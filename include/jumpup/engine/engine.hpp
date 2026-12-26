#pragma once

#include "jumpup/bw_meter/bw_meter.hpp"
#include "jumpup/common/types.hpp"
#include "jumpup/config/config_manager.hpp"
#include "jumpup/diag/alerts.hpp"
#include "jumpup/diag/diagnostics.hpp"
#include "jumpup/diag/logger.hpp"
#include "jumpup/health_mon/health_mon.hpp"
#include "jumpup/net_discover/net_discover.hpp"
#include "jumpup/peer_sched/peer_sched.hpp"
#include "jumpup/piece_sched/piece_sched.hpp"
#include "jumpup/piece_sched/piece_sched_lt.hpp"
#include "jumpup/platform/interfaces.hpp"
#include "jumpup/platform/notifications.hpp"
#include "jumpup/platform/types.hpp"
#include "jumpup/recovery_mgr/recovery_mgr.hpp"
#include "jumpup/stats/stats.hpp"
#include "jumpup/verifier/verifier.hpp"
#include "jumpup/verifier/verifier_lt.hpp"
#if defined(__linux__)
#include "jumpup/steer/steer_policy_bridge.hpp"
#endif

#include <libtorrent/info_hash.hpp>
#include <libtorrent/io_context.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/torrent_handle.hpp>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace jumpup::engine {

class JumpUpSessionPlugin;

class DelegatingQuarantineEnforcer final : public verifier::IQuarantineEnforcer {
public:
    DelegatingQuarantineEnforcer() = default;
    ~DelegatingQuarantineEnforcer() override = default;

    DelegatingQuarantineEnforcer(const DelegatingQuarantineEnforcer&) = delete;
    DelegatingQuarantineEnforcer& operator=(const DelegatingQuarantineEnforcer&) = delete;
    DelegatingQuarantineEnforcer(DelegatingQuarantineEnforcer&&) = delete;
    DelegatingQuarantineEnforcer& operator=(DelegatingQuarantineEnforcer&&) = delete;

    void bind(verifier::IQuarantineEnforcer* target) noexcept;
    [[nodiscard]] verifier::IQuarantineEnforcer* target() const noexcept;

    void block_peer_ip(std::string_view remote_ip,
                       std::string_view reason) override;
    void disconnect_peer_ip(std::string_view remote_ip,
                            std::string_view reason) override;

private:
    mutable std::mutex mutex_{};
    verifier::IQuarantineEnforcer* target_ = nullptr;
};

struct TrackerEndpoint {
    std::string ip{};
    uint16_t port = 0;

    auto operator<=>(const TrackerEndpoint&) const = default;
};

class TrackerEndpointSet {
public:
    void add_ip_port(std::string ip, uint16_t port);
    void add_url_or_hostport(std::string_view spec,
                             lt::io_context* resolver_ios = nullptr);
    void replace_bootstrap_nodes(const std::vector<std::string>& specs,
                                 lt::io_context* resolver_ios = nullptr);
    void clear();

    [[nodiscard]] bool contains(std::string_view ip, uint16_t port) const;
    [[nodiscard]] std::size_t size() const;
    [[nodiscard]] std::vector<TrackerEndpoint> entries() const;

private:
    static void parse_and_collect(std::string_view spec,
                                  lt::io_context* resolver_ios,
                                  std::vector<TrackerEndpoint>& out);

    mutable std::shared_mutex mutex_{};
    std::set<TrackerEndpoint> endpoints_{};
    std::set<TrackerEndpoint> bootstrap_endpoints_{};
};

struct StatePathEnv {
    std::optional<std::string> home{};
    std::optional<std::string> xdg_data_home{};
    std::optional<std::string> local_app_data{};
    std::optional<std::string> app_data{};
};

[[nodiscard]] std::optional<std::filesystem::path> resolve_default_state_dir();
[[nodiscard]] std::optional<std::filesystem::path> resolve_default_state_dir(
    const StatePathEnv& env);

inline constexpr uint64_t kDiskCriticalFreeBytes = 64ULL * 1024ULL * 1024ULL;

enum class DiskSpaceState : uint8_t {
    Ok = 0,
    Low = 1,
    Full = 2,
    Unknown = 3
};

struct DiskStatusSnapshot {
    std::string path{};
    uint64_t available_bytes = 0;
    uint64_t total_bytes = 0;
    uint64_t warn_threshold_bytes = 0;
    std::string status = "unknown";  // "ok" | "low" | "full" | "unknown"
    std::string error{};
    DiskSpaceState state = DiskSpaceState::Unknown;

    bool operator==(const DiskStatusSnapshot&) const = default;
};

[[nodiscard]] DiskStatusSnapshot query_disk_status(
    const std::filesystem::path& target_dir,
    uint64_t warn_threshold_bytes);

struct EngineOptions {
    std::chrono::milliseconds alert_poll_interval{50};
    std::chrono::milliseconds stats_poll_interval{500};
    std::chrono::milliseconds endgame_eval_interval{250};
    std::chrono::milliseconds disk_check_interval{2000};
    std::chrono::milliseconds io_sync_timeout{250};
    std::optional<std::filesystem::path> state_dir{};
    std::chrono::milliseconds resume_save_interval{30000};
    std::chrono::milliseconds shutdown_resume_timeout{5000};
    bool enable_upnp = false;
    bool enable_natpmp = false;
    bool enable_lsd = false;
    bool allow_multiple_connections_per_ip = true;
    bool resolve_tracker_hostnames = true;
    bool disable_disk_io = false;
    uint64_t disk_warn_free_bytes = 1073741824ULL;
    bool pause_on_disk_full = true;
    std::string user_agent = "JumpUp/0.1";
    std::string peer_fingerprint = "-JU0100-";
    std::optional<std::string> listen_interfaces_override{};
    std::optional<std::string> outgoing_interfaces_override{};
    bool allow_strict_unmarked = true;
};

struct EngineDependencies {
    std::shared_ptr<config::ConfigManager> config_mgr{};
    net_discover::INetDiscoveryService* net_discover = nullptr;
    health_mon::IHealthMonitor* health_mon = nullptr;
    bw_meter::IBwMeter* bw_meter = nullptr;
    peer_sched::PeerScheduler* peer_sched = nullptr;
    piece_sched::PieceScheduler* piece_sched = nullptr;
    recovery_mgr::RecoveryManager* recovery_mgr = nullptr;
    verifier::Verifier* verifier = nullptr;
    DelegatingQuarantineEnforcer* quarantine_proxy = nullptr;
    platform::IRouteController* route_ctrl = nullptr;
    platform::IAntiLeakController* antileak_ctrl = nullptr;
    platform::ISocketBinder* socket_binder = nullptr;
    diag::Logger* logger = nullptr;
    diag::AlertRingBuffer* alerts = nullptr;
#if defined(__linux__)
    steer::SteerPolicyBridge* steer_bridge = nullptr;
#endif
    std::function<std::optional<uint32_t>()> active_mptcp_fwmark_provider{};
    std::function<std::optional<uint16_t>()> active_mptcp_relay_port_provider{};
    std::function<void(uint64_t sockfd_key,
                       uint16_t client_port,
                       std::string orig_ip,
                       uint16_t orig_port)>
        on_mptcp_redirect_register{};
    std::function<void(uint64_t sockfd_key)> on_mptcp_redirect_close{};
    std::function<void(const platform::DesktopNotification&)> on_desktop_notify{};
    std::function<DiskStatusSnapshot(const std::filesystem::path&, uint64_t)>
        disk_status_probe{};
};

struct TorrentAddResult {
    std::string id{};
    std::string infohash{};
    std::string name{};
    std::string save_dir{};
    bool already_existed = false;

    bool operator==(const TorrentAddResult&) const = default;
};

class TorrentEngine final : public recovery_mgr::EngineControl,
                            public stats::IEngineStatsProvider {
public:
    explicit TorrentEngine(EngineDependencies deps = {},
                           EngineOptions options = {});
    ~TorrentEngine() override;

    TorrentEngine(const TorrentEngine&) = delete;
    TorrentEngine& operator=(const TorrentEngine&) = delete;
    TorrentEngine(TorrentEngine&&) = delete;
    TorrentEngine& operator=(TorrentEngine&&) = delete;

    // Lifecycle (idempotent)
    [[nodiscard]] common::Result<void> start();
    void stop();
    [[nodiscard]] bool is_running() const noexcept;

    // Torrent management
    [[nodiscard]] common::Result<TorrentAddResult> add_torrent_base64(
        std::string_view base64_torrent,
        std::string_view save_dir = {});
    [[nodiscard]] common::Result<TorrentAddResult> add_torrent_bytes(
        const std::vector<char>& torrent_bytes,
        std::string_view save_dir = {});
    [[nodiscard]] common::Result<TorrentAddResult> add_magnet(
        std::string_view magnet_uri,
        std::string_view save_dir = {});

    [[nodiscard]] common::Result<void> pause_torrent(std::string_view id_or_infohash);
    [[nodiscard]] common::Result<void> resume_torrent(std::string_view id_or_infohash);
    [[nodiscard]] common::Result<void> remove_torrent(std::string_view id_or_infohash,
                                                      bool delete_files = false);
    [[nodiscard]] common::Result<void> set_file_priority(
        std::string_view id_or_infohash,
        int32_t file_index,
        int32_t priority);
    [[nodiscard]] common::Result<void> connect_peer(std::string_view id_or_infohash,
                                                    std::string_view ip,
                                                    uint16_t port);

    [[nodiscard]] bool has_torrent(std::string_view id_or_infohash) const;
    [[nodiscard]] std::size_t torrent_count() const;

    // recovery_mgr::EngineControl
    void disconnect_peers_on_wan(
        std::string_view ifname,
        const std::vector<std::string>& local_ips) override;
    void sync_wan_network_policy() override;
    void reannounce_healthy_wans() override;
    void set_all_wans_down_pause(bool paused) override;

    // stats::IEngineStatsProvider
    [[nodiscard]] std::vector<stats::TorrentTelemetrySnapshot>
    torrents_snapshot() const override;
    [[nodiscard]] std::optional<stats::TorrentDetailsSnapshot>
    torrent_details(std::string_view id_or_infohash) const override;
    [[nodiscard]] std::string libtorrent_version() const override;
    [[nodiscard]] std::vector<diag::SocketDiagEntry>
    active_peer_sockets() const override;

    // Inspection & steering
    void apply_general_policy(const config::GeneralConfig& cfg);
    void check_disk_space();
    [[nodiscard]] DiskStatusSnapshot disk_status() const;
    [[nodiscard]] DiskSpaceState disk_space_state() const noexcept;
    [[nodiscard]] bool upnp_enabled() const;
    [[nodiscard]] bool natpmp_enabled() const;
    [[nodiscard]] uint16_t listen_port() const;
    [[nodiscard]] bool is_listening() const;
    [[nodiscard]] uint64_t peer_disconnect_count() const noexcept;
    [[nodiscard]] bool all_wans_down_paused() const noexcept;
    [[nodiscard]] verifier::LtQuarantineEnforcer* quarantine_enforcer() const noexcept;
    [[nodiscard]] const TrackerEndpointSet& tracker_endpoints() const noexcept;
    [[nodiscard]] std::string current_listen_interfaces() const;
    [[nodiscard]] std::string current_outgoing_interfaces() const;

#if defined(__linux__)
    [[nodiscard]] steer::SteerPolicyBridge::PolicyResolver make_steer_resolver();
#endif

private:
    enum class LifecycleState : uint8_t {
        Stopped = 0,
        Running = 1,
        Stopping = 2
    };

    struct TorrentRecord {
        std::string id{};
        lt::info_hash_t info_hashes{};
        std::string name{};
        std::string save_dir{};
        int32_t num_pieces = 0;
        bool user_paused = false;
        bool disk_paused = false;
        bool save_path_missing = false;
        lt::torrent_handle handle{};
        std::string magnet_uri{};
        std::optional<std::chrono::steady_clock::time_point>
            last_finished_notify_at{};
    };

    struct SteeredConnEntry {
        uint64_t sockfd_key = 0;
        std::string remote_ep{};
        std::string wan_ifname{};
    };

    struct EffectiveWanInfo {
        std::string ifname{};
        std::string native_id{};
        uint32_t ifindex = 0;
        uint32_t fwmark = 0;
        common::RouteTableId table_id = 0;
        platform::PlatformInterfaceInfo platform_info{};
        config::InterfacePolicyConfig policy{};
        common::WanState state = common::WanState::DOWN;
        bool is_eligible_wan = false;
        bool metered_cap_reached = false;
        bool active = false;
        bool schedulable = false;
        double score = 0.0;
    };

    struct ComputedPolicy {
        config::JumpUpConfig config{};
        std::vector<EffectiveWanInfo> wans{};
        std::string listen_interfaces{};
        std::string outgoing_interfaces{};
        bool enable_incoming_tcp = true;
        bool enable_incoming_utp = true;
        bool enable_outgoing_tcp = true;
        bool enable_outgoing_utp = true;
        bool enable_dht = true;
        std::vector<std::string> dht_bootstrap_nodes{};
        std::map<std::string, std::string> ip_to_wan{};
        std::map<std::string, uint32_t> wan_to_fwmark{};
    };

    using WorkGuard = lt::executor_work_guard<lt::io_context::executor_type>;

    [[nodiscard]] stats::TorrentTelemetrySnapshot build_torrent_summary(
        const TorrentRecord& rec,
        const lt::torrent_status& st,
        const std::vector<lt::peer_info>& peers,
        bool global_paused) const;

    [[nodiscard]] ComputedPolicy compute_network_policy() const;
#if defined(__linux__)
    static void update_steer_wan_bindings(steer::SteerPolicyBridge* bridge,
                                          const ComputedPolicy& pol);
#endif
    [[nodiscard]] std::string format_wan_listen_endpoints(
        const EffectiveWanInfo& wan,
        uint16_t port) const;
    [[nodiscard]] std::vector<std::string> format_wan_outgoing_endpoints(
        const EffectiveWanInfo& wan) const;

    [[nodiscard]] std::string resolve_wan_for_endpoints(
        const lt::tcp::endpoint& local,
        const lt::tcp::endpoint& remote) const;
    void cache_peer_wan(std::string_view remote_ep, std::string_view wan_ifname);
    [[nodiscard]] std::optional<std::pair<uint64_t, std::string>>
    claim_steered_connection(std::string_view remote_ep);

    [[nodiscard]] std::string find_torrent_key_locked(
        std::string_view id_or_infohash) const;
    [[nodiscard]] std::string find_duplicate_torrent_locked(
        const std::string& canonical_id,
        const lt::info_hash_t& ih) const;
    void populate_tracker_endpoints_from_handle(const lt::torrent_handle& th);
    void populate_tracker_endpoints_literal_and_spec(
        const std::vector<std::string>& trackers,
        const std::vector<std::pair<std::string, int>>& dht_nodes,
        const std::vector<std::string>& handle_trackers,
        lt::io_context* resolver_ios,
        bool skip_literal_dht = false);

    [[nodiscard]] bool persistence_enabled() const noexcept;
    [[nodiscard]] std::filesystem::path torrent_state_path(
        std::string_view canonical_id,
        std::string_view ext) const;
    void write_meta_locked(const TorrentRecord& rec);
    void remove_state_files_locked(std::string_view canonical_id);
    void request_save_resume_data(const lt::torrent_handle& th,
                                  lt::resume_data_flags_t flags);
    void flush_resume_state_on_shutdown();
    void restore_persisted_torrents();
    void reconcile_missing_save_dirs();
    void resume_handle_and_announce(const lt::torrent_handle& th,
                                    bool force_announce = true);
    void enqueue_tracker_hostname_resolution(
        std::vector<std::string> trackers,
        std::vector<std::pair<std::string, int>> dht_nodes,
        std::vector<std::string> handle_trackers);
    void dns_loop();
    void pump_loop();
    void run_disk_check_internal(bool force_enospc = false,
                                 const std::filesystem::path& enospc_dir = {});
    void pause_downloading_torrents_for_disk_full();
    void handle_disk_enospc_alert(const std::string& tid,
                                  const std::filesystem::path& alert_path);

    EngineDependencies deps_;
    EngineOptions options_;

    // Lock acquisition order (strictly acyclic; never invert):
    //   1. lifecycle_mutex_
    //   2. api_mutex_ (shared for API/EngineControl/stats calls; unique in stop())
    //   3. sync_mutex_ (serializes sync_wan_network_policy())
    //      -> policy_mutex_ (leaf)
    //   4. torrent_op_mutex_ (serializes add/remove/pause/resume/set_all_wans_down_pause)
    //      -> state_io_mutex_ (serializes state_dir file writes/deletes)
    //      -> torrents_mutex_ (leaf)
    //   Leaf mutexes (never acquire any other engine mutex while held):
    //     pump_mutex_, torrents_mutex_, policy_mutex_, peer_wan_mutex_, steered_mutex_
    std::atomic<LifecycleState> lifecycle_state_{LifecycleState::Stopped};
    mutable std::mutex lifecycle_mutex_{};
    mutable std::shared_mutex api_mutex_{};
    mutable std::mutex sync_mutex_{};
    mutable std::mutex disk_op_mutex_{};
    mutable std::mutex torrent_op_mutex_{};
    mutable std::mutex state_io_mutex_{};

    std::unique_ptr<lt::io_context> io_ctx_{};
    std::unique_ptr<WorkGuard> work_guard_{};
    std::thread io_thread_{};

    std::unique_ptr<lt::session> ses_{};
    std::shared_ptr<JumpUpSessionPlugin> session_plugin_{};
    std::unique_ptr<verifier::LtVerifierAlertBridge> alert_bridge_{};
    std::unique_ptr<verifier::LtQuarantineEnforcer> quarantine_enforcer_{};

    config::ConfigManager::SubscriptionId config_sub_id_ = 0;
    net_discover::INetDiscoveryService::SubscriptionId discover_sub_id_ = 0;

    std::mutex pump_mutex_{};
    std::condition_variable pump_cv_{};
    std::condition_variable resume_cv_{};
    bool stop_requested_ = false;
    bool alert_pending_ = false;
    std::size_t pending_resume_saves_ = 0;
    bool shutting_down_resume_ = false;
    std::thread pump_thread_{};

    struct PendingTrackerDns {
        std::vector<std::string> trackers{};
        std::vector<std::pair<std::string, int>> dht_nodes{};
        std::vector<std::string> handle_trackers{};
    };
    std::mutex dns_mutex_{};
    std::condition_variable dns_cv_{};
    bool dns_stop_requested_ = false;
    std::deque<PendingTrackerDns> pending_tracker_dns_{};
    std::thread dns_thread_{};

    std::atomic<bool> all_wans_down_paused_{false};
    std::atomic<bool> warned_strict_unmarked_{false};

    mutable std::mutex torrents_mutex_{};
    std::map<std::string, TorrentRecord> torrents_{};

    mutable std::mutex policy_mutex_{};
    std::string current_listen_interfaces_{};
    std::string current_outgoing_interfaces_{};
    bool applied_incoming_tcp_ = true;
    bool applied_incoming_utp_ = true;
    bool applied_outgoing_tcp_ = true;
    bool applied_outgoing_utp_ = true;
    bool applied_dht_ = true;
    std::vector<std::string> applied_dht_bootstrap_nodes_{};
    int64_t applied_max_dl_bps_ = 0;
    int64_t applied_max_ul_bps_ = 0;
    int32_t applied_max_conns_ = 200;
    int32_t applied_max_conns_per_torrent_ = 50;
    bool applied_enable_pex_ = true;
    bool applied_enable_lsd_ = false;
    bool applied_enable_upnp_ = false;
    bool applied_enable_natpmp_ = false;
    uint64_t effective_disk_warn_bytes_ = 1073741824ULL;
    bool effective_pause_on_disk_full_ = true;
    std::string effective_save_dir_{};
    std::optional<config::GeneralConfig> last_synced_general_{};
    std::map<std::string, std::string> ip_to_wan_{};
    std::map<std::string, uint32_t> wan_to_fwmark_{};
    std::map<std::string, uint32_t> applied_routes_{};

    mutable std::mutex disk_mutex_{};
    DiskSpaceState disk_state_ = DiskSpaceState::Unknown;
    DiskStatusSnapshot last_disk_status_{};
    bool enospc_triggered_ = false;
    std::filesystem::path enospc_path_{};
    std::atomic<bool> disk_full_paused_{false};

    mutable std::shared_mutex peer_wan_mutex_{};
    std::map<std::string, std::string> peer_wan_cache_{};

    mutable std::mutex steered_mutex_{};
    std::deque<SteeredConnEntry> pending_steered_connects_{};

    TrackerEndpointSet tracker_endpoints_{};
};

}  // namespace jumpup::engine
