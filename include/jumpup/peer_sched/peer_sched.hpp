#pragma once

#include "jumpup/bw_meter/types.hpp"
#include "jumpup/common/types.hpp"
#include "jumpup/config/config_manager.hpp"
#include "jumpup/diag/logger.hpp"
#include "jumpup/health_mon/types.hpp"
#include "jumpup/net_discover/types.hpp"
#include "jumpup/platform/types.hpp"
#if defined(__linux__)
#include "jumpup/steer/steer_policy_bridge.hpp"
#endif

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace jumpup::peer_sched {

struct PeerTarget {
    std::string dst_ip{};
    uint16_t dst_port = 0;
    platform::AddressFamily family = platform::AddressFamily::Any;
    bool is_tracker_or_dht = false;

    bool operator==(const PeerTarget&) const = default;
};

struct SelectedWan {
    std::string ifname{};
    std::string native_id{};
    uint32_t ifindex = 0;
    uint32_t fwmark = 0;
    std::string bind_ip{};
    std::string ipv4_addr{};
    std::string ipv6_addr{};
    double score = 0.0;
    common::WanState state = common::WanState::DOWN;
    bool is_metered = false;
    bool outbound_only = false;

    bool operator==(const SelectedWan&) const = default;
};

struct WanSchedulerSnapshot {
    std::string ifname{};
    std::string native_id{};
    uint32_t ifindex = 0;
    uint32_t fwmark = 0;
    common::WanState state = common::WanState::DOWN;
    bool enabled = true;
    bool is_eligible_wan = false;
    bool is_metered = false;
    bool metered_cap_reached = false;
    bool outbound_only = false;
    double raw_score = 0.0;
    double score = 0.0;
    double ewma_dl_capacity_mbps = 10.0;
    double ewma_rtt_ms = 0.0;
    double ewma_loss = 0.0;
    double stability_score = 1.0;
    double ul_utilization = 0.0;
    double cost_weight = 1.0;
    uint32_t max_peers = 64;
    uint32_t target_peers = 16;
    uint32_t connecting_peers = 0;
    uint32_t established_peers = 0;
    uint32_t active_peers = 0;

    bool operator==(const WanSchedulerSnapshot&) const = default;
};

struct PeerSchedulerOptions {
    uint64_t rng_seed = 0;
    std::chrono::milliseconds connecting_ttl{30000};
    bool auto_track_steer_connects = true;
    using WarmupFactorProvider = std::function<std::optional<double>(
        std::string_view ifname,
        std::chrono::steady_clock::time_point now)>;
    WarmupFactorProvider warmup_factor_provider{};
};

class PeerScheduler {
public:
    explicit PeerScheduler(std::shared_ptr<config::ConfigManager> config_mgr,
                           diag::Logger* logger = nullptr,
                           PeerSchedulerOptions options = {});
    ~PeerScheduler();

    PeerScheduler(const PeerScheduler&) = delete;
    PeerScheduler& operator=(const PeerScheduler&) = delete;
    PeerScheduler(PeerScheduler&&) = delete;
    PeerScheduler& operator=(PeerScheduler&&) = delete;

    void set_warmup_factor_provider(PeerSchedulerOptions::WarmupFactorProvider provider);

    void on_interfaces_updated(const std::vector<net_discover::DiscoveredInterface>& interfaces);
    void on_health_updated(const std::vector<health_mon::InterfaceHealth>& healths);
    void on_health_transition(const health_mon::HealthTransitionEvent& ev);
    void on_bandwidth_updated(const std::vector<bw_meter::InterfaceBandwidth>& bws);
    void on_config_updated(const config::JumpUpConfig& cfg);

    void tick(std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

    [[nodiscard]] double score_interface(std::string_view ifname_or_id) const;

    [[nodiscard]] std::optional<SelectedWan> select_interface_for_new_peer(
        const PeerTarget& target = {},
        std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

    [[nodiscard]] std::optional<SelectedWan> select_interface_for_tracker_or_dht(
        platform::AddressFamily family = platform::AddressFamily::Any) const;

    bool on_peer_connecting(
        uint64_t conn_id,
        std::string_view ifname_or_id,
        std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
    void on_peer_connected(uint64_t conn_id, std::string_view ifname_or_id);
    void on_peer_closed(uint64_t conn_id);
    void clear_wan_peers(std::string_view ifname_or_id);

    [[nodiscard]] std::optional<std::string> pinned_interface(uint64_t conn_id) const;
    [[nodiscard]] std::vector<WanSchedulerSnapshot> snapshots() const;
    [[nodiscard]] std::optional<WanSchedulerSnapshot> interface_snapshot(
        std::string_view ifname_or_id) const;

#if defined(__linux__)
    [[nodiscard]] steer::SteerPolicyBridge::PolicyResolver make_steer_resolver();
#endif

private:
    enum class PeerConnState : uint8_t {
        Connecting = 0,
        Established = 1
    };

    struct PeerConnEntry {
        std::string key{};
        std::string ifname{};
        PeerConnState state = PeerConnState::Connecting;
        std::chrono::steady_clock::time_point created_at{};
    };

    struct WanEntry {
        std::string key{};
        std::string ifname{};
        std::string native_id{};
        uint32_t ifindex = 0;
        uint32_t fwmark = 0;
        std::string ipv4_addr{};
        std::string ipv6_addr{};
        bool is_eligible_wan = false;
        config::InterfacePolicyConfig policy{};
        health_mon::InterfaceHealth health{};
        bw_meter::InterfaceBandwidth bw{};
        bool has_bw_sample = false;
        bool has_score_sample = false;
        double raw_score = 0.0;
        double smoothed_score = 0.0;
        uint32_t connecting_peers = 0;
        uint32_t established_peers = 0;
    };

    std::string resolve_key_locked(std::string_view ifname_or_id) const;
    void apply_config_locked(const config::JumpUpConfig& cfg);
    config::InterfacePolicyConfig resolve_policy_locked(std::string_view ifname,
                                                        std::string_view native_id) const;
    void prune_stale_connecting_locked(std::chrono::steady_clock::time_point now);
    void erase_conn_locked(std::map<uint64_t, PeerConnEntry>::iterator cit);
    bool record_peer_connecting_locked(
        uint64_t conn_id,
        const std::string& key,
        std::chrono::steady_clock::time_point now,
        std::optional<double> external_warmup_factor);
    std::optional<SelectedWan> select_interface_for_new_peer_locked(
        const PeerTarget& target,
        const std::map<std::string, double>& warmup_factors,
        std::chrono::steady_clock::time_point now,
        std::string* out_selected_key = nullptr);
    double compute_base_score_locked(const WanEntry& entry) const;
    double compute_raw_score_locked(const WanEntry& entry,
                                    std::optional<double> external_warmup_factor) const;
    double compute_degraded_fallback_score_locked(const WanEntry& entry) const;
    void refresh_entry_immediate_locked(WanEntry& entry,
                                        std::optional<double> external_warmup_factor,
                                        bool force_seed_if_warmup = false);
    void refresh_all_immediate_locked(const std::map<std::string, double>& warmup_factors);
    std::map<std::string, double> query_warmup_factors(
        std::chrono::steady_clock::time_point now) const;
    SelectedWan build_selected_wan_locked(const WanEntry& entry,
                                          platform::AddressFamily family) const;
    bool supports_family_locked(const WanEntry& entry,
                                platform::AddressFamily family,
                                std::string& chosen_bind_ip) const;

    std::shared_ptr<config::ConfigManager> config_mgr_;
    diag::Logger* logger_;
    PeerSchedulerOptions options_;
    config::ConfigManager::SubscriptionId config_sub_id_ = 0;

    mutable std::mutex mutex_{};
    config::JumpUpConfig cached_config_{};
    uint64_t last_seen_config_gen_ = 0;
    PeerSchedulerOptions::WarmupFactorProvider warmup_factor_provider_{};
    std::map<std::string, WanEntry> wans_{};
    std::map<uint64_t, PeerConnEntry> conns_{};
    std::mt19937_64 rng_;
};

}  // namespace jumpup::peer_sched
