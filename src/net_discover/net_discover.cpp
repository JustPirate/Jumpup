#include "jumpup/net_discover/net_discover.hpp"

#include "jumpup/platform/platform.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <system_error>
#include <utility>

namespace jumpup::net_discover {

namespace {

std::string trim_copy(std::string_view sv) {
    while (!sv.empty() &&
           std::isspace(static_cast<unsigned char>(sv.front())) != 0) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() &&
           std::isspace(static_cast<unsigned char>(sv.back())) != 0) {
        sv.remove_suffix(1);
    }
    return std::string(sv);
}

std::string to_lower_copy(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (const char ch : sv) {
        out.push_back(static_cast<char>(
            std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

config::InterfacePolicyConfig find_interface_policy(
    const config::JumpUpConfig& cfg,
    const platform::PlatformInterfaceInfo& info) {
    if (!info.name.empty()) {
        if (const auto it = cfg.interfaces.find(info.name);
            it != cfg.interfaces.end()) {
            return it->second;
        }
    }
    if (!info.native_id.empty()) {
        if (const auto it = cfg.interfaces.find(info.native_id);
            it != cfg.interfaces.end()) {
            return it->second;
        }
    }
    return config::InterfacePolicyConfig{};
}

bool platform_info_differs(const platform::PlatformInterfaceInfo& a,
                           const platform::PlatformInterfaceInfo& b) {
    return a != b;
}

bool addresses_changed(const platform::PlatformInterfaceInfo& a,
                       const platform::PlatformInterfaceInfo& b) {
    return a.ipv4_addrs != b.ipv4_addrs || a.ipv6_addrs != b.ipv6_addrs;
}

bool routes_changed(const platform::PlatformInterfaceInfo& a,
                    const platform::PlatformInterfaceInfo& b) {
    return a.gateway_v4 != b.gateway_v4 || a.gateway_v6 != b.gateway_v6;
}

std::optional<std::array<uint8_t, 4>> parse_ipv4_bytes(std::string_view sv) {
    if (sv.empty()) {
        return std::nullopt;
    }
    std::array<uint8_t, 4> out{};
    std::size_t octet_idx = 0;
    std::size_t pos = 0;
    while (pos < sv.size()) {
        if (octet_idx >= 4u) {
            return std::nullopt;
        }
        const std::size_t dot = sv.find('.', pos);
        const std::string_view seg =
            (dot == std::string_view::npos) ? sv.substr(pos)
                                            : sv.substr(pos, dot - pos);
        if (seg.empty() || seg.size() > 3u) {
            return std::nullopt;
        }
        uint32_t val = 0;
        for (const char ch : seg) {
            if (ch < '0' || ch > '9') {
                return std::nullopt;
            }
            val = val * 10u + static_cast<uint32_t>(ch - '0');
        }
        if (val > 255u) {
            return std::nullopt;
        }
        out[octet_idx++] = static_cast<uint8_t>(val);
        if (dot == std::string_view::npos) {
            break;
        }
        pos = dot + 1u;
        if (pos == sv.size()) {
            return std::nullopt;
        }
    }
    if (octet_idx != 4u) {
        return std::nullopt;
    }
    return out;
}

bool parse_ipv6_hextet(std::string_view seg, uint16_t& out) {
    if (seg.empty() || seg.size() > 4u) {
        return false;
    }
    uint32_t val = 0;
    for (const char ch : seg) {
        uint32_t digit = 0;
        if (ch >= '0' && ch <= '9') {
            digit = static_cast<uint32_t>(ch - '0');
        } else if (ch >= 'a' && ch <= 'f') {
            digit = 10u + static_cast<uint32_t>(ch - 'a');
        } else if (ch >= 'A' && ch <= 'F') {
            digit = 10u + static_cast<uint32_t>(ch - 'A');
        } else {
            return false;
        }
        val = (val << 4u) | digit;
    }
    out = static_cast<uint16_t>(val);
    return true;
}

bool parse_ipv6_side(std::string_view sv,
                     bool allow_ipv4_tail,
                     std::vector<uint16_t>& groups) {
    groups.clear();
    if (sv.empty()) {
        return true;
    }
    std::size_t pos = 0;
    while (pos < sv.size()) {
        const std::size_t colon = sv.find(':', pos);
        const std::string_view seg =
            (colon == std::string_view::npos) ? sv.substr(pos)
                                              : sv.substr(pos, colon - pos);
        if (seg.empty()) {
            return false;
        }
        if (seg.find('.') != std::string_view::npos) {
            if (!allow_ipv4_tail || colon != std::string_view::npos) {
                return false;
            }
            const auto v4 = parse_ipv4_bytes(seg);
            if (!v4.has_value()) {
                return false;
            }
            groups.push_back(static_cast<uint16_t>(
                (static_cast<uint16_t>((*v4)[0]) << 8u) | (*v4)[1]));
            groups.push_back(static_cast<uint16_t>(
                (static_cast<uint16_t>((*v4)[2]) << 8u) | (*v4)[3]));
            break;
        }
        uint16_t h = 0;
        if (!parse_ipv6_hextet(seg, h)) {
            return false;
        }
        groups.push_back(h);
        if (colon == std::string_view::npos) {
            break;
        }
        pos = colon + 1u;
        if (pos == sv.size()) {
            return false;
        }
    }
    return true;
}

std::optional<std::array<uint8_t, 16>> parse_ipv6_bytes(std::string_view sv) {
    if (const auto pct = sv.find('%'); pct != std::string_view::npos) {
        if (pct + 1u >= sv.size()) {
            return std::nullopt;
        }
        sv = sv.substr(0, pct);
    }
    if (sv.empty()) {
        return std::nullopt;
    }

    const std::size_t dbl = sv.find("::");
    std::vector<uint16_t> left;
    std::vector<uint16_t> right;

    if (dbl == std::string_view::npos) {
        if (sv.front() == ':' || sv.back() == ':') {
            return std::nullopt;
        }
        if (!parse_ipv6_side(sv, true, left) || left.size() != 8u) {
            return std::nullopt;
        }
    } else {
        if (sv.find("::", dbl + 2u) != std::string_view::npos) {
            return std::nullopt;
        }
        const std::string_view left_sv = sv.substr(0, dbl);
        const std::string_view right_sv = sv.substr(dbl + 2u);
        if ((!left_sv.empty() &&
             (left_sv.front() == ':' || left_sv.back() == ':')) ||
            (!right_sv.empty() &&
             (right_sv.front() == ':' || right_sv.back() == ':'))) {
            return std::nullopt;
        }
        const bool allow_v4_left = right_sv.empty();
        if (!parse_ipv6_side(left_sv, allow_v4_left, left) ||
            !parse_ipv6_side(right_sv, true, right)) {
            return std::nullopt;
        }
        if (left.size() + right.size() >= 8u) {
            return std::nullopt;
        }
    }

    std::array<uint8_t, 16> out{};
    const std::size_t zero_count = 8u - (left.size() + right.size());
    std::size_t idx = 0;
    for (const uint16_t h : left) {
        out[idx++] = static_cast<uint8_t>((h >> 8u) & 0xFFu);
        out[idx++] = static_cast<uint8_t>(h & 0xFFu);
    }
    idx += zero_count * 2u;
    for (const uint16_t h : right) {
        out[idx++] = static_cast<uint8_t>((h >> 8u) & 0xFFu);
        out[idx++] = static_cast<uint8_t>(h & 0xFFu);
    }
    return out;
}

template <std::size_t N>
bool same_subnet_bytes(const std::array<uint8_t, N>& a,
                       const std::array<uint8_t, N>& b,
                       uint8_t prefix_len) noexcept {
    const std::size_t max_bits = N * 8u;
    if (prefix_len > max_bits) {
        return false;
    }
    const std::size_t full_bytes = prefix_len / 8u;
    const std::size_t rem_bits = prefix_len % 8u;
    for (std::size_t i = 0; i < full_bytes; ++i) {
        if (a[i] != b[i]) {
            return false;
        }
    }
    if (rem_bits != 0u) {
        const uint8_t mask = static_cast<uint8_t>(0xFFu << (8u - rem_bits));
        if ((a[full_bytes] & mask) != (b[full_bytes] & mask)) {
            return false;
        }
    }
    return true;
}

bool is_ipv6_unspecified(const std::array<uint8_t, 16>& b) noexcept {
    for (const uint8_t byte : b) {
        if (byte != 0u) {
            return false;
        }
    }
    return true;
}

bool is_ipv6_loopback(const std::array<uint8_t, 16>& b) noexcept {
    for (std::size_t i = 0; i < 15u; ++i) {
        if (b[i] != 0u) {
            return false;
        }
    }
    return b[15] == 1u;
}

bool is_ipv6_multicast(const std::array<uint8_t, 16>& b) noexcept {
    return b[0] == 0xFFu;
}

bool is_ipv6_link_local(const std::array<uint8_t, 16>& b) noexcept {
    return b[0] == 0xFEu && (b[1] & 0xC0u) == 0x80u;
}

bool is_ipv6_non_link_local_unicast(const std::array<uint8_t, 16>& b) noexcept {
    return !is_ipv6_unspecified(b) && !is_ipv6_loopback(b) &&
           !is_ipv6_multicast(b) && !is_ipv6_link_local(b);
}

#if defined(__linux__)

bool is_systemd_active_stdout(const diag::CommandOutput& out) {
    if (out.exit_code != 0) {
        return false;
    }
    return to_lower_copy(trim_copy(out.stdout_text)) == "active";
}

bool is_networkd_managed_admin_state(std::string_view admin_state) {
    const std::string lower = to_lower_copy(trim_copy(admin_state));
    return lower == "configured" || lower == "configuring" ||
           lower == "linger" || lower == "failed";
}

bool has_dbus_or_permission_failure(const diag::CommandOutput& out) {
    const std::string err = to_lower_copy(out.stderr_text);
    return err.find("operation not permitted") != std::string::npos ||
           err.find("failed to connect") != std::string::npos ||
           err.find("dbus") != std::string::npos ||
           err.find("system bus") != std::string::npos ||
           err.find("transport") != std::string::npos;
}

bool has_invalid_dbus_env() {
    const char* env = std::getenv("DBUS_SYSTEM_BUS_ADDRESS");
    if (env == nullptr || *env == '\0') {
        return false;
    }
    std::string_view sv(env);
    constexpr std::string_view kUnixPrefix = "unix:path=";
    if (sv.rfind(kUnixPrefix, 0) == 0) {
        std::string path(sv.substr(kUnixPrefix.size()));
        const auto comma = path.find(',');
        if (comma != std::string::npos) {
            path.resize(comma);
        }
        std::error_code ec;
        return !std::filesystem::exists(path, ec);
    }
    return false;
}

std::map<std::string, std::string> parse_kv_file(
    const std::filesystem::path& path) {
    std::map<std::string, std::string> kv;
    std::ifstream in(path);
    if (!in.is_open()) {
        return kv;
    }
    std::string line;
    while (std::getline(in, line)) {
        const std::string trimmed = trim_copy(line);
        if (trimmed.empty() || trimmed.front() == '#' ||
            trimmed.front() == '[' || trimmed.front() == ';') {
            continue;
        }
        const auto eq = trimmed.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        const std::string key = trim_copy(std::string_view(trimmed).substr(0, eq));
        const std::string val =
            trim_copy(std::string_view(trimmed).substr(eq + 1));
        if (!key.empty()) {
            kv[key] = val;
        }
    }
    return kv;
}

bool info_has_ipv4(const platform::PlatformInterfaceInfo& info,
                   std::string_view ip) {
    for (const auto& p : info.ipv4_addrs) {
        if (p.address == ip) {
            return true;
        }
    }
    return false;
}

bool mac_matches_suffix(std::string_view mac, std::string_view client_id) {
    if (mac.empty() || client_id.empty()) {
        return false;
    }
    const std::string mac_l = to_lower_copy(mac);
    const std::string cid_l = to_lower_copy(client_id);
    if (cid_l == mac_l) {
        return true;
    }
    return cid_l == ("01:" + mac_l);
}

#endif  // defined(__linux__)

}  // namespace

NetDiscover::NetDiscover(std::unique_ptr<platform::INetDiscovery> platform_discovery,
                         std::shared_ptr<config::ConfigManager> config_mgr,
                         diag::Logger* logger,
                         diag::AlertRingBuffer* alerts,
                         std::shared_ptr<diag::ICommandRunner> cmd_runner,
                         NetDiscoveryOptions options)
    : platform_discovery_(std::move(platform_discovery)),
      config_mgr_(std::move(config_mgr)),
      logger_(logger),
      alerts_(alerts),
      cmd_runner_(cmd_runner ? std::move(cmd_runner)
                             : diag::default_command_runner()),
      options_(std::move(options)) {
    if (config_mgr_) {
        std::lock_guard<std::mutex> lock(state_mutex_);
        cached_config_ = config_mgr_->snapshot();
        last_seen_config_gen_ = config_mgr_->generation();
    }
}

NetDiscover::~NetDiscover() {
    stop();
}

common::Result<std::unique_ptr<NetDiscover>> NetDiscover::create(
    std::shared_ptr<config::ConfigManager> config_mgr,
    diag::Logger* logger,
    diag::AlertRingBuffer* alerts,
    NetDiscoveryOptions options) {
    auto plat_res = platform::create_net_discovery();
    if (!plat_res) {
        return common::Result<std::unique_ptr<NetDiscover>>::err(
            plat_res.error());
    }
    return common::Result<std::unique_ptr<NetDiscover>>::ok(
        std::make_unique<NetDiscover>(
            std::move(plat_res.value()), std::move(config_mgr), logger, alerts,
            diag::default_command_runner(), std::move(options)));
}

common::Result<void> NetDiscover::start() {
    std::lock_guard<std::mutex> lc_lock(lifecycle_mutex_);
    if (running_) {
        return common::Result<void>::ok();
    }
    if (!platform_discovery_) {
        return common::Result<void>::err(
            std::errc::invalid_argument,
            "NetDiscover requires a non-null INetDiscovery backend");
    }

    config::ConfigManager::SubscriptionId cfg_sub = 0;
    if (config_mgr_) {
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            cached_config_ = config_mgr_->snapshot();
            last_seen_config_gen_ = config_mgr_->generation();
        }
        cfg_sub = config_mgr_->subscribe(
            [this](const config::ConfigChangeEvent& ev) {
                handle_config_event(ev);
            });
    }

    if (options_.detect_host_manager) {
        const auto detected = detect_host_manager_state();
        networkd_same_netns_.store(detected.networkd_same_netns,
                                   std::memory_order_release);
        host_manager_.store(detected.manager, std::memory_order_release);
    } else {
        networkd_same_netns_.store(false, std::memory_order_release);
        host_manager_.store(
            platform::current_platform_os() == platform::PlatformOs::Linux
                ? NetworkBackendManager::Unknown
                : NetworkBackendManager::OsNative,
            std::memory_order_release);
    }

    std::vector<PendingNotification> initial_notes;
    if (options_.run_initial_refresh_on_start) {
        auto enum_res = platform_discovery_->enumerate_interfaces();
        if (!enum_res) {
            if (config_mgr_ && cfg_sub != 0u) {
                config_mgr_->unsubscribe(cfg_sub);
            }
            return common::Result<void>::err(enum_res.error());
        }
        const auto mgr = host_manager_.load(std::memory_order_acquire);
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            initial_notes = reconcile_snapshot_locked(
                enum_res.value(), mgr, true,
                DiscoveryEventKind::InitialSync, {});
        }
    }

    stop_requested_.store(false, std::memory_order_release);
    initial_emitted_.store(false, std::memory_order_release);
    start_thread_id_ = std::this_thread::get_id();

    const auto watch_res = platform_discovery_->start_watch(
        [this](const platform::NetworkChangeEvent& ev) {
            handle_platform_event(ev);
        });
    if (!watch_res) {
        stop_requested_.store(true, std::memory_order_release);
        initial_emitted_.store(true, std::memory_order_release);
        if (config_mgr_ && cfg_sub != 0u) {
            config_mgr_->unsubscribe(cfg_sub);
        }
        return watch_res;
    }

    config_sub_id_ = cfg_sub;
    running_ = true;

    if (logger_) {
        logger_->info(
            "net_discover", "Interface discovery started",
            {{"host_manager",
              std::string(to_string(host_manager_.load(
                  std::memory_order_acquire)))}});
    }

    emit_notifications(initial_notes);
    {
        std::lock_guard<std::mutex> lk(wake_mutex_);
        initial_emitted_.store(true, std::memory_order_release);
    }
    wake_cv_.notify_all();

    if (options_.poll_interval_ms > 0u) {
        poll_thread_ = std::thread([this]() { poll_loop(); });
    }
    return common::Result<void>::ok();
}

void NetDiscover::stop() {
    std::lock_guard<std::mutex> lc_lock(lifecycle_mutex_);
    if (!running_) {
        return;
    }

    stop_requested_.store(true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lk(wake_mutex_);
        wake_cv_.notify_all();
    }

    // Never hold state_mutex_ across stop_watch(), unsubscribe(), or join().
    if (platform_discovery_) {
        platform_discovery_->stop_watch();
    }
    if (config_mgr_ && config_sub_id_ != 0u) {
        config_mgr_->unsubscribe(config_sub_id_);
        config_sub_id_ = 0;
    }
    if (poll_thread_.joinable()) {
        poll_thread_.join();
    }

    running_ = false;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        cached_gateways_.clear();
    }
    if (logger_) {
        logger_->info("net_discover", "Interface discovery stopped");
    }
}

common::Result<std::vector<DiscoveredInterface>> NetDiscover::refresh() {
    if (!platform_discovery_) {
        return common::Result<std::vector<DiscoveredInterface>>::err(
            std::errc::invalid_argument,
            "NetDiscover requires a non-null INetDiscovery backend");
    }

    if (options_.detect_host_manager &&
        host_manager_.load(std::memory_order_acquire) ==
            NetworkBackendManager::Unknown) {
        const auto detected = detect_host_manager_state();
        networkd_same_netns_.store(detected.networkd_same_netns,
                                   std::memory_order_release);
        host_manager_.store(detected.manager, std::memory_order_release);
    }

    auto enum_res = platform_discovery_->enumerate_interfaces();
    if (!enum_res) {
        return common::Result<std::vector<DiscoveredInterface>>::err(
            enum_res.error());
    }

    const auto mgr = host_manager_.load(std::memory_order_acquire);
    std::vector<PendingNotification> notes;
    std::vector<DiscoveredInterface> snap;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        const bool is_initial = interfaces_.empty() && sequence_ == 0u;
        notes = reconcile_snapshot_locked(
            enum_res.value(), mgr, is_initial, std::nullopt, {});
        snap = build_snapshot_locked();
    }

    emit_notifications(notes);
    return common::Result<std::vector<DiscoveredInterface>>::ok(std::move(snap));
}

std::vector<DiscoveredInterface> NetDiscover::snapshot() const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    return build_snapshot_locked();
}

std::optional<DiscoveredInterface> NetDiscover::find_interface(
    std::string_view name_or_native_id) const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    const std::string key(name_or_native_id);
    if (const auto it = interfaces_.find(key); it != interfaces_.end()) {
        return it->second;
    }
    for (const auto& [id, iface] : interfaces_) {
        (void)id;
        if (iface.platform_info.name == name_or_native_id ||
            iface.platform_info.native_id == name_or_native_id) {
            return iface;
        }
    }
    return std::nullopt;
}

NetworkBackendManager NetDiscover::host_manager() const noexcept {
    return host_manager_.load(std::memory_order_acquire);
}

INetDiscoveryService::SubscriptionId NetDiscover::subscribe(
    DiscoveryCallback cb) {
    if (!cb) {
        return 0;
    }
    std::lock_guard<std::mutex> lock(sub_mutex_);
    const SubscriptionId id = next_sub_id_++;
    subscribers_.emplace(id, std::move(cb));
    return id;
}

void NetDiscover::unsubscribe(SubscriptionId id) {
    if (id == 0u) {
        return;
    }
    std::lock_guard<std::mutex> lock(sub_mutex_);
    subscribers_.erase(id);
}

void NetDiscover::handle_platform_event(
    const platform::NetworkChangeEvent& ev) {
    if (stop_requested_.load(std::memory_order_acquire)) {
        return;
    }
    if (!initial_emitted_.load(std::memory_order_acquire) &&
        std::this_thread::get_id() != start_thread_id_) {
        std::unique_lock<std::mutex> lk(wake_mutex_);
        wake_cv_.wait(lk, [this]() {
            return initial_emitted_.load(std::memory_order_acquire) ||
                   stop_requested_.load(std::memory_order_acquire);
        });
        if (stop_requested_.load(std::memory_order_acquire)) {
            return;
        }
    }

    std::optional<DiscoveryEventKind> hint_kind;
    switch (ev.kind) {
        case platform::NetworkEventKind::LinkAdded:
            hint_kind = DiscoveryEventKind::InterfaceAdded;
            break;
        case platform::NetworkEventKind::LinkUpdated:
            hint_kind = DiscoveryEventKind::InterfaceUpdated;
            break;
        case platform::NetworkEventKind::LinkRemoved:
            hint_kind = DiscoveryEventKind::InterfaceRemoved;
            break;
        case platform::NetworkEventKind::AddressChanged:
            hint_kind = DiscoveryEventKind::AddressChanged;
            break;
        case platform::NetworkEventKind::RouteChanged:
            hint_kind = DiscoveryEventKind::RouteChanged;
            break;
        case platform::NetworkEventKind::Resync:
            hint_kind = std::nullopt;
            break;
    }

    const auto mgr = host_manager_.load(std::memory_order_acquire);
    std::vector<PendingNotification> notes;

    if (!ev.snapshot.empty()) {
        std::lock_guard<std::mutex> lock(state_mutex_);
        notes = reconcile_snapshot_locked(
            ev.snapshot, mgr, false, hint_kind, ev.native_id);
    } else if (ev.kind == platform::NetworkEventKind::LinkRemoved &&
               !ev.native_id.empty()) {
        std::lock_guard<std::mutex> lock(state_mutex_);
        auto it = interfaces_.find(ev.native_id);
        if (it != interfaces_.end()) {
            DiscoveredInterface removed = it->second;
            interfaces_.erase(it);
            cached_gateways_.erase(removed.platform_info.native_id);
            ++sequence_;
            NetDiscoveryEvent note{};
            note.kind = DiscoveryEventKind::InterfaceRemoved;
            note.native_id = removed.platform_info.native_id;
            note.interface = std::move(removed);
            note.snapshot = build_snapshot_locked();
            note.host_manager = mgr;
            note.sequence = sequence_;
            notes.push_back(PendingNotification{std::move(note)});
        }
    } else if (ev.info.has_value()) {
        std::lock_guard<std::mutex> lock(state_mutex_);
        const auto now = std::chrono::steady_clock::now();
        platform::PlatformInterfaceInfo info = *ev.info;
        if (!options_.include_loopback &&
            info.type == platform::PlatformInterfaceType::Loopback) {
            return;
        }
        const std::string key =
            !info.native_id.empty() ? info.native_id : info.name;
        if (key.empty()) {
            return;
        }
        apply_gateway_cache_locked(key, info);
        const config::InterfacePolicyConfig policy =
            find_interface_policy(cached_config_, info);

        DiscoveredInterface updated{};
        updated.platform_info = info;
        updated.policy = policy;
        updated.effective_fwmark = resolve_effective_fwmark(info, policy);
        updated.effective_table_id = resolve_effective_table_id(info, policy);
        updated.is_eligible_wan = is_interface_eligible_wan(info, policy);
        updated.manager_info = inspect_interface_manager(info, mgr);
        updated.last_updated = now;

        auto it = interfaces_.find(key);
        DiscoveryEventKind resolved_kind = DiscoveryEventKind::InterfaceUpdated;
        if (it == interfaces_.end()) {
            updated.first_seen = now;
            interfaces_.emplace(key, updated);
            resolved_kind = DiscoveryEventKind::InterfaceAdded;
        } else {
            updated.first_seen = it->second.first_seen;
            if (hint_kind.has_value()) {
                resolved_kind = *hint_kind;
            } else if (addresses_changed(it->second.platform_info, info)) {
                resolved_kind = DiscoveryEventKind::AddressChanged;
            } else if (routes_changed(it->second.platform_info, info)) {
                resolved_kind = DiscoveryEventKind::RouteChanged;
            }
            it->second = updated;
        }

        ++sequence_;
        NetDiscoveryEvent note{};
        note.kind = resolved_kind;
        note.native_id = key;
        note.interface = std::move(updated);
        note.snapshot = build_snapshot_locked();
        note.host_manager = mgr;
        note.sequence = sequence_;
        notes.push_back(PendingNotification{std::move(note)});
    } else if (platform_discovery_) {
        auto enum_res = platform_discovery_->enumerate_interfaces();
        if (enum_res) {
            std::lock_guard<std::mutex> lock(state_mutex_);
            notes = reconcile_snapshot_locked(
                enum_res.value(), mgr, false, hint_kind, ev.native_id);
        }
    }

    emit_notifications(notes);
}

void NetDiscover::handle_config_event(const config::ConfigChangeEvent& ev) {
    std::vector<PendingNotification> notes;
    const auto mgr = host_manager_.load(std::memory_order_acquire);

    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (ev.generation <= last_seen_config_gen_) {
            return;
        }
        last_seen_config_gen_ = ev.generation;
        cached_config_ = ev.config;

        const auto now = std::chrono::steady_clock::now();
        for (auto& [key, entry] : interfaces_) {
            const config::InterfacePolicyConfig next_policy =
                find_interface_policy(cached_config_, entry.platform_info);
            const uint32_t next_mark =
                resolve_effective_fwmark(entry.platform_info, next_policy);
            const common::RouteTableId next_table =
                resolve_effective_table_id(entry.platform_info, next_policy);
            const bool next_eligible =
                is_interface_eligible_wan(entry.platform_info, next_policy);

            if (entry.policy != next_policy ||
                entry.effective_fwmark != next_mark ||
                entry.effective_table_id != next_table ||
                entry.is_eligible_wan != next_eligible) {
                entry.policy = next_policy;
                entry.effective_fwmark = next_mark;
                entry.effective_table_id = next_table;
                entry.is_eligible_wan = next_eligible;
                entry.last_updated = now;

                ++sequence_;
                NetDiscoveryEvent note{};
                note.kind = DiscoveryEventKind::PolicyUpdated;
                note.native_id = key;
                note.interface = entry;
                note.host_manager = mgr;
                note.sequence = sequence_;
                notes.push_back(PendingNotification{std::move(note)});
            }
        }
        if (!notes.empty()) {
            const auto snap = build_snapshot_locked();
            for (auto& n : notes) {
                n.event.snapshot = snap;
            }
        }
    }

    emit_notifications(notes);
}

void NetDiscover::poll_loop() {
    while (!stop_requested_.load(std::memory_order_acquire)) {
        {
            std::unique_lock<std::mutex> lk(wake_mutex_);
            wake_cv_.wait_for(
                lk, std::chrono::milliseconds(options_.poll_interval_ms),
                [this]() {
                    return stop_requested_.load(std::memory_order_acquire);
                });
        }
        if (stop_requested_.load(std::memory_order_acquire)) {
            break;
        }
        (void)refresh();
    }
}

NetDiscover::HostManagerDetection NetDiscover::detect_host_manager_state() const {
    HostManagerDetection result{};
#if defined(__linux__)
    bool nm_active = false;
    bool networkd_active = false;
    bool systemctl_blocked = false;
    const bool invalid_dbus = has_invalid_dbus_env();

    if (cmd_runner_ && !invalid_dbus) {
        const auto timeout = std::chrono::milliseconds(300);
        const auto nm_res = cmd_runner_->run(
            {"systemctl", "is-active", "NetworkManager"}, timeout);
        if (nm_res) {
            nm_active = is_systemd_active_stdout(nm_res.value());
            if (!nm_active && has_dbus_or_permission_failure(nm_res.value())) {
                systemctl_blocked = true;
            }
        }
        const auto sd_res = cmd_runner_->run(
            {"systemctl", "is-active", "systemd-networkd"}, timeout);
        if (sd_res) {
            networkd_active = is_systemd_active_stdout(sd_res.value());
            if (!networkd_active &&
                has_dbus_or_permission_failure(sd_res.value())) {
                systemctl_blocked = true;
            }
        }
    }

    // Only inspect /run markers if D-Bus / systemctl was not explicitly blocked
    // or unreachable (e.g., invalid DBUS_SYSTEM_BUS_ADDRESS or unprivileged userns).
    if (!nm_active && !networkd_active && !invalid_dbus && !systemctl_blocked) {
        std::error_code ec;
        if (std::filesystem::exists("/run/NetworkManager/NetworkManager.pid",
                                    ec)) {
            nm_active = true;
        }
        if (std::filesystem::exists("/run/systemd/netif/state", ec)) {
            const auto kv = parse_kv_file("/run/systemd/netif/state");
            if (kv.find("OPER_STATE") != kv.end() ||
                kv.find("ONLINE_STATE") != kv.end()) {
                networkd_active = true;
            }
        }
    }

    if (networkd_active && cmd_runner_ && !invalid_dbus) {
        // Verify we share systemd-networkd's network namespace so host
        // /run/systemd/netif/links/<ifindex> files never mislabel netns links.
        const auto nc_res = cmd_runner_->run(
            {"networkctl", "status", "--no-pager"},
            std::chrono::milliseconds(300));
        result.networkd_same_netns =
            (nc_res.has_value() && nc_res.value().exit_code == 0);
    }

    if (nm_active && networkd_active) {
        result.manager = NetworkBackendManager::Both;
    } else if (nm_active) {
        result.manager = NetworkBackendManager::NetworkManager;
    } else if (networkd_active) {
        result.manager = NetworkBackendManager::SystemdNetworkd;
    } else if (invalid_dbus || systemctl_blocked) {
        result.manager = NetworkBackendManager::Unknown;
    } else {
        result.manager = NetworkBackendManager::Unmanaged;
    }
#else
    result.manager = NetworkBackendManager::OsNative;
#endif
    return result;
}

InterfaceManagerInfo NetDiscover::inspect_interface_manager(
    const platform::PlatformInterfaceInfo& info,
    NetworkBackendManager host_mgr) const {
    InterfaceManagerInfo mgr_info{};
    mgr_info.host_manager = host_mgr;

#if defined(__linux__)
    if (host_mgr == NetworkBackendManager::Unknown ||
        host_mgr == NetworkBackendManager::Unmanaged) {
        mgr_info.state_detail = "unmanaged";
        return mgr_info;
    }

    std::error_code ec;
    if ((host_mgr == NetworkBackendManager::SystemdNetworkd ||
         host_mgr == NetworkBackendManager::Both) &&
        info.ifindex > 0u &&
        networkd_same_netns_.load(std::memory_order_acquire) &&
        !options_.systemd_netif_links_dir.empty()) {
        const std::filesystem::path sd_link =
            std::filesystem::path(options_.systemd_netif_links_dir) /
            std::to_string(info.ifindex);
        if (std::filesystem::exists(sd_link, ec)) {
            const auto kv = parse_kv_file(sd_link);
            // systemd-networkd /run/systemd/netif/links/<ifindex> files do not
            // include IFNAME on modern systemd; if IFNAME is present, still
            // verify it, and require a managed ADMIN_STATE (not "unmanaged").
            const auto ifname_it = kv.find("IFNAME");
            const bool ifname_ok =
                (ifname_it == kv.end() || ifname_it->second.empty() ||
                 ifname_it->second == info.name);
            const auto ad_it = kv.find("ADMIN_STATE");
            if (ifname_ok && ad_it != kv.end() &&
                is_networkd_managed_admin_state(ad_it->second)) {
                mgr_info.managed_by_networkd = true;
                if (const auto op_it = kv.find("OPER_STATE");
                    op_it != kv.end() && !op_it->second.empty()) {
                    mgr_info.state_detail = op_it->second;
                } else {
                    mgr_info.state_detail = ad_it->second;
                }
            }
        }
    }

    if ((host_mgr == NetworkBackendManager::NetworkManager ||
         host_mgr == NetworkBackendManager::Both) &&
        info.ifindex > 0u && !options_.nm_devices_dir.empty()) {
        const std::filesystem::path nm_dev =
            std::filesystem::path(options_.nm_devices_dir) /
            std::to_string(info.ifindex);
        if (std::filesystem::exists(nm_dev, ec)) {
            const auto kv = parse_kv_file(nm_dev);
            const auto managed_it = kv.find("managed");
            if (managed_it != kv.end() &&
                to_lower_copy(managed_it->second) == "true") {
                bool validated = false;
                bool conflict = false;

                if (const auto ip_it = kv.find("dhcp4.ip_address");
                    ip_it != kv.end() && !ip_it->second.empty()) {
                    if (info_has_ipv4(info, ip_it->second)) {
                        validated = true;
                    } else {
                        conflict = true;
                    }
                }
                if (const auto cid_it = kv.find("dhcp4.dhcp_client_identifier");
                    cid_it != kv.end() && !cid_it->second.empty() &&
                    !info.mac_addr.empty()) {
                    if (mac_matches_suffix(info.mac_addr, cid_it->second)) {
                        validated = true;
                    } else {
                        conflict = true;
                    }
                }
                if (const auto hw_it = kv.find("perm-hw-addr-fake");
                    hw_it != kv.end() && !hw_it->second.empty() &&
                    hw_it->second != "00:00:00:00:00:00" &&
                    !info.mac_addr.empty()) {
                    if (to_lower_copy(hw_it->second) ==
                        to_lower_copy(info.mac_addr)) {
                        validated = true;
                    } else {
                        conflict = true;
                    }
                }

                // Never trust unvalidated NM device files for Virtual/Loopback
                // interfaces (avoids host /run leaking into unshare -Urmn).
                if (!conflict &&
                    (validated ||
                     (info.type != platform::PlatformInterfaceType::Virtual &&
                      info.type !=
                          platform::PlatformInterfaceType::Loopback))) {
                    mgr_info.managed_by_nm = true;
                    if (mgr_info.state_detail.empty()) {
                        mgr_info.state_detail = "managed";
                    }
                }
            }
        }
    }

    if (!mgr_info.managed_by_nm && !mgr_info.managed_by_networkd &&
        mgr_info.state_detail.empty()) {
        mgr_info.state_detail = "unmanaged";
    }
#else
    mgr_info.state_detail = "os-native";
#endif
    return mgr_info;
}

void NetDiscover::apply_gateway_cache_locked(
    const std::string& key,
    platform::PlatformInterfaceInfo& info) {
    if (key.empty()) {
        return;
    }

    auto cache_it = cached_gateways_.find(key);
    CachedInterfaceGateways cache_entry =
        (cache_it != cached_gateways_.end()) ? cache_it->second
                                             : CachedInterfaceGateways{};

    // --- IPv4 gateway cache ---
    if (info.gateway_v4.has_value() && !info.gateway_v4->empty()) {
        const auto gw_bytes = parse_ipv4_bytes(*info.gateway_v4);
        std::optional<CachedV4Gateway> matched_v4;
        if (gw_bytes.has_value()) {
            // Prefer < /32 subnet match first, then fall back to /32 (gw, addr).
            for (const auto& p : info.ipv4_addrs) {
                if (p.prefix_len == 0u || p.prefix_len >= 32u) {
                    continue;
                }
                const auto addr_bytes = parse_ipv4_bytes(p.address);
                if (addr_bytes.has_value() &&
                    same_subnet_bytes(*addr_bytes, *gw_bytes, p.prefix_len)) {
                    matched_v4 =
                        CachedV4Gateway{*info.gateway_v4, p.address, p.prefix_len};
                    break;
                }
            }
            if (!matched_v4.has_value()) {
                for (const auto& p : info.ipv4_addrs) {
                    if (p.prefix_len != 32u) {
                        continue;
                    }
                    const auto addr_bytes = parse_ipv4_bytes(p.address);
                    if (addr_bytes.has_value()) {
                        matched_v4 = CachedV4Gateway{*info.gateway_v4, p.address,
                                                     p.prefix_len};
                        break;
                    }
                }
            }
        }
        if (matched_v4.has_value()) {
            cache_entry.v4 = std::move(matched_v4);
        } else if (!info.ipv4_addrs.empty() || !gw_bytes.has_value() ||
                   (cache_entry.v4.has_value() &&
                    cache_entry.v4->gateway != *info.gateway_v4)) {
            cache_entry.v4.reset();
        }
    } else if (!info.ipv4_addrs.empty() && cache_entry.v4.has_value()) {
        const auto cached_gw = parse_ipv4_bytes(cache_entry.v4->gateway);
        const auto cached_addr = parse_ipv4_bytes(cache_entry.v4->addr);
        bool restored = false;
        if (cached_gw.has_value() && cached_addr.has_value()) {
            for (const auto& p : info.ipv4_addrs) {
                const auto cur_addr = parse_ipv4_bytes(p.address);
                if (!cur_addr.has_value() || p.prefix_len == 0u ||
                    p.prefix_len > 32u) {
                    continue;
                }
                if (cache_entry.v4->prefix_len == 32u) {
                    if (p.prefix_len == 32u && *cur_addr == *cached_addr) {
                        restored = true;
                        break;
                    }
                } else if (p.prefix_len < 32u &&
                           same_subnet_bytes(*cur_addr, *cached_gw,
                                             p.prefix_len) &&
                           same_subnet_bytes(*cur_addr, *cached_addr,
                                             cache_entry.v4->prefix_len)) {
                    restored = true;
                    break;
                }
            }
        }
        if (restored) {
            info.gateway_v4 = cache_entry.v4->gateway;
        } else {
            cache_entry.v4.reset();
        }
    }

    // --- IPv6 gateway cache ---
    struct ParsedV6Prefix {
        std::array<uint8_t, 16> bytes{};
        std::string addr{};
        uint8_t prefix_len = 0;
    };
    std::vector<ParsedV6Prefix> non_ll_prefixes;
    bool has_ll_addr = false;
    for (const auto& p : info.ipv6_addrs) {
        const auto addr_bytes = parse_ipv6_bytes(p.address);
        if (!addr_bytes.has_value() || p.prefix_len == 0u ||
            p.prefix_len > 128u) {
            continue;
        }
        if (is_ipv6_link_local(*addr_bytes)) {
            has_ll_addr = true;
        } else if (is_ipv6_non_link_local_unicast(*addr_bytes)) {
            non_ll_prefixes.push_back(
                ParsedV6Prefix{*addr_bytes, p.address, p.prefix_len});
        }
    }

    if (info.gateway_v6.has_value() && !info.gateway_v6->empty()) {
        const auto gw_bytes = parse_ipv6_bytes(*info.gateway_v6);
        if (!gw_bytes.has_value()) {
            cache_entry.v6.reset();
        } else if (is_ipv6_link_local(*gw_bytes)) {
            CachedV6Gateway next_v6{};
            next_v6.gateway = *info.gateway_v6;
            next_v6.is_link_local = true;
            for (const auto& np : non_ll_prefixes) {
                next_v6.associated_prefixes.push_back(
                    CachedV6Prefix{np.addr, np.prefix_len});
            }
            cache_entry.v6 = std::move(next_v6);
        } else if (is_ipv6_non_link_local_unicast(*gw_bytes)) {
            CachedV6Gateway next_v6{};
            next_v6.gateway = *info.gateway_v6;
            next_v6.is_link_local = false;
            for (const auto& np : non_ll_prefixes) {
                if (np.prefix_len < 128u &&
                    same_subnet_bytes(np.bytes, *gw_bytes, np.prefix_len)) {
                    next_v6.associated_prefixes.push_back(
                        CachedV6Prefix{np.addr, np.prefix_len});
                }
            }
            if (next_v6.associated_prefixes.empty()) {
                for (const auto& np : non_ll_prefixes) {
                    if (np.prefix_len == 128u) {
                        next_v6.associated_prefixes.push_back(
                            CachedV6Prefix{np.addr, np.prefix_len});
                    }
                }
            }
            if (!next_v6.associated_prefixes.empty()) {
                cache_entry.v6 = std::move(next_v6);
            } else if (!non_ll_prefixes.empty() ||
                       (cache_entry.v6.has_value() &&
                        cache_entry.v6->gateway != *info.gateway_v6)) {
                cache_entry.v6.reset();
            }
        } else {
            cache_entry.v6.reset();
        }
    } else if (!info.ipv6_addrs.empty() && cache_entry.v6.has_value()) {
        if (cache_entry.v6->is_link_local) {
            if (!cache_entry.v6->associated_prefixes.empty()) {
                if (!non_ll_prefixes.empty()) {
                    bool matched = false;
                    for (const auto& cur : non_ll_prefixes) {
                        for (const auto& cached_p :
                             cache_entry.v6->associated_prefixes) {
                            const auto cached_bytes =
                                parse_ipv6_bytes(cached_p.addr);
                            if (!cached_bytes.has_value()) {
                                continue;
                            }
                            if (cached_p.prefix_len == 128u) {
                                if (cur.prefix_len == 128u &&
                                    cur.bytes == *cached_bytes) {
                                    matched = true;
                                    break;
                                }
                            } else if (cur.prefix_len < 128u &&
                                       same_subnet_bytes(cur.bytes,
                                                         *cached_bytes,
                                                         cur.prefix_len) &&
                                       same_subnet_bytes(cur.bytes,
                                                         *cached_bytes,
                                                         cached_p.prefix_len)) {
                                matched = true;
                                break;
                            }
                        }
                        if (matched) {
                            break;
                        }
                    }
                    if (matched) {
                        info.gateway_v6 = cache_entry.v6->gateway;
                    } else {
                        cache_entry.v6.reset();
                    }
                }
            } else {
                if (non_ll_prefixes.empty() && has_ll_addr) {
                    info.gateway_v6 = cache_entry.v6->gateway;
                } else if (!non_ll_prefixes.empty()) {
                    cache_entry.v6.reset();
                }
            }
        } else {
            const auto cached_gw = parse_ipv6_bytes(cache_entry.v6->gateway);
            if (!non_ll_prefixes.empty()) {
                bool matched = false;
                if (cached_gw.has_value()) {
                    for (const auto& cur : non_ll_prefixes) {
                        for (const auto& cached_p :
                             cache_entry.v6->associated_prefixes) {
                            const auto cached_bytes =
                                parse_ipv6_bytes(cached_p.addr);
                            if (!cached_bytes.has_value()) {
                                continue;
                            }
                            if (cached_p.prefix_len == 128u) {
                                if (cur.prefix_len == 128u &&
                                    cur.bytes == *cached_bytes) {
                                    matched = true;
                                    break;
                                }
                            } else if (cur.prefix_len < 128u &&
                                       same_subnet_bytes(cur.bytes, *cached_gw,
                                                         cur.prefix_len) &&
                                       same_subnet_bytes(cur.bytes,
                                                         *cached_bytes,
                                                         cached_p.prefix_len)) {
                                matched = true;
                                break;
                            }
                        }
                        if (matched) {
                            break;
                        }
                    }
                }
                if (matched) {
                    info.gateway_v6 = cache_entry.v6->gateway;
                } else {
                    cache_entry.v6.reset();
                }
            }
        }
    }

    if (cache_entry.v4.has_value() || cache_entry.v6.has_value()) {
        cached_gateways_[key] = std::move(cache_entry);
    } else if (cache_it != cached_gateways_.end()) {
        cached_gateways_.erase(cache_it);
    }
}

std::vector<NetDiscover::PendingNotification>
NetDiscover::reconcile_snapshot_locked(
    const std::vector<platform::PlatformInterfaceInfo>& raw_interfaces,
    NetworkBackendManager host_mgr,
    bool is_initial_sync,
    std::optional<DiscoveryEventKind> hint_kind,
    std::string_view hint_native_id) {
    std::vector<PendingNotification> notes;
    const auto now = std::chrono::steady_clock::now();

    std::map<std::string, DiscoveredInterface> next_map;
    std::vector<std::pair<DiscoveryEventKind, std::string>> changes;

    for (const auto& raw_info : raw_interfaces) {
        if (!options_.include_loopback &&
            raw_info.type == platform::PlatformInterfaceType::Loopback) {
            continue;
        }
        const std::string key =
            !raw_info.native_id.empty() ? raw_info.native_id : raw_info.name;
        if (key.empty()) {
            continue;
        }

        platform::PlatformInterfaceInfo info = raw_info;
        apply_gateway_cache_locked(key, info);

        const config::InterfacePolicyConfig policy =
            find_interface_policy(cached_config_, info);

        DiscoveredInterface entry{};
        entry.platform_info = info;
        entry.policy = policy;
        entry.effective_fwmark = resolve_effective_fwmark(info, policy);
        entry.effective_table_id = resolve_effective_table_id(info, policy);
        entry.is_eligible_wan = is_interface_eligible_wan(info, policy);
        entry.manager_info = inspect_interface_manager(info, host_mgr);
        entry.last_updated = now;

        const auto old_it = interfaces_.find(key);
        if (old_it == interfaces_.end()) {
            entry.first_seen = now;
            if (!is_initial_sync) {
                changes.emplace_back(DiscoveryEventKind::InterfaceAdded, key);
            }
        } else {
            entry.first_seen = old_it->second.first_seen;
            const bool info_changed =
                platform_info_differs(old_it->second.platform_info, info);
            const bool policy_changed =
                old_it->second.policy != policy ||
                old_it->second.effective_fwmark != entry.effective_fwmark ||
                old_it->second.effective_table_id != entry.effective_table_id ||
                old_it->second.is_eligible_wan != entry.is_eligible_wan;
            if (info_changed) {
                DiscoveryEventKind kind = DiscoveryEventKind::InterfaceUpdated;
                if (addresses_changed(old_it->second.platform_info, info)) {
                    kind = DiscoveryEventKind::AddressChanged;
                } else if (routes_changed(old_it->second.platform_info, info)) {
                    kind = DiscoveryEventKind::RouteChanged;
                } else if (hint_kind.has_value() &&
                           (hint_native_id.empty() ||
                            hint_native_id == key)) {
                    kind = *hint_kind;
                }
                changes.emplace_back(kind, key);
            } else if (policy_changed) {
                changes.emplace_back(DiscoveryEventKind::PolicyUpdated, key);
            } else {
                entry.last_updated = old_it->second.last_updated;
            }
        }
        next_map.emplace(key, std::move(entry));
    }

    std::vector<DiscoveredInterface> removed;
    if (!is_initial_sync) {
        for (const auto& [old_key, old_val] : interfaces_) {
            if (next_map.find(old_key) == next_map.end()) {
                removed.push_back(old_val);
                cached_gateways_.erase(old_key);
            }
        }
    }

    interfaces_ = std::move(next_map);
    const auto snap = build_snapshot_locked();

    if (is_initial_sync) {
        ++sequence_;
        NetDiscoveryEvent note{};
        note.kind = DiscoveryEventKind::InitialSync;
        note.snapshot = snap;
        note.host_manager = host_mgr;
        note.sequence = sequence_;
        notes.push_back(PendingNotification{std::move(note)});
        return notes;
    }

    for (const auto& [kind, key] : changes) {
        ++sequence_;
        NetDiscoveryEvent note{};
        note.kind = kind;
        note.native_id = key;
        if (const auto it = interfaces_.find(key); it != interfaces_.end()) {
            note.interface = it->second;
        }
        note.snapshot = snap;
        note.host_manager = host_mgr;
        note.sequence = sequence_;
        notes.push_back(PendingNotification{std::move(note)});
    }

    for (const auto& rem : removed) {
        ++sequence_;
        NetDiscoveryEvent note{};
        note.kind = DiscoveryEventKind::InterfaceRemoved;
        note.native_id = rem.platform_info.native_id;
        note.interface = rem;
        note.snapshot = snap;
        note.host_manager = host_mgr;
        note.sequence = sequence_;
        notes.push_back(PendingNotification{std::move(note)});
    }

    return notes;
}

std::vector<DiscoveredInterface> NetDiscover::build_snapshot_locked() const {
    std::vector<DiscoveredInterface> out;
    out.reserve(interfaces_.size());
    for (const auto& [key, entry] : interfaces_) {
        (void)key;
        out.push_back(entry);
    }
    return out;
}

void NetDiscover::emit_notifications(
    const std::vector<PendingNotification>& notes) {
    if (notes.empty()) {
        return;
    }

    if (alerts_) {
        for (const auto& n : notes) {
            if (n.event.kind == DiscoveryEventKind::InterfaceAdded) {
                alerts_->push_alert(
                    diag::AlertSeverity::Info, "net_discover",
                    "interface_added", "Discovered network interface",
                    n.event.interface
                        ? n.event.interface->platform_info.name
                        : n.event.native_id);
            } else if (n.event.kind == DiscoveryEventKind::InterfaceRemoved) {
                alerts_->push_alert(
                    diag::AlertSeverity::Warning, "net_discover",
                    "interface_removed", "Network interface removed",
                    n.event.interface
                        ? n.event.interface->platform_info.name
                        : n.event.native_id);
            }
        }
    }

    std::vector<DiscoveryCallback> callbacks;
    {
        std::lock_guard<std::mutex> lock(sub_mutex_);
        callbacks.reserve(subscribers_.size());
        for (const auto& [id, cb] : subscribers_) {
            (void)id;
            if (cb) {
                callbacks.push_back(cb);
            }
        }
    }

    for (const auto& n : notes) {
        for (const auto& cb : callbacks) {
            cb(n.event);
        }
    }
}

}  // namespace jumpup::net_discover
