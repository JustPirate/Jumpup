#include "jumpup/config/config.hpp"

#include "jumpup/common/crypto.hpp"
#include "jumpup/platform/types.hpp"

#if __has_include(<toml++/toml.hpp>)
#include <toml++/toml.hpp>
#else
#include <toml++/toml.h>
#endif

#include <atomic>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <memory>
#include <sstream>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <io.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace jumpup::config {

namespace {

std::atomic<uint64_t> g_tmp_seq{1};

std::string to_lower_ascii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (const char ch : sv) {
        out.push_back(static_cast<char>(
            std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

bool is_valid_log_level(std::string_view lvl) {
    const std::string lower = to_lower_ascii(lvl);
    return lower == "trace" || lower == "debug" || lower == "info" ||
           lower == "warn" || lower == "warning" || lower == "error" ||
           lower == "critical";
}

bool is_whitespace_only(std::string_view sv) noexcept {
    for (const char ch : sv) {
        if (std::isspace(static_cast<unsigned char>(ch)) == 0) {
            return false;
        }
    }
    return true;
}

bool has_control_chars(std::string_view sv) noexcept {
    for (const char raw_ch : sv) {
        if (static_cast<unsigned char>(raw_ch) < 0x20u) {
            return true;
        }
    }
    return false;
}

std::string trim_ascii_ws(std::string_view sv) {
    std::size_t start = 0;
    while (start < sv.size() &&
           std::isspace(static_cast<unsigned char>(sv[start])) != 0) {
        ++start;
    }
    std::size_t end = sv.size();
    while (end > start &&
           std::isspace(static_cast<unsigned char>(sv[end - 1])) != 0) {
        --end;
    }
    return std::string(sv.substr(start, end - start));
}

std::filesystem::path normalize_dir_path(const std::filesystem::path& p) {
    std::filesystem::path norm = p.lexically_normal();
    while (norm.has_relative_path() && norm.filename().empty()) {
        const auto parent = norm.parent_path();
        if (parent == norm || parent.empty()) {
            break;
        }
        norm = parent;
    }
    if (norm.empty()) {
        return std::filesystem::path(".");
    }
    return norm;
}

std::filesystem::path join_home_subpath(std::string_view home,
                                        std::string_view rest) {
    while (!rest.empty() && (rest.front() == '/'
#if defined(_WIN32)
                             || rest.front() == '\\'
#endif
                             )) {
        rest.remove_prefix(1);
    }
    std::filesystem::path base(home);
    if (rest.empty()) {
        return normalize_dir_path(base);
    }
    return normalize_dir_path(base / std::filesystem::path(rest));
}

#if !defined(_WIN32)
std::optional<std::filesystem::path> parse_xdg_user_dirs_download(
    const std::filesystem::path& user_dirs_path,
    const std::optional<std::string>& home) {
    std::error_code ec;
    if (!std::filesystem::exists(user_dirs_path, ec) || ec ||
        !std::filesystem::is_regular_file(user_dirs_path, ec) || ec) {
        return std::nullopt;
    }
    std::ifstream ifs(user_dirs_path);
    if (!ifs.is_open()) {
        return std::nullopt;
    }

    std::optional<std::filesystem::path> resolved;
    std::string line;
    while (std::getline(ifs, line)) {
        const std::string trimmed = trim_ascii_ws(line);
        if (trimmed.empty() || trimmed.front() == '#') {
            continue;
        }
        constexpr std::string_view kKey = "XDG_DOWNLOAD_DIR";
        if (trimmed.rfind(kKey, 0) != 0) {
            continue;
        }
        std::string_view rest(trimmed);
        rest.remove_prefix(kKey.size());
        std::size_t eq_pos = 0;
        while (eq_pos < rest.size() &&
               std::isspace(static_cast<unsigned char>(rest[eq_pos])) != 0) {
            ++eq_pos;
        }
        if (eq_pos >= rest.size() || rest[eq_pos] != '=') {
            continue;
        }
        rest.remove_prefix(eq_pos + 1);
        std::string rhs = trim_ascii_ws(rest);
        if (rhs.empty()) {
            continue;
        }

        std::string raw_val;
        if (rhs.front() == '"' || rhs.front() == '\'') {
            const char quote = rhs.front();
            bool closed = false;
            std::size_t i = 1;
            for (; i < rhs.size(); ++i) {
                const char ch = rhs[i];
                if (quote == '"' && ch == '\\' && i + 1 < rhs.size()) {
                    raw_val.push_back(rhs[i + 1]);
                    ++i;
                    continue;
                }
                if (ch == quote) {
                    closed = true;
                    ++i;
                    break;
                }
                raw_val.push_back(ch);
            }
            if (!closed) {
                continue;
            }
            const std::string trailing = trim_ascii_ws(std::string_view(rhs).substr(i));
            if (!trailing.empty() && trailing.front() != '#') {
                continue;
            }
        } else {
            const std::size_t hash_pos = rhs.find('#');
            if (hash_pos != std::string::npos) {
                rhs.resize(hash_pos);
            }
            raw_val = trim_ascii_ws(rhs);
        }

        if (raw_val.empty() || has_control_chars(raw_val)) {
            continue;
        }

        std::filesystem::path candidate;
        if (raw_val == "$HOME" || raw_val == "${HOME}") {
            if (!home.has_value() || home->empty()) {
                continue;
            }
            candidate = normalize_dir_path(std::filesystem::path(*home));
        } else if (raw_val.rfind("$HOME/", 0) == 0) {
            if (!home.has_value() || home->empty()) {
                continue;
            }
            candidate = join_home_subpath(*home, std::string_view(raw_val).substr(6));
        } else if (raw_val.rfind("${HOME}/", 0) == 0) {
            if (!home.has_value() || home->empty()) {
                continue;
            }
            candidate = join_home_subpath(*home, std::string_view(raw_val).substr(8));
        } else {
            candidate = normalize_dir_path(std::filesystem::path(raw_val));
        }

        if (!candidate.empty() && candidate.is_absolute()) {
            resolved = std::move(candidate);
        }
    }
    return resolved;
}
#endif

bool is_ascii_digit(char ch) noexcept {
    return ch >= '0' && ch <= '9';
}

bool is_ascii_hex(char ch) noexcept {
    return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') ||
           (ch >= 'A' && ch <= 'F');
}

bool is_ascii_alpha(char ch) noexcept {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
}

bool is_valid_ipv4_literal(std::string_view ip) noexcept {
    if (ip.empty()) {
        return false;
    }
    uint32_t octet_count = 0;
    std::size_t pos = 0;
    while (pos <= ip.size()) {
        const std::size_t dot = ip.find('.', pos);
        const std::string_view part =
            dot == std::string_view::npos ? ip.substr(pos)
                                          : ip.substr(pos, dot - pos);
        if (part.empty() || part.size() > 3u) {
            return false;
        }
        if (part.size() > 1u && part.front() == '0') {
            return false;
        }
        uint32_t val = 0;
        for (const char ch : part) {
            if (!is_ascii_digit(ch)) {
                return false;
            }
            val = val * 10u + static_cast<uint32_t>(ch - '0');
        }
        if (val > 255u) {
            return false;
        }
        ++octet_count;
        if (dot == std::string_view::npos) {
            break;
        }
        pos = dot + 1u;
        if (pos == ip.size()) {
            return false;
        }
    }
    return octet_count == 4u;
}

bool parse_ipv6_groups(std::string_view part,
                       bool allow_trailing_ipv4,
                       uint32_t& out_hextets) noexcept {
    out_hextets = 0;
    if (part.empty()) {
        return true;
    }
    std::size_t pos = 0;
    while (pos <= part.size()) {
        const std::size_t colon = part.find(':', pos);
        const bool is_last = (colon == std::string_view::npos);
        const std::string_view token =
            is_last ? part.substr(pos) : part.substr(pos, colon - pos);
        if (token.empty()) {
            return false;
        }
        if (is_last && allow_trailing_ipv4 &&
            token.find('.') != std::string_view::npos) {
            if (!is_valid_ipv4_literal(token)) {
                return false;
            }
            out_hextets += 2u;
            break;
        }
        if (token.size() > 4u) {
            return false;
        }
        for (const char ch : token) {
            if (!is_ascii_hex(ch)) {
                return false;
            }
        }
        ++out_hextets;
        if (is_last) {
            break;
        }
        pos = colon + 1u;
        if (pos == part.size()) {
            return false;
        }
    }
    return true;
}

bool is_valid_ipv6_literal(std::string_view ip) noexcept {
    if (ip.size() < 2u || ip.find(":::") != std::string_view::npos) {
        return false;
    }
    const std::size_t dbl = ip.find("::");
    if (dbl == std::string_view::npos) {
        if (ip.front() == ':' || ip.back() == ':') {
            return false;
        }
        uint32_t hextets = 0;
        return parse_ipv6_groups(ip, true, hextets) && hextets == 8u;
    }

    if (ip.find("::", dbl + 2u) != std::string_view::npos) {
        return false;
    }
    const std::string_view left = ip.substr(0u, dbl);
    const std::string_view right = ip.substr(dbl + 2u);
    if (!left.empty() && (left.front() == ':' || left.back() == ':')) {
        return false;
    }
    if (!right.empty() && (right.front() == ':' || right.back() == ':')) {
        return false;
    }

    uint32_t left_hextets = 0;
    uint32_t right_hextets = 0;
    if (!parse_ipv6_groups(left, false, left_hextets)) {
        return false;
    }
    if (!parse_ipv6_groups(right, true, right_hextets)) {
        return false;
    }
    return (left_hextets + right_hextets) <= 7u;
}

bool is_valid_rfc1123_hostname(std::string_view host) noexcept {
    if (host.empty() || host.size() > 253u) {
        return false;
    }
    std::size_t pos = 0;
    std::string_view last_label{};
    while (pos <= host.size()) {
        const std::size_t dot = host.find('.', pos);
        const bool is_last = (dot == std::string_view::npos);
        const std::string_view label =
            is_last ? host.substr(pos) : host.substr(pos, dot - pos);
        if (label.empty() || label.size() > 63u) {
            return false;
        }
        if (label.front() == '-' || label.back() == '-') {
            return false;
        }
        for (const char ch : label) {
            if (!is_ascii_alpha(ch) && !is_ascii_digit(ch) && ch != '-') {
                return false;
            }
        }
        last_label = label;
        if (is_last) {
            break;
        }
        pos = dot + 1u;
        if (pos == host.size()) {
            return false;
        }
    }
    for (const char ch : last_label) {
        if (is_ascii_alpha(ch)) {
            return true;
        }
    }
    return false;
}

bool is_valid_host_port(std::string_view spec) noexcept {
    if (spec.empty()) {
        return false;
    }
    for (const char raw_ch : spec) {
        const unsigned char ch = static_cast<unsigned char>(raw_ch);
        if (ch < 0x20u || ch >= 0x7Fu || std::isspace(ch) != 0 ||
            raw_ch == ',') {
            return false;
        }
    }

    std::string_view port_sv;
    if (spec.front() == '[') {
        const auto close = spec.find(']');
        if (close == std::string_view::npos || close <= 1u) {
            return false;
        }
        const std::string_view inner = spec.substr(1u, close - 1u);
        if (!is_valid_ipv6_literal(inner)) {
            return false;
        }
        if (close + 2u >= spec.size() || spec[close + 1u] != ':') {
            return false;
        }
        port_sv = spec.substr(close + 2u);
    } else {
        if (spec.find('[') != std::string_view::npos ||
            spec.find(']') != std::string_view::npos) {
            return false;
        }
        const auto colon = spec.find(':');
        if (colon == std::string_view::npos || colon == 0u ||
            colon + 1u >= spec.size()) {
            return false;
        }
        if (spec.find(':', colon + 1u) != std::string_view::npos) {
            return false;
        }
        const std::string_view host_sv = spec.substr(0u, colon);
        if (!is_valid_ipv4_literal(host_sv) &&
            !is_valid_rfc1123_hostname(host_sv)) {
            return false;
        }
        port_sv = spec.substr(colon + 1u);
    }

    if (port_sv.empty()) {
        return false;
    }
    if (port_sv.size() > 1u && port_sv.front() == '0') {
        return false;
    }
    for (const char ch : port_sv) {
        if (!is_ascii_digit(ch)) {
            return false;
        }
    }
    uint32_t port = 0;
    const char* begin = port_sv.data();
    const char* end = port_sv.data() + port_sv.size();
    const auto [ptr, ec] = std::from_chars(begin, end, port, 10);
    if (ec != std::errc{} || ptr != end) {
        return false;
    }
    return port >= 1u && port <= 65535u;
}

bool is_valid_port_sv(std::string_view port_sv) noexcept {
    if (port_sv.empty()) {
        return false;
    }
    if (port_sv.size() > 1u && port_sv.front() == '0') {
        return false;
    }
    for (const char ch : port_sv) {
        if (!is_ascii_digit(ch)) {
            return false;
        }
    }
    uint32_t port = 0;
    const char* begin = port_sv.data();
    const char* end = port_sv.data() + port_sv.size();
    const auto [ptr, ec] = std::from_chars(begin, end, port, 10);
    if (ec != std::errc{} || ptr != end) {
        return false;
    }
    return port >= 1u && port <= 65535u;
}

bool is_valid_origin(std::string_view origin) noexcept {
    if (origin.empty()) {
        return false;
    }
    for (const char raw_ch : origin) {
        const unsigned char ch = static_cast<unsigned char>(raw_ch);
        if (ch < 0x20u || ch >= 0x7Fu || std::isspace(ch) != 0) {
            return false;
        }
    }
    std::string_view authority;
    if (origin.rfind("http://", 0) == 0) {
        authority = origin.substr(7u);
    } else if (origin.rfind("https://", 0) == 0) {
        authority = origin.substr(8u);
    } else {
        return false;
    }
    if (authority.empty()) {
        return false;
    }
    for (const char ch : authority) {
        if (ch == '/' || ch == '?' || ch == '#' || ch == '@' || ch == '\\') {
            return false;
        }
    }
    if (authority.front() == '[') {
        const auto close = authority.find(']');
        if (close == std::string_view::npos || close <= 1u) {
            return false;
        }
        if (!is_valid_ipv6_literal(authority.substr(1u, close - 1u))) {
            return false;
        }
        if (close + 1u == authority.size()) {
            return true;
        }
        if (authority[close + 1u] != ':') {
            return false;
        }
        return is_valid_port_sv(authority.substr(close + 2u));
    }
    if (authority.find('[') != std::string_view::npos ||
        authority.find(']') != std::string_view::npos) {
        return false;
    }
    const auto colon = authority.find(':');
    if (colon == std::string_view::npos) {
        return is_valid_ipv4_literal(authority) ||
               is_valid_rfc1123_hostname(authority);
    }
    if (colon == 0u || authority.find(':', colon + 1u) != std::string_view::npos) {
        return false;
    }
    const std::string_view host_sv = authority.substr(0u, colon);
    if (!is_valid_ipv4_literal(host_sv) &&
        !is_valid_rfc1123_hostname(host_sv)) {
        return false;
    }
    return is_valid_port_sv(authority.substr(colon + 1u));
}

bool has_whitespace_or_control(std::string_view sv) noexcept {
    for (const char raw_ch : sv) {
        const unsigned char ch = static_cast<unsigned char>(raw_ch);
        if (ch < 0x20u || ch == 0x7Fu || std::isspace(ch) != 0) {
            return true;
        }
    }
    return false;
}

bool equals_ascii_ci(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

std::optional<std::string> get_env_nonempty(const char* name) {
#if defined(_WIN32)
    char* raw = nullptr;
    std::size_t len = 0;
    if (::_dupenv_s(&raw, &len, name) != 0 || raw == nullptr) {
        return std::nullopt;
    }
    std::unique_ptr<char, decltype(&std::free)> guard(raw, &std::free);
    if (raw[0] == '\0') {
        return std::nullopt;
    }
    return std::string(raw);
#else
    const char* val = std::getenv(name);
    if (val == nullptr || val[0] == '\0') {
        return std::nullopt;
    }
    return std::string(val);
#endif
}

common::Result<bool> read_bool(const toml::node& node,
                               std::string_view key_path) {
    if (!node.is_boolean()) {
        return common::Result<bool>::err(
            EINVAL, "expected boolean for '" + std::string(key_path) + "'");
    }
    return common::Result<bool>::ok(node.as_boolean()->get());
}

common::Result<std::string> read_string(const toml::node& node,
                                        std::string_view key_path) {
    if (!node.is_string()) {
        return common::Result<std::string>::err(
            EINVAL, "expected string for '" + std::string(key_path) + "'");
    }
    return common::Result<std::string>::ok(node.as_string()->get());
}

common::Result<int64_t> read_i64(const toml::node& node,
                                 std::string_view key_path) {
    if (!node.is_integer()) {
        return common::Result<int64_t>::err(
            EINVAL, "expected integer for '" + std::string(key_path) + "'");
    }
    return common::Result<int64_t>::ok(node.as_integer()->get());
}

common::Result<uint64_t> read_u64(const toml::node& node,
                                  std::string_view key_path) {
    const auto r = read_i64(node, key_path);
    if (!r) {
        return common::Result<uint64_t>::err(r.error());
    }
    if (r.value() < 0) {
        return common::Result<uint64_t>::err(
            EINVAL, "expected non-negative integer for '" +
                        std::string(key_path) + "'");
    }
    return common::Result<uint64_t>::ok(static_cast<uint64_t>(r.value()));
}

common::Result<uint32_t> read_u32(const toml::node& node,
                                  std::string_view key_path) {
    const auto r = read_u64(node, key_path);
    if (!r) {
        return common::Result<uint32_t>::err(r.error());
    }
    if (r.value() > std::numeric_limits<uint32_t>::max()) {
        return common::Result<uint32_t>::err(
            EINVAL,
            "integer out of uint32 range for '" + std::string(key_path) + "'");
    }
    return common::Result<uint32_t>::ok(static_cast<uint32_t>(r.value()));
}

common::Result<uint16_t> read_u16(const toml::node& node,
                                  std::string_view key_path) {
    const auto r = read_u64(node, key_path);
    if (!r) {
        return common::Result<uint16_t>::err(r.error());
    }
    if (r.value() > std::numeric_limits<uint16_t>::max()) {
        return common::Result<uint16_t>::err(
            EINVAL,
            "integer out of uint16 range for '" + std::string(key_path) + "'");
    }
    return common::Result<uint16_t>::ok(static_cast<uint16_t>(r.value()));
}

common::Result<double> read_double(const toml::node& node,
                                   std::string_view key_path) {
    if (node.is_floating_point()) {
        return common::Result<double>::ok(node.as_floating_point()->get());
    }
    if (node.is_integer()) {
        return common::Result<double>::ok(
            static_cast<double>(node.as_integer()->get()));
    }
    return common::Result<double>::err(
        EINVAL, "expected number for '" + std::string(key_path) + "'");
}

void add_warning(std::vector<std::string>* warnings, std::string msg) {
    if (warnings != nullptr) {
        warnings->push_back(std::move(msg));
    }
}

common::Result<void> parse_general_section(
    const toml::table& tbl,
    GeneralConfig& out,
    std::vector<std::string>* warnings) {
    for (const auto& [k, v] : tbl) {
        const std::string_view key = k.str();
        if (key == "save_dir") {
            const auto r = read_string(v, "general.save_dir");
            if (!r) return common::Result<void>::err(r.error());
            out.save_dir = r.value();
        } else if (key == "log_level") {
            const auto r = read_string(v, "general.log_level");
            if (!r) return common::Result<void>::err(r.error());
            out.log_level = to_lower_ascii(r.value());
        } else if (key == "log_dir") {
            const auto r = read_string(v, "general.log_dir");
            if (!r) return common::Result<void>::err(r.error());
            out.log_dir = r.value();
        } else if (key == "listen_port") {
            const auto r = read_u16(v, "general.listen_port");
            if (!r) return common::Result<void>::err(r.error());
            out.listen_port = r.value();
        } else if (key == "enable_tcp") {
            const auto r = read_bool(v, "general.enable_tcp");
            if (!r) return common::Result<void>::err(r.error());
            out.enable_tcp = r.value();
        } else if (key == "enable_utp") {
            const auto r = read_bool(v, "general.enable_utp");
            if (!r) return common::Result<void>::err(r.error());
            out.enable_utp = r.value();
        } else if (key == "enable_dht") {
            const auto r = read_bool(v, "general.enable_dht");
            if (!r) return common::Result<void>::err(r.error());
            out.enable_dht = r.value();
        } else if (key == "dht_bootstrap_nodes") {
            if (!v.is_array()) {
                return common::Result<void>::err(
                    EINVAL,
                    "expected string array for 'general.dht_bootstrap_nodes'");
            }
            const auto* arr = v.as_array();
            std::vector<std::string> nodes;
            nodes.reserve(arr->size());
            for (const auto& elem : *arr) {
                if (!elem.is_string()) {
                    return common::Result<void>::err(
                        EINVAL,
                        "expected string element in 'general.dht_bootstrap_nodes'");
                }
                nodes.push_back(elem.as_string()->get());
            }
            out.dht_bootstrap_nodes = std::move(nodes);
        } else if (key == "strict_unmarked") {
            const auto r = read_bool(v, "general.strict_unmarked");
            if (!r) return common::Result<void>::err(r.error());
            out.strict_unmarked = r.value();
        } else if (key == "block_dns_leaks") {
            const auto r = read_bool(v, "general.block_dns_leaks");
            if (!r) return common::Result<void>::err(r.error());
            out.block_dns_leaks = r.value();
        } else if (key == "max_download_rate_bps") {
            const auto r = read_i64(v, "general.max_download_rate_bps");
            if (!r) return common::Result<void>::err(r.error());
            out.max_download_rate_bps = r.value();
        } else if (key == "max_upload_rate_bps") {
            const auto r = read_i64(v, "general.max_upload_rate_bps");
            if (!r) return common::Result<void>::err(r.error());
            out.max_upload_rate_bps = r.value();
        } else if (key == "max_connections") {
            const auto r = read_i64(v, "general.max_connections");
            if (!r) return common::Result<void>::err(r.error());
            if (r.value() < std::numeric_limits<int32_t>::min() ||
                r.value() > std::numeric_limits<int32_t>::max()) {
                return common::Result<void>::err(
                    EINVAL,
                    "integer out of int32 range for 'general.max_connections'");
            }
            out.max_connections = static_cast<int32_t>(r.value());
        } else if (key == "max_connections_per_torrent") {
            const auto r = read_i64(v, "general.max_connections_per_torrent");
            if (!r) return common::Result<void>::err(r.error());
            if (r.value() < std::numeric_limits<int32_t>::min() ||
                r.value() > std::numeric_limits<int32_t>::max()) {
                return common::Result<void>::err(
                    EINVAL,
                    "integer out of int32 range for 'general.max_connections_per_torrent'");
            }
            out.max_connections_per_torrent = static_cast<int32_t>(r.value());
        } else if (key == "enable_pex") {
            const auto r = read_bool(v, "general.enable_pex");
            if (!r) return common::Result<void>::err(r.error());
            out.enable_pex = r.value();
        } else if (key == "enable_lsd") {
            const auto r = read_bool(v, "general.enable_lsd");
            if (!r) return common::Result<void>::err(r.error());
            out.enable_lsd = r.value();
        } else if (key == "enable_upnp") {
            const auto r = read_bool(v, "general.enable_upnp");
            if (!r) return common::Result<void>::err(r.error());
            out.enable_upnp = r.value();
        } else if (key == "enable_natpmp") {
            const auto r = read_bool(v, "general.enable_natpmp");
            if (!r) return common::Result<void>::err(r.error());
            out.enable_natpmp = r.value();
        } else if (key == "onboarding_completed") {
            const auto r = read_bool(v, "general.onboarding_completed");
            if (!r) return common::Result<void>::err(r.error());
            out.onboarding_completed = r.value();
        } else if (key == "enable_notifications") {
            const auto r = read_bool(v, "general.enable_notifications");
            if (!r) return common::Result<void>::err(r.error());
            out.enable_notifications = r.value();
        } else if (key == "disk_warn_free_bytes") {
            const auto r = read_u64(v, "general.disk_warn_free_bytes");
            if (!r) return common::Result<void>::err(r.error());
            out.disk_warn_free_bytes = r.value();
        } else if (key == "pause_on_disk_full") {
            const auto r = read_bool(v, "general.pause_on_disk_full");
            if (!r) return common::Result<void>::err(r.error());
            out.pause_on_disk_full = r.value();
        } else {
            add_warning(warnings,
                        "unknown key in [general]: " + std::string(key));
        }
    }
    return common::Result<void>::ok();
}

common::Result<void> parse_ui_section(const toml::table& tbl,
                                      UiConfig& out,
                                      std::vector<std::string>* warnings) {
    for (const auto& [k, v] : tbl) {
        const std::string_view key = k.str();
        if (key == "bind") {
            const auto r = read_string(v, "ui.bind");
            if (!r) return common::Result<void>::err(r.error());
            out.bind = r.value();
        } else if (key == "port") {
            const auto r = read_u16(v, "ui.port");
            if (!r) return common::Result<void>::err(r.error());
            out.port = r.value();
        } else if (key == "auth_enabled") {
            const auto r = read_bool(v, "ui.auth_enabled");
            if (!r) return common::Result<void>::err(r.error());
            out.auth_enabled = r.value();
        } else if (key == "auth_token") {
            const auto r = read_string(v, "ui.auth_token");
            if (!r) return common::Result<void>::err(r.error());
            out.auth_token = r.value();
        } else if (key == "auth_username") {
            const auto r = read_string(v, "ui.auth_username");
            if (!r) return common::Result<void>::err(r.error());
            out.auth_username = r.value();
        } else if (key == "auth_password_hash") {
            const auto r = read_string(v, "ui.auth_password_hash");
            if (!r) return common::Result<void>::err(r.error());
            out.auth_password_hash = r.value();
        } else if (key == "enable_tray") {
            const auto r = read_bool(v, "ui.enable_tray");
            if (!r) return common::Result<void>::err(r.error());
            out.enable_tray = r.value();
        } else if (key == "allowed_origins") {
            if (!v.is_array()) {
                return common::Result<void>::err(
                    EINVAL,
                    "expected string array for 'ui.allowed_origins'");
            }
            const auto* arr = v.as_array();
            std::vector<std::string> origins;
            origins.reserve(arr->size());
            for (const auto& elem : *arr) {
                if (!elem.is_string()) {
                    return common::Result<void>::err(
                        EINVAL,
                        "expected string element in 'ui.allowed_origins'");
                }
                origins.push_back(elem.as_string()->get());
            }
            out.allowed_origins = std::move(origins);
        } else {
            add_warning(warnings, "unknown key in [ui]: " + std::string(key));
        }
    }
    return common::Result<void>::ok();
}

common::Result<void> parse_health_section(const toml::table& tbl,
                                          HealthConfig& out,
                                          std::vector<std::string>* warnings) {
    for (const auto& [k, v] : tbl) {
        const std::string_view key = k.str();
        if (key == "probe_targets") {
            if (!v.is_array()) {
                return common::Result<void>::err(
                    EINVAL, "expected string array for 'health.probe_targets'");
            }
            const auto* arr = v.as_array();
            std::vector<std::string> targets;
            targets.reserve(arr->size());
            for (const auto& elem : *arr) {
                if (!elem.is_string()) {
                    return common::Result<void>::err(
                        EINVAL,
                        "expected string element in 'health.probe_targets'");
                }
                targets.push_back(elem.as_string()->get());
            }
            out.probe_targets = std::move(targets);
        } else if (key == "probe_interval_ms") {
            const auto r = read_u32(v, "health.probe_interval_ms");
            if (!r) return common::Result<void>::err(r.error());
            out.probe_interval_ms = r.value();
        } else if (key == "probe_timeout_ms") {
            const auto r = read_u32(v, "health.probe_timeout_ms");
            if (!r) return common::Result<void>::err(r.error());
            out.probe_timeout_ms = r.value();
        } else if (key == "degraded_rtt_ms") {
            const auto r = read_u32(v, "health.degraded_rtt_ms");
            if (!r) return common::Result<void>::err(r.error());
            out.degraded_rtt_ms = r.value();
        } else if (key == "degraded_loss") {
            const auto r = read_double(v, "health.degraded_loss");
            if (!r) return common::Result<void>::err(r.error());
            out.degraded_loss = r.value();
        } else if (key == "down_failures") {
            const auto r = read_u32(v, "health.down_failures");
            if (!r) return common::Result<void>::err(r.error());
            out.down_failures = r.value();
        } else if (key == "recovery_successes") {
            const auto r = read_u32(v, "health.recovery_successes");
            if (!r) return common::Result<void>::err(r.error());
            out.recovery_successes = r.value();
        } else {
            add_warning(warnings,
                        "unknown key in [health]: " + std::string(key));
        }
    }
    return common::Result<void>::ok();
}

common::Result<void> parse_scheduler_section(
    const toml::table& tbl,
    SchedulerConfig& out,
    std::vector<std::string>* warnings) {
    for (const auto& [k, v] : tbl) {
        const std::string_view key = k.str();
        if (key == "tick_interval_ms") {
            const auto r = read_u32(v, "scheduler.tick_interval_ms");
            if (!r) return common::Result<void>::err(r.error());
            out.tick_interval_ms = r.value();
        } else if (key == "warmup_duration_sec") {
            const auto r = read_u32(v, "scheduler.warmup_duration_sec");
            if (!r) return common::Result<void>::err(r.error());
            out.warmup_duration_sec = r.value();
        } else if (key == "ewma_alpha") {
            const auto r = read_double(v, "scheduler.ewma_alpha");
            if (!r) return common::Result<void>::err(r.error());
            out.ewma_alpha = r.value();
        } else if (key == "initial_capacity_mbps") {
            const auto r = read_double(v, "scheduler.initial_capacity_mbps");
            if (!r) return common::Result<void>::err(r.error());
            out.initial_capacity_mbps = r.value();
        } else {
            add_warning(warnings,
                        "unknown key in [scheduler]: " + std::string(key));
        }
    }
    return common::Result<void>::ok();
}

common::Result<void> parse_interface_section(
    std::string_view ifname,
    const toml::table& tbl,
    InterfacePolicyConfig& out,
    std::vector<std::string>* warnings) {
    const std::string prefix = "interfaces." + std::string(ifname) + ".";
    const bool has_is_metered = tbl.contains("is_metered");
    const bool has_metered = tbl.contains("metered");
    if (has_is_metered && has_metered) {
        return common::Result<void>::err(
            EINVAL, prefix + " specifies conflicting alias keys 'is_metered' and 'metered'");
    }

    const bool has_limit_bytes = tbl.contains("metered_limit_bytes");
    const bool has_cap_mb = tbl.contains("metered_cap_mb");
    if (has_limit_bytes && has_cap_mb) {
        return common::Result<void>::err(
            EINVAL,
            prefix +
                " specifies conflicting alias keys 'metered_limit_bytes' and 'metered_cap_mb'");
    }

    for (const auto& [k, v] : tbl) {
        const std::string_view key = k.str();
        const std::string full_key = prefix + std::string(key);
        if (key == "enabled") {
            const auto r = read_bool(v, full_key);
            if (!r) return common::Result<void>::err(r.error());
            out.enabled = r.value();
        } else if (key == "is_metered" || key == "metered") {
            const auto r = read_bool(v, full_key);
            if (!r) return common::Result<void>::err(r.error());
            out.is_metered = r.value();
        } else if (key == "metered_limit_bytes") {
            const auto r = read_u64(v, full_key);
            if (!r) return common::Result<void>::err(r.error());
            out.metered_limit_bytes = r.value();
        } else if (key == "metered_cap_mb") {
            const auto r = read_u64(v, full_key);
            if (!r) return common::Result<void>::err(r.error());
            constexpr uint64_t kBytesPerMb = 1024ULL * 1024ULL;
            if (r.value() > std::numeric_limits<uint64_t>::max() / kBytesPerMb) {
                return common::Result<void>::err(
                    EINVAL, full_key + " overflows uint64_t bytes");
            }
            out.metered_limit_bytes = r.value() * kBytesPerMb;
        } else if (key == "cost_weight") {
            const auto r = read_double(v, full_key);
            if (!r) return common::Result<void>::err(r.error());
            out.cost_weight = r.value();
        } else if (key == "max_peers") {
            const auto r = read_u32(v, full_key);
            if (!r) return common::Result<void>::err(r.error());
            out.max_peers = r.value();
        } else if (key == "target_peers") {
            const auto r = read_u32(v, full_key);
            if (!r) return common::Result<void>::err(r.error());
            out.target_peers = r.value();
        } else if (key == "outbound_only") {
            const auto r = read_bool(v, full_key);
            if (!r) return common::Result<void>::err(r.error());
            out.outbound_only = r.value();
        } else if (key == "fwmark") {
            const auto r = read_u32(v, full_key);
            if (!r) return common::Result<void>::err(r.error());
            if (r.value() == 0u) {
                out.fwmark.reset();
            } else {
                out.fwmark = r.value();
            }
        } else if (key == "table_id") {
            const auto r = read_u32(v, full_key);
            if (!r) return common::Result<void>::err(r.error());
            if (r.value() == 0u) {
                out.table_id.reset();
            } else {
                out.table_id = r.value();
            }
        } else {
            add_warning(warnings, "unknown key in [" + prefix.substr(0, prefix.size() - 1) +
                                      "]: " + std::string(key));
        }
    }
    return common::Result<void>::ok();
}

common::Result<void> parse_mptcp_section(const toml::table& tbl,
                                         MptcpConfig& out,
                                         std::vector<std::string>* warnings) {
    for (const auto& [k, v] : tbl) {
        const std::string_view key = k.str();
        if (key == "enabled") {
            const auto r = read_bool(v, "mptcp.enabled");
            if (!r) return common::Result<void>::err(r.error());
            out.enabled = r.value();
        } else if (key == "vps_host") {
            const auto r = read_string(v, "mptcp.vps_host");
            if (!r) return common::Result<void>::err(r.error());
            out.vps_host = r.value();
        } else if (key == "vps_port") {
            const auto r = read_u16(v, "mptcp.vps_port");
            if (!r) return common::Result<void>::err(r.error());
            out.vps_port = r.value();
        } else if (key == "path_manager") {
            const auto r = read_string(v, "mptcp.path_manager");
            if (!r) return common::Result<void>::err(r.error());
            out.path_manager = to_lower_ascii(r.value());
        } else if (key == "fwmark") {
            const auto r = read_u32(v, "mptcp.fwmark");
            if (!r) return common::Result<void>::err(r.error());
            out.fwmark = r.value();
        } else {
            add_warning(warnings,
                        "unknown key in [mptcp]: " + std::string(key));
        }
    }
    return common::Result<void>::ok();
}

common::Result<void> validate_mptcp_config(const MptcpConfig& mptcp) {
    if (mptcp.path_manager != "kernel" && mptcp.path_manager != "userspace") {
        return common::Result<void>::err(
            EINVAL,
            "mptcp.path_manager must be 'kernel' or 'userspace'");
    }
    if (mptcp.fwmark == 0u) {
        return common::Result<void>::err(EINVAL,
                                         "mptcp.fwmark must be non-zero");
    }
    if (!mptcp.vps_host.empty() && is_whitespace_only(mptcp.vps_host)) {
        return common::Result<void>::err(
            EINVAL, "mptcp.vps_host must not be whitespace-only");
    }
    if (!mptcp.vps_host.empty() && mptcp.vps_port == 0u) {
        return common::Result<void>::err(
            EINVAL, "mptcp.vps_port must be 1..65535 when vps_host is set");
    }
    if (mptcp.vps_host.empty() && mptcp.vps_port != 0u) {
        return common::Result<void>::err(
            EINVAL, "mptcp.vps_host must be set when vps_port is non-zero");
    }
    return common::Result<void>::ok();
}

}  // namespace

bool is_valid_ui_bind(std::string_view bind_addr) noexcept {
    if (bind_addr.empty() || bind_addr.size() > 64u ||
        has_whitespace_or_control(bind_addr)) {
        return false;
    }
    if (equals_ascii_ci(bind_addr, "localhost")) {
        return true;
    }
    if (bind_addr.front() == '[' || bind_addr.back() == ']') {
        if (bind_addr.size() < 4u || bind_addr.front() != '[' ||
            bind_addr.back() != ']') {
            return false;
        }
        return is_valid_ipv6_literal(
            bind_addr.substr(1u, bind_addr.size() - 2u));
    }
    return is_valid_ipv4_literal(bind_addr) || is_valid_ipv6_literal(bind_addr);
}

bool is_loopback_bind(std::string_view bind_addr) noexcept {
    std::size_t start = 0;
    while (start < bind_addr.size() &&
           std::isspace(static_cast<unsigned char>(bind_addr[start])) != 0) {
        ++start;
    }
    std::size_t end = bind_addr.size();
    while (end > start &&
           std::isspace(static_cast<unsigned char>(bind_addr[end - 1])) != 0) {
        --end;
    }
    std::string_view s = bind_addr.substr(start, end - start);
    if (s.empty()) {
        return false;
    }
    if (s.front() == '[' || s.back() == ']') {
        if (s.size() < 2u || s.front() != '[' || s.back() != ']') {
            return false;
        }
        s = s.substr(1u, s.size() - 2u);
    }
    if (equals_ascii_ci(s, "localhost") || s == "::1") {
        return true;
    }
    if (is_valid_ipv4_literal(s) && s.rfind("127.", 0) == 0) {
        return true;
    }
    return false;
}

bool is_ui_auth_required(const UiConfig& ui) noexcept {
    return ui.auth_enabled || !is_loopback_bind(ui.bind) ||
           !ui.auth_token.empty() || !ui.auth_password_hash.empty();
}

std::filesystem::path resolve_default_download_dir() {
    DownloadPathEnv env{};
    env.home = get_env_nonempty("HOME");
    env.xdg_config_home = get_env_nonempty("XDG_CONFIG_HOME");
    env.xdg_download_dir = get_env_nonempty("XDG_DOWNLOAD_DIR");
    env.user_profile = get_env_nonempty("USERPROFILE");
    return resolve_default_download_dir(env);
}

std::filesystem::path resolve_default_download_dir(const DownloadPathEnv& env) {
#if defined(_WIN32)
    if (env.user_profile.has_value() && !env.user_profile->empty()) {
        return normalize_dir_path(std::filesystem::path(*env.user_profile) /
                                  "Downloads");
    }
    if (env.home.has_value() && !env.home->empty()) {
        return normalize_dir_path(std::filesystem::path(*env.home) /
                                  "Downloads");
    }
    return std::filesystem::path("./downloads");
#else
    if (env.xdg_download_dir.has_value() && !env.xdg_download_dir->empty() &&
        !has_control_chars(*env.xdg_download_dir)) {
        const std::filesystem::path env_path(*env.xdg_download_dir);
        if (env_path.is_absolute()) {
            return normalize_dir_path(env_path);
        }
    }

    std::filesystem::path user_dirs_path;
    if (env.xdg_config_home.has_value() && !env.xdg_config_home->empty()) {
        user_dirs_path =
            std::filesystem::path(*env.xdg_config_home) / "user-dirs.dirs";
    } else if (env.home.has_value() && !env.home->empty()) {
        user_dirs_path =
            std::filesystem::path(*env.home) / ".config" / "user-dirs.dirs";
    }
    if (!user_dirs_path.empty()) {
        if (const auto parsed =
                parse_xdg_user_dirs_download(user_dirs_path, env.home);
            parsed.has_value()) {
            return *parsed;
        }
    }

    if (env.home.has_value() && !env.home->empty()) {
        return normalize_dir_path(std::filesystem::path(*env.home) /
                                  "Downloads");
    }
    return std::filesystem::path("./downloads");
#endif
}

std::string default_save_dir() {
    return resolve_default_download_dir().string();
}

common::Result<std::filesystem::path> validate_download_dir_path(
    std::string_view raw_path,
    bool create_if_missing) {
    DownloadPathEnv env{};
    env.home = get_env_nonempty("HOME");
    env.xdg_config_home = get_env_nonempty("XDG_CONFIG_HOME");
    env.xdg_download_dir = get_env_nonempty("XDG_DOWNLOAD_DIR");
    env.user_profile = get_env_nonempty("USERPROFILE");
    return validate_download_dir_path(raw_path, env, create_if_missing);
}

common::Result<std::filesystem::path> validate_download_dir_path(
    std::string_view raw_path,
    const DownloadPathEnv& env,
    bool create_if_missing) {
    if (raw_path.empty() || is_whitespace_only(raw_path)) {
        return common::Result<std::filesystem::path>::err(
            EINVAL, "download directory path must not be empty");
    }
    if (has_control_chars(raw_path)) {
        return common::Result<std::filesystem::path>::err(
            EINVAL, "download directory path must not contain control characters");
    }

    std::filesystem::path expanded;
    if (raw_path == "~") {
        if (!env.home.has_value() || env.home->empty()) {
            return common::Result<std::filesystem::path>::err(
                EINVAL, "cannot expand '~' because HOME is not set");
        }
        expanded = std::filesystem::path(*env.home);
    } else if (raw_path.rfind("~/", 0) == 0
#if defined(_WIN32)
               || raw_path.rfind("~\\", 0) == 0
#endif
    ) {
        if (!env.home.has_value() || env.home->empty()) {
            return common::Result<std::filesystem::path>::err(
                EINVAL, "cannot expand '~/' because HOME is not set");
        }
        expanded = join_home_subpath(*env.home, raw_path.substr(2));
    } else if (raw_path.front() == '~') {
        return common::Result<std::filesystem::path>::err(
            EINVAL,
            "unsupported '~user' path syntax; use an explicit path or '~/...'");
    } else {
        expanded = std::filesystem::path(raw_path);
    }

    const std::filesystem::path normalized = normalize_dir_path(expanded);

    auto check_dir_writable = [](const std::filesystem::path& dir,
                                 std::string_view role) -> common::Result<void> {
#if defined(_WIN32)
        std::error_code pec;
        if (!std::filesystem::exists(dir, pec) || pec) {
            const int err = pec.value() != 0 ? pec.value() : EIO;
            return common::Result<void>::err(
                common::Error::from_errno(
                    err, std::string(role) + " '" + dir.string() + "'"));
        }
        if (!is_directory_writable(dir)) {
            return common::Result<void>::err(
                common::Error::from_errno(
                    EACCES,
                    std::string(role) + " is not writable '" + dir.string() +
                        "'"));
        }
        return common::Result<void>::ok();
#else
        if (::access(dir.c_str(), W_OK | X_OK) != 0) {
            const int err = errno != 0 ? errno : EACCES;
            return common::Result<void>::err(
                common::Error::from_errno(
                    err,
                    std::string(role) + " is not writable '" + dir.string() +
                        "'"));
        }
        return common::Result<void>::ok();
#endif
    };

    std::error_code ec;
    const bool exists = std::filesystem::exists(normalized, ec);
    if (ec) {
        const int err = ec.value() != 0 ? ec.value() : EIO;
        return common::Result<std::filesystem::path>::err(
            common::Error::from_errno(
                err, "inspect download directory '" + normalized.string() + "'"));
    }

    if (exists) {
        const bool is_dir = std::filesystem::is_directory(normalized, ec);
        if (ec) {
            const int err = ec.value() != 0 ? ec.value() : EIO;
            return common::Result<std::filesystem::path>::err(
                common::Error::from_errno(
                    err,
                    "inspect download directory '" + normalized.string() + "'"));
        }
        if (!is_dir) {
            return common::Result<std::filesystem::path>::err(
                ENOTDIR,
                "download path exists and is not a directory: '" +
                    normalized.string() + "'");
        }
        const auto wres = check_dir_writable(normalized, "download directory");
        if (!wres) {
            return common::Result<std::filesystem::path>::err(wres.error());
        }
        return common::Result<std::filesystem::path>::ok(normalized);
    }

    std::filesystem::path ancestor =
        normalized.parent_path().empty() ? std::filesystem::path(".")
                                         : normalized.parent_path();
    while (!ancestor.empty()) {
        std::error_code aec;
        const bool anc_exists = std::filesystem::exists(ancestor, aec);
        if (aec) {
            const int err = aec.value() != 0 ? aec.value() : EIO;
            return common::Result<std::filesystem::path>::err(
                common::Error::from_errno(
                    err,
                    "inspect parent directory '" + ancestor.string() + "'"));
        }
        if (anc_exists) {
            break;
        }
        const auto next = ancestor.parent_path();
        if (next == ancestor) {
            ancestor.clear();
            break;
        }
        ancestor = next;
    }
    if (ancestor.empty()) {
        ancestor = std::filesystem::path(".");
    }

    const bool anc_is_dir = std::filesystem::is_directory(ancestor, ec);
    if (ec) {
        const int err = ec.value() != 0 ? ec.value() : EIO;
        return common::Result<std::filesystem::path>::err(
            common::Error::from_errno(
                err, "inspect parent directory '" + ancestor.string() + "'"));
    }
    if (!anc_is_dir) {
        return common::Result<std::filesystem::path>::err(
            ENOTDIR,
            "parent path is not a directory: '" + ancestor.string() + "'");
    }

    const auto anc_wres = check_dir_writable(ancestor, "parent directory");
    if (!anc_wres) {
        return common::Result<std::filesystem::path>::err(anc_wres.error());
    }

    if (create_if_missing) {
        std::filesystem::create_directories(normalized, ec);
        if (ec) {
            const int err = ec.value() != 0 ? ec.value() : EIO;
            return common::Result<std::filesystem::path>::err(
                common::Error::from_errno(
                    err,
                    "create download directory '" + normalized.string() + "'"));
        }
        const bool created_is_dir = std::filesystem::is_directory(normalized, ec);
        if (ec || !created_is_dir) {
            return common::Result<std::filesystem::path>::err(
                ENOTDIR,
                "created path is not a directory: '" + normalized.string() +
                    "'");
        }
        const auto created_wres =
            check_dir_writable(normalized, "download directory");
        if (!created_wres) {
            return common::Result<std::filesystem::path>::err(
                created_wres.error());
        }
    }

    return common::Result<std::filesystem::path>::ok(normalized);
}

std::vector<std::filesystem::path> resolve_default_config_paths() {
    ConfigPathEnv env{};
    env.home = get_env_nonempty("HOME");
    env.xdg_config_home = get_env_nonempty("XDG_CONFIG_HOME");
    env.app_data = get_env_nonempty("APPDATA");
    env.program_data = get_env_nonempty("ProgramData");
    return resolve_default_config_paths(env);
}

std::vector<std::filesystem::path> resolve_default_config_paths(
    const ConfigPathEnv& env) {
    std::vector<std::filesystem::path> paths;
#if defined(_WIN32)
    if (env.app_data.has_value() && !env.app_data->empty()) {
        paths.push_back(std::filesystem::path(*env.app_data) / "jumpup" /
                        "config.toml");
    } else if (env.home.has_value() && !env.home->empty()) {
        paths.push_back(std::filesystem::path(*env.home) / "AppData" /
                        "Roaming" / "jumpup" / "config.toml");
    }
    if (env.program_data.has_value() && !env.program_data->empty()) {
        paths.push_back(std::filesystem::path(*env.program_data) / "jumpup" /
                        "config.toml");
    } else {
        paths.push_back(std::filesystem::path("C:\\ProgramData\\jumpup\\config.toml"));
    }
#else
    if (env.xdg_config_home.has_value() && !env.xdg_config_home->empty()) {
        paths.push_back(std::filesystem::path(*env.xdg_config_home) / "jumpup" /
                        "config.toml");
    } else if (env.home.has_value() && !env.home->empty()) {
        paths.push_back(std::filesystem::path(*env.home) / ".config" /
                        "jumpup" / "config.toml");
    }
    paths.push_back(std::filesystem::path("/etc/jumpup/config.toml"));
#endif
    return paths;
}

std::optional<std::filesystem::path> find_existing_config_path() {
    return find_existing_config_path(ConfigPathEnv{
        get_env_nonempty("HOME"),
        get_env_nonempty("XDG_CONFIG_HOME"),
        get_env_nonempty("APPDATA"),
        get_env_nonempty("ProgramData"),
    });
}

std::optional<std::filesystem::path> find_existing_config_path(
    const ConfigPathEnv& env) {
    for (const auto& candidate : resolve_default_config_paths(env)) {
        std::error_code ec;
        if (std::filesystem::exists(candidate, ec) && !ec &&
            std::filesystem::is_regular_file(candidate, ec) && !ec) {
            return candidate;
        }
    }
    return std::nullopt;
}

std::optional<std::filesystem::path> resolve_user_config_path() {
    ConfigPathEnv env{};
    env.home = get_env_nonempty("HOME");
    env.xdg_config_home = get_env_nonempty("XDG_CONFIG_HOME");
    env.app_data = get_env_nonempty("APPDATA");
    env.program_data = get_env_nonempty("ProgramData");
    return resolve_user_config_path(env);
}

std::optional<std::filesystem::path> resolve_user_config_path(
    const ConfigPathEnv& env) {
#if defined(_WIN32)
    if (env.app_data.has_value() && !env.app_data->empty()) {
        return std::filesystem::path(*env.app_data) / "jumpup" /
               "config.toml";
    }
    if (env.home.has_value() && !env.home->empty()) {
        return std::filesystem::path(*env.home) / "AppData" / "Roaming" /
               "jumpup" / "config.toml";
    }
    return std::nullopt;
#else
    if (env.xdg_config_home.has_value() && !env.xdg_config_home->empty()) {
        return std::filesystem::path(*env.xdg_config_home) / "jumpup" /
               "config.toml";
    }
    if (env.home.has_value() && !env.home->empty()) {
        return std::filesystem::path(*env.home) / ".config" / "jumpup" /
               "config.toml";
    }
    return std::nullopt;
#endif
}

bool is_directory_writable(const std::filesystem::path& dir) noexcept {
    if (dir.empty()) {
        return false;
    }
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec) || ec) {
        return false;
    }
#if defined(_WIN32)
    // Windows sets FILE_ATTRIBUTE_READONLY on shell folders (Downloads, Desktop,
    // etc.) for desktop.ini customization, which causes _waccess(dir, 2) and
    // std::filesystem::status().permissions() to falsely report non-writable.
    // Probe actual NTFS/volume write permission with a self-deleting temp file.
    const uint64_t stamp = static_cast<uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const uint64_t seq = g_tmp_seq.fetch_add(1, std::memory_order_relaxed);
    const std::filesystem::path probe =
        dir / (".jumpup_write_probe_" +
               std::to_string(static_cast<unsigned long>(::GetCurrentProcessId())) +
               "_" + std::to_string(stamp) + "_" + std::to_string(seq));
    const HANDLE h = ::CreateFileW(
        probe.c_str(), GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        CREATE_NEW,
        FILE_ATTRIBUTE_TEMPORARY | FILE_ATTRIBUTE_HIDDEN |
            FILE_FLAG_DELETE_ON_CLOSE,
        nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return false;
    }
    ::CloseHandle(h);
    return true;
#else
    return ::access(dir.c_str(), W_OK | X_OK) == 0;
#endif
}

bool is_config_path_writable(const std::filesystem::path& path) {
    if (path.empty()) {
        return false;
    }

    const std::filesystem::path parent =
        path.parent_path().empty() ? std::filesystem::path(".")
                                   : path.parent_path();
    std::error_code ec;
    const bool target_exists = std::filesystem::exists(path, ec);
    if (ec) {
        return false;
    }

#if defined(_WIN32)
    if (target_exists) {
        if (std::filesystem::is_directory(path, ec) || ec) {
            return false;
        }
        const auto st = std::filesystem::status(path, ec);
        if (ec ||
            (st.permissions() & std::filesystem::perms::owner_write) ==
                std::filesystem::perms::none) {
            return false;
        }
        if (::_waccess(path.c_str(), 2) != 0) {
            return false;
        }
        return is_directory_writable(parent);
    }

    std::filesystem::path ancestor = parent;
    while (!ancestor.empty()) {
        std::error_code aec;
        if (std::filesystem::exists(ancestor, aec)) {
            if (aec) {
                return false;
            }
            break;
        }
        if (aec) {
            return false;
        }
        const auto next = ancestor.parent_path();
        if (next == ancestor) {
            break;
        }
        ancestor = next;
    }
    if (ancestor.empty()) {
        ancestor = std::filesystem::path(".");
    }
    return is_directory_writable(ancestor);
#else
    if (target_exists) {
        if (std::filesystem::is_directory(path, ec) || ec) {
            return false;
        }
        return ::access(path.c_str(), W_OK) == 0 &&
               ::access(parent.c_str(), W_OK | X_OK) == 0;
    }

    std::filesystem::path ancestor = parent;
    while (!ancestor.empty()) {
        std::error_code aec;
        if (std::filesystem::exists(ancestor, aec)) {
            if (aec) {
                return false;
            }
            break;
        }
        if (aec) {
            return false;
        }
        const auto next = ancestor.parent_path();
        if (next == ancestor) {
            break;
        }
        ancestor = next;
    }
    if (ancestor.empty()) {
        ancestor = std::filesystem::path(".");
    }
    return std::filesystem::is_directory(ancestor, ec) && !ec &&
           ::access(ancestor.c_str(), W_OK | X_OK) == 0;
#endif
}

common::Result<void> validate_interface_policy(
    std::string_view ifname,
    const InterfacePolicyConfig& policy) {
    const auto id_valid = platform::validate_interface_policy_key(ifname);
    if (!id_valid) {
        return id_valid;
    }
    if (!std::isfinite(policy.cost_weight) || policy.cost_weight < 1.0) {
        return common::Result<void>::err(
            EINVAL,
            "interface '" + std::string(ifname) +
                "' cost_weight must be finite and >= 1.0");
    }
    if (policy.fwmark.has_value() && *policy.fwmark == 0u) {
        return common::Result<void>::err(
            EINVAL,
            "interface '" + std::string(ifname) +
                "' explicit fwmark must be non-zero");
    }
    if (policy.table_id.has_value() &&
        common::is_reserved_table_id(*policy.table_id)) {
        return common::Result<void>::err(
            EINVAL,
            "interface '" + std::string(ifname) +
                "' table_id collides with reserved Linux routing table");
    }
    if (policy.metered_limit_bytes >
        static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
        return common::Result<void>::err(
            ERANGE,
            "interface '" + std::string(ifname) +
                "' metered_limit_bytes exceeds TOML signed 64-bit integer max");
    }
    return common::Result<void>::ok();
}

common::Result<void> validate_config(const JumpUpConfig& cfg) {
    if (cfg.general.save_dir.empty() || is_whitespace_only(cfg.general.save_dir)) {
        return common::Result<void>::err(EINVAL,
                                         "general.save_dir must not be empty");
    }
    if (has_control_chars(cfg.general.save_dir)) {
        return common::Result<void>::err(
            EINVAL, "general.save_dir must not contain control characters");
    }
    if (!is_valid_log_level(cfg.general.log_level)) {
        return common::Result<void>::err(
            EINVAL, "general.log_level is invalid: '" + cfg.general.log_level + "'");
    }
    for (const auto& node : cfg.general.dht_bootstrap_nodes) {
        if (!is_valid_host_port(node)) {
            return common::Result<void>::err(
                EINVAL,
                "general.dht_bootstrap_nodes entry is invalid: '" + node + "'");
        }
    }
    if (cfg.general.max_download_rate_bps < 0) {
        return common::Result<void>::err(
            EINVAL, "general.max_download_rate_bps must be >= 0");
    }
    if (cfg.general.max_upload_rate_bps < 0) {
        return common::Result<void>::err(
            EINVAL, "general.max_upload_rate_bps must be >= 0");
    }
    if (cfg.general.max_connections < 0) {
        return common::Result<void>::err(
            EINVAL, "general.max_connections must be >= 0");
    }
    if (cfg.general.max_connections_per_torrent < 0) {
        return common::Result<void>::err(
            EINVAL, "general.max_connections_per_torrent must be >= 0");
    }
    if (cfg.general.disk_warn_free_bytes >
        static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
        return common::Result<void>::err(
            ERANGE,
            "general.disk_warn_free_bytes exceeds TOML signed 64-bit integer max");
    }
    if (!is_valid_ui_bind(cfg.ui.bind)) {
        return common::Result<void>::err(
            EINVAL,
            "ui.bind must be a numeric IPv4/IPv6 literal or 'localhost': '" +
                cfg.ui.bind + "'");
    }
    if (cfg.ui.port == 0u) {
        return common::Result<void>::err(
            EINVAL, "ui.port must be in range [1, 65535]");
    }
    if (!cfg.ui.auth_token.empty()) {
        if (cfg.ui.auth_token.size() < 16u) {
            return common::Result<void>::err(
                EINVAL,
                "ui.auth_token must be at least 16 characters when configured");
        }
        if (has_whitespace_or_control(cfg.ui.auth_token)) {
            return common::Result<void>::err(
                EINVAL,
                "ui.auth_token must not contain whitespace or control characters");
        }
    }
    if (has_control_chars(cfg.ui.auth_username)) {
        return common::Result<void>::err(
            EINVAL, "ui.auth_username must not contain control characters");
    }
    if (!cfg.ui.auth_password_hash.empty()) {
        if (cfg.ui.auth_username.empty() ||
            is_whitespace_only(cfg.ui.auth_username)) {
            return common::Result<void>::err(
                EINVAL,
                "ui.auth_username must not be empty when ui.auth_password_hash is set");
        }
        if (!common::crypto::is_valid_password_hash(cfg.ui.auth_password_hash)) {
            return common::Result<void>::err(
                EINVAL,
                "ui.auth_password_hash must be a valid pbkdf2-sha256 hash with iterations >= 10000");
        }
    }
    for (const auto& origin : cfg.ui.allowed_origins) {
        if (!is_valid_origin(origin)) {
            return common::Result<void>::err(
                EINVAL,
                "ui.allowed_origins entry is invalid: '" + origin + "'");
        }
    }
    if (cfg.health.probe_interval_ms == 0u) {
        return common::Result<void>::err(
            EINVAL, "health.probe_interval_ms must be > 0");
    }
    if (cfg.health.probe_timeout_ms == 0u) {
        return common::Result<void>::err(
            EINVAL, "health.probe_timeout_ms must be > 0");
    }
    if (cfg.health.degraded_rtt_ms == 0u) {
        return common::Result<void>::err(
            EINVAL, "health.degraded_rtt_ms must be > 0");
    }
    if (!std::isfinite(cfg.health.degraded_loss) ||
        cfg.health.degraded_loss < 0.0 || cfg.health.degraded_loss > 1.0) {
        return common::Result<void>::err(
            EINVAL, "health.degraded_loss must be in [0.0, 1.0]");
    }
    if (cfg.health.down_failures == 0u) {
        return common::Result<void>::err(EINVAL,
                                         "health.down_failures must be >= 1");
    }
    if (cfg.health.recovery_successes == 0u) {
        return common::Result<void>::err(
            EINVAL, "health.recovery_successes must be >= 1");
    }
    for (const auto& target : cfg.health.probe_targets) {
        if (target.empty() || is_whitespace_only(target)) {
            return common::Result<void>::err(
                EINVAL, "health.probe_targets must not contain empty entries");
        }
    }
    if (cfg.scheduler.tick_interval_ms == 0u) {
        return common::Result<void>::err(
            EINVAL, "scheduler.tick_interval_ms must be > 0");
    }
    if (!std::isfinite(cfg.scheduler.ewma_alpha) ||
        cfg.scheduler.ewma_alpha <= 0.0 || cfg.scheduler.ewma_alpha > 1.0) {
        return common::Result<void>::err(
            EINVAL, "scheduler.ewma_alpha must be in (0.0, 1.0]");
    }
    if (!std::isfinite(cfg.scheduler.initial_capacity_mbps) ||
        cfg.scheduler.initial_capacity_mbps <= 0.0) {
        return common::Result<void>::err(
            EINVAL, "scheduler.initial_capacity_mbps must be finite and > 0.0");
    }
    for (const auto& [ifname, policy] : cfg.interfaces) {
        const auto r = validate_interface_policy(ifname, policy);
        if (!r) {
            return r;
        }
    }
    const auto mptcp_res = validate_mptcp_config(cfg.mptcp);
    if (!mptcp_res) {
        return mptcp_res;
    }
    return common::Result<void>::ok();
}

common::Result<JumpUpConfig> parse_toml(std::string_view toml_text,
                                        std::vector<std::string>* warnings) {
    if (warnings != nullptr) {
        warnings->clear();
    }

    toml::table root;
    try {
        root = toml::parse(toml_text);
    } catch (const toml::parse_error& err) {
        return common::Result<JumpUpConfig>::err(
            EINVAL, std::string("TOML parse error: ") + err.what());
    }

    JumpUpConfig cfg{};
    for (const auto& [k, v] : root) {
        const std::string_view section = k.str();
        if (section == "general") {
            if (!v.is_table()) {
                return common::Result<JumpUpConfig>::err(
                    EINVAL, "[general] must be a TOML table");
            }
            if (const auto r =
                    parse_general_section(*v.as_table(), cfg.general, warnings);
                !r) {
                return common::Result<JumpUpConfig>::err(r.error());
            }
        } else if (section == "ui") {
            if (!v.is_table()) {
                return common::Result<JumpUpConfig>::err(
                    EINVAL, "[ui] must be a TOML table");
            }
            if (const auto r = parse_ui_section(*v.as_table(), cfg.ui, warnings);
                !r) {
                return common::Result<JumpUpConfig>::err(r.error());
            }
        } else if (section == "health") {
            if (!v.is_table()) {
                return common::Result<JumpUpConfig>::err(
                    EINVAL, "[health] must be a TOML table");
            }
            if (const auto r =
                    parse_health_section(*v.as_table(), cfg.health, warnings);
                !r) {
                return common::Result<JumpUpConfig>::err(r.error());
            }
        } else if (section == "scheduler") {
            if (!v.is_table()) {
                return common::Result<JumpUpConfig>::err(
                    EINVAL, "[scheduler] must be a TOML table");
            }
            if (const auto r = parse_scheduler_section(*v.as_table(),
                                                       cfg.scheduler, warnings);
                !r) {
                return common::Result<JumpUpConfig>::err(r.error());
            }
        } else if (section == "interfaces") {
            if (!v.is_table()) {
                return common::Result<JumpUpConfig>::err(
                    EINVAL, "[interfaces] must be a TOML table");
            }
            for (const auto& [ifk, ifv] : *v.as_table()) {
                const std::string ifname(ifk.str());
                if (!ifv.is_table()) {
                    return common::Result<JumpUpConfig>::err(
                        EINVAL, "[interfaces." + ifname + "] must be a TOML table");
                }
                InterfacePolicyConfig pol{};
                if (const auto r = parse_interface_section(
                        ifname, *ifv.as_table(), pol, warnings);
                    !r) {
                    return common::Result<JumpUpConfig>::err(r.error());
                }
                cfg.interfaces[ifname] = std::move(pol);
            }
        } else if (section == "mptcp") {
            if (!v.is_table()) {
                return common::Result<JumpUpConfig>::err(
                    EINVAL, "[mptcp] must be a TOML table");
            }
            if (const auto r =
                    parse_mptcp_section(*v.as_table(), cfg.mptcp, warnings);
                !r) {
                return common::Result<JumpUpConfig>::err(r.error());
            }
        } else {
            add_warning(warnings,
                        "unknown top-level section: " + std::string(section));
        }
    }

    if (const auto valid = validate_config(cfg); !valid) {
        return common::Result<JumpUpConfig>::err(valid.error());
    }
    return common::Result<JumpUpConfig>::ok(std::move(cfg));
}

common::Result<JumpUpConfig> load_config(const std::filesystem::path& path,
                                         std::vector<std::string>* warnings) {
    if (path.empty()) {
        return common::Result<JumpUpConfig>::err(
            EINVAL, "config file path must not be empty");
    }

    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        if (ec) {
            return common::Result<JumpUpConfig>::err(
                ec.value() != 0 ? ec.value() : EIO,
                "failed to stat config file '" + path.string() + "': " +
                    ec.message());
        }
        return common::Result<JumpUpConfig>::err(
            ENOENT, "config file does not exist: " + path.string());
    }
    if (std::filesystem::is_directory(path, ec)) {
        return common::Result<JumpUpConfig>::err(
            EISDIR, "config path is a directory: " + path.string());
    }

    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) {
        const int err = errno != 0 ? errno : EACCES;
        return common::Result<JumpUpConfig>::err(
            common::Error::from_errno(err, "open config '" + path.string() + "'"));
    }

    std::ostringstream oss;
    oss << ifs.rdbuf();
    if (ifs.bad()) {
        const int err = errno != 0 ? errno : EIO;
        return common::Result<JumpUpConfig>::err(
            common::Error::from_errno(err, "read config '" + path.string() + "'"));
    }

    return parse_toml(oss.str(), warnings);
}

common::Result<std::string> serialize_toml(const JumpUpConfig& cfg) {
    if (const auto valid = validate_config(cfg); !valid) {
        return common::Result<std::string>::err(valid.error());
    }

    toml::table root;

    toml::table general;
    general.insert("save_dir", cfg.general.save_dir);
    general.insert("log_level", to_lower_ascii(cfg.general.log_level));
    general.insert("log_dir", cfg.general.log_dir);
    general.insert("listen_port", static_cast<int64_t>(cfg.general.listen_port));
    general.insert("enable_tcp", cfg.general.enable_tcp);
    general.insert("enable_utp", cfg.general.enable_utp);
    general.insert("enable_dht", cfg.general.enable_dht);
    toml::array dht_nodes;
    for (const auto& node : cfg.general.dht_bootstrap_nodes) {
        dht_nodes.push_back(node);
    }
    general.insert("dht_bootstrap_nodes", std::move(dht_nodes));
    general.insert("strict_unmarked", cfg.general.strict_unmarked);
    general.insert("block_dns_leaks", cfg.general.block_dns_leaks);
    general.insert("max_download_rate_bps", cfg.general.max_download_rate_bps);
    general.insert("max_upload_rate_bps", cfg.general.max_upload_rate_bps);
    general.insert("max_connections",
                   static_cast<int64_t>(cfg.general.max_connections));
    general.insert("max_connections_per_torrent",
                   static_cast<int64_t>(cfg.general.max_connections_per_torrent));
    general.insert("enable_pex", cfg.general.enable_pex);
    general.insert("enable_lsd", cfg.general.enable_lsd);
    general.insert("enable_upnp", cfg.general.enable_upnp);
    general.insert("enable_natpmp", cfg.general.enable_natpmp);
    general.insert("onboarding_completed", cfg.general.onboarding_completed);
    general.insert("enable_notifications", cfg.general.enable_notifications);
    if (cfg.general.disk_warn_free_bytes >
        static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
        return common::Result<std::string>::err(
            ERANGE,
            "disk_warn_free_bytes exceeds TOML signed 64-bit integer max");
    }
    general.insert("disk_warn_free_bytes",
                   static_cast<int64_t>(cfg.general.disk_warn_free_bytes));
    general.insert("pause_on_disk_full", cfg.general.pause_on_disk_full);
    root.insert("general", std::move(general));

    toml::table ui;
    ui.insert("bind", cfg.ui.bind);
    ui.insert("port", static_cast<int64_t>(cfg.ui.port));
    ui.insert("auth_enabled", cfg.ui.auth_enabled);
    ui.insert("auth_token", cfg.ui.auth_token);
    ui.insert("auth_username", cfg.ui.auth_username);
    ui.insert("auth_password_hash", cfg.ui.auth_password_hash);
    ui.insert("enable_tray", cfg.ui.enable_tray);
    toml::array origins;
    for (const auto& origin : cfg.ui.allowed_origins) {
        origins.push_back(origin);
    }
    ui.insert("allowed_origins", std::move(origins));
    root.insert("ui", std::move(ui));

    toml::table health;
    toml::array targets;
    for (const auto& t : cfg.health.probe_targets) {
        targets.push_back(t);
    }
    health.insert("probe_targets", std::move(targets));
    health.insert("probe_interval_ms",
                  static_cast<int64_t>(cfg.health.probe_interval_ms));
    health.insert("probe_timeout_ms",
                  static_cast<int64_t>(cfg.health.probe_timeout_ms));
    health.insert("degraded_rtt_ms",
                  static_cast<int64_t>(cfg.health.degraded_rtt_ms));
    health.insert("degraded_loss", cfg.health.degraded_loss);
    health.insert("down_failures",
                  static_cast<int64_t>(cfg.health.down_failures));
    health.insert("recovery_successes",
                  static_cast<int64_t>(cfg.health.recovery_successes));
    root.insert("health", std::move(health));

    toml::table scheduler;
    scheduler.insert("tick_interval_ms",
                     static_cast<int64_t>(cfg.scheduler.tick_interval_ms));
    scheduler.insert("warmup_duration_sec",
                     static_cast<int64_t>(cfg.scheduler.warmup_duration_sec));
    scheduler.insert("ewma_alpha", cfg.scheduler.ewma_alpha);
    scheduler.insert("initial_capacity_mbps",
                     cfg.scheduler.initial_capacity_mbps);
    root.insert("scheduler", std::move(scheduler));

    if (!cfg.interfaces.empty()) {
        toml::table ifaces;
        for (const auto& [name, pol] : cfg.interfaces) {
            toml::table it;
            it.insert("enabled", pol.enabled);
            it.insert("is_metered", pol.is_metered);
            if (pol.metered_limit_bytes >
                static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
                return common::Result<std::string>::err(
                    ERANGE,
                    "metered_limit_bytes exceeds TOML signed 64-bit integer max");
            }
            it.insert("metered_limit_bytes",
                      static_cast<int64_t>(pol.metered_limit_bytes));
            it.insert("cost_weight", pol.cost_weight);
            it.insert("max_peers", static_cast<int64_t>(pol.max_peers));
            it.insert("target_peers", static_cast<int64_t>(pol.target_peers));
            it.insert("outbound_only", pol.outbound_only);
            if (pol.fwmark.has_value()) {
                it.insert("fwmark", static_cast<int64_t>(*pol.fwmark));
            }
            if (pol.table_id.has_value()) {
                it.insert("table_id", static_cast<int64_t>(*pol.table_id));
            }
            ifaces.insert(name, std::move(it));
        }
        root.insert("interfaces", std::move(ifaces));
    }

    toml::table mptcp;
    mptcp.insert("enabled", cfg.mptcp.enabled);
    mptcp.insert("vps_host", cfg.mptcp.vps_host);
    mptcp.insert("vps_port", static_cast<int64_t>(cfg.mptcp.vps_port));
    mptcp.insert("path_manager", cfg.mptcp.path_manager);
    mptcp.insert("fwmark", static_cast<int64_t>(cfg.mptcp.fwmark));
    root.insert("mptcp", std::move(mptcp));

    std::ostringstream oss;
    oss << root << '\n';
    return common::Result<std::string>::ok(oss.str());
}

common::Result<void> save_config(const std::filesystem::path& path,
                                 const JumpUpConfig& cfg) {
    if (path.empty()) {
        return common::Result<void>::err(EINVAL,
                                         "config save path must not be empty");
    }

    const auto toml_res = serialize_toml(cfg);
    if (!toml_res) {
        return common::Result<void>::err(toml_res.error());
    }

    std::error_code ec;
    if (std::filesystem::exists(path, ec) && !ec &&
        std::filesystem::is_directory(path, ec) && !ec) {
        return common::Result<void>::err(
            EISDIR,
            "config save path '" + path.string() + "' is a directory");
    }
    ec.clear();
    const auto parent = path.parent_path();
    if (!parent.empty()) {
#if !defined(_WIN32)
        const bool parent_existed = std::filesystem::exists(parent, ec);
#endif
        std::filesystem::create_directories(parent, ec);
        if (ec) {
            return common::Result<void>::err(
                ec.value() != 0 ? ec.value() : EIO,
                "failed to create config directory '" + parent.string() +
                    "': " + ec.message());
        }
#if !defined(_WIN32)
        if (!parent_existed) {
            (void)::chmod(parent.c_str(), 0700);
        }
#endif
    }

    const uint64_t stamp = static_cast<uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const uint64_t seq = g_tmp_seq.fetch_add(1, std::memory_order_relaxed);
    const std::filesystem::path tmp_path(
        path.string() + ".tmp." + std::to_string(stamp) + "." +
        std::to_string(seq));

    {
#if !defined(_WIN32)
        const int fd = ::open(tmp_path.c_str(),
                              O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC,
                              0600);
        if (fd < 0) {
            const int err = errno != 0 ? errno : EIO;
            return common::Result<void>::err(
                common::Error::from_errno(err, "open temp config '" + tmp_path.string() + "'"));
        }
        if (::fchmod(fd, 0600) != 0) {
            const int err = errno != 0 ? errno : EIO;
            ::close(fd);
            std::filesystem::remove(tmp_path, ec);
            return common::Result<void>::err(
                common::Error::from_errno(err, "chmod temp config '" + tmp_path.string() + "'"));
        }
        const std::string& payload = toml_res.value();
        std::size_t off = 0;
        while (off < payload.size()) {
            const ssize_t n = ::write(fd, payload.data() + off, payload.size() - off);
            if (n < 0) {
                if (errno == EINTR) {
                    continue;
                }
                const int err = errno != 0 ? errno : EIO;
                ::close(fd);
                std::filesystem::remove(tmp_path, ec);
                return common::Result<void>::err(
                    common::Error::from_errno(err, "write temp config '" + tmp_path.string() + "'"));
            }
            off += static_cast<std::size_t>(n);
        }
        if (::close(fd) != 0) {
            const int err = errno != 0 ? errno : EIO;
            std::filesystem::remove(tmp_path, ec);
            return common::Result<void>::err(
                common::Error::from_errno(err, "close temp config '" + tmp_path.string() + "'"));
        }
#else
        std::ofstream ofs(tmp_path, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open()) {
            const int err = errno != 0 ? errno : EIO;
            return common::Result<void>::err(
                common::Error::from_errno(err, "open temp config '" + tmp_path.string() + "'"));
        }
        ofs.write(toml_res.value().data(),
                  static_cast<std::streamsize>(toml_res.value().size()));
        ofs.flush();
        if (ofs.fail() || ofs.bad()) {
            const int err = errno != 0 ? errno : EIO;
            ofs.close();
            std::filesystem::remove(tmp_path, ec);
            return common::Result<void>::err(
                common::Error::from_errno(err, "write temp config '" + tmp_path.string() + "'"));
        }
#endif
    }

    std::filesystem::rename(tmp_path, path, ec);
    if (ec) {
        std::error_code rm_ec;
        std::filesystem::remove(tmp_path, rm_ec);
        return common::Result<void>::err(
            ec.value() != 0 ? ec.value() : EIO,
            "failed to rename temp config to '" + path.string() +
                "': " + ec.message());
    }
    return common::Result<void>::ok();
}

}  // namespace jumpup::config

