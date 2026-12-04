#pragma once

#include "jumpup/bw_meter/bw_meter.hpp"
#include "jumpup/common/types.hpp"
#include "jumpup/config/config_manager.hpp"
#include "jumpup/diag/alerts.hpp"
#include "jumpup/diag/diagnostics.hpp"
#include "jumpup/health_mon/health_mon.hpp"
#include "jumpup/net_discover/net_discover.hpp"
#include "jumpup/peer_sched/peer_sched.hpp"
#include "jumpup/piece_sched/piece_sched.hpp"
#include "jumpup/platform/types.hpp"
#include "jumpup/recovery_mgr/recovery_mgr.hpp"
#include "jumpup/verifier/verifier.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <vector>

namespace jumpup::stats {

struct MptcpStatusSnapshot {
    bool supported = false;
    bool enabled = false;
    bool tunnel_active = false;
    std::string vps_host{};
    uint16_t vps_port = 0;
    std::string path_manager = "kernel";
    uint32_t fwmark = 0x2000u;

    bool operator==(const MptcpStatusSnapshot&) const = default;
};

struct GlobalStatusSnapshot {
    std::string platform{};  // "linux", "windows", "macos", "unknown"
    platform::PlatformCapabilities capabilities{};
    uint32_t active_torrents = 0;
    uint32_t total_torrents = 0;
    uint32_t active_peers = 0;
    double dl_rate = 0.0;
    double ul_rate = 0.0;
    uint64_t verified_bytes = 0;
    uint64_t total_rx_bytes = 0;
    uint64_t total_tx_bytes = 0;
    bool all_wans_down_paused = false;
    MptcpStatusSnapshot mptcp{};

    bool operator==(const GlobalStatusSnapshot&) const = default;
};

struct InterfaceTelemetrySnapshot {
    std::string ifname{};
    std::string native_id{};
    uint32_t ifindex = 0;
    platform::PlatformInterfaceType type = platform::PlatformInterfaceType::Unknown;
    std::string mac_addr{};
    std::string gateway_v4{};
    std::string gateway_v6{};
    std::vector<std::string> ipv4_addrs{};
    std::vector<std::string> ipv6_addrs{};
    bool admin_up = false;
    bool carrier_up = false;
    uint32_t mtu = 0;
    bool is_eligible_wan = false;

    bool enabled = true;
    common::WanState state = common::WanState::DOWN;
    double ewma_rtt_ms = 0.0;
    double ewma_jitter_ms = 0.0;
    double ewma_loss = 0.0;
    double stability_score = 1.0;

    double rx_bps = 0.0;
    double tx_bps = 0.0;
    uint64_t total_rx_bytes = 0;
    uint64_t total_tx_bytes = 0;
    uint64_t torrent_rx_bytes = 0;
    uint64_t torrent_tx_bytes = 0;
    double torrent_rx_bps = 0.0;
    double torrent_tx_bps = 0.0;
    double background_rx_bps = 0.0;
    double background_tx_bps = 0.0;
    double ewma_dl_capacity_mbps = 10.0;
    double ewma_ul_capacity_mbps = 10.0;
    double dl_utilization = 0.0;
    double ul_utilization = 0.0;

    bool metered = false;
    uint64_t metered_cap_mb = 0;
    uint64_t metered_limit_bytes = 0;
    uint64_t metered_bytes_used = 0;
    bool metered_cap_reached = false;
    double cost_weight = 1.0;
    uint32_t max_peers = 64;
    uint32_t target_peers = 16;
    bool outbound_only = false;

    uint32_t active_peers = 0;
    uint32_t connecting_peers = 0;
    uint32_t established_peers = 0;
    double score = 0.0;
    double ewma_block_latency_ms = 100.0;

    uint32_t fwmark = 0;
    common::RouteTableId table_id = 0;

    bool operator==(const InterfaceTelemetrySnapshot&) const = default;
};

struct TorrentTelemetrySnapshot {
    std::string id{};
    std::string infohash{};
    std::string name{};
    std::string state{};
    std::string save_dir{};
    double progress = 0.0;
    uint64_t total_bytes = 0;
    uint64_t verified_bytes = 0;
    double dl_rate = 0.0;
    double ul_rate = 0.0;
    uint32_t active_peers = 0;
    std::map<std::string, uint32_t> peers_by_wan{};
    int64_t eta_sec = -1;
    bool paused = false;
    uint64_t hash_fail_count = 0;

    bool operator==(const TorrentTelemetrySnapshot&) const = default;
};

struct TorrentTrackerSnapshot {
    std::string url{};
    int32_t tier = 0;
    std::string status{};
    uint32_t peers = 0;
    int64_t next_announce_sec = -1;
    std::string message{};

    bool operator==(const TorrentTrackerSnapshot&) const = default;
};

struct TorrentPeerSnapshot {
    std::string remote_endpoint{};
    std::string local_endpoint{};
    std::string wan_ifname{};
    std::string client{};
    std::string proto{};  // "tcp" or "utp"
    std::string flags{};
    double dl_rate = 0.0;
    double ul_rate = 0.0;
    double progress = 0.0;

    bool operator==(const TorrentPeerSnapshot&) const = default;
};

struct TorrentFileSnapshot {
    int32_t index = 0;
    std::string path{};
    uint64_t size_bytes = 0;
    double progress = 0.0;
    int32_t priority = 1;  // 0=skip, 1=normal, 4=high, 7=max

    bool operator==(const TorrentFileSnapshot&) const = default;
};

struct TorrentDetailsSnapshot {
    TorrentTelemetrySnapshot summary{};
    std::vector<TorrentTrackerSnapshot> trackers{};
    std::vector<TorrentPeerSnapshot> peers{};
    std::vector<TorrentFileSnapshot> files{};

    bool operator==(const TorrentDetailsSnapshot&) const = default;
};

struct DiagnosticsTelemetrySnapshot {
    diag::DiagnosticSnapshot system{};
    std::string libtorrent_version = "disabled";
    std::vector<std::string> quarantined_ips{};
    std::vector<verifier::PeerStrikeRecord> peer_strikes{};
    std::vector<piece_sched::WanBlockLatencyStats> wan_block_latency{};
    std::vector<recovery_mgr::WanRecoverySnapshot> wan_recovery{};
    std::vector<peer_sched::WanSchedulerSnapshot> scheduler_wans{};
};

struct SystemSnapshot {
    uint64_t sequence = 0;
    std::chrono::system_clock::time_point timestamp{};
    GlobalStatusSnapshot status{};
    std::vector<InterfaceTelemetrySnapshot> interfaces{};
    std::vector<TorrentTelemetrySnapshot> torrents{};
    std::vector<diag::AlertEntry> alerts{};
    MptcpStatusSnapshot mptcp{};
};

class IEngineStatsProvider {
public:
    virtual ~IEngineStatsProvider() = default;

    [[nodiscard]] virtual std::vector<TorrentTelemetrySnapshot>
    torrents_snapshot() const = 0;

    [[nodiscard]] virtual std::string libtorrent_version() const = 0;

    [[nodiscard]] virtual std::vector<diag::SocketDiagEntry>
    active_peer_sockets() const {
        return {};
    }

    [[nodiscard]] virtual std::optional<TorrentDetailsSnapshot>
    torrent_details(std::string_view id_or_infohash) const {
        (void)id_or_infohash;
        return std::nullopt;
    }
};

class IMptcpStatusProvider {
public:
    virtual ~IMptcpStatusProvider() = default;

    [[nodiscard]] virtual MptcpStatusSnapshot mptcp_status() const = 0;
};

struct StatsAggregatorOptions {
    std::size_t alert_limit = 100;
    std::optional<platform::PlatformCapabilities> capabilities_override{};
    std::string engine_unavailable_version = "disabled";
};

struct StatsDependencies {
    std::shared_ptr<config::ConfigManager> config_mgr{};
    net_discover::INetDiscoveryService* net_discover = nullptr;
    health_mon::IHealthMonitor* health_mon = nullptr;
    bw_meter::IBwMeter* bw_meter = nullptr;
    peer_sched::PeerScheduler* peer_sched = nullptr;
    piece_sched::PieceScheduler* piece_sched = nullptr;
    recovery_mgr::RecoveryManager* recovery_mgr = nullptr;
    verifier::Verifier* verifier = nullptr;
    diag::AlertRingBuffer* alerts = nullptr;
    diag::DiagnosticCollector* diag_collector = nullptr;
    IEngineStatsProvider* engine_provider = nullptr;
    IMptcpStatusProvider* mptcp_provider = nullptr;
};

class StatsAggregator {
public:
    explicit StatsAggregator(StatsDependencies deps = {},
                             StatsAggregatorOptions options = {});
    ~StatsAggregator() = default;

    StatsAggregator(const StatsAggregator&) = delete;
    StatsAggregator& operator=(const StatsAggregator&) = delete;
    StatsAggregator(StatsAggregator&&) = delete;
    StatsAggregator& operator=(StatsAggregator&&) = delete;

    void set_engine_provider(IEngineStatsProvider* provider);
    void set_mptcp_provider(IMptcpStatusProvider* provider);

    void tick();

    [[nodiscard]] SystemSnapshot snapshot() const;
    [[nodiscard]] GlobalStatusSnapshot status_snapshot() const;
    [[nodiscard]] std::vector<InterfaceTelemetrySnapshot> interfaces_snapshot() const;
    [[nodiscard]] std::optional<InterfaceTelemetrySnapshot> interface_snapshot(
        std::string_view ifname_or_native_id) const;
    [[nodiscard]] std::vector<TorrentTelemetrySnapshot> torrents_snapshot() const;
    [[nodiscard]] std::optional<TorrentTelemetrySnapshot> torrent_snapshot(
        std::string_view id_or_infohash) const;
    [[nodiscard]] std::optional<TorrentDetailsSnapshot> torrent_details(
        std::string_view id_or_infohash) const;
    [[nodiscard]] std::vector<diag::AlertEntry> alerts_snapshot(
        std::size_t limit = 0) const;
    [[nodiscard]] MptcpStatusSnapshot mptcp_snapshot() const;
    [[nodiscard]] DiagnosticsTelemetrySnapshot diagnostics_snapshot(
        const diag::DiagnosticOptions& opts = {}) const;

private:
    StatsDependencies deps_{};
    StatsAggregatorOptions options_{};

    mutable std::mutex tick_mutex_{};
    mutable std::mutex providers_mutex_{};
    mutable std::shared_mutex snapshot_mutex_{};
    SystemSnapshot current_{};
    uint64_t next_sequence_ = 1;
};

}  // namespace jumpup::stats
