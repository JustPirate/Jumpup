#include "jumpup/engine/engine.hpp"
#include "session_plugin.hpp"

#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/alert_types.hpp>
#include <libtorrent/announce_entry.hpp>
#include <libtorrent/disabled_disk_io.hpp>
#include <libtorrent/error_code.hpp>
#include <libtorrent/load_torrent.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/peer_info.hpp>
#include <libtorrent/session_params.hpp>
#include <libtorrent/settings_pack.hpp>
#include <libtorrent/socket.hpp>
#include <libtorrent/torrent_flags.hpp>
#include <libtorrent/torrent_info.hpp>
#include <libtorrent/torrent_status.hpp>
#include <libtorrent/version.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <filesystem>
#include <future>
#include <sstream>
#include <tuple>
#include <utility>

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

bool is_usable_ipv4(std::string_view ip_str, std::string& out_norm) {
    lt::error_code ec;
    const lt::address addr = lt::make_address(std::string(ip_str), ec);
    if (ec || !addr.is_v4() || addr.is_unspecified()) {
        return false;
    }
    out_norm = addr.to_string();
    return true;
}

bool is_usable_ipv6(std::string_view ip_str, std::string& out_norm) {
    std::string raw(ip_str);
    const std::size_t pct = raw.find('%');
    if (pct != std::string::npos) {
        raw.resize(pct);
    }
    lt::error_code ec;
    const lt::address addr = lt::make_address(raw, ec);
    if (ec || !addr.is_v6() || addr.is_unspecified() || addr.is_loopback()) {
        return false;
    }
    const auto v6 = addr.to_v6();
    if (v6.is_link_local() || v6.is_loopback() || v6.is_multicast() ||
        v6.is_unspecified()) {
        return false;
    }
    out_norm = v6.to_string();
    return true;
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

}  // namespace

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
    }

    io_ctx_ = std::make_unique<lt::io_context>();
    work_guard_ = std::make_unique<WorkGuard>(lt::make_work_guard(*io_ctx_));
    io_thread_ = std::thread([this]() { io_ctx_->run(); });

    const ComputedPolicy init_pol = compute_network_policy();

    tracker_endpoints_.replace_bootstrap_nodes(
        init_pol.dht_bootstrap_nodes,
        options_.resolve_tracker_hostnames ? io_ctx_.get() : nullptr);

    {
        std::lock_guard<std::mutex> plk(policy_mutex_);
        current_listen_interfaces_ = init_pol.listen_interfaces;
        current_outgoing_interfaces_ = init_pol.outgoing_interfaces;
        applied_incoming_tcp_ = init_pol.enable_incoming_tcp;
        applied_incoming_utp_ = init_pol.enable_incoming_utp;
        applied_outgoing_tcp_ = init_pol.enable_outgoing_tcp;
        applied_outgoing_utp_ = init_pol.enable_outgoing_utp;
        applied_dht_ = init_pol.enable_dht;
        applied_dht_bootstrap_nodes_ = init_pol.dht_bootstrap_nodes;
        ip_to_wan_ = init_pol.ip_to_wan;
        wan_to_fwmark_ = init_pol.wan_to_fwmark;
    }

    lt::settings_pack sp;
    sp.set_str(lt::settings_pack::user_agent, options_.user_agent);
    sp.set_str(lt::settings_pack::peer_fingerprint, options_.peer_fingerprint);
    sp.set_bool(lt::settings_pack::enable_upnp, options_.enable_upnp);
    sp.set_bool(lt::settings_pack::enable_natpmp, options_.enable_natpmp);
    sp.set_bool(lt::settings_pack::enable_lsd, options_.enable_lsd);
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
        lt::alert_category::peer | lt::alert_category::tracker |
        lt::alert_category::connect | lt::alert_category::ip_block |
        lt::alert_category::dht | lt::alert_category::piece_progress |
        lt::alert_category::block_progress;
    sp.set_int(lt::settings_pack::alert_mask,
               static_cast<int>(static_cast<unsigned int>(mask)));

    lt::session_params params(std::move(sp));
    if (options_.disable_disk_io) {
        params.disk_io_constructor = lt::disabled_disk_io_constructor;
    }

    ses_ = std::make_unique<lt::session>(std::move(params), *io_ctx_);

    if (deps_.verifier != nullptr) {
        alert_bridge_ =
            std::make_unique<verifier::LtVerifierAlertBridge>(*deps_.verifier);
    }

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
    ses_->add_extension(session_plugin_);

    auto disconnect_peer_fn = [this](std::string_view remote_ip,
                                     std::string_view) {
        if (lifecycle_state_.load(std::memory_order_acquire) !=
            LifecycleState::Running) {
            return;
        }
        std::string ip_copy(remote_ip);
        if (ip_copy.empty() || !io_ctx_ || !session_plugin_) {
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

    pump_thread_ = std::thread([this]() { pump_loop(); });

    sync_wan_network_policy();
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

    {
        std::lock_guard<std::mutex> lk(pump_mutex_);
        stop_requested_ = true;
    }
    pump_cv_.notify_all();
    if (pump_thread_.joinable()) {
        pump_thread_.join();
    }

    quarantine_enforcer_.reset();

    work_guard_.reset();
    lt::session_proxy proxy;
    if (ses_) {
        proxy = ses_->abort();
        ses_.reset();
    }
    if (io_thread_.joinable()) {
        io_thread_.join();
    }
    proxy = lt::session_proxy{};
    io_ctx_.reset();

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
    }
    tracker_endpoints_.clear();
    all_wans_down_paused_.store(false, std::memory_order_release);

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
    lt::add_torrent_params atp = lt::load_torrent_buffer(
        lt::span<char const>(torrent_bytes.data(), torrent_bytes.size()),
        ec,
        lt::load_torrent_limits{});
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
                       : std::string("./downloads"));
        if (effective_save_dir.empty()) {
            effective_save_dir = "./downloads";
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

        atp.save_path = effective_save_dir;
        atp.flags &= ~lt::torrent_flags::auto_managed;
        const bool global_paused =
            all_wans_down_paused_.load(std::memory_order_acquire);
        if (global_paused) {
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
            if (global_paused) {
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
                                  th,
                              });
        }
    }

    if (options_.resolve_tracker_hostnames && io_ctx_) {
        populate_tracker_endpoints_literal_and_spec(
            trackers, dht_nodes, handle_tracker_urls, io_ctx_.get(), true);
    }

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
                       : std::string("./downloads"));
        if (effective_save_dir.empty()) {
            effective_save_dir = "./downloads";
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

        atp.save_path = effective_save_dir;
        atp.flags &= ~lt::torrent_flags::auto_managed;
        const bool global_paused =
            all_wans_down_paused_.load(std::memory_order_acquire);
        if (global_paused) {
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
            if (global_paused) {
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
                                  th,
                              });
        }
    }

    if (options_.resolve_tracker_hostnames && io_ctx_) {
        populate_tracker_endpoints_literal_and_spec(
            trackers, dht_nodes, handle_tracker_urls, io_ctx_.get(), true);
    }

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
    std::string canonical_id;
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
        canonical_id = rec.id;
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
        deps_.verifier->set_torrent_paused(canonical_id, true);
    }
    return common::Result<void>::ok();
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
    std::string canonical_id;
    lt::torrent_handle th;
    {
        std::lock_guard<std::mutex> tlk(torrents_mutex_);
        const std::string key = find_torrent_key_locked(id_or_infohash);
        if (key.empty()) {
            return common::Result<void>::err(
                ENOENT, "Torrent not found");
        }
        auto& rec = torrents_.at(key);
        rec.user_paused = false;
        canonical_id = rec.id;
        th = rec.handle;
    }

    const bool global_paused =
        all_wans_down_paused_.load(std::memory_order_acquire);
    if (th.is_valid()) {
        try {
            th.unset_flags(lt::torrent_flags::auto_managed);
            if (!global_paused) {
                th.resume();
            }
        } catch (const lt::system_error&) {
        }
    }
    if (deps_.verifier != nullptr) {
        deps_.verifier->set_torrent_paused(canonical_id, global_paused);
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
    if (!is_running() || !io_ctx_ || !session_plugin_) {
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

    if (deps_.peer_sched != nullptr && !ifname_str.empty()) {
        deps_.peer_sched->clear_wan_peers(ifname_str);
    }
}

void TorrentEngine::sync_wan_network_policy() {
    std::shared_lock<std::shared_mutex> api_lock(api_mutex_);
    if (!is_running() || !ses_) {
        return;
    }
    std::lock_guard<std::mutex> sync_lock(sync_mutex_);

    const ComputedPolicy pol = compute_network_policy();

    tracker_endpoints_.replace_bootstrap_nodes(
        pol.dht_bootstrap_nodes,
        options_.resolve_tracker_hostnames ? io_ctx_.get() : nullptr);

#if defined(__linux__)
    if (deps_.steer_bridge != nullptr) {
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
        deps_.steer_bridge->update_wan_bindings(std::move(entries));
    }
#endif

    if (deps_.route_ctrl != nullptr) {
        std::map<std::string, uint32_t> prev_routes;
        {
            std::lock_guard<std::mutex> plk(policy_mutex_);
            prev_routes = applied_routes_;
        }

        std::map<std::string, uint32_t> next_routes;
        for (const auto& w : pol.wans) {
            if (!w.active) {
                continue;
            }
            platform::WanRouteSpec spec{};
            spec.native_id = w.native_id;
            spec.display_name = w.ifname;
            spec.ifindex = w.ifindex;
            if (!w.platform_info.ipv4_addrs.empty()) {
                spec.ipv4_cidr = w.platform_info.ipv4_addrs.front();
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

            std::vector<std::string> warnings;
            const auto res = deps_.route_ctrl->apply_wan_route(spec, &warnings);
            if (!res && deps_.logger != nullptr) {
                deps_.logger->warn(
                    "engine",
                    "apply_wan_route failed for " + w.ifname + ": " +
                        res.error().message);
            }
            next_routes[w.native_id] = w.ifindex;
        }

        for (const auto& [old_id, old_idx] : prev_routes) {
            if (next_routes.find(old_id) == next_routes.end()) {
                const auto res =
                    deps_.route_ctrl->remove_wan_route(old_id, old_idx);
                if (!res && deps_.logger != nullptr) {
                    deps_.logger->warn(
                        "engine",
                        "remove_wan_route failed for " + old_id + ": " +
                            res.error().message);
                }
            }
        }

        std::lock_guard<std::mutex> plk(policy_mutex_);
        applied_routes_ = std::move(next_routes);
    }

    if (deps_.antileak_ctrl != nullptr) {
        platform::AntileakPolicy anti{};
        anti.strict_unmarked = pol.config.general.strict_unmarked;
        anti.block_dns_leaks = pol.config.general.block_dns_leaks;
        for (const auto& w : pol.wans) {
            if (w.active) {
                anti.allowed_wans.push_back(platform::AllowedWanBinding{
                    w.native_id,
                    w.ifname,
                    w.ifindex,
                    w.fwmark,
                });
            } else if (!w.native_id.empty()) {
                anti.denied_native_ids.push_back(w.native_id);
            }
        }
        const auto res = deps_.antileak_ctrl->sync_antileak(anti);
        if (!res && deps_.logger != nullptr) {
            deps_.logger->warn(
                "engine",
                "sync_antileak failed: " + res.error().message);
        }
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
    std::vector<std::string> added_dht_nodes;
    {
        std::lock_guard<std::mutex> plk(policy_mutex_);
        ip_to_wan_ = pol.ip_to_wan;
        wan_to_fwmark_ = pol.wan_to_fwmark;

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
            pol.dht_bootstrap_nodes != applied_dht_bootstrap_nodes_) {
            need_apply = true;
        }

        if (pol.enable_dht) {
            for (const auto& node : pol.dht_bootstrap_nodes) {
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
        applied_dht_bootstrap_nodes_ = pol.dht_bootstrap_nodes;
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
        if (pol.enable_dht && !pol.dht_bootstrap_nodes.empty()) {
            sp.set_str(lt::settings_pack::dht_bootstrap_nodes,
                       join_csv(pol.dht_bootstrap_nodes));
        } else if (!pol.enable_dht) {
            sp.set_str(lt::settings_pack::dht_bootstrap_nodes, "");
        }
        ses_->apply_settings(std::move(sp));
    }

    if (need_reopen) {
        ses_->reopen_network_sockets();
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
    all_wans_down_paused_.store(paused, std::memory_order_release);

    struct Target {
        std::string id;
        lt::torrent_handle handle;
        bool user_paused;
    };
    std::vector<Target> targets;
    {
        std::lock_guard<std::mutex> tlk(torrents_mutex_);
        targets.reserve(torrents_.size());
        for (const auto& [id, rec] : torrents_) {
            (void)id;
            targets.push_back(Target{rec.id, rec.handle, rec.user_paused});
        }
    }

    for (const auto& t : targets) {
        if (t.handle.is_valid()) {
            try {
                t.handle.unset_flags(lt::torrent_flags::auto_managed);
                if (paused) {
                    t.handle.pause();
                } else if (!t.user_paused) {
                    t.handle.resume();
                }
            } catch (const lt::system_error&) {
            }
        }
        if (deps_.verifier != nullptr) {
            deps_.verifier->set_torrent_paused(t.id, paused || t.user_paused);
        }
    }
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

        stats::TorrentTelemetrySnapshot snap{};
        snap.id = rec.id;
        snap.infohash = rec.id;
        snap.name = !st.name.empty() ? st.name : rec.name;
        snap.save_dir = !st.save_path.empty() ? st.save_path : rec.save_dir;
        snap.progress = static_cast<double>(st.progress);

        if (const auto ti = st.torrent_file.lock(); ti && ti->is_valid()) {
            snap.total_bytes = static_cast<uint64_t>(
                std::max<std::int64_t>(0, ti->size_on_disk()));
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

        snap.paused = rec.user_paused || global_paused ||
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
                p.local_endpoint(), p.remote_endpoint());
            if (!wan.empty()) {
                ++snap.peers_by_wan[wan];
                ++mapped_sum;
            }
        }
        snap.active_peers = std::max(mapped_sum, non_connecting_count);
        out.push_back(std::move(snap));
    }

    return out;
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
            if (rec.handle.is_valid()) {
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
            const lt::tcp::endpoint loc = p.local_endpoint();
            const lt::tcp::endpoint rem = p.remote_endpoint();
            entry.local_addr = piece_sched::format_lt_endpoint(loc);
            entry.remote_addr = piece_sched::format_lt_endpoint(rem);
            const std::string wan = resolve_wan_for_endpoints(loc, rem);
            if (!wan.empty()) {
                if (const auto fit = fwmarks.find(wan); fit != fwmarks.end()) {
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
            }
            if (peer_sched_resolver) {
                return peer_sched_resolver(req);
            }
            return std::nullopt;
        }

        if (req.hook != steer::HookKind::Connect) {
            return std::nullopt;
        }

        if (deps_.peer_sched == nullptr) {
            return std::nullopt;
        }

        platform::AddressFamily fam = platform::AddressFamily::Any;
        if (req.family == steer::AddressFamily::IPv4) {
            fam = platform::AddressFamily::IPv4;
        } else if (req.family == steer::AddressFamily::IPv6) {
            fam = platform::AddressFamily::IPv6;
        }

        if (tracker_endpoints_.contains(req.addr_str, req.port)) {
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

        if (!peer_sched_resolver) {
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
    out.enable_outgoing_utp = out.config.general.enable_utp;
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

    if (options_.listen_interfaces_override.has_value()) {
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
    } else if (!active_wans.empty()) {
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
    } else {
        out.listen_interfaces.clear();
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

std::string TorrentEngine::format_wan_listen_endpoints(
    const EffectiveWanInfo& wan,
    uint16_t port) const {
    const std::string port_s = std::to_string(port);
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
        std::string dev;
        if (deps_.socket_binder != nullptr) {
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
        std::string dev;
        if (deps_.socket_binder != nullptr) {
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

void TorrentEngine::pump_loop() {
    auto wan_resolver = [this](const lt::tcp::endpoint& remote,
                               const lt::tcp::endpoint& local) -> std::string {
        return resolve_wan_for_endpoints(local, remote);
    };

    auto last_stats_flush = std::chrono::steady_clock::now();
    auto last_endgame_eval = std::chrono::steady_clock::now();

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

            const bool torrent_tracked = !tid.empty() && has_torrent(tid);

            if (deps_.piece_sched != nullptr && torrent_tracked) {
                (void)piece_sched::process_piece_alert(
                    *deps_.piece_sched, al, tid, wan_resolver);
            }

            if (const auto* pia = lt::alert_cast<lt::piece_info_alert>(al)) {
                if (deps_.piece_sched != nullptr && torrent_tracked &&
                    pia->handle.is_valid()) {
                    try {
                        bool still_tracked = false;
                        int32_t num_pieces = 0;
                        {
                            std::lock_guard<std::mutex> tlk(torrents_mutex_);
                            if (const auto it = torrents_.find(tid);
                                it != torrents_.end()) {
                                still_tracked = true;
                                num_pieces = it->second.num_pieces;
                            }
                        }
                        if (still_tracked) {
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
                            if (num_pieces > 0 && has_torrent(tid)) {
                                (void)piece_sched::evaluate_endgame_from_alert(
                                    *deps_.piece_sched,
                                    tid,
                                    *pia,
                                    num_pieces,
                                    st.num_pieces,
                                    wan_resolver);
                            }
                        }
                    } catch (const lt::system_error&) {
                    }
                }
            } else if (const auto* mra =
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
                    } catch (const lt::system_error&) {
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
            std::vector<lt::torrent_handle> active_handles;
            {
                std::lock_guard<std::mutex> tlk(torrents_mutex_);
                active_handles.reserve(torrents_.size());
                for (const auto& [id, rec] : torrents_) {
                    (void)id;
                    if (!rec.user_paused && rec.handle.is_valid()) {
                        active_handles.push_back(rec.handle);
                    }
                }
            }
            for (const auto& th : active_handles) {
                try {
                    const lt::torrent_status st = th.status({});
                    if (!st.is_finished && !st.is_seeding &&
                        !(st.flags & lt::torrent_flags::paused)) {
                        th.post_download_queue();
                    }
                } catch (const lt::system_error&) {
                }
            }
        }

        if ((now - last_stats_flush) >= options_.stats_poll_interval) {
            last_stats_flush = now;
            if (io_ctx_ && session_plugin_) {
                auto plugin = session_plugin_;
                lt::post(*io_ctx_, [plugin = std::move(plugin)]() {
                    plugin->flush_all_bw_deltas();
                });
            }
        }
    }
}

}  // namespace jumpup::engine
