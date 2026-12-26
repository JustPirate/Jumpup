#include "jumpup/engine/engine.hpp"
#include "jumpup/common/lt_compat.hpp"
#include "jumpup/diag/error_formatter.hpp"
#include "jumpup/stats/json.hpp"
#include "session_plugin.hpp"

#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/alert_types.hpp>
#include <libtorrent/announce_entry.hpp>
#include <libtorrent/disabled_disk_io.hpp>
#include <libtorrent/error_code.hpp>
#include <libtorrent/load_torrent.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/peer_info.hpp>
#include <libtorrent/read_resume_data.hpp>
#include <libtorrent/session_params.hpp>
#include <libtorrent/settings_pack.hpp>
#include <libtorrent/socket.hpp>
#include <libtorrent/torrent_flags.hpp>
#include <libtorrent/torrent_info.hpp>
#include <libtorrent/torrent_status.hpp>
#include <libtorrent/version.hpp>
#include <libtorrent/write_resume_data.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>
#include <limits>
#include <sstream>
#include <tuple>
#include <utility>

#if defined(__APPLE__)
#include <unistd.h>
#endif

namespace jumpup::engine {

namespace {

std::string to_lower_ascii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (const unsigned char ch : sv) {
        out.push_back(static_cast<char>(std::tolower(ch)));
    }
    return out;
}

std::string trim_ascii(std::string_view sv) {
    std::size_t start = 0;
    while (start < sv.size() &&
           std::isspace(static_cast<unsigned char>(sv[start]))) {
        ++start;
    }
    std::size_t end = sv.size();
    while (end > start &&
           std::isspace(static_cast<unsigned char>(sv[end - 1]))) {
        --end;
    }
    return std::string(sv.substr(start, end - start));
}

bool starts_with_ci(std::string_view hay, std::string_view prefix) {
    if (hay.size() < prefix.size()) {
        return false;
    }
    for (std::size_t i = 0; i < prefix.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(hay[i])) !=
            std::tolower(static_cast<unsigned char>(prefix[i]))) {
            return false;
        }
    }
    return true;
}

std::optional<uint16_t> parse_port_str(std::string_view sv) {
    if (sv.empty()) {
        return std::nullopt;
    }
    uint32_t val = 0;
    for (const unsigned char ch : sv) {
        if (!std::isdigit(ch)) {
            return std::nullopt;
        }
        val = val * 10u + static_cast<uint32_t>(ch - '0');
        if (val > 65535u) {
            return std::nullopt;
        }
    }
    if (val == 0u) {
        return std::nullopt;
    }
    return static_cast<uint16_t>(val);
}

bool parse_host_port_pair(std::string_view spec,
                          std::string& out_host,
                          uint16_t& out_port,
                          uint16_t default_port) {
    std::string trimmed = trim_ascii(spec);
    if (trimmed.empty()) {
        return false;
    }
    std::string_view sv(trimmed);

    if (sv.front() == '[') {
        const std::size_t close = sv.find(']');
        if (close == std::string_view::npos) {
            return false;
        }
        out_host = std::string(sv.substr(1, close - 1));
        std::string_view rest = sv.substr(close + 1);
        if (rest.empty()) {
            out_port = default_port;
            return !out_host.empty() && out_port != 0u;
        }
        if (rest.front() != ':') {
            return false;
        }
        const auto p = parse_port_str(rest.substr(1));
        if (!p.has_value()) {
            return false;
        }
        out_port = *p;
        return !out_host.empty();
    }

    const std::size_t colon_count =
        static_cast<std::size_t>(std::count(sv.begin(), sv.end(), ':'));
    if (colon_count == 0u) {
        out_host = std::string(sv);
        out_port = default_port;
        return !out_host.empty() && out_port != 0u;
    }
    if (colon_count == 1u) {
        const std::size_t pos = sv.find(':');
        out_host = std::string(sv.substr(0, pos));
        const auto p = parse_port_str(sv.substr(pos + 1));
        if (!p.has_value() || out_host.empty()) {
            return false;
        }
        out_port = *p;
        return true;
    }

    // Bare IPv6 address without port (requires default_port > 0).
    out_host = std::string(sv);
    out_port = default_port;
    return !out_host.empty() && out_port != 0u;
}

std::string normalize_ip_or_keep(std::string_view ip) {
    lt::error_code ec;
    const lt::address addr = lt::make_address(std::string(ip), ec);
    if (!ec) {
        return addr.to_string();
    }
    return std::string(ip);
}

bool is_self_listen_endpoint(std::string_view listen_csv,
                             std::string_view addr_str,
                             uint16_t port) {
    if (listen_csv.empty() || addr_str.empty() || port == 0u) {
        return false;
    }
    std::string norm_req;
    std::size_t pos = 0;
    while (pos < listen_csv.size()) {
        const std::size_t comma = listen_csv.find(',', pos);
        const std::string_view token =
            (comma == std::string_view::npos)
                ? listen_csv.substr(pos)
                : listen_csv.substr(pos, comma - pos);
        pos = (comma == std::string_view::npos) ? listen_csv.size()
                                                : (comma + 1u);

        std::string host;
        uint16_t listen_port = 0;
        if (!parse_host_port_pair(token, host, listen_port, 0)) {
            continue;
        }
        if (listen_port != port) {
            continue;
        }
        if (host == addr_str) {
            return true;
        }
        if (norm_req.empty()) {
            norm_req = normalize_ip_or_keep(addr_str);
        }
        if (normalize_ip_or_keep(host) == norm_req) {
            return true;
        }
    }
    return false;
}

common::Result<std::vector<char>> decode_base64_strict(std::string_view input) {
    static constexpr std::array<int8_t, 256> kDec = []() {
        std::array<int8_t, 256> t{};
        t.fill(-1);
        for (int i = 0; i < 26; ++i) {
            t[static_cast<std::size_t>('A' + i)] = static_cast<int8_t>(i);
            t[static_cast<std::size_t>('a' + i)] = static_cast<int8_t>(26 + i);
        }
        for (int i = 0; i < 10; ++i) {
            t[static_cast<std::size_t>('0' + i)] = static_cast<int8_t>(52 + i);
        }
        t[static_cast<std::size_t>('+')] = 62;
        t[static_cast<std::size_t>('/')] = 63;
        return t;
    }();

    std::string clean;
    clean.reserve(input.size());
    for (const unsigned char ch : input) {
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
            continue;
        }
        clean.push_back(static_cast<char>(ch));
    }

    if (clean.empty() || (clean.size() % 4u) != 0u) {
        return common::Result<std::vector<char>>::err(
            EINVAL, "Invalid base64 length");
    }

    std::vector<char> out;
    out.reserve((clean.size() / 4u) * 3u);

    const std::size_t n = clean.size();
    for (std::size_t i = 0; i < n; i += 4u) {
        const unsigned char c0 = static_cast<unsigned char>(clean[i]);
        const unsigned char c1 = static_cast<unsigned char>(clean[i + 1]);
        const unsigned char c2 = static_cast<unsigned char>(clean[i + 2]);
        const unsigned char c3 = static_cast<unsigned char>(clean[i + 3]);

        const int8_t v0 = kDec[c0];
        const int8_t v1 = kDec[c1];
        if (v0 < 0 || v1 < 0) {
            return common::Result<std::vector<char>>::err(
                EINVAL, "Invalid base64 character");
        }

        const bool last_quartet = (i + 4u == n);
        if (c2 == '=') {
            if (!last_quartet || c3 != '=') {
                return common::Result<std::vector<char>>::err(
                    EINVAL, "Invalid base64 padding");
            }
            const uint32_t triple =
                (static_cast<uint32_t>(v0) << 18) |
                (static_cast<uint32_t>(v1) << 12);
            out.push_back(static_cast<char>((triple >> 16) & 0xFFu));
            continue;
        }

        const int8_t v2 = kDec[c2];
        if (v2 < 0) {
            return common::Result<std::vector<char>>::err(
                EINVAL, "Invalid base64 character");
        }

        if (c3 == '=') {
            if (!last_quartet) {
                return common::Result<std::vector<char>>::err(
                    EINVAL, "Invalid base64 padding");
            }
            const uint32_t triple =
                (static_cast<uint32_t>(v0) << 18) |
                (static_cast<uint32_t>(v1) << 12) |
                (static_cast<uint32_t>(v2) << 6);
            out.push_back(static_cast<char>((triple >> 16) & 0xFFu));
            out.push_back(static_cast<char>((triple >> 8) & 0xFFu));
            continue;
        }

        const int8_t v3 = kDec[c3];
        if (v3 < 0) {
            return common::Result<std::vector<char>>::err(
                EINVAL, "Invalid base64 character");
        }

        const uint32_t triple =
            (static_cast<uint32_t>(v0) << 18) |
            (static_cast<uint32_t>(v1) << 12) |
            (static_cast<uint32_t>(v2) << 6) |
            static_cast<uint32_t>(v3);
        out.push_back(static_cast<char>((triple >> 16) & 0xFFu));
        out.push_back(static_cast<char>((triple >> 8) & 0xFFu));
        out.push_back(static_cast<char>(triple & 0xFFu));
    }

    if (out.empty()) {
        return common::Result<std::vector<char>>::err(
            EINVAL, "Decoded base64 payload is empty");
    }
    return common::Result<std::vector<char>>::ok(std::move(out));
}

bool is_usable_ipv4(std::string_view ip_str, std::string& out_norm) noexcept {
    return platform::is_usable_wan_ipv4(ip_str, &out_norm);
}

bool is_usable_ipv6(std::string_view ip_str, std::string& out_norm) noexcept {
    return platform::is_usable_wan_ipv6(ip_str, &out_norm);
}

std::string join_csv(const std::vector<std::string>& items) {
    std::string out;
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (i > 0u) {
            out.push_back(',');
        }
        out.append(items[i]);
    }
    return out;
}

std::string sha1_hex_lower(const lt::sha1_hash& h) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(h.size() * 2u);
    for (const auto b : h) {
        const auto v = static_cast<unsigned char>(b);
        out.push_back(kHex[(v >> 4) & 0x0Fu]);
        out.push_back(kHex[v & 0x0Fu]);
    }
    return out;
}

std::string torrent_state_string(const lt::torrent_status& st, bool paused) {
    if (paused && !st.is_finished && !st.is_seeding) {
        return "paused";
    }
    switch (st.state) {
        case lt::torrent_status::checking_files:
            return "checking_files";
        case lt::torrent_status::downloading_metadata:
            return "downloading_metadata";
        case lt::torrent_status::downloading:
            return "downloading";
        case lt::torrent_status::finished:
            return "finished";
        case lt::torrent_status::seeding:
            return "seeding";
        case lt::torrent_status::checking_resume_data:
            return "checking_resume_data";
    }
    return "unknown";
}

config::InterfacePolicyConfig resolve_effective_policy(
    const config::JumpUpConfig& cfg,
    bool has_config_mgr,
    std::string_view ifname,
    std::string_view native_id,
    const config::InterfacePolicyConfig& discovered_policy) {
    if (has_config_mgr) {
        if (!ifname.empty()) {
            if (const auto it = cfg.interfaces.find(std::string(ifname));
                it != cfg.interfaces.end()) {
                return it->second;
            }
        }
        if (!native_id.empty()) {
            if (const auto it = cfg.interfaces.find(std::string(native_id));
                it != cfg.interfaces.end()) {
                return it->second;
            }
        }
    }
    return discovered_policy;
}

int clamp_rate_limit(int64_t bps) noexcept {
    if (bps <= 0) {
        return 0;
    }
    const int64_t max_int = static_cast<int64_t>(std::numeric_limits<int>::max());
    return static_cast<int>(std::min(bps, max_int));
}

int normalize_max_connections(int32_t v) noexcept {
    if (v <= 0) {
        return 65535;
    }
    return std::max<int>(2, v);
}

int normalize_max_torrent_connections(int32_t v) noexcept {
    if (v <= 0) {
        return -1;
    }
    return std::max<int>(2, v);
}

std::string format_peer_flags(const lt::peer_info& p) {
    std::string out;
    if (p.flags & lt::peer_info::interesting) {
        out.push_back('D');
    }
    if (p.flags & lt::peer_info::remote_interested) {
        out.push_back('U');
    }
    if (p.flags & lt::peer_info::choked) {
        out.push_back('c');
    }
    if (p.flags & lt::peer_info::remote_choked) {
        out.push_back('C');
    }
    if (p.flags & lt::peer_info::seed) {
        out.push_back('S');
    }
    if (p.flags & lt::peer_info::optimistic_unchoke) {
        out.push_back('O');
    }
    if (p.flags & lt::peer_info::snubbed) {
        out.push_back('s');
    }
    if ((p.flags & lt::peer_info::rc4_encrypted) ||
        (p.flags & lt::peer_info::plaintext_encrypted)) {
        out.push_back('E');
    }
    if (!(p.flags & lt::peer_info::outgoing_connection)) {
        out.push_back('I');
    }
    if (p.flags & lt::peer_info::connecting) {
        out.push_back('?');
    }
    return out;
}

std::atomic<uint64_t> g_state_tmp_seq{1};

bool is_canonical_hex_id(std::string_view id) noexcept {
    if (id.size() != 40u && id.size() != 64u) {
        return false;
    }
    for (const char ch : id) {
        const bool is_digit = (ch >= '0' && ch <= '9');
        const bool is_lower_hex = (ch >= 'a' && ch <= 'f');
        if (!is_digit && !is_lower_hex) {
            return false;
        }
    }
    return true;
}

common::Result<void> atomic_write_bytes(const std::filesystem::path& target,
                                        const char* data,
                                        std::size_t size) {
    if (target.empty()) {
        return common::Result<void>::err(
            EINVAL, "target state file path must not be empty");
    }

    std::error_code ec;
    const auto parent = target.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, ec);
        if (ec) {
            return common::Result<void>::err(
                ec.value() != 0 ? ec.value() : EIO,
                "failed to create state directory '" + parent.string() +
                    "': " + ec.message());
        }
    }

    const uint64_t stamp = static_cast<uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const uint64_t seq = g_state_tmp_seq.fetch_add(1, std::memory_order_relaxed);
    const std::filesystem::path tmp_path(
        target.string() + ".tmp." + std::to_string(stamp) + "." +
        std::to_string(seq));

    {
        std::ofstream ofs(tmp_path, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open()) {
            const int err = errno != 0 ? errno : EIO;
            return common::Result<void>::err(
                common::Error::from_errno(
                    err, "open temp state file '" + tmp_path.string() + "'"));
        }
        if (size > 0u && data != nullptr) {
            ofs.write(data, static_cast<std::streamsize>(size));
        }
        ofs.flush();
        if (ofs.fail() || ofs.bad()) {
            const int err = errno != 0 ? errno : EIO;
            ofs.close();
            std::filesystem::remove(tmp_path, ec);
            return common::Result<void>::err(
                common::Error::from_errno(
                    err, "write temp state file '" + tmp_path.string() + "'"));
        }
    }

    std::filesystem::rename(tmp_path, target, ec);
    if (ec) {
        std::error_code rm_ec;
        std::filesystem::remove(tmp_path, rm_ec);
        return common::Result<void>::err(
            ec.value() != 0 ? ec.value() : EIO,
            "failed to rename temp state file to '" + target.string() +
                "': " + ec.message());
    }
    return common::Result<void>::ok();
}

common::Result<std::vector<char>> read_file_bytes(
    const std::filesystem::path& path) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) {
        const int err = errno != 0 ? errno : EIO;
        return common::Result<std::vector<char>>::err(
            common::Error::from_errno(err, "open '" + path.string() + "'"));
    }
    const auto end_pos = ifs.tellg();
    if (end_pos < 0) {
        return common::Result<std::vector<char>>::err(
            EIO, "failed to determine size of '" + path.string() + "'");
    }
    const auto len = static_cast<std::size_t>(end_pos);
    std::vector<char> buf(len);
    ifs.seekg(0, std::ios::beg);
    if (len > 0u) {
        ifs.read(buf.data(), static_cast<std::streamsize>(len));
    }
    if (ifs.bad() || (len > 0u && ifs.fail())) {
        const int err = errno != 0 ? errno : EIO;
        return common::Result<std::vector<char>>::err(
            common::Error::from_errno(err, "read '" + path.string() + "'"));
    }
    return common::Result<std::vector<char>>::ok(std::move(buf));
}

struct PersistedMetaInfo {
    std::string save_dir{};
    bool user_paused = false;
    bool disk_paused = false;
    std::string magnet_uri{};
};

bool is_enospc_error(const lt::error_code& ec) noexcept {
    if (!ec) {
        return false;
    }
    if (ec == std::errc::no_space_on_device || ec.value() == ENOSPC) {
        return true;
    }
    return ec.default_error_condition() == std::errc::no_space_on_device;
}

std::string disk_state_string(DiskSpaceState s) {
    switch (s) {
        case DiskSpaceState::Ok:
            return "ok";
        case DiskSpaceState::Low:
            return "low";
        case DiskSpaceState::Full:
            return "full";
        case DiskSpaceState::Unknown:
            return "unknown";
    }
    return "unknown";
}

std::string format_bytes_human(uint64_t bytes) {
    constexpr uint64_t kKiB = 1024ULL;
    constexpr uint64_t kMiB = 1024ULL * 1024ULL;
    constexpr uint64_t kGiB = 1024ULL * 1024ULL * 1024ULL;
    std::ostringstream oss;
    oss.precision(1);
    oss << std::fixed;
    if (bytes >= kGiB) {
        oss << (static_cast<double>(bytes) / static_cast<double>(kGiB)) << " GiB";
    } else if (bytes >= kMiB) {
        oss << (static_cast<double>(bytes) / static_cast<double>(kMiB)) << " MiB";
    } else if (bytes >= kKiB) {
        oss << (static_cast<double>(bytes) / static_cast<double>(kKiB)) << " KiB";
    } else {
        oss << bytes << " B";
    }
    return oss.str();
}

std::optional<PersistedMetaInfo> parse_persisted_meta(
    const std::filesystem::path& path,
    std::string_view expected_id,
    diag::Logger* logger) {
    const auto raw = read_file_bytes(path);
    if (!raw) {
        if (logger != nullptr) {
            logger->warn("engine",
                         "Failed to read meta file '" + path.string() +
                             "': " + raw.error().message);
        }
        return std::nullopt;
    }

    const std::string_view sv(raw.value().data(), raw.value().size());
    const auto parsed = stats::parse_json(sv);
    if (!parsed || !parsed.value().is_object()) {
        if (logger != nullptr) {
            logger->warn("engine",
                         "Corrupt meta JSON in '" + path.string() + "'");
        }
        return std::nullopt;
    }

    const auto& root = parsed.value();
    if (const auto* id_val = root.find("id")) {
        if (const auto* id_str = id_val->as_string()) {
            if (!id_str->empty() && *id_str != expected_id) {
                if (logger != nullptr) {
                    logger->warn("engine",
                                 "Meta id mismatch in '" + path.string() +
                                     "': expected '" +
                                     std::string(expected_id) + "', got '" +
                                     *id_str + "'");
                }
                return std::nullopt;
            }
        }
    }

    PersistedMetaInfo out{};
    if (const auto* sd = root.find("save_dir")) {
        if (const auto* s = sd->as_string()) {
            out.save_dir = *s;
        }
    }
    if (const auto* up = root.find("user_paused")) {
        if (const auto b = up->as_bool()) {
            out.user_paused = *b;
        }
    }
    if (const auto* dp = root.find("disk_paused")) {
        if (const auto b = dp->as_bool()) {
            out.disk_paused = *b;
        }
    }
    if (const auto* mu = root.find("magnet_uri")) {
        if (const auto* s = mu->as_string()) {
            out.magnet_uri = *s;
        }
    }
    return out;
}

struct RouteAntileakWanSpec {
    std::string ifname{};
    std::string native_id{};
    uint32_t ifindex = 0;
    uint32_t fwmark = 0;
    common::RouteTableId table_id = 0;
    platform::PlatformInterfaceInfo platform_info{};
    config::InterfacePolicyConfig policy{};
    bool is_eligible_wan = false;
    bool metered_cap_reached = false;
    bool active = false;
};

#if defined(__APPLE__)
std::optional<uint32_t> parse_positive_uid_env(const char* name) noexcept {
    const char* raw = std::getenv(name);
    if (raw == nullptr || raw[0] == '\0') {
        return std::nullopt;
    }
    const std::string_view sv(raw);
    for (const char ch : sv) {
        if (ch < '0' || ch > '9') {
            return std::nullopt;
        }
    }
    uint32_t val = 0;
    const auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), val, 10);
    if (ec != std::errc{} || ptr != sv.data() + sv.size() || val == 0u) {
        return std::nullopt;
    }
    return val;
}

std::optional<uint32_t> resolve_apple_pf_uid() noexcept {
    if (const auto u = parse_positive_uid_env("JUMPUP_PF_UID")) {
        return u;
    }
    if (const auto u = parse_positive_uid_env("SUDO_UID")) {
        return u;
    }
    const uid_t uid = ::getuid();
    if (uid > 0) {
        return static_cast<uint32_t>(uid);
    }
    return std::nullopt;
}
#endif

void sync_routes_and_antileak_impl(
    const EngineDependencies& deps,
    const config::GeneralConfig& general_cfg,
    const std::vector<RouteAntileakWanSpec>& wans,
    std::mutex& policy_mutex,
    std::map<std::string, uint32_t>& applied_routes,
    bool allow_strict_unmarked,
    std::atomic<bool>& warned_strict_unmarked) {
    std::optional<uint32_t> mptcp_mark;
    if (deps.active_mptcp_fwmark_provider) {
        const auto m = deps.active_mptcp_fwmark_provider();
        if (m.has_value() && *m != 0u) {
            mptcp_mark = *m;
        }
    }
#if defined(__APPLE__)
    const std::optional<uint32_t> apple_pf_uid = resolve_apple_pf_uid();
#endif

    auto has_usable_ipv4 = [](const std::vector<platform::IpPrefix>& addrs) {
        std::string norm;
        for (const auto& v4 : addrs) {
            if (is_usable_ipv4(v4.address, norm)) {
                return true;
            }
        }
        return false;
    };
    auto has_usable_ipv6 = [](const std::vector<platform::IpPrefix>& addrs) {
        std::string norm;
        for (const auto& v6 : addrs) {
            if (is_usable_ipv6(v6.address, norm)) {
                return true;
            }
        }
        return false;
    };
    auto is_route_ready = [&has_usable_ipv4, &has_usable_ipv6](
                              const RouteAntileakWanSpec& w) {
        return w.policy.enabled && w.is_eligible_wan &&
               w.platform_info.admin_up && w.platform_info.carrier_up &&
               (has_usable_ipv4(w.platform_info.ipv4_addrs) ||
                has_usable_ipv6(w.platform_info.ipv6_addrs)) &&
               !(w.policy.is_metered && w.metered_cap_reached);
    };

    if (deps.route_ctrl != nullptr) {
        std::map<std::string, uint32_t> prev_routes;
        {
            std::lock_guard<std::mutex> plk(policy_mutex);
            prev_routes = applied_routes;
        }

        std::map<std::string, uint32_t> next_routes;
        for (const auto& w : wans) {
            if (!is_route_ready(w) || w.native_id.empty()) {
                continue;
            }
            platform::WanRouteSpec spec{};
            spec.native_id = w.native_id;
            spec.display_name = w.ifname;
            spec.ifindex = w.ifindex;
            for (const auto& v4 : w.platform_info.ipv4_addrs) {
                std::string norm;
                if (is_usable_ipv4(v4.address, norm)) {
                    spec.ipv4_cidr = platform::IpPrefix{norm, v4.prefix_len};
                    break;
                }
            }
            spec.gateway_v4 = w.platform_info.gateway_v4;
            for (const auto& v6 : w.platform_info.ipv6_addrs) {
                std::string norm;
                if (is_usable_ipv6(v6.address, norm)) {
                    spec.ipv6_cidr = platform::IpPrefix{norm, v6.prefix_len};
                    break;
                }
            }
            spec.gateway_v6 = w.platform_info.gateway_v6;
            if (w.fwmark != 0u) {
                spec.fwmark = w.fwmark;
            }
            if (w.table_id != 0u) {
                spec.table_id = w.table_id;
            }
            if (mptcp_mark.has_value()) {
                spec.preserve_fwmarks.push_back(*mptcp_mark);
            }
#if defined(__APPLE__)
            spec.uid = apple_pf_uid;
#endif

            std::vector<std::string> warnings;
            const auto res = deps.route_ctrl->apply_wan_route(spec, &warnings);
            if (!res && deps.logger != nullptr) {
                deps.logger->warn(
                    "engine",
                    "apply_wan_route failed for " + w.ifname + ": " +
                        res.error().message);
            }
            next_routes[w.native_id] = w.ifindex;
        }

        for (const auto& [old_id, old_idx] : prev_routes) {
            if (next_routes.find(old_id) == next_routes.end()) {
                const auto res =
                    deps.route_ctrl->remove_wan_route(old_id, old_idx);
                if (!res && deps.logger != nullptr) {
                    deps.logger->warn(
                        "engine",
                        "remove_wan_route failed for " + old_id + ": " +
                            res.error().message);
                }
            }
        }

        std::lock_guard<std::mutex> plk(policy_mutex);
        applied_routes = std::move(next_routes);
    }

    bool effective_strict_unmarked = general_cfg.strict_unmarked;
    if (effective_strict_unmarked && !allow_strict_unmarked) {
        effective_strict_unmarked = false;
        if (!warned_strict_unmarked.exchange(true, std::memory_order_acq_rel)) {
            constexpr std::string_view kClampMsg =
                "strict_unmarked requires SO_MARK (CAP_NET_ADMIN); unprivileged "
                "mode enforces per-interface denied drops and SteerPolicyBridge "
                "0-WAN denial";
            if (deps.logger != nullptr) {
                deps.logger->warn("engine", std::string(kClampMsg));
            }
            if (deps.alerts != nullptr) {
                deps.alerts->push_alert(diag::AlertSeverity::Warning, "engine",
                                        "STRICT_UNMARKED_CLAMPED", kClampMsg);
            }
        }
    }

    if (deps.antileak_ctrl != nullptr) {
        platform::AntileakPolicy anti{};
        anti.strict_unmarked = effective_strict_unmarked;
        anti.block_dns_leaks = general_cfg.block_dns_leaks;
#if defined(__APPLE__)
        anti.uid = apple_pf_uid;
#endif
        for (const auto& w : wans) {
            if (w.native_id.empty()) {
                continue;
            }
            const bool route_ready = is_route_ready(w);
            if (w.active && route_ready) {
                anti.allowed_wans.push_back(platform::AllowedWanBinding{
                    w.native_id,
                    w.ifname,
                    w.ifindex,
                    w.fwmark,
                });
                if (mptcp_mark.has_value()) {
                    anti.extra_bindings.push_back(platform::AllowedWanBinding{
                        w.native_id,
                        w.ifname,
                        w.ifindex,
                        *mptcp_mark,
                    });
                }
            } else if (route_ready) {
                if (w.fwmark != 0u) {
                    anti.extra_bindings.push_back(platform::AllowedWanBinding{
                        w.native_id,
                        w.ifname,
                        w.ifindex,
                        w.fwmark,
                    });
                }
            } else {
                anti.denied_native_ids.push_back(w.native_id);
            }
        }
        const auto res = deps.antileak_ctrl->sync_antileak(anti);
        if (!res && deps.logger != nullptr) {
            deps.logger->warn(
                "engine",
                "sync_antileak failed: " + res.error().message);
        }
    }
}

}  // namespace

// -----------------------------------------------------------------------------
// Disk Space Monitoring
// -----------------------------------------------------------------------------

DiskStatusSnapshot query_disk_status(const std::filesystem::path& target_dir,
                                     uint64_t warn_threshold_bytes) {
    DiskStatusSnapshot out{};
    out.path = target_dir.string();
    out.warn_threshold_bytes = warn_threshold_bytes;
    out.status = "unknown";
    out.state = DiskSpaceState::Unknown;

    if (target_dir.empty()) {
        out.error = "save_dir is empty";
        return out;
    }

    std::filesystem::path probe = target_dir.lexically_normal();
    if (probe.is_relative()) {
        std::error_code abs_ec;
        const auto abs_p = std::filesystem::absolute(probe, abs_ec);
        if (!abs_ec && !abs_p.empty()) {
            probe = abs_p.lexically_normal();
        }
    }

    std::filesystem::path existing_dir;
    for (int depth = 0; depth < 256 && !probe.empty(); ++depth) {
        std::error_code ex_ec;
        if (std::filesystem::exists(probe, ex_ec) && !ex_ec) {
            std::error_code dir_ec;
            if (std::filesystem::is_directory(probe, dir_ec) && !dir_ec) {
                existing_dir = probe;
                break;
            }
        }
        const auto parent = probe.parent_path();
        if (parent.empty() || parent == probe) {
            break;
        }
        probe = parent;
    }

    if (existing_dir.empty()) {
        out.error = "No existing ancestor directory found";
        return out;
    }

    std::error_code sp_ec;
    const auto sp = std::filesystem::space(existing_dir, sp_ec);
    if (sp_ec || sp.capacity == static_cast<std::uintmax_t>(-1) ||
        sp.available == static_cast<std::uintmax_t>(-1)) {
        out.error = sp_ec ? sp_ec.message() : "filesystem space unavailable";
        return out;
    }

    out.available_bytes = static_cast<uint64_t>(sp.available);
    out.total_bytes = static_cast<uint64_t>(sp.capacity);
    if (out.available_bytes < kDiskCriticalFreeBytes) {
        out.state = DiskSpaceState::Full;
        out.status = "full";
    } else if (warn_threshold_bytes > 0u &&
               out.available_bytes < warn_threshold_bytes) {
        out.state = DiskSpaceState::Low;
        out.status = "low";
    } else {
        out.state = DiskSpaceState::Ok;
        out.status = "ok";
    }
    return out;
}

// -----------------------------------------------------------------------------
// State Directory Resolution
// -----------------------------------------------------------------------------

std::optional<std::filesystem::path> resolve_default_state_dir() {
    auto env_nonempty = [](const char* name) -> std::optional<std::string> {
        const char* val = std::getenv(name);
        if (val == nullptr || val[0] == '\0') {
            return std::nullopt;
        }
        return std::string(val);
    };
    StatePathEnv env{};
    env.home = env_nonempty("HOME");
    env.xdg_data_home = env_nonempty("XDG_DATA_HOME");
    env.local_app_data = env_nonempty("LOCALAPPDATA");
    env.app_data = env_nonempty("APPDATA");
    return resolve_default_state_dir(env);
}

std::optional<std::filesystem::path> resolve_default_state_dir(
    const StatePathEnv& env) {
#if defined(_WIN32)
    if (env.local_app_data.has_value() && !env.local_app_data->empty()) {
        return std::filesystem::path(*env.local_app_data) / "jumpup" / "state";
    }
    if (env.app_data.has_value() && !env.app_data->empty()) {
        return std::filesystem::path(*env.app_data) / "jumpup" / "state";
    }
    if (env.home.has_value() && !env.home->empty()) {
        return std::filesystem::path(*env.home) / "AppData" / "Local" /
               "jumpup" / "state";
    }
    return std::nullopt;
#else
    if (env.xdg_data_home.has_value() && !env.xdg_data_home->empty()) {
        return std::filesystem::path(*env.xdg_data_home) / "jumpup" / "state";
    }
    if (env.home.has_value() && !env.home->empty()) {
        return std::filesystem::path(*env.home) / ".local" / "share" /
               "jumpup" / "state";
    }
    return std::nullopt;
#endif
}

// -----------------------------------------------------------------------------
// DelegatingQuarantineEnforcer
// -----------------------------------------------------------------------------

void DelegatingQuarantineEnforcer::bind(
    verifier::IQuarantineEnforcer* target) noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    target_ = target;
}

verifier::IQuarantineEnforcer* DelegatingQuarantineEnforcer::target() const noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    return target_;
}

void DelegatingQuarantineEnforcer::block_peer_ip(std::string_view remote_ip,
                                                 std::string_view reason) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (target_ != nullptr) {
        target_->block_peer_ip(remote_ip, reason);
    }
}

void DelegatingQuarantineEnforcer::disconnect_peer_ip(std::string_view remote_ip,
                                                      std::string_view reason) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (target_ != nullptr) {
        target_->disconnect_peer_ip(remote_ip, reason);
    }
}

// -----------------------------------------------------------------------------
// TrackerEndpointSet
// -----------------------------------------------------------------------------

void TrackerEndpointSet::parse_and_collect(std::string_view spec,
                                             lt::io_context* resolver_ios,
                                             std::vector<TrackerEndpoint>& out) {
    std::string s = trim_ascii(spec);
    if (s.empty()) {
        return;
    }

    uint16_t default_port = 0;
    std::string_view rest(s);
    const std::size_t scheme_pos = rest.find("://");
    if (scheme_pos != std::string_view::npos) {
        const std::string_view scheme = rest.substr(0, scheme_pos);
        if (starts_with_ci(scheme, "http") && scheme.size() == 4u) {
            default_port = 80;
        } else if (starts_with_ci(scheme, "https") && scheme.size() == 5u) {
            default_port = 443;
        } else if (starts_with_ci(scheme, "udp") && scheme.size() == 3u) {
            default_port = 80;
        } else if (starts_with_ci(scheme, "ws") && scheme.size() == 2u) {
            default_port = 80;
        } else if (starts_with_ci(scheme, "wss") && scheme.size() == 3u) {
            default_port = 443;
        } else {
            return;
        }
        rest = rest.substr(scheme_pos + 3u);
        const std::size_t path_pos = rest.find_first_of("/?#");
        if (path_pos != std::string_view::npos) {
            rest = rest.substr(0, path_pos);
        }
        const std::size_t at_pos = rest.rfind('@');
        if (at_pos != std::string_view::npos) {
            rest = rest.substr(at_pos + 1u);
        }
    }

    std::string host;
    uint16_t port = 0;
    if (!parse_host_port_pair(rest, host, port, default_port)) {
        return;
    }

    lt::error_code ec;
    const lt::address addr = lt::make_address(host, ec);
    if (!ec) {
        out.push_back(TrackerEndpoint{addr.to_string(), port});
        return;
    }

    if (resolver_ios == nullptr) {
        return;
    }

    boost::system::error_code bec;
    boost::asio::ip::tcp::resolver resolver(*resolver_ios);
    const auto results = resolver.resolve(host, std::to_string(port), bec);
    if (bec) {
        return;
    }
    for (const auto& entry : results) {
        out.push_back(TrackerEndpoint{
            entry.endpoint().address().to_string(), port});
    }
}

void TrackerEndpointSet::add_ip_port(std::string ip, uint16_t port) {
    if (ip.empty() || port == 0u) {
        return;
    }
    std::string norm = normalize_ip_or_keep(ip);
    std::unique_lock<std::shared_mutex> lock(mutex_);
    endpoints_.insert(TrackerEndpoint{std::move(norm), port});
}

void TrackerEndpointSet::add_url_or_hostport(std::string_view spec,
                                             lt::io_context* resolver_ios) {
    std::vector<TrackerEndpoint> parsed;
    parse_and_collect(spec, resolver_ios, parsed);
    if (parsed.empty()) {
        return;
    }
    std::unique_lock<std::shared_mutex> lock(mutex_);
    for (auto& ep : parsed) {
        endpoints_.insert(std::move(ep));
    }
}

void TrackerEndpointSet::replace_bootstrap_nodes(
    const std::vector<std::string>& specs,
    lt::io_context* resolver_ios) {
    std::vector<TrackerEndpoint> parsed;
    for (const auto& spec : specs) {
        parse_and_collect(spec, resolver_ios, parsed);
    }
    std::unique_lock<std::shared_mutex> lock(mutex_);
    bootstrap_endpoints_.clear();
    for (auto& ep : parsed) {
        bootstrap_endpoints_.insert(std::move(ep));
    }
}

void TrackerEndpointSet::clear() {
    std::unique_lock<std::shared_mutex> lock(mutex_);
    endpoints_.clear();
    bootstrap_endpoints_.clear();
}

bool TrackerEndpointSet::contains(std::string_view ip, uint16_t port) const {
    if (ip.empty() || port == 0u) {
        return false;
    }
    const TrackerEndpoint key{normalize_ip_or_keep(ip), port};
    std::shared_lock<std::shared_mutex> lock(mutex_);
    return endpoints_.find(key) != endpoints_.end() ||
           bootstrap_endpoints_.find(key) != bootstrap_endpoints_.end();
}

std::size_t TrackerEndpointSet::size() const {
    std::shared_lock<std::shared_mutex> lock(mutex_);
    if (bootstrap_endpoints_.empty()) {
        return endpoints_.size();
    }
    if (endpoints_.empty()) {
        return bootstrap_endpoints_.size();
    }
    std::set<TrackerEndpoint> merged = endpoints_;
    merged.insert(bootstrap_endpoints_.begin(), bootstrap_endpoints_.end());
    return merged.size();
}

std::vector<TrackerEndpoint> TrackerEndpointSet::entries() const {
    std::shared_lock<std::shared_mutex> lock(mutex_);
    std::set<TrackerEndpoint> merged = endpoints_;
    merged.insert(bootstrap_endpoints_.begin(), bootstrap_endpoints_.end());
    return std::vector<TrackerEndpoint>(merged.begin(), merged.end());
}

// -----------------------------------------------------------------------------
// TorrentEngine
// -----------------------------------------------------------------------------

TorrentEngine::TorrentEngine(EngineDependencies deps, EngineOptions options)
    : deps_(std::move(deps)), options_(std::move(options)) {}

TorrentEngine::~TorrentEngine() {
    stop();
}

bool TorrentEngine::is_running() const noexcept {
    return lifecycle_state_.load(std::memory_order_acquire) ==
           LifecycleState::Running;
}

common::Result<void> TorrentEngine::start() {
    std::lock_guard<std::mutex> lock(lifecycle_mutex_);
    if (lifecycle_state_.load(std::memory_order_acquire) ==
        LifecycleState::Running) {
        return common::Result<void>::ok();
    }

    if (deps_.logger != nullptr) {
        deps_.logger->info("engine", "Starting TorrentEngine");
    }

    {
        std::lock_guard<std::mutex> plk(pump_mutex_);
        stop_requested_ = false;
        alert_pending_ = false;
        pending_resume_saves_ = 0;
        shutting_down_resume_ = false;
    }

    io_ctx_ = std::make_unique<lt::io_context>();
    work_guard_ = std::make_unique<WorkGuard>(lt::make_work_guard(*io_ctx_));
    io_thread_ = std::thread([this]() { io_ctx_->run(); });

    const ComputedPolicy init_pol = compute_network_policy();

#if defined(__linux__)
    update_steer_wan_bindings(deps_.steer_bridge, init_pol);
#endif

    {
        std::vector<RouteAntileakWanSpec> ra_wans;
        ra_wans.reserve(init_pol.wans.size());
        for (const auto& w : init_pol.wans) {
            ra_wans.push_back(RouteAntileakWanSpec{
                w.ifname,
                w.native_id,
                w.ifindex,
                w.fwmark,
                w.table_id,
                w.platform_info,
                w.policy,
                w.is_eligible_wan,
                w.metered_cap_reached,
                w.active,
            });
        }
        sync_routes_and_antileak_impl(deps_, init_pol.config.general, ra_wans,
                                      policy_mutex_, applied_routes_,
                                      options_.allow_strict_unmarked,
                                      warned_strict_unmarked_);
    }

    tracker_endpoints_.replace_bootstrap_nodes(
        init_pol.enable_dht ? init_pol.dht_bootstrap_nodes
                            : std::vector<std::string>{},
        (init_pol.enable_dht && options_.resolve_tracker_hostnames)
            ? io_ctx_.get()
            : nullptr);

    const bool eff_lsd =
        (deps_.config_mgr != nullptr)
            ? init_pol.config.general.enable_lsd
            : (options_.enable_lsd || init_pol.config.general.enable_lsd);
    const bool eff_upnp =
        (deps_.config_mgr != nullptr)
            ? (init_pol.config.general.enable_upnp || options_.enable_upnp)
            : options_.enable_upnp;
    const bool eff_natpmp =
        (deps_.config_mgr != nullptr)
            ? (init_pol.config.general.enable_natpmp || options_.enable_natpmp)
            : options_.enable_natpmp;
    const uint64_t eff_disk_warn =
        (deps_.config_mgr != nullptr && options_.disk_warn_free_bytes == 1073741824ULL)
            ? init_pol.config.general.disk_warn_free_bytes
            : options_.disk_warn_free_bytes;
    const bool eff_pause_disk_full =
        (deps_.config_mgr != nullptr && options_.pause_on_disk_full)
            ? init_pol.config.general.pause_on_disk_full
            : options_.pause_on_disk_full;
    const std::string eff_save_dir =
        !init_pol.config.general.save_dir.empty()
            ? init_pol.config.general.save_dir
            : config::default_save_dir();

    {
        std::lock_guard<std::mutex> plk(policy_mutex_);
        current_listen_interfaces_ = init_pol.listen_interfaces;
        current_outgoing_interfaces_ = init_pol.outgoing_interfaces;
        applied_incoming_tcp_ = init_pol.enable_incoming_tcp;
        applied_incoming_utp_ = init_pol.enable_incoming_utp;
        applied_outgoing_tcp_ = init_pol.enable_outgoing_tcp;
        applied_outgoing_utp_ = init_pol.enable_outgoing_utp;
        applied_dht_ = init_pol.enable_dht;
        applied_dht_bootstrap_nodes_ =
            init_pol.enable_dht ? init_pol.dht_bootstrap_nodes
                                : std::vector<std::string>{};
        applied_max_dl_bps_ = init_pol.config.general.max_download_rate_bps;
        applied_max_ul_bps_ = init_pol.config.general.max_upload_rate_bps;
        applied_max_conns_ = init_pol.config.general.max_connections;
        applied_max_conns_per_torrent_ =
            init_pol.config.general.max_connections_per_torrent;
        applied_enable_pex_ = init_pol.config.general.enable_pex;
        applied_enable_lsd_ = eff_lsd;
        applied_enable_upnp_ = eff_upnp;
        applied_enable_natpmp_ = eff_natpmp;
        effective_disk_warn_bytes_ = eff_disk_warn;
        effective_pause_on_disk_full_ = eff_pause_disk_full;
        effective_save_dir_ = eff_save_dir;
        last_synced_general_ = init_pol.config.general;
        ip_to_wan_ = init_pol.ip_to_wan;
        wan_to_fwmark_ = init_pol.wan_to_fwmark;
    }

    lt::settings_pack sp;
    sp.set_str(lt::settings_pack::user_agent, options_.user_agent);
    sp.set_str(lt::settings_pack::peer_fingerprint, options_.peer_fingerprint);
    sp.set_bool(lt::settings_pack::enable_upnp, eff_upnp);
    sp.set_bool(lt::settings_pack::enable_natpmp, eff_natpmp);
    sp.set_bool(lt::settings_pack::enable_lsd, eff_lsd);
    sp.set_int(lt::settings_pack::download_rate_limit,
               clamp_rate_limit(init_pol.config.general.max_download_rate_bps));
    sp.set_int(lt::settings_pack::upload_rate_limit,
               clamp_rate_limit(init_pol.config.general.max_upload_rate_bps));
    sp.set_int(lt::settings_pack::connections_limit,
               normalize_max_connections(init_pol.config.general.max_connections));
    sp.set_int(lt::settings_pack::min_reconnect_time, 1);
    sp.set_bool(lt::settings_pack::allow_multiple_connections_per_ip,
                options_.allow_multiple_connections_per_ip);
    sp.set_bool(lt::settings_pack::enable_dht, init_pol.enable_dht);
    if (init_pol.enable_dht && !init_pol.dht_bootstrap_nodes.empty()) {
        sp.set_str(lt::settings_pack::dht_bootstrap_nodes,
                   join_csv(init_pol.dht_bootstrap_nodes));
    }
    sp.set_bool(lt::settings_pack::enable_outgoing_tcp,
                init_pol.enable_outgoing_tcp);
    sp.set_bool(lt::settings_pack::enable_outgoing_utp,
                init_pol.enable_outgoing_utp);
    sp.set_bool(lt::settings_pack::enable_incoming_tcp,
                init_pol.enable_incoming_tcp);
    sp.set_bool(lt::settings_pack::enable_incoming_utp,
                init_pol.enable_incoming_utp);
    sp.set_str(lt::settings_pack::listen_interfaces, init_pol.listen_interfaces);
    sp.set_str(lt::settings_pack::outgoing_interfaces,
               init_pol.outgoing_interfaces);

    const lt::alert_category_t mask =
        lt::alert_category::error | lt::alert_category::status |
        lt::alert_category::storage |
        lt::alert_category::peer | lt::alert_category::tracker |
        lt::alert_category::connect | lt::alert_category::ip_block |
        lt::alert_category::dht | lt::alert_category::piece_progress |
        lt::alert_category::block_progress;
    sp.set_int(lt::settings_pack::alert_mask,
               static_cast<int>(static_cast<unsigned int>(mask)));

    SteeredClaimFn claim_fn;
#if defined(__linux__)
    if (deps_.steer_bridge != nullptr) {
        claim_fn = [this](std::string_view remote_ep) {
            return claim_steered_connection(remote_ep);
        };
    }
#endif

    session_plugin_ = std::make_shared<JumpUpSessionPlugin>(
        deps_.verifier,
        deps_.bw_meter,
        deps_.peer_sched,
        [this](const lt::tcp::endpoint& local, const lt::tcp::endpoint& remote) {
            return resolve_wan_for_endpoints(local, remote);
        },
        [this](std::string_view remote_ep, std::string_view wan_ifname) {
            cache_peer_wan(remote_ep, wan_ifname);
        },
        std::move(claim_fn));

    lt::session_params params(std::move(sp));
    if (options_.disable_disk_io) {
        params.disk_io_constructor = lt::disabled_disk_io_constructor;
    }
#if defined(__APPLE__)
    // Homebrew's libtorrent-rasterbar bottle and Boost bottle can have an
    // external io_context ABI mismatch on macOS kqueue_reactor; keep the
    // session's io_context internal to libtorrent on macOS.
    params.extensions.push_back(session_plugin_);
    ses_ = std::make_unique<lt::session>(std::move(params));
#else
    ses_ = std::make_unique<lt::session>(std::move(params), *io_ctx_);
#endif

    if (deps_.verifier != nullptr) {
        alert_bridge_ =
            std::make_unique<verifier::LtVerifierAlertBridge>(*deps_.verifier);
    }

#if !defined(__APPLE__)
    ses_->add_extension(session_plugin_);
#endif

    auto disconnect_peer_fn = [this](std::string_view remote_ip,
                                     std::string_view) {
        if (lifecycle_state_.load(std::memory_order_acquire) !=
            LifecycleState::Running) {
            return;
        }
        std::string ip_copy(remote_ip);
        if (ip_copy.empty() || !session_plugin_) {
            return;
        }
#if defined(__APPLE__)
        session_plugin_->enqueue_disconnect_peers_by_ip(std::move(ip_copy));
#else
        if (!io_ctx_) {
            return;
        }
        if (std::this_thread::get_id() == io_thread_.get_id()) {
            session_plugin_->disconnect_peers_by_ip(ip_copy);
            return;
        }
        auto plugin = session_plugin_;
        auto done = std::make_shared<std::promise<void>>();
        auto fut = done->get_future();
        lt::dispatch(*io_ctx_,
                     [this,
                      plugin = std::move(plugin),
                      ip = std::move(ip_copy),
                      done = std::move(done)]() mutable {
                         if (lifecycle_state_.load(std::memory_order_acquire) ==
                             LifecycleState::Running) {
                             plugin->disconnect_peers_by_ip(ip);
                         }
                         done->set_value();
                     });
        if (options_.io_sync_timeout.count() > 0) {
            (void)fut.wait_for(options_.io_sync_timeout);
        }
#endif
    };

    quarantine_enforcer_ = std::make_unique<verifier::LtQuarantineEnforcer>(
        *ses_, std::move(disconnect_peer_fn));
    if (deps_.quarantine_proxy != nullptr) {
        deps_.quarantine_proxy->bind(quarantine_enforcer_.get());
    }

    ses_->set_alert_notify([this]() {
        {
            std::lock_guard<std::mutex> lk(pump_mutex_);
            alert_pending_ = true;
        }
        pump_cv_.notify_one();
    });

    lifecycle_state_.store(LifecycleState::Running, std::memory_order_release);

    if (deps_.config_mgr != nullptr) {
        config_sub_id_ = deps_.config_mgr->subscribe(
            [this](const config::ConfigChangeEvent&) {
                if (is_running()) {
                    sync_wan_network_policy();
                }
            });
    }
    if (deps_.recovery_mgr == nullptr && deps_.net_discover != nullptr) {
        discover_sub_id_ = deps_.net_discover->subscribe(
            [this](const net_discover::NetDiscoveryEvent&) {
                if (is_running()) {
                    sync_wan_network_policy();
                }
            });
    }

#if defined(__linux__)
    if (deps_.steer_bridge != nullptr) {
        deps_.steer_bridge->set_resolver(make_steer_resolver());
    }
#endif

    // Restore persisted torrents before spawning pump_thread_ so immediate
    // alerts (e.g., torrent_checked_alert) always see populated torrents_.
    {
        std::lock_guard<std::mutex> dlk(dns_mutex_);
        dns_stop_requested_ = false;
        pending_tracker_dns_.clear();
    }
    dns_thread_ = std::thread([this]() { dns_loop(); });

    restore_persisted_torrents();

    pump_thread_ = std::thread([this]() { pump_loop(); });

    sync_wan_network_policy();
    run_disk_check_internal();
    return common::Result<void>::ok();
}

void TorrentEngine::stop() {
    std::lock_guard<std::mutex> lock(lifecycle_mutex_);
    if (lifecycle_state_.load(std::memory_order_acquire) ==
        LifecycleState::Stopped) {
        return;
    }

    lifecycle_state_.store(LifecycleState::Stopping, std::memory_order_release);

    if (deps_.config_mgr != nullptr && config_sub_id_ != 0u) {
        deps_.config_mgr->unsubscribe(config_sub_id_);
        config_sub_id_ = 0;
    }
    if (deps_.net_discover != nullptr && discover_sub_id_ != 0u) {
        deps_.net_discover->unsubscribe(discover_sub_id_);
        discover_sub_id_ = 0;
    }

    if (deps_.quarantine_proxy != nullptr) {
        deps_.quarantine_proxy->bind(nullptr);
    }

#if defined(__linux__)
    if (deps_.steer_bridge != nullptr) {
        deps_.steer_bridge->clear_resolver();
    }
#endif

    // Wait for any in-flight EngineControl / IEngineStatsProvider / torrent ops.
    {
        std::unique_lock<std::shared_mutex> api_lock(api_mutex_);
    }

    flush_resume_state_on_shutdown();

    {
        std::lock_guard<std::mutex> dlk(dns_mutex_);
        dns_stop_requested_ = true;
        pending_tracker_dns_.clear();
    }
    dns_cv_.notify_all();
    if (dns_thread_.joinable()) {
        dns_thread_.join();
    }

    {
        std::lock_guard<std::mutex> lk(pump_mutex_);
        stop_requested_ = true;
    }
    pump_cv_.notify_all();
    if (pump_thread_.joinable()) {
        pump_thread_.join();
    }

    quarantine_enforcer_.reset();

#if defined(__APPLE__)
    if (ses_) {
        lt::session_proxy proxy = ses_->abort();
        (void)proxy;
        ses_.reset();
    }
    work_guard_.reset();
    if (io_thread_.joinable()) {
        io_thread_.join();
    }
    io_ctx_.reset();
#else
    lt::session_proxy proxy;
    if (ses_) {
        proxy = ses_->abort();
        ses_.reset();
    }
    work_guard_.reset();
    if (io_thread_.joinable()) {
        io_thread_.join();
    }
    proxy = lt::session_proxy{};
    io_ctx_.reset();
#endif

    session_plugin_.reset();
    alert_bridge_.reset();

    {
        std::lock_guard<std::mutex> tlk(torrents_mutex_);
        torrents_.clear();
    }
    {
        std::unique_lock<std::shared_mutex> pwk(peer_wan_mutex_);
        peer_wan_cache_.clear();
    }
    {
        std::lock_guard<std::mutex> slk(steered_mutex_);
        pending_steered_connects_.clear();
    }
    {
        std::lock_guard<std::mutex> plk(policy_mutex_);
        applied_routes_.clear();
        current_listen_interfaces_.clear();
        current_outgoing_interfaces_.clear();
        last_synced_general_.reset();
    }
    {
        std::lock_guard<std::mutex> dlk(disk_mutex_);
        disk_state_ = DiskSpaceState::Unknown;
        last_disk_status_ = DiskStatusSnapshot{};
        enospc_triggered_ = false;
        enospc_path_.clear();
    }
    tracker_endpoints_.clear();
    all_wans_down_paused_.store(false, std::memory_order_release);
    disk_full_paused_.store(false, std::memory_order_release);
    warned_strict_unmarked_.store(false, std::memory_order_release);

    lifecycle_state_.store(LifecycleState::Stopped, std::memory_order_release);
}

common::Result<TorrentAddResult> TorrentEngine::add_torrent_base64(
    std::string_view base64_torrent,
    std::string_view save_dir) {
    auto decoded = decode_base64_strict(base64_torrent);
    if (!decoded) {
        return common::Result<TorrentAddResult>::err(decoded.error());
    }
    return add_torrent_bytes(decoded.value(), save_dir);
}

common::Result<TorrentAddResult> TorrentEngine::add_torrent_bytes(
    const std::vector<char>& torrent_bytes,
    std::string_view save_dir) {
    if (torrent_bytes.empty()) {
        return common::Result<TorrentAddResult>::err(
            EINVAL, "Torrent buffer is empty");
    }

    std::shared_lock<std::shared_mutex> api_lock(api_mutex_);
    if (!is_running() || !ses_) {
        return common::Result<TorrentAddResult>::err(
            std::errc::operation_not_permitted,
            "TorrentEngine is not running");
    }

    lt::error_code ec;
    lt::add_torrent_params atp = lt_compat::load_torrent_buffer_compat(
        lt::span<char const>(torrent_bytes.data(), torrent_bytes.size()), ec);
    if (ec || !atp.ti || !atp.ti->is_valid()) {
        return common::Result<TorrentAddResult>::err(
            EINVAL,
            ec ? ("Invalid torrent data: " + ec.message())
               : "Invalid torrent info");
    }

    const lt::info_hash_t ih = atp.ti->info_hashes();
    const std::string canonical_id = verifier::info_hash_hex(ih);
    if (canonical_id.empty()) {
        return common::Result<TorrentAddResult>::err(
            EINVAL, "Torrent missing valid infohash");
    }

    std::vector<std::string> trackers;
    std::vector<std::pair<std::string, int>> dht_nodes;
    std::vector<std::string> handle_tracker_urls;
    std::string name;
    std::string effective_save_dir;

    {
        std::lock_guard<std::mutex> op_lock(torrent_op_mutex_);
        {
            std::lock_guard<std::mutex> tlk(torrents_mutex_);
            const std::string dup_key =
                find_duplicate_torrent_locked(canonical_id, ih);
            if (!dup_key.empty()) {
                const auto& rec = torrents_.at(dup_key);
                return common::Result<TorrentAddResult>::ok(TorrentAddResult{
                    rec.id,
                    rec.id,
                    rec.name,
                    rec.save_dir,
                    true,
                });
            }
        }

        effective_save_dir =
            !save_dir.empty()
                ? std::string(save_dir)
                : (deps_.config_mgr != nullptr
                       ? deps_.config_mgr->snapshot().general.save_dir
                       : config::default_save_dir());
        if (effective_save_dir.empty()) {
            effective_save_dir = config::default_save_dir();
        }

        std::error_code fs_ec;
        std::filesystem::create_directories(effective_save_dir, fs_ec);
        if (fs_ec) {
            return common::Result<TorrentAddResult>::err(
                fs_ec.value() != 0 ? fs_ec.value() : EIO,
                "Failed to create save directory: " + fs_ec.message());
        }

        const auto ti = atp.ti;
        name = !ti->name().empty() ? ti->name() : atp.name;
        const int32_t num_pieces = ti->num_pieces();
        trackers = atp.trackers;
        dht_nodes = atp.dht_nodes;

        const config::GeneralConfig gcfg =
            (deps_.config_mgr != nullptr)
                ? deps_.config_mgr->snapshot().general
                : config::GeneralConfig{};
        atp.save_path = effective_save_dir;
        atp.max_connections = normalize_max_torrent_connections(
            gcfg.max_connections_per_torrent);
        atp.flags &= ~lt::torrent_flags::auto_managed;
        if (!gcfg.enable_pex) {
            atp.flags |= lt::torrent_flags::disable_pex;
        } else {
            atp.flags &= ~lt::torrent_flags::disable_pex;
        }
        const bool global_paused =
            all_wans_down_paused_.load(std::memory_order_acquire);
        const bool disk_paused =
            disk_full_paused_.load(std::memory_order_acquire);
        const bool effective_paused = global_paused || disk_paused;
        if (effective_paused) {
            atp.flags |= lt::torrent_flags::paused;
        } else {
            atp.flags &= ~lt::torrent_flags::paused;
        }

        lt::torrent_handle th = ses_->add_torrent(std::move(atp), ec);
        if (ec || !th.is_valid()) {
            return common::Result<TorrentAddResult>::err(
                EIO,
                ec ? ("Failed to add torrent: " + ec.message())
                   : "Failed to add torrent");
        }

        try {
            const auto htrackers = th.trackers();
            handle_tracker_urls.reserve(htrackers.size());
            for (const auto& ae : htrackers) {
                if (!ae.url.empty()) {
                    handle_tracker_urls.push_back(ae.url);
                }
            }
        } catch (const lt::system_error&) {
        }

        populate_tracker_endpoints_literal_and_spec(
            trackers, dht_nodes, handle_tracker_urls, nullptr, false);

        if (deps_.verifier != nullptr) {
            deps_.verifier->register_torrent(
                verifier::make_verify_spec_from_torrent_info(canonical_id, *ti));
            if (effective_paused) {
                deps_.verifier->set_torrent_paused(canonical_id, true);
            }
        }

        {
            std::lock_guard<std::mutex> tlk(torrents_mutex_);
            torrents_.emplace(canonical_id,
                              TorrentRecord{
                                  canonical_id,
                                  ih,
                                  name,
                                  effective_save_dir,
                                  num_pieces,
                                  false,
                                  disk_paused,
                                  false,
                                  th,
                                  {},
                                  std::nullopt,
                              });
        }

        if (persistence_enabled()) {
            {
                std::lock_guard<std::mutex> io_lock(state_io_mutex_);
                const auto tres = atomic_write_bytes(
                    torrent_state_path(canonical_id, ".torrent"),
                    torrent_bytes.data(),
                    torrent_bytes.size());
                if (!tres && deps_.logger != nullptr) {
                    deps_.logger->warn(
                        "engine",
                        "Failed to persist .torrent for " + canonical_id +
                            ": " + tres.error().message);
                }
                TorrentRecord meta_rec{};
                meta_rec.id = canonical_id;
                meta_rec.save_dir = effective_save_dir;
                meta_rec.user_paused = false;
                meta_rec.disk_paused = disk_paused;
                write_meta_locked(meta_rec);
            }
            request_save_resume_data(th, lt::torrent_handle::save_info_dict);
        }
    }

    enqueue_tracker_hostname_resolution(
        std::move(trackers), std::move(dht_nodes), std::move(handle_tracker_urls));

    return common::Result<TorrentAddResult>::ok(TorrentAddResult{
        canonical_id,
        canonical_id,
        name,
        effective_save_dir,
        false,
    });
}

common::Result<TorrentAddResult> TorrentEngine::add_magnet(
    std::string_view magnet_uri,
    std::string_view save_dir) {
    if (magnet_uri.empty()) {
        return common::Result<TorrentAddResult>::err(
            EINVAL, "Magnet URI is empty");
    }

    std::shared_lock<std::shared_mutex> api_lock(api_mutex_);
    if (!is_running() || !ses_) {
        return common::Result<TorrentAddResult>::err(
            std::errc::operation_not_permitted,
            "TorrentEngine is not running");
    }

    lt::add_torrent_params atp;
    lt::error_code ec;
    lt::parse_magnet_uri(lt::string_view(magnet_uri.data(), magnet_uri.size()),
                         atp, ec);
    if (ec || (!atp.info_hashes.has_v1() && !atp.info_hashes.has_v2())) {
        return common::Result<TorrentAddResult>::err(
            EINVAL,
            ec ? ("Invalid magnet URI: " + ec.message())
               : "Magnet URI missing infohash");
    }

    const lt::info_hash_t ih = atp.info_hashes;
    const std::string canonical_id = verifier::info_hash_hex(ih);
    if (canonical_id.empty()) {
        return common::Result<TorrentAddResult>::err(
            EINVAL, "Magnet URI missing valid infohash");
    }

    std::vector<std::string> trackers;
    std::vector<std::pair<std::string, int>> dht_nodes;
    std::vector<std::string> handle_tracker_urls;
    std::string name;
    std::string effective_save_dir;

    {
        std::lock_guard<std::mutex> op_lock(torrent_op_mutex_);
        {
            std::lock_guard<std::mutex> tlk(torrents_mutex_);
            const std::string dup_key =
                find_duplicate_torrent_locked(canonical_id, ih);
            if (!dup_key.empty()) {
                const auto& rec = torrents_.at(dup_key);
                return common::Result<TorrentAddResult>::ok(TorrentAddResult{
                    rec.id,
                    rec.id,
                    rec.name,
                    rec.save_dir,
                    true,
                });
            }
        }

        effective_save_dir =
            !save_dir.empty()
                ? std::string(save_dir)
                : (deps_.config_mgr != nullptr
                       ? deps_.config_mgr->snapshot().general.save_dir
                       : config::default_save_dir());
        if (effective_save_dir.empty()) {
            effective_save_dir = config::default_save_dir();
        }

        std::error_code fs_ec;
        std::filesystem::create_directories(effective_save_dir, fs_ec);
        if (fs_ec) {
            return common::Result<TorrentAddResult>::err(
                fs_ec.value() != 0 ? fs_ec.value() : EIO,
                "Failed to create save directory: " + fs_ec.message());
        }

        name = atp.name;
        trackers = atp.trackers;
        dht_nodes = atp.dht_nodes;

        const config::GeneralConfig gcfg =
            (deps_.config_mgr != nullptr)
                ? deps_.config_mgr->snapshot().general
                : config::GeneralConfig{};
        atp.save_path = effective_save_dir;
        atp.max_connections = normalize_max_torrent_connections(
            gcfg.max_connections_per_torrent);
        atp.flags &= ~lt::torrent_flags::auto_managed;
        if (!gcfg.enable_pex) {
            atp.flags |= lt::torrent_flags::disable_pex;
        } else {
            atp.flags &= ~lt::torrent_flags::disable_pex;
        }
        const bool global_paused =
            all_wans_down_paused_.load(std::memory_order_acquire);
        const bool disk_paused =
            disk_full_paused_.load(std::memory_order_acquire);
        const bool effective_paused = global_paused || disk_paused;
        if (effective_paused) {
            atp.flags |= lt::torrent_flags::paused;
        } else {
            atp.flags &= ~lt::torrent_flags::paused;
        }

        lt::torrent_handle th = ses_->add_torrent(std::move(atp), ec);
        if (ec || !th.is_valid()) {
            return common::Result<TorrentAddResult>::err(
                EIO,
                ec ? ("Failed to add magnet: " + ec.message())
                   : "Failed to add magnet");
        }

        try {
            const auto htrackers = th.trackers();
            handle_tracker_urls.reserve(htrackers.size());
            for (const auto& ae : htrackers) {
                if (!ae.url.empty()) {
                    handle_tracker_urls.push_back(ae.url);
                }
            }
        } catch (const lt::system_error&) {
        }

        populate_tracker_endpoints_literal_and_spec(
            trackers, dht_nodes, handle_tracker_urls, nullptr, false);

        if (deps_.verifier != nullptr) {
            verifier::TorrentVerifySpec spec{};
            spec.torrent_id = canonical_id;
            spec.name = name;
            spec.protocol = ih.has_v2()
                                ? (ih.has_v1()
                                       ? verifier::TorrentHashProtocol::Hybrid
                                       : verifier::TorrentHashProtocol::V2Sha256)
                                : verifier::TorrentHashProtocol::V1Sha1;
            deps_.verifier->register_torrent(spec);
            if (effective_paused) {
                deps_.verifier->set_torrent_paused(canonical_id, true);
            }
        }

        {
            std::lock_guard<std::mutex> tlk(torrents_mutex_);
            torrents_.emplace(canonical_id,
                              TorrentRecord{
                                  canonical_id,
                                  ih,
                                  name,
                                  effective_save_dir,
                                  0,
                                  false,
                                  disk_paused,
                                  false,
                                  th,
                                  std::string(magnet_uri),
                                  std::nullopt,
                              });
        }

        if (persistence_enabled()) {
            std::lock_guard<std::mutex> io_lock(state_io_mutex_);
            const auto mres = atomic_write_bytes(
                torrent_state_path(canonical_id, ".magnet"),
                magnet_uri.data(),
                magnet_uri.size());
            if (!mres && deps_.logger != nullptr) {
                deps_.logger->warn(
                    "engine",
                    "Failed to persist .magnet for " + canonical_id + ": " +
                        mres.error().message);
            }
            TorrentRecord meta_rec{};
            meta_rec.id = canonical_id;
            meta_rec.save_dir = effective_save_dir;
            meta_rec.user_paused = false;
            meta_rec.disk_paused = disk_paused;
            meta_rec.magnet_uri = std::string(magnet_uri);
            write_meta_locked(meta_rec);
        }
    }

    enqueue_tracker_hostname_resolution(
        std::move(trackers), std::move(dht_nodes), std::move(handle_tracker_urls));

    return common::Result<TorrentAddResult>::ok(TorrentAddResult{
        canonical_id,
        canonical_id,
        name,
        effective_save_dir,
        false,
    });
}

common::Result<void> TorrentEngine::pause_torrent(
    std::string_view id_or_infohash) {
    std::shared_lock<std::shared_mutex> api_lock(api_mutex_);
    if (!is_running() || !ses_) {
        return common::Result<void>::err(
            std::errc::operation_not_permitted,
            "TorrentEngine is not running");
    }

    std::lock_guard<std::mutex> op_lock(torrent_op_mutex_);
    TorrentRecord rec_copy{};
    lt::torrent_handle th;
    {
        std::lock_guard<std::mutex> tlk(torrents_mutex_);
        const std::string key = find_torrent_key_locked(id_or_infohash);
        if (key.empty()) {
            return common::Result<void>::err(
                ENOENT, "Torrent not found");
        }
        auto& rec = torrents_.at(key);
        rec.user_paused = true;
        rec_copy = rec;
        th = rec.handle;
    }

    if (th.is_valid()) {
        try {
            th.unset_flags(lt::torrent_flags::auto_managed);
            th.pause();
        } catch (const lt::system_error&) {
        }
    }
    if (deps_.verifier != nullptr) {
        deps_.verifier->set_torrent_paused(rec_copy.id, true);
    }
    if (persistence_enabled()) {
        {
            std::lock_guard<std::mutex> io_lock(state_io_mutex_);
            write_meta_locked(rec_copy);
        }
        if (!rec_copy.save_path_missing) {
            request_save_resume_data(th, lt::torrent_handle::save_info_dict);
        }
    }
    return common::Result<void>::ok();
}

void TorrentEngine::resume_handle_and_announce(const lt::torrent_handle& th,
                                               bool force_announce) {
    if (!th.is_valid()) {
        return;
    }
    try {
        th.clear_error();
        th.unset_flags(lt::torrent_flags::auto_managed);
        th.resume();
        if (force_announce) {
            th.force_reannounce(
                0, -1, lt::torrent_handle::ignore_min_interval);
            bool dht_enabled = false;
            {
                std::lock_guard<std::mutex> plk(policy_mutex_);
                dht_enabled = applied_dht_;
            }
            if (dht_enabled) {
                th.force_dht_announce();
            }
        }
    } catch (const lt::system_error&) {
    }
}

common::Result<void> TorrentEngine::resume_torrent(
    std::string_view id_or_infohash) {
    std::shared_lock<std::shared_mutex> api_lock(api_mutex_);
    if (!is_running() || !ses_) {
        return common::Result<void>::err(
            std::errc::operation_not_permitted,
            "TorrentEngine is not running");
    }

    std::lock_guard<std::mutex> op_lock(torrent_op_mutex_);
    TorrentRecord rec_copy{};
    lt::torrent_handle th;
    {
        std::lock_guard<std::mutex> tlk(torrents_mutex_);
        const std::string key = find_torrent_key_locked(id_or_infohash);
        if (key.empty()) {
            return common::Result<void>::err(
                ENOENT, "Torrent not found");
        }
        rec_copy = torrents_.at(key);
        th = rec_copy.handle;
    }

    if (rec_copy.save_path_missing) {
        const auto dir_res = config::validate_download_dir_path(
            rec_copy.save_dir, /*create_if_missing=*/true);
        if (!dir_res) {
            return common::Result<void>::err(
                dir_res.error().err_no,
                "Save directory '" + rec_copy.save_dir +
                    "' is unavailable: " + dir_res.error().message);
        }
    }

    {
        std::lock_guard<std::mutex> tlk(torrents_mutex_);
        const std::string key = find_torrent_key_locked(id_or_infohash);
        if (key.empty()) {
            return common::Result<void>::err(
                ENOENT, "Torrent not found");
        }
        auto& rec = torrents_.at(key);
        rec.save_path_missing = false;
        rec.user_paused = false;
        rec.disk_paused = false;
        rec_copy = rec;
        th = rec.handle;
    }

    const bool global_paused =
        all_wans_down_paused_.load(std::memory_order_acquire);
    if (th.is_valid()) {
        if (!global_paused) {
            resume_handle_and_announce(th, /*force_announce=*/true);
        } else {
            try {
                th.unset_flags(lt::torrent_flags::auto_managed);
            } catch (const lt::system_error&) {
            }
        }
    }
    if (deps_.verifier != nullptr) {
        deps_.verifier->set_torrent_paused(rec_copy.id, global_paused);
    }
    if (persistence_enabled()) {
        {
            std::lock_guard<std::mutex> io_lock(state_io_mutex_);
            write_meta_locked(rec_copy);
        }
        request_save_resume_data(th, lt::torrent_handle::save_info_dict);
    }
    return common::Result<void>::ok();
}

common::Result<void> TorrentEngine::remove_torrent(
    std::string_view id_or_infohash,
    bool delete_files) {
    std::shared_lock<std::shared_mutex> api_lock(api_mutex_);
    if (!is_running() || !ses_) {
        return common::Result<void>::err(
            std::errc::operation_not_permitted,
            "TorrentEngine is not running");
    }

    std::lock_guard<std::mutex> op_lock(torrent_op_mutex_);
    std::string canonical_id;
    lt::torrent_handle th;
    {
        std::lock_guard<std::mutex> tlk(torrents_mutex_);
        const std::string key = find_torrent_key_locked(id_or_infohash);
        if (key.empty()) {
            return common::Result<void>::err(
                ENOENT, "Torrent not found");
        }
        canonical_id = torrents_.at(key).id;
        th = torrents_.at(key).handle;
        torrents_.erase(key);
    }

    if (persistence_enabled()) {
        std::lock_guard<std::mutex> io_lock(state_io_mutex_);
        remove_state_files_locked(canonical_id);
    }

    if (th.is_valid()) {
        try {
            ses_->remove_torrent(
                th, delete_files ? lt::session::delete_files
                                 : lt::remove_flags_t{});
        } catch (const lt::system_error&) {
        }
    }
    if (deps_.piece_sched != nullptr) {
        deps_.piece_sched->clear_torrent(canonical_id);
    }
    if (deps_.verifier != nullptr) {
        deps_.verifier->remove_torrent(canonical_id);
    }
    return common::Result<void>::ok();
}

common::Result<void> TorrentEngine::set_file_priority(
    std::string_view id_or_infohash,
    int32_t file_index,
    int32_t priority) {
    if (file_index < 0) {
        return common::Result<void>::err(
            EINVAL, "file_index must be >= 0");
    }
    if (priority < 0 || priority > 7) {
        return common::Result<void>::err(
            EINVAL, "file priority must be in [0, 7]");
    }

    std::shared_lock<std::shared_mutex> api_lock(api_mutex_);
    if (!is_running() || !ses_) {
        return common::Result<void>::err(
            std::errc::operation_not_permitted,
            "TorrentEngine is not running");
    }

    std::lock_guard<std::mutex> op_lock(torrent_op_mutex_);
    lt::torrent_handle th;
    {
        std::lock_guard<std::mutex> tlk(torrents_mutex_);
        const std::string key = find_torrent_key_locked(id_or_infohash);
        if (key.empty()) {
            return common::Result<void>::err(ENOENT, "Torrent not found");
        }
        th = torrents_.at(key).handle;
    }

    if (!th.is_valid()) {
        return common::Result<void>::err(
            ENOENT, "Torrent handle is no longer valid");
    }

    try {
        const auto ti = th.torrent_file();
        if (!ti || !ti->is_valid()) {
            return common::Result<void>::err(
                EINVAL, "Torrent metadata is not yet available");
        }
        if (file_index >= ti->num_files()) {
            return common::Result<void>::err(
                EINVAL, "file_index out of range");
        }
        th.file_priority(
            lt::file_index_t{file_index},
            lt::download_priority_t{static_cast<std::uint8_t>(priority)});
    } catch (const lt::system_error& ex) {
        return common::Result<void>::err(
            EIO, std::string("set_file_priority failed: ") + ex.what());
    }
    if (persistence_enabled()) {
        request_save_resume_data(th, lt::torrent_handle::save_info_dict);
    }
    return common::Result<void>::ok();
}

common::Result<void> TorrentEngine::connect_peer(
    std::string_view id_or_infohash,
    std::string_view ip,
    uint16_t port) {
    if (ip.empty() || port == 0u) {
        return common::Result<void>::err(
            EINVAL, "Invalid peer IP or port");
    }
    lt::error_code ec;
    const lt::address addr = lt::make_address(std::string(ip), ec);
    if (ec) {
        return common::Result<void>::err(
            EINVAL, "Invalid peer IP address: " + ec.message());
    }

    std::shared_lock<std::shared_mutex> api_lock(api_mutex_);
    if (!is_running() || !ses_) {
        return common::Result<void>::err(
            std::errc::operation_not_permitted,
            "TorrentEngine is not running");
    }

    lt::torrent_handle th;
    {
        std::lock_guard<std::mutex> tlk(torrents_mutex_);
        const std::string key = find_torrent_key_locked(id_or_infohash);
        if (key.empty()) {
            return common::Result<void>::err(
                ENOENT, "Torrent not found");
        }
        th = torrents_.at(key).handle;
    }

    if (!th.is_valid()) {
        return common::Result<void>::err(
            ENOENT, "Torrent handle is no longer valid");
    }
    try {
        th.connect_peer(lt::tcp::endpoint(addr, port));
    } catch (const lt::system_error& ex) {
        return common::Result<void>::err(
            EIO, std::string("connect_peer failed: ") + ex.what());
    }
    return common::Result<void>::ok();
}

bool TorrentEngine::has_torrent(std::string_view id_or_infohash) const {
    std::lock_guard<std::mutex> tlk(torrents_mutex_);
    return !find_torrent_key_locked(id_or_infohash).empty();
}

std::size_t TorrentEngine::torrent_count() const {
    std::lock_guard<std::mutex> tlk(torrents_mutex_);
    return torrents_.size();
}

void TorrentEngine::disconnect_peers_on_wan(
    std::string_view ifname,
    const std::vector<std::string>& local_ips) {
    std::shared_lock<std::shared_mutex> api_lock(api_mutex_);
    if (!is_running() || !session_plugin_) {
        return;
    }

    std::vector<std::string> norm_ips;
    norm_ips.reserve(local_ips.size());
    for (const auto& ip : local_ips) {
        if (!ip.empty()) {
            norm_ips.push_back(normalize_ip_or_keep(ip));
        }
    }

    const std::string ifname_str(ifname);
    auto is_remote_on_wan = [this, ifname_str](const lt::tcp::endpoint& remote) -> bool {
        if (remote.address().is_unspecified() || ifname_str.empty()) {
            return false;
        }
        const std::string rem_ep = piece_sched::format_lt_endpoint(remote);
        if (rem_ep.empty()) {
            return false;
        }
        {
            std::shared_lock<std::shared_mutex> pwk(peer_wan_mutex_);
            if (const auto it = peer_wan_cache_.find(rem_ep);
                it != peer_wan_cache_.end() && it->second == ifname_str) {
                return true;
            }
        }
        {
            std::lock_guard<std::mutex> slk(steered_mutex_);
            for (const auto& e : pending_steered_connects_) {
                if (e.remote_ep == rem_ep && e.wan_ifname == ifname_str) {
                    return true;
                }
            }
        }
        return false;
    };

#if defined(__APPLE__)
    session_plugin_->enqueue_disconnect_peers_on_wan(
        ifname_str, std::move(norm_ips), std::move(is_remote_on_wan));
#else
    if (!io_ctx_) {
        return;
    }
    if (std::this_thread::get_id() == io_thread_.get_id()) {
        session_plugin_->disconnect_peers_on_wan(
            ifname_str, norm_ips, is_remote_on_wan);
    } else {
        auto plugin = session_plugin_;
        auto done = std::make_shared<std::promise<void>>();
        auto fut = done->get_future();
        lt::post(*io_ctx_,
                 [this,
                  plugin = std::move(plugin),
                  ifname_str,
                  ips = std::move(norm_ips),
                  is_remote_on_wan = std::move(is_remote_on_wan),
                  done = std::move(done)]() mutable {
                     if (is_running()) {
                         plugin->disconnect_peers_on_wan(
                             ifname_str, ips, is_remote_on_wan);
                     }
                     done->set_value();
                 });
        if (options_.io_sync_timeout.count() > 0) {
            (void)fut.wait_for(options_.io_sync_timeout);
        }
    }
#endif

    if (deps_.peer_sched != nullptr && !ifname_str.empty()) {
        deps_.peer_sched->clear_wan_peers(ifname_str);
    }
}

void TorrentEngine::sync_wan_network_policy() {
    std::shared_lock<std::shared_mutex> api_lock(api_mutex_);
    if (!is_running() || !ses_) {
        return;
    }
    std::unique_lock<std::mutex> sync_lock(sync_mutex_);

    const ComputedPolicy pol = compute_network_policy();

#if defined(__linux__)
    update_steer_wan_bindings(deps_.steer_bridge, pol);
#endif

    {
        std::vector<RouteAntileakWanSpec> ra_wans;
        ra_wans.reserve(pol.wans.size());
        for (const auto& w : pol.wans) {
            ra_wans.push_back(RouteAntileakWanSpec{
                w.ifname,
                w.native_id,
                w.ifindex,
                w.fwmark,
                w.table_id,
                w.platform_info,
                w.policy,
                w.is_eligible_wan,
                w.metered_cap_reached,
                w.active,
            });
        }
        sync_routes_and_antileak_impl(deps_, pol.config.general, ra_wans,
                                      policy_mutex_, applied_routes_,
                                      options_.allow_strict_unmarked,
                                      warned_strict_unmarked_);
    }

    if (deps_.piece_sched != nullptr) {
        for (const auto& w : pol.wans) {
            if (!w.ifname.empty()) {
                deps_.piece_sched->on_wan_state_changed(w.ifname, w.state);
            }
        }
    }

    bool need_apply = false;
    bool need_reopen = false;
    bool need_per_torrent_update = false;
    bool need_disk_check = false;
    bool had_custom_dht_nodes = false;
    std::vector<std::string> added_dht_nodes;
    const bool eff_lsd =
        (deps_.config_mgr != nullptr)
            ? pol.config.general.enable_lsd
            : (options_.enable_lsd || pol.config.general.enable_lsd);
    const int64_t next_max_dl = pol.config.general.max_download_rate_bps;
    const int64_t next_max_ul = pol.config.general.max_upload_rate_bps;
    const int32_t next_max_conns = pol.config.general.max_connections;
    const int32_t next_max_conns_per_t =
        pol.config.general.max_connections_per_torrent;
    const bool next_enable_pex = pol.config.general.enable_pex;
    const std::vector<std::string> eff_dht_nodes =
        pol.enable_dht ? pol.dht_bootstrap_nodes : std::vector<std::string>{};
    bool eff_upnp = false;
    bool eff_natpmp = false;
    {
        std::lock_guard<std::mutex> plk(policy_mutex_);
        ip_to_wan_ = pol.ip_to_wan;
        wan_to_fwmark_ = pol.wan_to_fwmark;

        eff_upnp = applied_enable_upnp_;
        eff_natpmp = applied_enable_natpmp_;
        if (deps_.config_mgr != nullptr &&
            (!last_synced_general_.has_value() ||
             *last_synced_general_ != pol.config.general)) {
            const auto& g = pol.config.general;
            if (!last_synced_general_.has_value() ||
                last_synced_general_->enable_upnp != g.enable_upnp) {
                eff_upnp = g.enable_upnp;
                options_.enable_upnp = g.enable_upnp;
            }
            if (!last_synced_general_.has_value() ||
                last_synced_general_->enable_natpmp != g.enable_natpmp) {
                eff_natpmp = g.enable_natpmp;
                options_.enable_natpmp = g.enable_natpmp;
            }
            if (!last_synced_general_.has_value() ||
                last_synced_general_->disk_warn_free_bytes != g.disk_warn_free_bytes) {
                effective_disk_warn_bytes_ = g.disk_warn_free_bytes;
                options_.disk_warn_free_bytes = g.disk_warn_free_bytes;
                need_disk_check = true;
            }
            if (!last_synced_general_.has_value() ||
                last_synced_general_->pause_on_disk_full != g.pause_on_disk_full) {
                effective_pause_on_disk_full_ = g.pause_on_disk_full;
                options_.pause_on_disk_full = g.pause_on_disk_full;
                need_disk_check = true;
            }
            if (!last_synced_general_.has_value() ||
                last_synced_general_->save_dir != g.save_dir) {
                effective_save_dir_ = !g.save_dir.empty()
                                          ? g.save_dir
                                          : config::default_save_dir();
                need_disk_check = true;
            }
            last_synced_general_ = g;
        }

        if (pol.listen_interfaces != current_listen_interfaces_ ||
            pol.enable_incoming_tcp != applied_incoming_tcp_ ||
            pol.enable_incoming_utp != applied_incoming_utp_) {
            need_apply = true;
            need_reopen = true;
        }
        if (pol.outgoing_interfaces != current_outgoing_interfaces_ ||
            pol.enable_outgoing_tcp != applied_outgoing_tcp_ ||
            pol.enable_outgoing_utp != applied_outgoing_utp_ ||
            pol.enable_dht != applied_dht_ ||
            eff_dht_nodes != applied_dht_bootstrap_nodes_ ||
            next_max_dl != applied_max_dl_bps_ ||
            next_max_ul != applied_max_ul_bps_ ||
            next_max_conns != applied_max_conns_ ||
            eff_lsd != applied_enable_lsd_ ||
            eff_upnp != applied_enable_upnp_ ||
            eff_natpmp != applied_enable_natpmp_) {
            need_apply = true;
        }
        if (next_max_conns_per_t != applied_max_conns_per_torrent_ ||
            next_enable_pex != applied_enable_pex_) {
            need_per_torrent_update = true;
        }

        if (pol.enable_dht) {
            for (const auto& node : eff_dht_nodes) {
                if (std::find(applied_dht_bootstrap_nodes_.begin(),
                              applied_dht_bootstrap_nodes_.end(),
                              node) == applied_dht_bootstrap_nodes_.end()) {
                    added_dht_nodes.push_back(node);
                }
            }
        }

        current_listen_interfaces_ = pol.listen_interfaces;
        current_outgoing_interfaces_ = pol.outgoing_interfaces;
        applied_incoming_tcp_ = pol.enable_incoming_tcp;
        applied_incoming_utp_ = pol.enable_incoming_utp;
        applied_outgoing_tcp_ = pol.enable_outgoing_tcp;
        applied_outgoing_utp_ = pol.enable_outgoing_utp;
        applied_dht_ = pol.enable_dht;
        had_custom_dht_nodes = !applied_dht_bootstrap_nodes_.empty();
        applied_dht_bootstrap_nodes_ = eff_dht_nodes;
        applied_max_dl_bps_ = next_max_dl;
        applied_max_ul_bps_ = next_max_ul;
        applied_max_conns_ = next_max_conns;
        applied_max_conns_per_torrent_ = next_max_conns_per_t;
        applied_enable_pex_ = next_enable_pex;
        applied_enable_lsd_ = eff_lsd;
        applied_enable_upnp_ = eff_upnp;
        applied_enable_natpmp_ = eff_natpmp;
    }

    if (need_apply) {
        lt::settings_pack sp;
        sp.set_str(lt::settings_pack::listen_interfaces, pol.listen_interfaces);
        sp.set_str(lt::settings_pack::outgoing_interfaces,
                   pol.outgoing_interfaces);
        sp.set_bool(lt::settings_pack::enable_incoming_tcp,
                    pol.enable_incoming_tcp);
        sp.set_bool(lt::settings_pack::enable_incoming_utp,
                    pol.enable_incoming_utp);
        sp.set_bool(lt::settings_pack::enable_outgoing_tcp,
                    pol.enable_outgoing_tcp);
        sp.set_bool(lt::settings_pack::enable_outgoing_utp,
                    pol.enable_outgoing_utp);
        sp.set_bool(lt::settings_pack::enable_dht, pol.enable_dht);
        sp.set_bool(lt::settings_pack::enable_lsd, eff_lsd);
        sp.set_bool(lt::settings_pack::enable_upnp, eff_upnp);
        sp.set_bool(lt::settings_pack::enable_natpmp, eff_natpmp);
        sp.set_int(lt::settings_pack::download_rate_limit,
                   clamp_rate_limit(next_max_dl));
        sp.set_int(lt::settings_pack::upload_rate_limit,
                   clamp_rate_limit(next_max_ul));
        sp.set_int(lt::settings_pack::connections_limit,
                   normalize_max_connections(next_max_conns));
        if (pol.enable_dht && !pol.dht_bootstrap_nodes.empty()) {
            sp.set_str(lt::settings_pack::dht_bootstrap_nodes,
                       join_csv(pol.dht_bootstrap_nodes));
        } else if (!pol.enable_dht || had_custom_dht_nodes) {
            sp.set_str(lt::settings_pack::dht_bootstrap_nodes, "");
        }
        ses_->apply_settings(std::move(sp));
    }

    if (need_per_torrent_update) {
        std::vector<lt::torrent_handle> handles;
        {
            std::lock_guard<std::mutex> tlk(torrents_mutex_);
            handles.reserve(torrents_.size());
            for (const auto& [id, rec] : torrents_) {
                (void)id;
                if (rec.handle.is_valid()) {
                    handles.push_back(rec.handle);
                }
            }
        }
        const int max_per_t =
            normalize_max_torrent_connections(next_max_conns_per_t);
        for (const auto& th : handles) {
            try {
                th.set_max_connections(max_per_t);
                if (!next_enable_pex) {
                    th.set_flags(lt::torrent_flags::disable_pex);
                } else {
                    th.unset_flags(lt::torrent_flags::disable_pex);
                }
            } catch (const lt::system_error&) {
            }
        }
    }

    if (need_reopen) {
        ses_->reopen_network_sockets();
        if (!all_wans_down_paused_.load(std::memory_order_acquire) &&
            (pol.enable_outgoing_tcp || pol.enable_outgoing_utp)) {
            std::vector<lt::torrent_handle> handles;
            {
                std::lock_guard<std::mutex> tlk(torrents_mutex_);
                handles.reserve(torrents_.size());
                for (const auto& [id, rec] : torrents_) {
                    (void)id;
                    if (!rec.user_paused && rec.handle.is_valid()) {
                        handles.push_back(rec.handle);
                    }
                }
            }
            for (const auto& th : handles) {
                try {
                    th.force_reannounce(
                        0, -1, lt::torrent_handle::ignore_min_interval);
                    th.force_dht_announce();
                } catch (const lt::system_error&) {
                }
            }
        }
    }

    if (pol.enable_dht && !added_dht_nodes.empty()) {
        for (const auto& spec : added_dht_nodes) {
            std::string host;
            uint16_t port = 0;
            if (parse_host_port_pair(spec, host, port, 0)) {
                ses_->add_dht_node({host, static_cast<int>(port)});
            }
        }
    }

    sync_lock.unlock();
    tracker_endpoints_.replace_bootstrap_nodes(
        pol.enable_dht ? pol.dht_bootstrap_nodes : std::vector<std::string>{},
        (pol.enable_dht && options_.resolve_tracker_hostnames) ? io_ctx_.get()
                                                               : nullptr);
    if (need_disk_check) {
        run_disk_check_internal();
    }
}

void TorrentEngine::apply_general_policy(const config::GeneralConfig& cfg) {
    bool upnp_natpmp_changed = false;
    {
        std::lock_guard<std::mutex> plk(policy_mutex_);
        options_.enable_upnp = cfg.enable_upnp;
        options_.enable_natpmp = cfg.enable_natpmp;
        options_.disk_warn_free_bytes = cfg.disk_warn_free_bytes;
        options_.pause_on_disk_full = cfg.pause_on_disk_full;
        effective_disk_warn_bytes_ = cfg.disk_warn_free_bytes;
        effective_pause_on_disk_full_ = cfg.pause_on_disk_full;
        effective_save_dir_ = !cfg.save_dir.empty()
                                  ? cfg.save_dir
                                  : config::default_save_dir();
        last_synced_general_ = cfg;
        if (applied_enable_upnp_ != cfg.enable_upnp ||
            applied_enable_natpmp_ != cfg.enable_natpmp) {
            applied_enable_upnp_ = cfg.enable_upnp;
            applied_enable_natpmp_ = cfg.enable_natpmp;
            upnp_natpmp_changed = true;
        }
    }

    std::shared_lock<std::shared_mutex> api_lock(api_mutex_);
    if (!is_running() || !ses_) {
        return;
    }
    if (upnp_natpmp_changed) {
        lt::settings_pack sp;
        sp.set_bool(lt::settings_pack::enable_upnp, cfg.enable_upnp);
        sp.set_bool(lt::settings_pack::enable_natpmp, cfg.enable_natpmp);
        ses_->apply_settings(std::move(sp));
    }
    run_disk_check_internal();
}

void TorrentEngine::check_disk_space() {
    std::shared_lock<std::shared_mutex> api_lock(api_mutex_);
    if (!is_running()) {
        return;
    }
    run_disk_check_internal();
}

DiskStatusSnapshot TorrentEngine::disk_status() const {
    std::string target_dir;
    uint64_t warn_bytes = 0;
    {
        std::lock_guard<std::mutex> plk(policy_mutex_);
        target_dir = effective_save_dir_;
        warn_bytes = effective_disk_warn_bytes_;
    }
    if (target_dir.empty() && deps_.config_mgr != nullptr) {
        const auto gcfg = deps_.config_mgr->snapshot().general;
        target_dir = gcfg.save_dir;
        warn_bytes = gcfg.disk_warn_free_bytes;
    }
    if (target_dir.empty()) {
        target_dir = config::default_save_dir();
    }

    std::lock_guard<std::mutex> dlk(disk_mutex_);
    if (last_disk_status_.state != DiskSpaceState::Unknown ||
        !last_disk_status_.path.empty()) {
        return last_disk_status_;
    }
    return query_disk_status(std::filesystem::path(target_dir), warn_bytes);
}

DiskSpaceState TorrentEngine::disk_space_state() const noexcept {
    std::lock_guard<std::mutex> dlk(disk_mutex_);
    return disk_state_;
}

bool TorrentEngine::upnp_enabled() const {
    std::shared_lock<std::shared_mutex> api_lock(api_mutex_);
    if (is_running() && ses_) {
        return ses_->get_settings().get_bool(lt::settings_pack::enable_upnp);
    }
    std::lock_guard<std::mutex> plk(policy_mutex_);
    return applied_enable_upnp_ || options_.enable_upnp;
}

bool TorrentEngine::natpmp_enabled() const {
    std::shared_lock<std::shared_mutex> api_lock(api_mutex_);
    if (is_running() && ses_) {
        return ses_->get_settings().get_bool(lt::settings_pack::enable_natpmp);
    }
    std::lock_guard<std::mutex> plk(policy_mutex_);
    return applied_enable_natpmp_ || options_.enable_natpmp;
}

void TorrentEngine::reannounce_healthy_wans() {
    std::shared_lock<std::shared_mutex> api_lock(api_mutex_);
    if (!is_running() || !ses_ ||
        all_wans_down_paused_.load(std::memory_order_acquire)) {
        return;
    }

    std::vector<lt::torrent_handle> handles;
    {
        std::lock_guard<std::mutex> tlk(torrents_mutex_);
        handles.reserve(torrents_.size());
        for (const auto& [id, rec] : torrents_) {
            (void)id;
            if (!rec.user_paused && rec.handle.is_valid()) {
                handles.push_back(rec.handle);
            }
        }
    }

    for (const auto& th : handles) {
        try {
            th.force_reannounce(0, -1, lt::torrent_handle::ignore_min_interval);
            th.force_dht_announce();
        } catch (const lt::system_error&) {
        }
    }
}

void TorrentEngine::set_all_wans_down_pause(bool paused) {
    std::shared_lock<std::shared_mutex> api_lock(api_mutex_);
    if (!is_running() || !ses_) {
        return;
    }

    std::lock_guard<std::mutex> op_lock(torrent_op_mutex_);
    const bool was_paused =
        all_wans_down_paused_.exchange(paused, std::memory_order_release);

    struct Target {
        std::string id;
        lt::torrent_handle handle;
        bool user_paused;
        bool disk_paused;
        bool save_path_missing;
    };
    std::vector<Target> targets;
    {
        std::lock_guard<std::mutex> tlk(torrents_mutex_);
        targets.reserve(torrents_.size());
        for (const auto& [id, rec] : torrents_) {
            (void)id;
            targets.push_back(Target{rec.id,
                                     rec.handle,
                                     rec.user_paused,
                                     rec.disk_paused,
                                     rec.save_path_missing});
        }
    }

    for (const auto& t : targets) {
        if (t.handle.is_valid()) {
            try {
                t.handle.unset_flags(lt::torrent_flags::auto_managed);
                if (paused) {
                    t.handle.pause();
                } else if (!t.user_paused && !t.disk_paused &&
                           !t.save_path_missing) {
                    t.handle.resume();
                    if (was_paused) {
                        t.handle.force_reannounce(
                            0, -1, lt::torrent_handle::ignore_min_interval);
                        t.handle.force_dht_announce();
                    }
                }
            } catch (const lt::system_error&) {
            }
        }
        if (deps_.verifier != nullptr) {
            deps_.verifier->set_torrent_paused(
                t.id,
                paused || t.user_paused || t.disk_paused ||
                    t.save_path_missing);
        }
    }
}

stats::TorrentTelemetrySnapshot TorrentEngine::build_torrent_summary(
    const TorrentRecord& rec,
    const lt::torrent_status& st,
    const std::vector<lt::peer_info>& peers,
    bool global_paused) const {
    stats::TorrentTelemetrySnapshot snap{};
    snap.id = rec.id;
    snap.infohash = rec.id;
    snap.name = !st.name.empty() ? st.name : rec.name;
    snap.save_dir = !st.save_path.empty() ? st.save_path : rec.save_dir;
    snap.progress = static_cast<double>(st.progress);

    if (const auto ti = st.torrent_file.lock(); ti && ti->is_valid()) {
        snap.total_bytes = static_cast<uint64_t>(
            std::max<std::int64_t>(0, lt_compat::torrent_size_on_disk(*ti)));
    } else if (st.total_wanted > 0) {
        snap.total_bytes = static_cast<uint64_t>(st.total_wanted);
    }

    if (deps_.verifier != nullptr) {
        if (const auto vst = deps_.verifier->torrent_status(rec.id)) {
            snap.verified_bytes = vst->verified_bytes;
            snap.hash_fail_count = vst->hash_fail_count;
            if (snap.total_bytes == 0u) {
                snap.total_bytes = vst->total_payload_bytes;
            }
        } else {
            snap.verified_bytes = static_cast<uint64_t>(
                std::max<std::int64_t>(0, st.total_done));
        }
    } else {
        snap.verified_bytes = static_cast<uint64_t>(
            std::max<std::int64_t>(0, st.total_done));
    }

    if (rec.save_path_missing && snap.progress == 0.0 &&
        snap.total_bytes > 0u && snap.verified_bytes > 0u) {
        snap.progress = std::clamp(
            static_cast<double>(snap.verified_bytes) /
                static_cast<double>(snap.total_bytes),
            0.0,
            1.0);
    }

    snap.dl_rate = static_cast<double>(std::max(0, st.download_rate));
    snap.ul_rate = static_cast<double>(std::max(0, st.upload_rate));

    if (st.is_finished || st.is_seeding) {
        snap.eta_sec = 0;
    } else if (st.download_payload_rate > 0 &&
               st.total_wanted >= st.total_wanted_done) {
        snap.eta_sec =
            (st.total_wanted - st.total_wanted_done) /
            st.download_payload_rate;
    } else {
        snap.eta_sec = -1;
    }

    snap.paused = rec.user_paused || rec.disk_paused ||
                  rec.save_path_missing || global_paused ||
                  static_cast<bool>(st.flags & lt::torrent_flags::paused);
    snap.state = torrent_state_string(st, snap.paused);

    uint32_t non_connecting_count = 0;
    uint32_t mapped_sum = 0;
    for (const auto& p : peers) {
        if (p.flags & lt::peer_info::connecting) {
            continue;
        }
        ++non_connecting_count;
        const std::string wan = resolve_wan_for_endpoints(
            lt_compat::peer_local_endpoint(p),
            lt_compat::peer_remote_endpoint(p));
        if (!wan.empty()) {
            ++snap.peers_by_wan[wan];
            ++mapped_sum;
        }
    }
    snap.active_peers = std::max(mapped_sum, non_connecting_count);
    if (snap.paused && non_connecting_count == 0u) {
        snap.dl_rate = 0.0;
        snap.ul_rate = 0.0;
    }
    return snap;
}

std::vector<stats::TorrentTelemetrySnapshot>
TorrentEngine::torrents_snapshot() const {
    std::shared_lock<std::shared_mutex> api_lock(api_mutex_);
    if (!is_running() || !ses_) {
        return {};
    }

    std::vector<TorrentRecord> recs;
    {
        std::lock_guard<std::mutex> tlk(torrents_mutex_);
        recs.reserve(torrents_.size());
        for (const auto& [id, rec] : torrents_) {
            (void)id;
            recs.push_back(rec);
        }
    }

    const bool global_paused =
        all_wans_down_paused_.load(std::memory_order_acquire);

    std::vector<stats::TorrentTelemetrySnapshot> out;
    out.reserve(recs.size());

    for (const auto& rec : recs) {
        if (!rec.handle.is_valid()) {
            continue;
        }
        lt::torrent_status st;
        std::vector<lt::peer_info> peers;
        try {
            st = rec.handle.status(
                lt::torrent_handle::query_name |
                lt::torrent_handle::query_save_path |
                lt::torrent_handle::query_torrent_file);
            rec.handle.get_peer_info(peers);
        } catch (const lt::system_error&) {
            continue;
        }

        out.push_back(build_torrent_summary(rec, st, peers, global_paused));
    }

    return out;
}

std::optional<stats::TorrentDetailsSnapshot>
TorrentEngine::torrent_details(std::string_view id_or_infohash) const {
    std::shared_lock<std::shared_mutex> api_lock(api_mutex_);
    if (!is_running() || !ses_) {
        return std::nullopt;
    }

    TorrentRecord rec{};
    {
        std::lock_guard<std::mutex> tlk(torrents_mutex_);
        const std::string key = find_torrent_key_locked(id_or_infohash);
        if (key.empty()) {
            return std::nullopt;
        }
        rec = torrents_.at(key);
    }

    if (!rec.handle.is_valid()) {
        return std::nullopt;
    }

    lt::torrent_status st;
    std::vector<lt::peer_info> peers;
    std::vector<lt::announce_entry> trackers;
    std::vector<std::int64_t> file_prog;
    std::vector<lt::download_priority_t> file_prios;
    try {
        st = rec.handle.status(
            lt::torrent_handle::query_name |
            lt::torrent_handle::query_save_path |
            lt::torrent_handle::query_torrent_file);
        rec.handle.get_peer_info(peers);
        trackers = rec.handle.trackers();
        file_prog = rec.handle.file_progress(
            lt::torrent_handle::piece_granularity);
        file_prios = rec.handle.get_file_priorities();
    } catch (const lt::system_error&) {
        return std::nullopt;
    }

    const bool global_paused =
        all_wans_down_paused_.load(std::memory_order_acquire);

    stats::TorrentDetailsSnapshot details{};
    details.summary = build_torrent_summary(rec, st, peers, global_paused);

    const auto now_lt = lt::clock_type::now();
    details.trackers.reserve(trackers.size());
    for (const auto& tr : trackers) {
        stats::TorrentTrackerSnapshot ts{};
        ts.url = tr.url;
        ts.tier = static_cast<int32_t>(tr.tier);
        ts.status = tr.verified ? "working" : "idle";

        bool any_updating = false;
        bool any_working = false;
        bool any_error = false;
        int64_t earliest_next_sec = -1;
        int32_t best_peers = -1;
        std::string first_msg;
        std::string err_msg;

        for (const auto& ep : tr.endpoints) {
            if (!ep.enabled) {
                continue;
            }
            for (const auto& ih_st : ep.info_hashes) {
                if (ih_st.updating) {
                    any_updating = true;
                }
                if (ih_st.last_error) {
                    any_error = true;
                    if (err_msg.empty()) {
                        err_msg = !ih_st.message.empty()
                                      ? ih_st.message
                                      : ih_st.last_error.message();
                    }
                } else if (ih_st.start_sent || ih_st.fails == 0) {
                    if (ih_st.start_sent || tr.verified) {
                        any_working = true;
                    }
                    if (first_msg.empty() && !ih_st.message.empty()) {
                        first_msg = ih_st.message;
                    }
                }
                if (ih_st.scrape_complete >= 0 || ih_st.scrape_incomplete >= 0) {
                    const int32_t cnt =
                        std::max(0, ih_st.scrape_complete) +
                        std::max(0, ih_st.scrape_incomplete);
                    best_peers = std::max(best_peers, cnt);
                }
                if (ih_st.next_announce != lt::time_point32::min() &&
                    ih_st.next_announce != lt::time_point32::max()) {
                    const auto diff = std::chrono::duration_cast<
                        std::chrono::seconds>(ih_st.next_announce - now_lt);
                    const int64_t sec = std::max<int64_t>(0, diff.count());
                    if (earliest_next_sec < 0 || sec < earliest_next_sec) {
                        earliest_next_sec = sec;
                    }
                }
            }
        }

        if (any_updating) {
            ts.status = "updating";
        } else if (any_working) {
            ts.status = "working";
        } else if (any_error) {
            ts.status = "error";
        }
        ts.peers = best_peers >= 0 ? static_cast<uint32_t>(best_peers) : 0u;
        ts.next_announce_sec = earliest_next_sec;
        ts.message = !err_msg.empty() ? err_msg : first_msg;
        details.trackers.push_back(std::move(ts));
    }

    details.peers.reserve(peers.size());
    for (const auto& p : peers) {
        stats::TorrentPeerSnapshot ps{};
        const lt::tcp::endpoint loc = lt_compat::peer_local_endpoint(p);
        const lt::tcp::endpoint rem = lt_compat::peer_remote_endpoint(p);
        ps.remote_endpoint = piece_sched::format_lt_endpoint(rem);
        ps.local_endpoint = piece_sched::format_lt_endpoint(loc);
        ps.wan_ifname = resolve_wan_for_endpoints(loc, rem);
        ps.client = p.client;
        ps.proto = (p.flags & lt::peer_info::utp_socket) ? "utp" : "tcp";
        ps.flags = format_peer_flags(p);
        ps.dl_rate = static_cast<double>(std::max(0, p.payload_down_speed));
        ps.ul_rate = static_cast<double>(std::max(0, p.payload_up_speed));
        ps.progress = std::clamp(static_cast<double>(p.progress), 0.0, 1.0);
        details.peers.push_back(std::move(ps));
    }

    if (const auto ti = st.torrent_file.lock(); ti && ti->is_valid()) {
        const lt::file_storage& fs = lt_compat::torrent_file_storage(*ti);
        const int num_files = fs.num_files();
        details.files.reserve(static_cast<std::size_t>(std::max(0, num_files)));
        for (int i = 0; i < num_files; ++i) {
            const lt::file_index_t fi{i};
            stats::TorrentFileSnapshot f{};
            f.index = static_cast<int32_t>(i);
            f.path = fs.file_path(fi);
            f.size_bytes = static_cast<uint64_t>(
                std::max<std::int64_t>(0, fs.file_size(fi)));
            const std::int64_t done_bytes =
                (static_cast<std::size_t>(i) < file_prog.size())
                    ? std::max<std::int64_t>(0, file_prog[static_cast<std::size_t>(i)])
                    : 0;
            if (f.size_bytes == 0u) {
                f.progress = 1.0;
            } else {
                f.progress = std::clamp(
                    static_cast<double>(done_bytes) /
                        static_cast<double>(f.size_bytes),
                    0.0,
                    1.0);
            }
            if (static_cast<std::size_t>(i) < file_prios.size()) {
                f.priority = static_cast<int32_t>(
                    static_cast<std::uint8_t>(file_prios[static_cast<std::size_t>(i)]));
            } else {
                f.priority = 1;
            }
            details.files.push_back(std::move(f));
        }
    }

    return details;
}

std::string TorrentEngine::libtorrent_version() const {
    return lt::version();
}

std::vector<diag::SocketDiagEntry>
TorrentEngine::active_peer_sockets() const {
    std::shared_lock<std::shared_mutex> api_lock(api_mutex_);
    if (!is_running() || !ses_) {
        return {};
    }

    std::vector<lt::torrent_handle> handles;
    {
        std::lock_guard<std::mutex> tlk(torrents_mutex_);
        handles.reserve(torrents_.size());
        for (const auto& [id, rec] : torrents_) {
            (void)id;
            if (!rec.save_path_missing && rec.handle.is_valid()) {
                handles.push_back(rec.handle);
            }
        }
    }

    std::map<std::string, uint32_t> fwmarks;
    {
        std::lock_guard<std::mutex> plk(policy_mutex_);
        fwmarks = wan_to_fwmark_;
    }

    std::vector<diag::SocketDiagEntry> out;
    for (const auto& th : handles) {
        std::vector<lt::peer_info> peers;
        try {
            th.get_peer_info(peers);
        } catch (const lt::system_error&) {
            continue;
        }
        for (const auto& p : peers) {
            diag::SocketDiagEntry entry{};
            entry.proto = (p.flags & lt::peer_info::utp_socket) ? "udp" : "tcp";
            entry.state =
                (p.flags & lt::peer_info::connecting) ? "SYN-SENT" : "ESTAB";
            const lt::tcp::endpoint loc = lt_compat::peer_local_endpoint(p);
            const lt::tcp::endpoint rem = lt_compat::peer_remote_endpoint(p);
            entry.local_addr = piece_sched::format_lt_endpoint(loc);
            entry.remote_addr = piece_sched::format_lt_endpoint(rem);
            const std::string wan = resolve_wan_for_endpoints(loc, rem);
            if (!wan.empty()) {
                if (wan == "mptcp") {
                    if (deps_.active_mptcp_fwmark_provider) {
                        if (const auto fm = deps_.active_mptcp_fwmark_provider();
                            fm.has_value()) {
                            entry.fwmark = *fm;
                        }
                    }
                } else if (const auto fit = fwmarks.find(wan);
                           fit != fwmarks.end()) {
                    entry.fwmark = fit->second;
                }
            }
            entry.process = "jumpup";
            out.push_back(std::move(entry));
        }
    }

    return out;
}

uint16_t TorrentEngine::listen_port() const {
    std::shared_lock<std::shared_mutex> api_lock(api_mutex_);
    if (!is_running() || !ses_) {
        return 0;
    }
    return ses_->listen_port();
}

bool TorrentEngine::is_listening() const {
    std::shared_lock<std::shared_mutex> api_lock(api_mutex_);
    if (!is_running() || !ses_) {
        return false;
    }
    return ses_->is_listening();
}

uint64_t TorrentEngine::peer_disconnect_count() const noexcept {
    return session_plugin_ ? session_plugin_->peer_disconnect_count() : 0u;
}

bool TorrentEngine::all_wans_down_paused() const noexcept {
    return all_wans_down_paused_.load(std::memory_order_acquire);
}

verifier::LtQuarantineEnforcer*
TorrentEngine::quarantine_enforcer() const noexcept {
    return quarantine_enforcer_.get();
}

const TrackerEndpointSet& TorrentEngine::tracker_endpoints() const noexcept {
    return tracker_endpoints_;
}

std::string TorrentEngine::current_listen_interfaces() const {
    std::lock_guard<std::mutex> plk(policy_mutex_);
    return current_listen_interfaces_;
}

std::string TorrentEngine::current_outgoing_interfaces() const {
    std::lock_guard<std::mutex> plk(policy_mutex_);
    return current_outgoing_interfaces_;
}

#if defined(__linux__)
steer::SteerPolicyBridge::PolicyResolver
TorrentEngine::make_steer_resolver() {
    steer::SteerPolicyBridge::PolicyResolver peer_sched_resolver;
    if (deps_.peer_sched != nullptr) {
        peer_sched_resolver = deps_.peer_sched->make_steer_resolver();
    }

    return [this, peer_sched_resolver = std::move(peer_sched_resolver)](
               const steer::SteerRequest& req)
               -> std::optional<steer::BridgeDecision> {
        if (req.hook == steer::HookKind::RedirectRegister) {
            if (deps_.on_mptcp_redirect_register &&
                req.local_bound_port != 0u &&
                !req.addr_str.empty() &&
                req.port != 0u) {
                deps_.on_mptcp_redirect_register(
                    req.sockfd_key,
                    req.local_bound_port,
                    req.addr_str,
                    req.port);
            }
            return steer::BridgeDecision{
                .allow = true,
                .bypass = true,
            };
        }

        if (req.hook == steer::HookKind::Close) {
            if (req.sockfd_key != 0u) {
                std::lock_guard<std::mutex> slk(steered_mutex_);
                for (auto it = pending_steered_connects_.begin();
                     it != pending_steered_connects_.end();) {
                    if (it->sockfd_key == req.sockfd_key) {
                        it = pending_steered_connects_.erase(it);
                    } else {
                        ++it;
                    }
                }
                if (deps_.on_mptcp_redirect_close) {
                    deps_.on_mptcp_redirect_close(req.sockfd_key);
                }
            }
            if (peer_sched_resolver) {
                return peer_sched_resolver(req);
            }
            return std::nullopt;
        }

        if (req.hook != steer::HookKind::Connect) {
            return std::nullopt;
        }

        if (req.protocol == steer::SteerProtocol::Tcp && req.port != 0u &&
            !req.addr_str.empty()) {
            std::string listen_ifaces;
            {
                std::lock_guard<std::mutex> plk(policy_mutex_);
                listen_ifaces = current_listen_interfaces_;
            }
            if (is_self_listen_endpoint(listen_ifaces, req.addr_str, req.port)) {
                return steer::BridgeDecision{
                    .allow = false,
                    .bypass = false,
                    .deny_errno = ECONNREFUSED,
                };
            }
        }

        platform::AddressFamily fam = platform::AddressFamily::Any;
        if (req.family == steer::AddressFamily::IPv4) {
            fam = platform::AddressFamily::IPv4;
        } else if (req.family == steer::AddressFamily::IPv6) {
            fam = platform::AddressFamily::IPv6;
        }

        // Trackers and DHT MUST always use a direct single-WAN path (never MPTCP relay).
        if (tracker_endpoints_.contains(req.addr_str, req.port)) {
            if (deps_.peer_sched == nullptr) {
                return std::nullopt;
            }
            const auto sel =
                deps_.peer_sched->select_interface_for_tracker_or_dht(fam);
            if (!sel.has_value()) {
                return std::nullopt;
            }
            return steer::BridgeDecision{
                .allow = true,
                .bypass = false,
                .mark = sel->fwmark,
                .bind_ip = sel->bind_ip,
                .ifname = sel->ifname,
            };
        }

        // Outgoing TCP IPv4 peer connects use local MPTCP relay when tunnel is active.
        if (req.protocol == steer::SteerProtocol::Tcp &&
            req.family == steer::AddressFamily::IPv4 &&
            deps_.active_mptcp_relay_port_provider) {
            if (const auto relay_port = deps_.active_mptcp_relay_port_provider();
                relay_port.has_value() && *relay_port != 0u) {
                if (!req.addr_str.empty() && req.port != 0u) {
                    const std::string remote_ep =
                        req.addr_str + ":" + std::to_string(req.port);
                    cache_peer_wan(remote_ep, "mptcp");
                    if (req.sockfd_key != 0u) {
                        constexpr std::size_t kMaxPendingSteeredConnects = 8192;
                        std::lock_guard<std::mutex> slk(steered_mutex_);
                        while (pending_steered_connects_.size() >=
                               kMaxPendingSteeredConnects) {
                            pending_steered_connects_.pop_front();
                        }
                        pending_steered_connects_.push_back(SteeredConnEntry{
                            req.sockfd_key,
                            remote_ep,
                            "mptcp",
                        });
                    }
                }
                return steer::BridgeDecision{
                    .allow = true,
                    .bypass = false,
                    .mark = 0,
                    .bind_ip = {},
                    .ifname = "mptcp",
                    .redirect = true,
                    .redirect_port = *relay_port,
                };
            }
        }

        if (deps_.peer_sched == nullptr || !peer_sched_resolver) {
            return std::nullopt;
        }

        auto dec = peer_sched_resolver(req);
        if (dec.has_value() && dec->allow && !dec->bypass &&
            !dec->ifname.empty() && !req.addr_str.empty() && req.port != 0u) {
            const std::string remote_ep =
                (req.family == steer::AddressFamily::IPv6)
                    ? ("[" + req.addr_str + "]:" + std::to_string(req.port))
                    : (req.addr_str + ":" + std::to_string(req.port));
            cache_peer_wan(remote_ep, dec->ifname);
            if (req.sockfd_key != 0u) {
                constexpr std::size_t kMaxPendingSteeredConnects = 8192;
                std::lock_guard<std::mutex> slk(steered_mutex_);
                while (pending_steered_connects_.size() >=
                       kMaxPendingSteeredConnects) {
                    pending_steered_connects_.pop_front();
                }
                pending_steered_connects_.push_back(SteeredConnEntry{
                    req.sockfd_key,
                    remote_ep,
                    dec->ifname,
                });
            }
        }
        return dec;
    };
}
#endif

TorrentEngine::ComputedPolicy TorrentEngine::compute_network_policy() const {
    ComputedPolicy out{};
    const bool has_cfg = deps_.config_mgr != nullptr;
    out.config = has_cfg ? deps_.config_mgr->snapshot() : config::JumpUpConfig{};
    out.enable_outgoing_tcp = out.config.general.enable_tcp;
    out.enable_outgoing_utp =
        (!out.config.general.enable_tcp && out.config.general.enable_utp);
    out.enable_incoming_tcp = out.config.general.enable_tcp;
    out.enable_incoming_utp = out.config.general.enable_utp;
    out.enable_dht = out.config.general.enable_dht;
    out.dht_bootstrap_nodes = out.config.general.dht_bootstrap_nodes;

    if (deps_.net_discover == nullptr) {
        if (options_.listen_interfaces_override.has_value()) {
            out.listen_interfaces = *options_.listen_interfaces_override;
        } else {
            const std::string port_s =
                std::to_string(out.config.general.listen_port);
            out.listen_interfaces = "0.0.0.0:" + port_s + ",[::]:" + port_s;
        }
        if (options_.outgoing_interfaces_override.has_value()) {
            out.outgoing_interfaces = *options_.outgoing_interfaces_override;
        } else {
            out.outgoing_interfaces.clear();
        }
        return out;
    }

    const auto discovered = deps_.net_discover->snapshot();
    const auto healths =
        deps_.health_mon != nullptr
            ? deps_.health_mon->snapshot()
            : std::vector<health_mon::InterfaceHealth>{};
    const auto bws =
        deps_.bw_meter != nullptr
            ? deps_.bw_meter->snapshot()
            : std::vector<bw_meter::InterfaceBandwidth>{};
    const auto scheds =
        deps_.peer_sched != nullptr
            ? deps_.peer_sched->snapshots()
            : std::vector<peer_sched::WanSchedulerSnapshot>{};

    auto find_health = [&](std::string_view ifname, std::string_view native_id)
        -> const health_mon::InterfaceHealth* {
        for (const auto& h : healths) {
            if ((!ifname.empty() && h.ifname == ifname) ||
                (!native_id.empty() && h.native_id == native_id)) {
                return &h;
            }
        }
        return nullptr;
    };

    auto find_bw = [&](std::string_view ifname, std::string_view native_id)
        -> const bw_meter::InterfaceBandwidth* {
        for (const auto& b : bws) {
            if ((!ifname.empty() && b.ifname == ifname) ||
                (!native_id.empty() && b.native_id == native_id)) {
                return &b;
            }
        }
        return nullptr;
    };

    auto find_sched = [&](std::string_view ifname, std::string_view native_id)
        -> const peer_sched::WanSchedulerSnapshot* {
        for (const auto& s : scheds) {
            if ((!ifname.empty() && s.ifname == ifname) ||
                (!native_id.empty() && s.native_id == native_id)) {
                return &s;
            }
        }
        return nullptr;
    };

    for (const auto& d : discovered) {
        if (d.platform_info.type == platform::PlatformInterfaceType::Loopback) {
            continue;
        }
        EffectiveWanInfo w{};
        w.platform_info = d.platform_info;
        w.native_id = d.platform_info.native_id;
        w.ifname = !d.platform_info.name.empty() ? d.platform_info.name
                                                 : d.platform_info.native_id;
        w.ifindex = d.platform_info.ifindex;
        w.policy = resolve_effective_policy(
            out.config, has_cfg, w.ifname, w.native_id, d.policy);
        w.is_eligible_wan =
            net_discover::is_interface_eligible_wan(d.platform_info, w.policy);
        w.fwmark =
            net_discover::resolve_effective_fwmark(d.platform_info, w.policy);
        w.table_id =
            net_discover::resolve_effective_table_id(d.platform_info, w.policy);

        const auto* h = find_health(w.ifname, w.native_id);
        const auto* b = find_bw(w.ifname, w.native_id);
        const auto* s = find_sched(w.ifname, w.native_id);

        if (!w.policy.enabled) {
            w.state = common::WanState::DISABLED_BY_USER;
        } else if (h != nullptr) {
            w.state = h->state;
        } else if (s != nullptr) {
            w.state = s->state;
        } else if (deps_.health_mon == nullptr &&
                   d.platform_info.admin_up && d.platform_info.carrier_up) {
            w.state = common::WanState::UP_HEALTHY;
        } else {
            w.state = common::WanState::DOWN;
        }

        if (b != nullptr) {
            w.metered_cap_reached =
                b->metered_cap_reached ||
                (w.policy.is_metered && w.policy.metered_limit_bytes > 0u &&
                 b->metered_bytes_used >= w.policy.metered_limit_bytes);
        } else if (s != nullptr) {
            w.metered_cap_reached = s->metered_cap_reached;
        }

        w.active = w.policy.enabled && w.is_eligible_wan &&
                   w.platform_info.admin_up && w.platform_info.carrier_up &&
                   platform::has_usable_wan_address(w.platform_info) &&
                   common::is_active_wan_state(w.state) &&
                   !(w.policy.is_metered && w.metered_cap_reached);
        w.schedulable =
            w.active && common::is_schedulable_wan_state(w.state);
        if (s != nullptr && s->score > 0.0) {
            w.score = s->score;
        } else if (deps_.peer_sched != nullptr) {
            w.score = deps_.peer_sched->score_interface(w.ifname);
            if (w.score <= 0.0 && !w.native_id.empty()) {
                w.score = deps_.peer_sched->score_interface(w.native_id);
            }
        }

        if (!w.ifname.empty()) {
            if (w.fwmark != 0u) {
                out.wan_to_fwmark[w.ifname] = w.fwmark;
            }
            for (const auto& p : w.platform_info.ipv4_addrs) {
                std::string norm;
                if (is_usable_ipv4(p.address, norm)) {
                    out.ip_to_wan[norm] = w.ifname;
                }
            }
            for (const auto& p : w.platform_info.ipv6_addrs) {
                std::string norm;
                if (is_usable_ipv6(p.address, norm)) {
                    out.ip_to_wan[norm] = w.ifname;
                }
            }
        }

        out.wans.push_back(std::move(w));
    }

    std::vector<const EffectiveWanInfo*> active_wans;
    std::vector<const EffectiveWanInfo*> non_metered_incoming;
    std::vector<const EffectiveWanInfo*> metered_incoming;
    std::vector<const EffectiveWanInfo*> non_metered_outbound;
    std::vector<const EffectiveWanInfo*> metered_outbound;

    for (const auto& w : out.wans) {
        if (!w.active) {
            continue;
        }
        active_wans.push_back(&w);
        if (!w.policy.outbound_only) {
            if (!w.policy.is_metered) {
                non_metered_incoming.push_back(&w);
            } else {
                metered_incoming.push_back(&w);
            }
        } else {
            if (!w.policy.is_metered) {
                non_metered_outbound.push_back(&w);
            } else {
                metered_outbound.push_back(&w);
            }
        }
    }

    const bool all_outbound_only =
        !active_wans.empty() &&
        non_metered_incoming.empty() &&
        metered_incoming.empty();

    if (active_wans.empty()) {
        out.listen_interfaces =
            options_.listen_interfaces_override.has_value()
                ? *options_.listen_interfaces_override
                : std::string("127.0.0.1:0");
        out.enable_incoming_tcp = false;
        out.enable_incoming_utp = false;
        out.enable_outgoing_tcp = false;
        out.enable_outgoing_utp = false;
        out.enable_dht = false;
    } else if (options_.listen_interfaces_override.has_value()) {
        out.listen_interfaces = *options_.listen_interfaces_override;
        if (all_outbound_only) {
            out.enable_incoming_tcp = false;
            out.enable_incoming_utp = false;
        }
    } else if (!non_metered_incoming.empty()) {
        std::vector<std::string> eps;
        for (const auto* w : non_metered_incoming) {
            const std::string ep =
                format_wan_listen_endpoints(*w, out.config.general.listen_port);
            if (!ep.empty()) {
                eps.push_back(ep);
            }
        }
        out.listen_interfaces = join_csv(eps);
        out.enable_incoming_tcp = out.config.general.enable_tcp;
        out.enable_incoming_utp = out.config.general.enable_utp;
    } else if (!metered_incoming.empty()) {
        std::vector<std::string> eps;
        for (const auto* w : metered_incoming) {
            const std::string ep =
                format_wan_listen_endpoints(*w, out.config.general.listen_port);
            if (!ep.empty()) {
                eps.push_back(ep);
            }
        }
        out.listen_interfaces = join_csv(eps);
        out.enable_incoming_tcp = out.config.general.enable_tcp;
        out.enable_incoming_utp = out.config.general.enable_utp;
    } else {
        const auto& chosen = !non_metered_outbound.empty()
                                 ? non_metered_outbound
                                 : metered_outbound;
        std::vector<std::string> eps;
        for (const auto* w : chosen) {
            const std::string ep = format_wan_listen_endpoints(*w, 0);
            if (!ep.empty()) {
                eps.push_back(ep);
            }
        }
        out.listen_interfaces = join_csv(eps);
        out.enable_incoming_tcp = false;
        out.enable_incoming_utp = false;
    }

    if (options_.outgoing_interfaces_override.has_value()) {
        out.outgoing_interfaces = *options_.outgoing_interfaces_override;
    } else {
#if defined(__linux__)
        if (deps_.steer_bridge != nullptr) {
            out.outgoing_interfaces.clear();
        } else
#endif
        if (active_wans.empty()) {
            out.outgoing_interfaces.clear();
        } else {
            std::vector<const EffectiveWanInfo*> out_wans;
            for (const auto* w : active_wans) {
                if (w->schedulable) {
                    out_wans.push_back(w);
                }
            }
            if (out_wans.empty()) {
                for (const auto* w : active_wans) {
                    if (w->state == common::WanState::DEGRADED) {
                        out_wans.push_back(w);
                    }
                }
            }

            double min_pos_score = 0.0;
            for (const auto* w : out_wans) {
                if (w->score > 0.0 &&
                    (min_pos_score <= 0.0 || w->score < min_pos_score)) {
                    min_pos_score = w->score;
                }
            }

            std::vector<std::string> weighted_eps;
            for (const auto* w : out_wans) {
                const auto eps = format_wan_outgoing_endpoints(*w);
                if (eps.empty()) {
                    continue;
                }
                int mult = 1;
                if (min_pos_score > 0.0 && w->score > 0.0) {
                    const double ratio = std::round(w->score / min_pos_score);
                    mult = std::clamp(static_cast<int>(ratio), 1, 8);
                }
                for (int m = 0; m < mult; ++m) {
                    for (const auto& ep : eps) {
                        weighted_eps.push_back(ep);
                    }
                }
            }
            out.outgoing_interfaces = join_csv(weighted_eps);
        }
    }

    return out;
}

#if defined(__linux__)
void TorrentEngine::update_steer_wan_bindings(
    steer::SteerPolicyBridge* bridge,
    const ComputedPolicy& pol) {
    if (bridge == nullptr) {
        return;
    }
    std::vector<steer::WanBindEntry> entries;
    for (const auto& w : pol.wans) {
        if (!w.active) {
            continue;
        }
        steer::WanBindEntry entry{};
        entry.ifname = w.ifname;
        entry.fwmark = w.fwmark;
        for (const auto& p : w.platform_info.ipv4_addrs) {
            std::string norm;
            if (is_usable_ipv4(p.address, norm)) {
                entry.ipv4_addr = std::move(norm);
                break;
            }
        }
        for (const auto& p : w.platform_info.ipv6_addrs) {
            std::string norm;
            if (is_usable_ipv6(p.address, norm)) {
                entry.ipv6_addr = std::move(norm);
                break;
            }
        }
        entries.push_back(std::move(entry));
    }
    bridge->update_wan_bindings(std::move(entries));
}
#endif

std::string TorrentEngine::format_wan_listen_endpoints(
    const EffectiveWanInfo& wan,
    uint16_t port) const {
    const std::string port_s = std::to_string(port);
    bool has_usable_v4 = false;
    for (const auto& p : wan.platform_info.ipv4_addrs) {
        std::string norm;
        if (is_usable_ipv4(p.address, norm)) {
            has_usable_v4 = true;
            break;
        }
    }

    std::string dev;
    bool emit_device_id = false;
    if (deps_.socket_binder != nullptr) {
        const auto caps = deps_.socket_binder->capabilities();
        if (!caps.pbr_supported && caps.socket_bind_supported) {
            dev = deps_.socket_binder->format_libtorrent_device_id(
                wan.platform_info);
            if (dev.empty()) {
                dev = !wan.native_id.empty() ? wan.native_id : wan.ifname;
            }
            if (!dev.empty()) {
                emit_device_id = (caps.os == platform::PlatformOs::MacOs)
                                     ? has_usable_v4
                                     : true;
            }
        }
    }
    if (emit_device_id) {
        return dev + ":" + port_s;
    }

    std::vector<std::string> eps;
    for (const auto& p : wan.platform_info.ipv4_addrs) {
        std::string norm;
        if (is_usable_ipv4(p.address, norm)) {
            eps.push_back(norm + ":" + port_s);
        }
    }
    for (const auto& p : wan.platform_info.ipv6_addrs) {
        std::string norm;
        if (is_usable_ipv6(p.address, norm)) {
            eps.push_back("[" + norm + "]:" + port_s);
        }
    }
    if (eps.empty()) {
        if (dev.empty() && deps_.socket_binder != nullptr) {
            dev = deps_.socket_binder->format_libtorrent_device_id(
                wan.platform_info);
        }
        if (dev.empty()) {
            dev = !wan.native_id.empty() ? wan.native_id : wan.ifname;
        }
        if (!dev.empty()) {
            eps.push_back(dev + ":" + port_s);
        }
    }
    return join_csv(eps);
}

std::vector<std::string> TorrentEngine::format_wan_outgoing_endpoints(
    const EffectiveWanInfo& wan) const {
    bool has_usable_v4 = false;
    for (const auto& p : wan.platform_info.ipv4_addrs) {
        std::string norm;
        if (is_usable_ipv4(p.address, norm)) {
            has_usable_v4 = true;
            break;
        }
    }

    std::string dev;
    bool emit_device_id = false;
    if (deps_.socket_binder != nullptr) {
        const auto caps = deps_.socket_binder->capabilities();
        if (!caps.pbr_supported && caps.socket_bind_supported) {
            dev = deps_.socket_binder->format_libtorrent_device_id(
                wan.platform_info);
            if (dev.empty()) {
                dev = !wan.native_id.empty() ? wan.native_id : wan.ifname;
            }
            if (!dev.empty()) {
                emit_device_id = (caps.os == platform::PlatformOs::MacOs)
                                     ? has_usable_v4
                                     : true;
            }
        }
    }
    if (emit_device_id) {
        return {std::move(dev)};
    }

    std::vector<std::string> eps;
    for (const auto& p : wan.platform_info.ipv4_addrs) {
        std::string norm;
        if (is_usable_ipv4(p.address, norm)) {
            eps.push_back(std::move(norm));
        }
    }
    for (const auto& p : wan.platform_info.ipv6_addrs) {
        std::string norm;
        if (is_usable_ipv6(p.address, norm)) {
            eps.push_back(std::move(norm));
        }
    }
    if (eps.empty()) {
        if (dev.empty() && deps_.socket_binder != nullptr) {
            dev = deps_.socket_binder->format_libtorrent_device_id(
                wan.platform_info);
        }
        if (dev.empty()) {
            dev = !wan.native_id.empty() ? wan.native_id : wan.ifname;
        }
        if (!dev.empty()) {
            eps.push_back(std::move(dev));
        }
    }
    return eps;
}

std::string TorrentEngine::resolve_wan_for_endpoints(
    const lt::tcp::endpoint& local,
    const lt::tcp::endpoint& remote) const {
    if (!local.address().is_unspecified()) {
        const std::string local_ip = local.address().to_string();
        std::lock_guard<std::mutex> plk(policy_mutex_);
        if (const auto it = ip_to_wan_.find(local_ip);
            it != ip_to_wan_.end()) {
            return it->second;
        }
    }
    if (!remote.address().is_unspecified()) {
        const std::string rem_ep = piece_sched::format_lt_endpoint(remote);
        if (!rem_ep.empty()) {
            {
                std::shared_lock<std::shared_mutex> pwk(peer_wan_mutex_);
                if (const auto it = peer_wan_cache_.find(rem_ep);
                    it != peer_wan_cache_.end()) {
                    return it->second;
                }
            }
            {
                std::lock_guard<std::mutex> slk(steered_mutex_);
                for (const auto& e : pending_steered_connects_) {
                    if (e.remote_ep == rem_ep) {
                        return e.wan_ifname;
                    }
                }
            }
        }
    }
    return {};
}

void TorrentEngine::cache_peer_wan(std::string_view remote_ep,
                                   std::string_view wan_ifname) {
    if (remote_ep.empty() || wan_ifname.empty()) {
        return;
    }
    std::unique_lock<std::shared_mutex> pwk(peer_wan_mutex_);
    if (peer_wan_cache_.size() >= 8192u) {
        peer_wan_cache_.clear();
    }
    peer_wan_cache_[std::string(remote_ep)] = std::string(wan_ifname);
}

std::optional<std::pair<uint64_t, std::string>>
TorrentEngine::claim_steered_connection(std::string_view remote_ep) {
    if (remote_ep.empty()) {
        return std::nullopt;
    }
    std::lock_guard<std::mutex> slk(steered_mutex_);
    for (auto it = pending_steered_connects_.begin();
         it != pending_steered_connects_.end();
         ++it) {
        if (it->remote_ep == remote_ep) {
            auto res = std::make_pair(it->sockfd_key, it->wan_ifname);
            pending_steered_connects_.erase(it);
            return res;
        }
    }
    return std::nullopt;
}

std::string TorrentEngine::find_torrent_key_locked(
    std::string_view id_or_infohash) const {
    if (id_or_infohash.empty()) {
        return {};
    }
    const std::string needle = to_lower_ascii(id_or_infohash);
    if (const auto it = torrents_.find(needle); it != torrents_.end()) {
        return it->first;
    }
    for (const auto& [k, rec] : torrents_) {
        if (to_lower_ascii(rec.id) == needle) {
            return k;
        }
        if (rec.info_hashes.has_v1() && needle.size() == 40u &&
            sha1_hex_lower(rec.info_hashes.v1) == needle) {
            return k;
        }
    }
    return {};
}

std::string TorrentEngine::find_duplicate_torrent_locked(
    const std::string& canonical_id,
    const lt::info_hash_t& ih) const {
    if (torrents_.find(canonical_id) != torrents_.end()) {
        return canonical_id;
    }
    for (const auto& [k, rec] : torrents_) {
        if (ih.has_v2() && rec.info_hashes.has_v2() &&
            ih.v2 == rec.info_hashes.v2) {
            return k;
        }
        if (ih.has_v1() && rec.info_hashes.has_v1() &&
            ih.v1 == rec.info_hashes.v1) {
            return k;
        }
    }
    return {};
}

void TorrentEngine::populate_tracker_endpoints_literal_and_spec(
    const std::vector<std::string>& trackers,
    const std::vector<std::pair<std::string, int>>& dht_nodes,
    const std::vector<std::string>& handle_trackers,
    lt::io_context* resolver_ios,
    bool skip_literal_dht) {
    for (const auto& tr : trackers) {
        tracker_endpoints_.add_url_or_hostport(tr, resolver_ios);
    }
    for (const auto& [host, port] : dht_nodes) {
        if (host.empty() || port <= 0 || port > 65535) {
            continue;
        }
        lt::error_code ec;
        const lt::address addr = lt::make_address(host, ec);
        if (!ec) {
            if (!skip_literal_dht) {
                tracker_endpoints_.add_ip_port(
                    addr.to_string(), static_cast<uint16_t>(port));
            }
        } else {
            tracker_endpoints_.add_url_or_hostport(
                host + ":" + std::to_string(port), resolver_ios);
        }
    }
    for (const auto& url : handle_trackers) {
        if (std::find(trackers.begin(), trackers.end(), url) ==
            trackers.end()) {
            tracker_endpoints_.add_url_or_hostport(url, resolver_ios);
        }
    }
}

void TorrentEngine::enqueue_tracker_hostname_resolution(
    std::vector<std::string> trackers,
    std::vector<std::pair<std::string, int>> dht_nodes,
    std::vector<std::string> handle_trackers) {
    if (!options_.resolve_tracker_hostnames) {
        return;
    }
    if (trackers.empty() && dht_nodes.empty() && handle_trackers.empty()) {
        return;
    }
    {
        std::lock_guard<std::mutex> dlk(dns_mutex_);
        if (dns_stop_requested_) {
            return;
        }
        pending_tracker_dns_.push_back(PendingTrackerDns{
            std::move(trackers),
            std::move(dht_nodes),
            std::move(handle_trackers),
        });
    }
    dns_cv_.notify_one();
}

void TorrentEngine::dns_loop() {
    lt::io_context dns_ios;
    while (true) {
        PendingTrackerDns task;
        {
            std::unique_lock<std::mutex> dlk(dns_mutex_);
            dns_cv_.wait(dlk, [this]() {
                return dns_stop_requested_ || !pending_tracker_dns_.empty();
            });
            if (dns_stop_requested_) {
                break;
            }
            task = std::move(pending_tracker_dns_.front());
            pending_tracker_dns_.pop_front();
        }
        populate_tracker_endpoints_literal_and_spec(
            task.trackers, task.dht_nodes, task.handle_trackers, &dns_ios, true);
    }
}

void TorrentEngine::populate_tracker_endpoints_from_handle(
    const lt::torrent_handle& th) {
    if (!th.is_valid()) {
        return;
    }
    lt::io_context* resolver_ios =
        options_.resolve_tracker_hostnames ? io_ctx_.get() : nullptr;
    try {
        const auto trackers = th.trackers();
        for (const auto& ae : trackers) {
            if (!ae.url.empty()) {
                tracker_endpoints_.add_url_or_hostport(ae.url, resolver_ios);
            }
        }
    } catch (const lt::system_error&) {
    }
}

bool TorrentEngine::persistence_enabled() const noexcept {
    return options_.state_dir.has_value() && !options_.state_dir->empty() &&
           !options_.disable_disk_io;
}

std::filesystem::path TorrentEngine::torrent_state_path(
    std::string_view canonical_id,
    std::string_view ext) const {
    return *options_.state_dir /
           (std::string(canonical_id) + std::string(ext));
}

void TorrentEngine::write_meta_locked(const TorrentRecord& rec) {
    if (!persistence_enabled() || !is_canonical_hex_id(rec.id)) {
        return;
    }
    stats::JsonObject obj;
    obj.emplace("id", stats::JsonValue(rec.id));
    obj.emplace("save_dir", stats::JsonValue(rec.save_dir));
    obj.emplace("user_paused", stats::JsonValue(rec.user_paused));
    if (rec.disk_paused) {
        obj.emplace("disk_paused", stats::JsonValue(true));
    }
    if (!rec.magnet_uri.empty()) {
        obj.emplace("magnet_uri", stats::JsonValue(rec.magnet_uri));
    }
    const std::string json_str =
        stats::dump_json(stats::JsonValue(std::move(obj))) + "\n";
    const auto res = atomic_write_bytes(
        torrent_state_path(rec.id, ".meta"), json_str.data(), json_str.size());
    if (!res && deps_.logger != nullptr) {
        deps_.logger->warn("engine",
                           "Failed to persist .meta for " + rec.id + ": " +
                               res.error().message);
    }
}

void TorrentEngine::remove_state_files_locked(std::string_view canonical_id) {
    if (!persistence_enabled() || !is_canonical_hex_id(canonical_id)) {
        return;
    }
    static constexpr std::array<std::string_view, 4> kExts{
        ".fastresume",
        ".torrent",
        ".magnet",
        ".meta",
    };
    for (const auto ext : kExts) {
        const auto p = torrent_state_path(canonical_id, ext);
        std::error_code ec;
        std::filesystem::remove(p, ec);
        if (ec && deps_.logger != nullptr) {
            deps_.logger->warn("engine",
                               "Failed to remove state file '" + p.string() +
                                   "': " + ec.message());
        }
    }
}

void TorrentEngine::request_save_resume_data(const lt::torrent_handle& th,
                                             lt::resume_data_flags_t flags) {
    if (!persistence_enabled() || !th.is_valid()) {
        return;
    }
    {
        std::lock_guard<std::mutex> lk(pump_mutex_);
        ++pending_resume_saves_;
    }
    try {
        th.save_resume_data(flags);
    } catch (const lt::system_error&) {
        std::lock_guard<std::mutex> lk(pump_mutex_);
        if (pending_resume_saves_ > 0u) {
            --pending_resume_saves_;
        }
        if (pending_resume_saves_ == 0u) {
            resume_cv_.notify_all();
        }
    }
}

void TorrentEngine::flush_resume_state_on_shutdown() {
    if (!persistence_enabled() || !ses_) {
        return;
    }
    {
        std::lock_guard<std::mutex> lk(pump_mutex_);
        shutting_down_resume_ = true;
    }

    std::vector<lt::torrent_handle> handles;
    {
        std::lock_guard<std::mutex> tlk(torrents_mutex_);
        handles.reserve(torrents_.size());
        for (const auto& [id, rec] : torrents_) {
            (void)id;
            if (!rec.save_path_missing && rec.handle.is_valid()) {
                handles.push_back(rec.handle);
            }
        }
    }

    for (const auto& th : handles) {
        request_save_resume_data(
            th,
            lt::torrent_handle::save_info_dict |
                lt::torrent_handle::flush_disk_cache);
    }

    std::unique_lock<std::mutex> lk(pump_mutex_);
    const auto timeout = std::max(std::chrono::milliseconds(0),
                                  options_.shutdown_resume_timeout);
    resume_cv_.wait_for(lk, timeout, [this]() {
        return pending_resume_saves_ == 0u;
    });
}

void TorrentEngine::restore_persisted_torrents() {
    if (!persistence_enabled() || !ses_) {
        return;
    }

    const std::filesystem::path state_dir = *options_.state_dir;
    std::error_code dir_ec;
    if (!std::filesystem::exists(state_dir, dir_ec) ||
        !std::filesystem::is_directory(state_dir, dir_ec)) {
        return;
    }

    std::lock_guard<std::mutex> io_lock(state_io_mutex_);

    std::set<std::string> candidate_ids;
    for (std::filesystem::directory_iterator it(state_dir, dir_ec), end;
         !dir_ec && it != end;
         it.increment(dir_ec)) {
        std::error_code entry_ec;
        if (!it->is_regular_file(entry_ec)) {
            continue;
        }
        const std::filesystem::path& p = it->path();
        const std::string fname = p.filename().string();
        if (fname.find(".tmp.") != std::string::npos) {
            std::error_code rm_ec;
            std::filesystem::remove(p, rm_ec);
            continue;
        }
        const std::string ext = p.extension().string();
        if (ext != ".fastresume" && ext != ".torrent" && ext != ".magnet" &&
            ext != ".meta") {
            continue;
        }
        const std::string stem = p.stem().string();
        if (is_canonical_hex_id(stem)) {
            candidate_ids.insert(stem);
        }
    }

    const config::GeneralConfig gcfg =
        (deps_.config_mgr != nullptr)
            ? deps_.config_mgr->snapshot().general
            : config::GeneralConfig{};
    const bool global_paused =
        all_wans_down_paused_.load(std::memory_order_acquire);

    for (const std::string& canonical_id : candidate_ids) {
        const std::filesystem::path meta_path =
            torrent_state_path(canonical_id, ".meta");
        const std::filesystem::path fr_path =
            torrent_state_path(canonical_id, ".fastresume");
        const std::filesystem::path tor_path =
            torrent_state_path(canonical_id, ".torrent");
        const std::filesystem::path mag_path =
            torrent_state_path(canonical_id, ".magnet");

        PersistedMetaInfo meta{};
        std::error_code ex_ec;
        if (std::filesystem::exists(meta_path, ex_ec)) {
            if (auto parsed_meta =
                    parse_persisted_meta(meta_path, canonical_id, deps_.logger)) {
                meta = std::move(*parsed_meta);
            }
        }

        std::string magnet_text;
        if (std::filesystem::exists(mag_path, ex_ec)) {
            const auto mag_bytes = read_file_bytes(mag_path);
            if (mag_bytes) {
                magnet_text = trim_ascii(std::string_view(
                    mag_bytes.value().data(), mag_bytes.value().size()));
            }
        }
        if (magnet_text.empty() && !meta.magnet_uri.empty()) {
            magnet_text = meta.magnet_uri;
        }

        auto load_torrent_file_bytes =
            [&](lt::add_torrent_params& out_atp) -> bool {
            if (!std::filesystem::exists(tor_path, ex_ec)) {
                return false;
            }
            const auto tbytes = read_file_bytes(tor_path);
            if (!tbytes || tbytes.value().empty()) {
                return false;
            }
            lt::error_code tec;
            out_atp = lt_compat::load_torrent_buffer_compat(
                lt::span<char const>(
                    tbytes.value().data(), tbytes.value().size()),
                tec);
            if (tec || !out_atp.ti || !out_atp.ti->is_valid()) {
                if (deps_.logger != nullptr) {
                    deps_.logger->warn(
                        "engine",
                        "Invalid persisted .torrent for " + canonical_id +
                            (tec ? (": " + tec.message()) : ""));
                }
                return false;
            }
            if (verifier::info_hash_hex(out_atp.ti->info_hashes()) !=
                canonical_id) {
                if (deps_.logger != nullptr) {
                    deps_.logger->warn(
                        "engine",
                        "Persisted .torrent infohash mismatch for " +
                            canonical_id);
                }
                return false;
            }
            return true;
        };

        auto load_magnet_uri = [&](lt::add_torrent_params& out_atp) -> bool {
            if (magnet_text.empty()) {
                return false;
            }
            lt::error_code mec;
            lt::parse_magnet_uri(
                lt::string_view(magnet_text.data(), magnet_text.size()),
                out_atp,
                mec);
            if (mec || (!out_atp.info_hashes.has_v1() &&
                        !out_atp.info_hashes.has_v2())) {
                if (deps_.logger != nullptr) {
                    deps_.logger->warn(
                        "engine",
                        "Invalid persisted magnet URI for " + canonical_id +
                            (mec ? (": " + mec.message()) : ""));
                }
                return false;
            }
            if (verifier::info_hash_hex(out_atp.info_hashes) != canonical_id) {
                if (deps_.logger != nullptr) {
                    deps_.logger->warn(
                        "engine",
                        "Persisted magnet infohash mismatch for " +
                            canonical_id);
                }
                return false;
            }
            return true;
        };

        lt::add_torrent_params atp;
        bool have_atp = false;

        if (std::filesystem::exists(fr_path, ex_ec)) {
            const auto fr_bytes = read_file_bytes(fr_path);
            if (fr_bytes && !fr_bytes.value().empty()) {
                lt::error_code rec_ec;
                lt::add_torrent_params r_atp = lt::read_resume_data(
                    lt::span<char const>(
                        fr_bytes.value().data(), fr_bytes.value().size()),
                    rec_ec,
                    lt::load_torrent_limits{});
                if (!rec_ec) {
                    const std::string parsed_id =
                        (r_atp.ti && r_atp.ti->is_valid())
                            ? verifier::info_hash_hex(r_atp.ti->info_hashes())
                            : verifier::info_hash_hex(r_atp.info_hashes);
                    if (parsed_id == canonical_id) {
                        atp = std::move(r_atp);
                        have_atp = true;
                    } else if (deps_.logger != nullptr) {
                        deps_.logger->warn(
                            "engine",
                            "Persisted .fastresume infohash mismatch for " +
                                canonical_id + " (got '" + parsed_id +
                                "'); falling back to .torrent/.magnet");
                    }
                } else if (deps_.logger != nullptr) {
                    deps_.logger->warn(
                        "engine",
                        "Corrupt .fastresume for " + canonical_id + ": " +
                            rec_ec.message() +
                            "; falling back to .torrent/.magnet");
                }
            }
        }

        if (have_atp && (!atp.ti || !atp.ti->is_valid())) {
            lt::add_torrent_params fallback_atp;
            if (load_torrent_file_bytes(fallback_atp)) {
                atp.ti = std::move(fallback_atp.ti);
                if (atp.trackers.empty()) {
                    atp.trackers = std::move(fallback_atp.trackers);
                    atp.tracker_tiers = std::move(fallback_atp.tracker_tiers);
                }
                if (atp.dht_nodes.empty()) {
                    atp.dht_nodes = std::move(fallback_atp.dht_nodes);
                }
                if (atp.name.empty()) {
                    atp.name = std::move(fallback_atp.name);
                }
            } else if (load_magnet_uri(fallback_atp)) {
                for (std::size_t i = 0; i < fallback_atp.trackers.size(); ++i) {
                    const auto& tr = fallback_atp.trackers[i];
                    if (std::find(atp.trackers.begin(),
                                  atp.trackers.end(),
                                  tr) == atp.trackers.end()) {
                        atp.trackers.push_back(tr);
                        if (i < fallback_atp.tracker_tiers.size()) {
                            atp.tracker_tiers.push_back(
                                fallback_atp.tracker_tiers[i]);
                        }
                    }
                }
                for (const auto& dn : fallback_atp.dht_nodes) {
                    if (std::find(atp.dht_nodes.begin(),
                                  atp.dht_nodes.end(),
                                  dn) == atp.dht_nodes.end()) {
                        atp.dht_nodes.push_back(dn);
                    }
                }
                if (atp.name.empty()) {
                    atp.name = std::move(fallback_atp.name);
                }
            }
        } else if (!have_atp) {
            if (load_torrent_file_bytes(atp)) {
                have_atp = true;
            } else if (load_magnet_uri(atp)) {
                have_atp = true;
            }
        }

        const bool has_valid_ti = atp.ti && atp.ti->is_valid();
        const bool has_valid_ih =
            atp.info_hashes.has_v1() || atp.info_hashes.has_v2();
        if (!have_atp || (!has_valid_ti && !has_valid_ih)) {
            if (deps_.logger != nullptr) {
                deps_.logger->warn(
                    "engine",
                    "Skipping unreadable persisted torrent state for " +
                        canonical_id);
            }
            continue;
        }

        std::string effective_save_dir =
            !meta.save_dir.empty()
                ? meta.save_dir
                : (!atp.save_path.empty() ? atp.save_path : gcfg.save_dir);
        if (effective_save_dir.empty()) {
            effective_save_dir = config::default_save_dir();
        }

        const auto dir_res = config::validate_download_dir_path(
            effective_save_dir, /*create_if_missing=*/true);
        const bool save_path_missing = !dir_res.has_value();
        if (save_path_missing) {
            const std::string msg =
                "Save directory '" + effective_save_dir +
                "' is unavailable while restoring " + canonical_id + " (" +
                dir_res.error().message +
                "); keeping torrent paused until the path is mounted.";
            if (deps_.logger != nullptr) {
                deps_.logger->warn("engine", msg);
            }
            if (deps_.alerts != nullptr) {
                deps_.alerts->push_alert(
                    diag::AlertSeverity::Warning,
                    "engine",
                    "save_dir_unavailable",
                    msg);
            }
        }

        atp.save_path = effective_save_dir;
        atp.max_connections =
            normalize_max_torrent_connections(gcfg.max_connections_per_torrent);
        atp.flags &= ~lt::torrent_flags::auto_managed;
        if (!gcfg.enable_pex) {
            atp.flags |= lt::torrent_flags::disable_pex;
        } else {
            atp.flags &= ~lt::torrent_flags::disable_pex;
        }
        const bool effective_paused = meta.user_paused || meta.disk_paused ||
                                      save_path_missing || global_paused;
        if (effective_paused) {
            atp.flags |= lt::torrent_flags::paused;
        } else {
            atp.flags &= ~lt::torrent_flags::paused;
        }

        const auto ti = atp.ti;
        const lt::info_hash_t ih =
            (ti && ti->is_valid()) ? ti->info_hashes() : atp.info_hashes;
        const std::string name =
            (ti && ti->is_valid() && !ti->name().empty()) ? ti->name()
                                                          : atp.name;
        const int32_t num_pieces =
            (ti && ti->is_valid()) ? ti->num_pieces() : 0;
        const std::vector<std::string> trackers = atp.trackers;
        const std::vector<std::pair<std::string, int>> dht_nodes =
            atp.dht_nodes;

        std::vector<bool> have_pieces;
        if (atp.have_pieces.size() > 0) {
            have_pieces.resize(static_cast<std::size_t>(atp.have_pieces.size()),
                               false);
            for (int i = 0; i < atp.have_pieces.size(); ++i) {
                have_pieces[static_cast<std::size_t>(i)] =
                    atp.have_pieces.get_bit(lt::piece_index_t{i});
            }
        }

        {
            std::lock_guard<std::mutex> tlk(torrents_mutex_);
            if (!find_duplicate_torrent_locked(canonical_id, ih).empty()) {
                continue;
            }
        }

        lt::error_code add_ec;
        lt::torrent_handle th = ses_->add_torrent(std::move(atp), add_ec);
        if (add_ec || !th.is_valid()) {
            if (deps_.logger != nullptr) {
                deps_.logger->warn(
                    "engine",
                    "Failed to restore torrent " + canonical_id +
                        (add_ec ? (": " + add_ec.message()) : ""));
            }
            continue;
        }

        std::vector<std::string> handle_tracker_urls;
        try {
            const auto htrackers = th.trackers();
            handle_tracker_urls.reserve(htrackers.size());
            for (const auto& ae : htrackers) {
                if (!ae.url.empty()) {
                    handle_tracker_urls.push_back(ae.url);
                }
            }
        } catch (const lt::system_error&) {
        }

        populate_tracker_endpoints_literal_and_spec(
            trackers, dht_nodes, handle_tracker_urls, nullptr, false);
        enqueue_tracker_hostname_resolution(
            std::move(trackers), std::move(dht_nodes), std::move(handle_tracker_urls));

        if (deps_.verifier != nullptr) {
            if (ti && ti->is_valid()) {
                deps_.verifier->register_torrent(
                    verifier::make_verify_spec_from_torrent_info(canonical_id,
                                                                 *ti));
                if (!have_pieces.empty()) {
                    deps_.verifier->sync_verified_pieces(canonical_id,
                                                         have_pieces);
                }
            } else {
                verifier::TorrentVerifySpec spec{};
                spec.torrent_id = canonical_id;
                spec.name = name;
                spec.protocol = ih.has_v2()
                                    ? (ih.has_v1()
                                           ? verifier::TorrentHashProtocol::Hybrid
                                           : verifier::TorrentHashProtocol::V2Sha256)
                                    : verifier::TorrentHashProtocol::V1Sha1;
                deps_.verifier->register_torrent(spec);
            }
            deps_.verifier->set_torrent_paused(canonical_id, effective_paused);
        }

        {
            std::lock_guard<std::mutex> tlk(torrents_mutex_);
            torrents_.emplace(canonical_id,
                              TorrentRecord{
                                  canonical_id,
                                  ih,
                                  name,
                                  effective_save_dir,
                                  num_pieces,
                                  meta.user_paused,
                                  meta.disk_paused,
                                  save_path_missing,
                                  th,
                                  magnet_text,
                                  std::nullopt,
                              });
        }
    }
}

void TorrentEngine::reconcile_missing_save_dirs() {
    if (!ses_) {
        return;
    }

    struct MissingCandidate {
        std::string id;
        std::string save_dir;
    };
    std::vector<MissingCandidate> candidates;
    {
        std::lock_guard<std::mutex> tlk(torrents_mutex_);
        for (const auto& [id, rec] : torrents_) {
            (void)id;
            if (rec.save_path_missing && !rec.save_dir.empty()) {
                candidates.push_back(MissingCandidate{rec.id, rec.save_dir});
            }
        }
    }
    if (candidates.empty()) {
        return;
    }

    std::vector<std::string> recovered_ids;
    for (const auto& c : candidates) {
        if (config::validate_download_dir_path(
                c.save_dir, /*create_if_missing=*/true)
                .has_value()) {
            recovered_ids.push_back(c.id);
        }
    }
    if (recovered_ids.empty()) {
        return;
    }

    std::lock_guard<std::mutex> op_lock(torrent_op_mutex_);
    const bool global_paused =
        all_wans_down_paused_.load(std::memory_order_acquire);
    const bool disk_paused_global =
        disk_full_paused_.load(std::memory_order_acquire);

    struct RecoveredAction {
        std::string id;
        std::string save_dir;
        lt::torrent_handle handle;
        bool should_resume;
    };
    std::vector<RecoveredAction> actions;
    {
        std::lock_guard<std::mutex> tlk(torrents_mutex_);
        for (const auto& id : recovered_ids) {
            const auto it = torrents_.find(id);
            if (it == torrents_.end() || !it->second.save_path_missing) {
                continue;
            }
            it->second.save_path_missing = false;
            const bool should_resume = !it->second.user_paused &&
                                       !it->second.disk_paused &&
                                       !global_paused &&
                                       !disk_paused_global;
            actions.push_back(RecoveredAction{it->second.id,
                                              it->second.save_dir,
                                              it->second.handle,
                                              should_resume});
        }
    }

    for (const auto& a : actions) {
        if (a.handle.is_valid()) {
            if (a.should_resume) {
                resume_handle_and_announce(a.handle, /*force_announce=*/true);
            } else {
                try {
                    a.handle.clear_error();
                } catch (const lt::system_error&) {
                }
            }
        }
        if (deps_.verifier != nullptr) {
            deps_.verifier->set_torrent_paused(a.id, !a.should_resume);
        }
        const std::string msg =
            "Save directory '" + a.save_dir + "' is now available for " +
            a.id +
            (a.should_resume ? "; resuming torrent."
                             : "; remaining paused per user/policy state.");
        if (deps_.logger != nullptr) {
            deps_.logger->info("engine", msg);
        }
        if (deps_.alerts != nullptr) {
            deps_.alerts->push_alert(
                diag::AlertSeverity::Info,
                "engine",
                "save_dir_recovered",
                msg);
        }
    }
}

void TorrentEngine::pause_downloading_torrents_for_disk_full() {
    if (!is_running() || !ses_) {
        return;
    }

    std::lock_guard<std::mutex> op_lock(torrent_op_mutex_);
    struct Candidate {
        std::string id;
        lt::torrent_handle handle;
    };
    std::vector<Candidate> candidates;
    {
        std::lock_guard<std::mutex> tlk(torrents_mutex_);
        candidates.reserve(torrents_.size());
        for (const auto& [id, rec] : torrents_) {
            (void)id;
            if (!rec.user_paused && !rec.disk_paused &&
                !rec.save_path_missing && rec.handle.is_valid()) {
                candidates.push_back(Candidate{rec.id, rec.handle});
            }
        }
    }

    std::vector<std::string> paused_ids;
    for (const auto& c : candidates) {
        try {
            const lt::torrent_status st = c.handle.status({});
            if (st.is_finished || st.is_seeding) {
                continue;
            }
            c.handle.unset_flags(lt::torrent_flags::auto_managed);
            c.handle.pause();
            paused_ids.push_back(c.id);
        } catch (const lt::system_error&) {
        }
    }

    if (paused_ids.empty()) {
        return;
    }

    std::vector<TorrentRecord> meta_updates;
    {
        std::lock_guard<std::mutex> tlk(torrents_mutex_);
        for (const auto& pid : paused_ids) {
            if (const auto it = torrents_.find(pid); it != torrents_.end()) {
                it->second.disk_paused = true;
                if (deps_.verifier != nullptr) {
                    deps_.verifier->set_torrent_paused(it->second.id, true);
                }
                if (persistence_enabled()) {
                    meta_updates.push_back(it->second);
                }
            }
        }
    }

    if (!meta_updates.empty()) {
        std::lock_guard<std::mutex> io_lock(state_io_mutex_);
        for (const auto& rec : meta_updates) {
            write_meta_locked(rec);
        }
    }
}

void TorrentEngine::run_disk_check_internal(
    bool force_enospc,
    const std::filesystem::path& enospc_dir) {
    std::lock_guard<std::mutex> disk_op_lock(disk_op_mutex_);

    std::string target_dir;
    uint64_t warn_bytes = 0;
    bool pause_on_full = true;
    {
        std::lock_guard<std::mutex> plk(policy_mutex_);
        target_dir = effective_save_dir_;
        warn_bytes = effective_disk_warn_bytes_;
        pause_on_full = effective_pause_on_disk_full_;
    }
    if (target_dir.empty() && deps_.config_mgr != nullptr) {
        const auto gcfg = deps_.config_mgr->snapshot().general;
        target_dir = gcfg.save_dir;
        warn_bytes = gcfg.disk_warn_free_bytes;
        pause_on_full = gcfg.pause_on_disk_full;
    }
    if (target_dir.empty()) {
        target_dir = config::default_save_dir();
    }

    const std::filesystem::path primary_path(target_dir);
    auto probe_fn = [&](const std::filesystem::path& p,
                        uint64_t w) -> DiskStatusSnapshot {
        if (deps_.disk_status_probe) {
            return deps_.disk_status_probe(p, w);
        }
        return query_disk_status(p, w);
    };

    DiskStatusSnapshot snap = probe_fn(primary_path, warn_bytes);

    std::filesystem::path prev_enospc_path;
    bool prev_enospc = false;
    {
        std::lock_guard<std::mutex> dlk(disk_mutex_);
        prev_enospc = enospc_triggered_;
        prev_enospc_path = enospc_path_;
    }

    const std::filesystem::path alt_probe_path =
        (force_enospc && !enospc_dir.empty())
            ? enospc_dir
            : (prev_enospc ? prev_enospc_path : std::filesystem::path{});
    if (!alt_probe_path.empty() && alt_probe_path != primary_path) {
        const DiskStatusSnapshot alt_snap =
            probe_fn(alt_probe_path, warn_bytes);
        if (alt_snap.state != DiskSpaceState::Unknown &&
            (snap.state == DiskSpaceState::Unknown ||
             (force_enospc && !enospc_dir.empty()) ||
             alt_snap.available_bytes < snap.available_bytes)) {
            snap = alt_snap;
        }
    }

    const uint64_t warn_hyst =
        (warn_bytes <=
         (std::numeric_limits<uint64_t>::max() - warn_bytes / 10ULL))
            ? (warn_bytes + warn_bytes / 10ULL)
            : std::numeric_limits<uint64_t>::max();
    const uint64_t recovery_ok_threshold =
        std::max<uint64_t>(kDiskCriticalFreeBytes * 2ULL, warn_hyst);

    DiskSpaceState prev_state = DiskSpaceState::Unknown;
    DiskSpaceState next_state = DiskSpaceState::Unknown;
    bool should_pause = false;

    {
        std::lock_guard<std::mutex> dlk(disk_mutex_);
        prev_state = disk_state_;

        if (force_enospc) {
            next_state = DiskSpaceState::Full;
            enospc_triggered_ = true;
            enospc_path_ = !enospc_dir.empty() ? enospc_dir : primary_path;
            if (snap.state == DiskSpaceState::Unknown) {
                snap.path = enospc_path_.string();
                snap.warn_threshold_bytes = warn_bytes;
            }
        } else if (snap.state == DiskSpaceState::Unknown) {
            if (enospc_triggered_) {
                next_state = DiskSpaceState::Full;
            } else {
                next_state = prev_state;
            }
        } else if (snap.available_bytes < kDiskCriticalFreeBytes) {
            next_state = DiskSpaceState::Full;
        } else if (enospc_triggered_) {
            if (snap.available_bytes >= recovery_ok_threshold) {
                enospc_triggered_ = false;
                enospc_path_.clear();
                next_state = DiskSpaceState::Ok;
            } else {
                next_state = DiskSpaceState::Full;
            }
        } else if (prev_state == DiskSpaceState::Full) {
            if (snap.available_bytes >= recovery_ok_threshold) {
                next_state = DiskSpaceState::Ok;
            } else if (snap.available_bytes >= kDiskCriticalFreeBytes * 2ULL &&
                       warn_bytes > 0u &&
                       snap.available_bytes < recovery_ok_threshold) {
                next_state = DiskSpaceState::Low;
            } else {
                next_state = DiskSpaceState::Full;
            }
        } else if (prev_state == DiskSpaceState::Low) {
            if (warn_bytes == 0u ||
                snap.available_bytes >= recovery_ok_threshold) {
                next_state = DiskSpaceState::Ok;
            } else {
                next_state = DiskSpaceState::Low;
            }
        } else {
            if (warn_bytes > 0u && snap.available_bytes < warn_bytes) {
                next_state = DiskSpaceState::Low;
            } else {
                next_state = DiskSpaceState::Ok;
            }
        }

        disk_state_ = next_state;
        snap.state = next_state;
        snap.status = disk_state_string(next_state);
        last_disk_status_ = snap;
        disk_full_paused_.store(
            next_state == DiskSpaceState::Full && pause_on_full,
            std::memory_order_release);
        should_pause =
            (next_state == DiskSpaceState::Full && pause_on_full &&
             (prev_state != DiskSpaceState::Full || force_enospc));
    }

    if (should_pause) {
        pause_downloading_torrents_for_disk_full();
    }

    if (next_state != prev_state) {
        if (next_state == DiskSpaceState::Full) {
            const auto fe = diag::translate_error(
                ENOSPC, "disk_full", "disk_full");
            const std::string msg =
                fe.summary + " (" + format_bytes_human(snap.available_bytes) +
                " free at '" + snap.path + "'). " + fe.hint;
            if (deps_.logger != nullptr) {
                deps_.logger->error("engine", msg);
            }
            if (deps_.alerts != nullptr) {
                deps_.alerts->push_alert(
                    diag::AlertSeverity::Error, "engine",
                    "disk_space_full", msg);
            }
            if (deps_.on_desktop_notify) {
                platform::DesktopNotification n{};
                n.dedup_key = "disk_space_full";
                n.title = "JumpUp: Disk Space Full";
                n.body = msg;
                n.urgency = platform::NotificationUrgency::Critical;
                n.category = "device.error";
                deps_.on_desktop_notify(n);
            }
        } else if (next_state == DiskSpaceState::Low &&
                   prev_state != DiskSpaceState::Full) {
            const std::string msg =
                "Low free disk space at '" + snap.path + "': " +
                format_bytes_human(snap.available_bytes) + " free (warning threshold " +
                format_bytes_human(warn_bytes) + ").";
            if (deps_.logger != nullptr) {
                deps_.logger->warn("engine", msg);
            }
            if (deps_.alerts != nullptr) {
                deps_.alerts->push_alert(
                    diag::AlertSeverity::Warning, "engine",
                    "disk_space_low", msg);
            }
            if (deps_.on_desktop_notify) {
                platform::DesktopNotification n{};
                n.dedup_key = "disk_space_low";
                n.title = "JumpUp: Low Disk Space";
                n.body = msg;
                n.urgency = platform::NotificationUrgency::Normal;
                n.category = "device";
                deps_.on_desktop_notify(n);
            }
        } else if (next_state == DiskSpaceState::Ok &&
                   (prev_state == DiskSpaceState::Full ||
                    prev_state == DiskSpaceState::Low)) {
            const std::string msg =
                "Free disk space recovered at '" + snap.path + "' (" +
                format_bytes_human(snap.available_bytes) +
                " free). Any disk-paused torrents remain paused until resumed manually.";
            if (deps_.logger != nullptr) {
                deps_.logger->info("engine", msg);
            }
            if (deps_.alerts != nullptr) {
                deps_.alerts->push_alert(
                    diag::AlertSeverity::Info, "engine",
                    "disk_space_ok", msg);
            }
            if (deps_.on_desktop_notify) {
                platform::DesktopNotification n{};
                n.dedup_key = "disk_space_ok";
                n.title = "JumpUp: Disk Space Recovered";
                n.body = msg;
                n.urgency = platform::NotificationUrgency::Normal;
                n.category = "device";
                deps_.on_desktop_notify(n);
            }
        }
    }
}

void TorrentEngine::handle_disk_enospc_alert(
    const std::string& tid,
    const std::filesystem::path& alert_path) {
    std::filesystem::path enospc_dir;
    if (!tid.empty()) {
        std::lock_guard<std::mutex> tlk(torrents_mutex_);
        if (const auto it = torrents_.find(tid); it != torrents_.end()) {
            if (!it->second.save_dir.empty()) {
                enospc_dir = std::filesystem::path(it->second.save_dir);
            }
        }
    }
    if (enospc_dir.empty() && !alert_path.empty()) {
        enospc_dir = alert_path.has_parent_path() ? alert_path.parent_path()
                                                  : alert_path;
    }
    run_disk_check_internal(/*force_enospc=*/true, enospc_dir);
}

void TorrentEngine::pump_loop() {
    auto wan_resolver = [this](const lt::tcp::endpoint& remote,
                               const lt::tcp::endpoint& local) -> std::string {
        return resolve_wan_for_endpoints(local, remote);
    };

    auto last_stats_flush = std::chrono::steady_clock::now();
    auto last_endgame_eval = std::chrono::steady_clock::now();
    auto last_resume_save = std::chrono::steady_clock::now();
    auto last_disk_check = std::chrono::steady_clock::now();

    for (;;) {
        {
            std::unique_lock<std::mutex> lk(pump_mutex_);
            pump_cv_.wait_for(lk, options_.alert_poll_interval, [this]() {
                return stop_requested_ || alert_pending_;
            });
            alert_pending_ = false;
            if (stop_requested_) {
                break;
            }
        }

        if (!ses_) {
            continue;
        }

        std::vector<lt::alert*> alerts;
        ses_->pop_alerts(&alerts);
        for (lt::alert* al : alerts) {
            if (al == nullptr) {
                continue;
            }

            if (alert_bridge_) {
                (void)alert_bridge_->process_alert(al);
            }

            std::string tid;
            if (const auto* ta = dynamic_cast<const lt::torrent_alert*>(al)) {
                if (ta->handle.is_valid()) {
                    try {
                        tid = verifier::info_hash_hex(ta->handle.info_hashes());
                    } catch (const lt::system_error&) {
                    }
                }
            }

            bool torrent_tracked = false;
            if (deps_.piece_sched != nullptr && !tid.empty()) {
                std::lock_guard<std::mutex> op_lock(torrent_op_mutex_);
                torrent_tracked = has_torrent(tid);
                if (torrent_tracked) {
                    (void)piece_sched::process_piece_alert(
                        *deps_.piece_sched, al, tid, wan_resolver);
#if LIBTORRENT_VERSION_NUM >= 20009
                    if (const auto* pia =
                            lt::alert_cast<lt::piece_info_alert>(al);
                        pia != nullptr && pia->handle.is_valid()) {
                        try {
                            int32_t num_pieces = 0;
                            {
                                std::lock_guard<std::mutex> tlk(torrents_mutex_);
                                if (const auto it = torrents_.find(tid);
                                    it != torrents_.end()) {
                                    num_pieces = it->second.num_pieces;
                                }
                            }
                            const lt::torrent_status st = pia->handle.status(
                                lt::torrent_handle::query_torrent_file);
                            if (num_pieces <= 0) {
                                if (const auto ti = st.torrent_file.lock();
                                    ti && ti->is_valid()) {
                                    num_pieces = ti->num_pieces();
                                    std::lock_guard<std::mutex> tlk(
                                        torrents_mutex_);
                                    if (const auto it = torrents_.find(tid);
                                        it != torrents_.end()) {
                                        it->second.num_pieces = num_pieces;
                                    }
                                }
                            }
                            if (num_pieces > 0) {
                                (void)piece_sched::evaluate_endgame_from_alert(
                                    *deps_.piece_sched,
                                    tid,
                                    *pia,
                                    num_pieces,
                                    st.num_pieces,
                                    wan_resolver);
                            }
                        } catch (const lt::system_error&) {
                        }
                    }
#endif
                }
            } else {
                torrent_tracked = !tid.empty() && has_torrent(tid);
            }

            if (const auto* mra =
                           lt::alert_cast<lt::metadata_received_alert>(al)) {
                if (torrent_tracked && mra->handle.is_valid()) {
                    populate_tracker_endpoints_from_handle(mra->handle);
                    try {
                        const auto ti = mra->handle.torrent_file();
                        std::string new_name;
                        int32_t new_num_pieces = 0;
                        if (ti && ti->is_valid()) {
                            new_name = ti->name();
                            new_num_pieces = ti->num_pieces();
                        } else {
                            const auto st = mra->handle.status(
                                lt::torrent_handle::query_name);
                            new_name = st.name;
                        }
                        if (!tid.empty()) {
                            std::lock_guard<std::mutex> tlk(torrents_mutex_);
                            if (const auto it = torrents_.find(tid);
                                it != torrents_.end()) {
                                if (!new_name.empty()) {
                                    it->second.name = std::move(new_name);
                                }
                                if (new_num_pieces > 0) {
                                    it->second.num_pieces = new_num_pieces;
                                }
                            }
                        }
                        if (persistence_enabled() && ti && ti->is_valid() &&
                            is_canonical_hex_id(tid)) {
                            bool still_tracked = false;
                            {
                                std::lock_guard<std::mutex> io_lock(
                                    state_io_mutex_);
                                {
                                    std::lock_guard<std::mutex> tlk(
                                        torrents_mutex_);
                                    still_tracked =
                                        (torrents_.find(tid) != torrents_.end());
                                }
                                if (still_tracked) {
                                    try {
                                        lt::add_torrent_params p;
                                        p.ti = std::const_pointer_cast<
                                            lt::torrent_info>(ti);
                                        const auto buf =
                                            lt::write_torrent_file_buf(
                                                p,
                                                lt::write_flags::
                                                    allow_missing_piece_layer);
                                        const auto wres = atomic_write_bytes(
                                            torrent_state_path(tid, ".torrent"),
                                            buf.data(),
                                            buf.size());
                                        if (!wres && deps_.logger != nullptr) {
                                            deps_.logger->warn(
                                                "engine",
                                                "Failed to persist metadata "
                                                ".torrent for " +
                                                    tid + ": " +
                                                    wres.error().message);
                                        }
                                    } catch (const lt::system_error& ex) {
                                        if (deps_.logger != nullptr) {
                                            deps_.logger->warn(
                                                "engine",
                                                "write_torrent_file_buf failed "
                                                "on metadata_received for " +
                                                    tid + ": " + ex.what());
                                        }
                                    } catch (const std::exception& ex) {
                                        if (deps_.logger != nullptr) {
                                            deps_.logger->warn(
                                                "engine",
                                                "write_torrent_file_buf failed "
                                                "on metadata_received for " +
                                                    tid + ": " + ex.what());
                                        }
                                    }
                                }
                            }
                            if (still_tracked) {
                                request_save_resume_data(
                                    mra->handle,
                                    lt::torrent_handle::save_info_dict);
                            }
                        }
                    } catch (const lt::system_error&) {
                    }
                }
            } else if (const auto* tfa =
                           lt::alert_cast<lt::torrent_finished_alert>(al)) {
                if (torrent_tracked && tfa->handle.is_valid()) {
                    std::string tname;
                    std::string tsave_dir;
                    bool should_notify = false;
                    const auto steady_now = std::chrono::steady_clock::now();
                    {
                        std::lock_guard<std::mutex> tlk(torrents_mutex_);
                        if (const auto it = torrents_.find(tid);
                            it != torrents_.end()) {
                            tname = it->second.name;
                            tsave_dir = it->second.save_dir;
                            if (!it->second.last_finished_notify_at.has_value() ||
                                (steady_now -
                                 *it->second.last_finished_notify_at) >=
                                    std::chrono::hours(1)) {
                                it->second.last_finished_notify_at = steady_now;
                                should_notify = true;
                            }
                        }
                    }
                    if (tname.empty()) {
                        try {
                            const auto st = tfa->handle.status(
                                lt::torrent_handle::query_name);
                            tname = st.name;
                        } catch (const lt::system_error&) {
                        }
                    }
                    if (should_notify && deps_.on_desktop_notify) {
                        platform::DesktopNotification notif{};
                        notif.dedup_key = "done:" + tid;
                        notif.title = tname.empty()
                                          ? std::string("Torrent Completed")
                                          : ("Torrent Completed: " + tname);
                        notif.body = tsave_dir.empty()
                                         ? std::string("Download finished and verified.")
                                         : ("Saved to " + tsave_dir);
                        notif.urgency = platform::NotificationUrgency::Normal;
                        notif.category = "transfer.complete";
                        deps_.on_desktop_notify(notif);
                    }
                }
                if (persistence_enabled() && torrent_tracked &&
                    tfa->handle.is_valid()) {
                    request_save_resume_data(
                        tfa->handle,
                        lt::torrent_handle::save_info_dict |
                            lt::torrent_handle::flush_disk_cache);
                }
            } else if (const auto* fea =
                           lt::alert_cast<lt::file_error_alert>(al)) {
                if (is_enospc_error(fea->error)) {
                    const char* fp = fea->filename();
                    handle_disk_enospc_alert(
                        tid,
                        (fp != nullptr && fp[0] != '\0')
                            ? std::filesystem::path(fp)
                            : std::filesystem::path{});
                }
            } else if (const auto* smfa =
                           lt::alert_cast<lt::storage_moved_failed_alert>(al)) {
                if (is_enospc_error(smfa->error)) {
                    const char* fp = smfa->file_path();
                    handle_disk_enospc_alert(
                        tid,
                        (fp != nullptr && fp[0] != '\0')
                            ? std::filesystem::path(fp)
                            : std::filesystem::path{});
                }
            } else if (const auto* tca =
                           lt::alert_cast<lt::torrent_checked_alert>(al)) {
                if (torrent_tracked && tca->handle.is_valid() &&
                    deps_.verifier != nullptr) {
                    try {
                        const auto st = tca->handle.status(
                            lt::torrent_handle::query_pieces);
                        if (st.pieces.size() > 0) {
                            std::vector<bool> have_pieces(
                                static_cast<std::size_t>(st.pieces.size()),
                                false);
                            for (int i = 0; i < st.pieces.size(); ++i) {
                                have_pieces[static_cast<std::size_t>(i)] =
                                    st.pieces.get_bit(lt::piece_index_t{i});
                            }
                            deps_.verifier->sync_verified_pieces(tid,
                                                                 have_pieces);
                        }
                    } catch (const lt::system_error&) {
                    }
                }
            } else if (auto* sra =
                           lt::alert_cast<lt::save_resume_data_alert>(al)) {
                std::string sra_tid = tid;
                if (sra_tid.empty()) {
                    sra_tid =
                        (sra->params.ti && sra->params.ti->is_valid())
                            ? verifier::info_hash_hex(
                                  sra->params.ti->info_hashes())
                            : verifier::info_hash_hex(sra->params.info_hashes);
                }
                if (persistence_enabled() && !sra_tid.empty() &&
                    is_canonical_hex_id(sra_tid)) {
                    std::lock_guard<std::mutex> io_lock(state_io_mutex_);
                    bool still_tracked = false;
                    bool user_paused = false;
                    bool disk_paused = false;
                    bool save_path_missing = false;
                    {
                        std::lock_guard<std::mutex> tlk(torrents_mutex_);
                        if (const auto it = torrents_.find(sra_tid);
                            it != torrents_.end()) {
                            still_tracked = true;
                            user_paused = it->second.user_paused;
                            disk_paused = it->second.disk_paused;
                            save_path_missing = it->second.save_path_missing;
                        }
                    }
                    if (still_tracked && !save_path_missing) {
                        lt::add_torrent_params params = std::move(sra->params);
                        params.flags &= ~lt::torrent_flags::auto_managed;
                        if (user_paused || disk_paused) {
                            params.flags |= lt::torrent_flags::paused;
                        } else {
                            params.flags &= ~lt::torrent_flags::paused;
                        }
                        try {
                            const auto fr_buf = lt::write_resume_data_buf(params);
                            const auto wres = atomic_write_bytes(
                                torrent_state_path(sra_tid, ".fastresume"),
                                fr_buf.data(),
                                fr_buf.size());
                            if (!wres && deps_.logger != nullptr) {
                                deps_.logger->warn(
                                    "engine",
                                    "Failed to write .fastresume for " +
                                        sra_tid + ": " + wres.error().message);
                            }
                        } catch (const lt::system_error& ex) {
                            if (deps_.logger != nullptr) {
                                deps_.logger->warn(
                                    "engine",
                                    "write_resume_data_buf failed for " +
                                        sra_tid + ": " + ex.what());
                            }
                        } catch (const std::exception& ex) {
                            if (deps_.logger != nullptr) {
                                deps_.logger->warn(
                                    "engine",
                                    "write_resume_data_buf failed for " +
                                        sra_tid + ": " + ex.what());
                            }
                        }

                        if (params.ti && params.ti->is_valid()) {
                            const auto tor_path =
                                torrent_state_path(sra_tid, ".torrent");
                            std::error_code ex_ec;
                            if (!std::filesystem::exists(tor_path, ex_ec)) {
                                try {
                                    const auto t_buf =
                                        lt::write_torrent_file_buf(
                                            params,
                                            lt::write_flags::
                                                allow_missing_piece_layer);
                                    const auto tres = atomic_write_bytes(
                                        tor_path, t_buf.data(), t_buf.size());
                                    if (!tres && deps_.logger != nullptr) {
                                        deps_.logger->warn(
                                            "engine",
                                            "Failed to write .torrent for " +
                                                sra_tid + ": " +
                                                tres.error().message);
                                    }
                                } catch (const lt::system_error& ex) {
                                    if (deps_.logger != nullptr) {
                                        deps_.logger->warn(
                                            "engine",
                                            "write_torrent_file_buf failed for " +
                                                sra_tid + ": " + ex.what());
                                    }
                                } catch (const std::exception& ex) {
                                    if (deps_.logger != nullptr) {
                                        deps_.logger->warn(
                                            "engine",
                                            "write_torrent_file_buf failed for " +
                                                sra_tid + ": " + ex.what());
                                    }
                                }
                            }
                        }
                    }
                }
                {
                    std::lock_guard<std::mutex> lk(pump_mutex_);
                    if (pending_resume_saves_ > 0u) {
                        --pending_resume_saves_;
                    }
                    if (pending_resume_saves_ == 0u) {
                        resume_cv_.notify_all();
                    }
                }
            } else if (const auto* srfa =
                           lt::alert_cast<lt::save_resume_data_failed_alert>(
                               al)) {
                if (srfa->error != lt::errors::resume_data_not_modified &&
                    srfa->error != lt::errors::torrent_removed &&
                    deps_.logger != nullptr) {
                    deps_.logger->warn(
                        "engine",
                        "save_resume_data failed" +
                            (!tid.empty() ? (" for " + tid) : std::string()) +
                            ": " + srfa->error.message());
                }
                {
                    std::lock_guard<std::mutex> lk(pump_mutex_);
                    if (pending_resume_saves_ > 0u) {
                        --pending_resume_saves_;
                    }
                    if (pending_resume_saves_ == 0u) {
                        resume_cv_.notify_all();
                    }
                }
            } else if (const auto* lfa =
                           lt::alert_cast<lt::listen_failed_alert>(al)) {
                const std::string msg = lfa->message();
                if (deps_.logger != nullptr) {
                    deps_.logger->warn("engine", "Listen failed: " + msg);
                }
                if (deps_.alerts != nullptr) {
                    deps_.alerts->push_alert(
                        diag::AlertSeverity::Warning,
                        "engine",
                        "listen_failed",
                        msg);
                }
            } else if (const auto* pba =
                           lt::alert_cast<lt::peer_blocked_alert>(al)) {
                if (pba->reason ==
                    lt::peer_blocked_alert::invalid_local_interface) {
                    const std::string msg = pba->message();
                    if (deps_.logger != nullptr) {
                        deps_.logger->warn("engine", "Peer blocked: " + msg);
                    }
                    if (deps_.alerts != nullptr) {
                        deps_.alerts->push_alert(
                            diag::AlertSeverity::Warning,
                            "engine",
                            "peer_blocked",
                            msg);
                    }
                }
            }
        }

        const auto now = std::chrono::steady_clock::now();

        if (deps_.piece_sched != nullptr &&
            (now - last_endgame_eval) >= options_.endgame_eval_interval) {
            last_endgame_eval = now;
            std::vector<std::pair<std::string, lt::torrent_handle>>
                active_handles;
            {
                std::lock_guard<std::mutex> tlk(torrents_mutex_);
                active_handles.reserve(torrents_.size());
                for (const auto& [id, rec] : torrents_) {
                    if (!rec.user_paused && rec.handle.is_valid()) {
                        active_handles.emplace_back(id, rec.handle);
                    }
                }
            }
            for (auto& [id, th] : active_handles) {
                try {
                    const lt::torrent_status st = th.status({});
                    if (!st.is_finished && !st.is_seeding &&
                        !(st.flags & lt::torrent_flags::paused)) {
#if LIBTORRENT_VERSION_NUM >= 20009
                        (void)id;
                        th.post_download_queue();
#else
                        std::lock_guard<std::mutex> op_lock(torrent_op_mutex_);
                        if (has_torrent(id)) {
                            (void)piece_sched::evaluate_endgame_lt(
                                *deps_.piece_sched, id, th, wan_resolver);
                        }
#endif
                    }
                } catch (const lt::system_error&) {
                }
            }
        }

        if (options_.disk_check_interval.count() > 0 &&
            (now - last_disk_check) >= options_.disk_check_interval) {
            last_disk_check = now;
            reconcile_missing_save_dirs();
            run_disk_check_internal();
        }

        if ((now - last_stats_flush) >= options_.stats_poll_interval) {
            last_stats_flush = now;
            if (session_plugin_) {
#if defined(__APPLE__)
                session_plugin_->request_flush_bw_deltas();
#else
                if (io_ctx_) {
                    auto plugin = session_plugin_;
                    lt::post(*io_ctx_, [plugin = std::move(plugin)]() {
                        plugin->flush_all_bw_deltas();
                    });
                }
#endif
            }
        }

        if (persistence_enabled() && options_.resume_save_interval.count() > 0 &&
            (now - last_resume_save) >= options_.resume_save_interval) {
            last_resume_save = now;
            bool is_shutting_down = false;
            {
                std::lock_guard<std::mutex> lk(pump_mutex_);
                is_shutting_down = shutting_down_resume_;
            }
            if (!is_shutting_down) {
                std::vector<lt::torrent_handle> handles;
                {
                    std::lock_guard<std::mutex> tlk(torrents_mutex_);
                    handles.reserve(torrents_.size());
                    for (const auto& [id, rec] : torrents_) {
                        (void)id;
                        if (!rec.save_path_missing && rec.handle.is_valid()) {
                            handles.push_back(rec.handle);
                        }
                    }
                }
                for (const auto& th : handles) {
                    request_save_resume_data(
                        th,
                        lt::torrent_handle::only_if_modified |
                            lt::torrent_handle::save_info_dict);
                }
            }
        }
    }
}

}  // namespace jumpup::engine
