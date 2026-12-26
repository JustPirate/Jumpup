#pragma once

#include "jumpup/bw_meter/types.hpp"
#include "jumpup/common/types.hpp"
#include "jumpup/config/config_manager.hpp"
#include "jumpup/diag/alerts.hpp"
#include "jumpup/diag/logger.hpp"
#include "jumpup/health_mon/health_mon.hpp"
#include "jumpup/net_discover/net_discover.hpp"

#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace jumpup::recovery_mgr {

class EngineControl {
public:
    virtual ~EngineControl() = default;

    // Immediately abort active peer sockets bound to `ifname` (or any of `local_ips`).
    // Must be idempotent when 0 sockets exist.
    virtual void disconnect_peers_on_wan(
        std::string_view ifname,
        const std::vector<std::string>& local_ips) = 0;

    // Recompute and apply route_mgr PBR, nftables antileak, SteerPolicyBridge,
    // and lt::session listen_interfaces from current WAN/config state.
    virtual void sync_wan_network_policy() = 0;

    // Trigger tracker/DHT re-announce on remaining healthy WANs.
    virtual void reannounce_healthy_wans() = 0;

    // Pause (true) when 0 active WANs remain, or resume (false) when >= 1 WAN recovers.
    virtual void set_all_wans_down_pause(bool paused) = 0;
};

struct RecoveryManagerOptions {
    uint32_t default_warmup_duration_sec = 10;
    double warmup_min_weight = 0.25;
};

struct WanRecoverySnapshot {
    std::string ifname{};
    std::string native_id{};
    common::WanState health_state = common::WanState::DOWN;
    bool present = true;
    bool config_enabled = true;
    bool metered_cap_reached = false;
    bool has_had_outage = false;
    bool in_warmup = false;
    double current_warmup_factor = 1.0;
    std::vector<std::string> known_ips{};

    bool operator==(const WanRecoverySnapshot&) const = default;
};

class RecoveryManager {
public:
    RecoveryManager(EngineControl* engine_ctrl,
                    std::shared_ptr<config::ConfigManager> config_mgr = nullptr,
                    health_mon::IHealthMonitor* health_mon = nullptr,
                    net_discover::INetDiscoveryService* net_discover = nullptr,
                    diag::Logger* logger = nullptr,
                    diag::AlertRingBuffer* alerts = nullptr,
                    RecoveryManagerOptions options = {});

    ~RecoveryManager();

    RecoveryManager(const RecoveryManager&) = delete;
    RecoveryManager& operator=(const RecoveryManager&) = delete;
    RecoveryManager(RecoveryManager&&) = delete;
    RecoveryManager& operator=(RecoveryManager&&) = delete;

    void start();
    void stop();

    void seed_interfaces(
        const std::vector<net_discover::DiscoveredInterface>& interfaces);
    void seed_health(const std::vector<health_mon::InterfaceHealth>& healths);

    void on_health_transition(
        const health_mon::HealthTransitionEvent& ev,
        std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

    void on_discovery_event(
        const net_discover::NetDiscoveryEvent& ev,
        std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

    void on_config_event(
        const config::ConfigChangeEvent& ev,
        std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

    void on_bandwidth_snapshot(
        const std::vector<bw_meter::InterfaceBandwidth>& bws,
        std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

    [[nodiscard]] double warmup_weight_factor(
        std::string_view ifname_or_id,
        std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now()) const;

    [[nodiscard]] bool is_in_warmup(
        std::string_view ifname_or_id,
        std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now()) const;

    [[nodiscard]] bool all_wans_down_paused() const;
    [[nodiscard]] std::optional<WanRecoverySnapshot> interface_snapshot(
        std::string_view ifname_or_id) const;
    [[nodiscard]] std::vector<WanRecoverySnapshot> snapshots() const;

private:
    struct WanRecoveryEntry {
        std::string key{};
        std::string ifname{};
        std::string native_id{};
        common::WanState health_state = common::WanState::DOWN;
        bool present = true;
        bool config_enabled = true;
        bool metered_cap_reached = false;
        bool has_had_outage = false;
        bool in_warmup = false;
        std::chrono::steady_clock::time_point warmup_started_at{};
        std::chrono::steady_clock::time_point warmup_until{};
        std::vector<std::string> known_ips{};
    };

    struct DisconnectRequest {
        std::string ifname{};
        std::vector<std::string> local_ips{};
    };

    struct AlertRequest {
        diag::AlertSeverity severity = diag::AlertSeverity::Info;
        std::string code{};
        std::string message{};
        std::string ifname{};
    };

    struct PendingActions {
        bool sync_policy = false;
        std::vector<DisconnectRequest> disconnects{};
        std::optional<bool> set_paused{};
        bool reannounce = false;
        std::vector<AlertRequest> alerts{};
    };

    static bool is_wan_active(const WanRecoveryEntry& e) noexcept;
    static bool is_wan_schedulable(const WanRecoveryEntry& e) noexcept;
    static double compute_warmup_factor_locked(
        const WanRecoveryEntry& e,
        double min_weight,
        std::chrono::steady_clock::time_point now) noexcept;

    std::string resolve_key_locked(std::string_view ifname_or_id) const;
    WanRecoveryEntry& ensure_entry_locked(std::string_view ifname,
                                          std::string_view native_id);
    std::pair<std::size_t, std::size_t> count_active_and_schedulable_locked() const;
    void handle_loss_of_wan_locked(WanRecoveryEntry& entry,
                                   bool was_active,
                                   std::string_view alert_code,
                                   std::string_view alert_msg,
                                   const std::vector<std::string>& cached_ips,
                                   PendingActions& out);
    void execute_actions(const PendingActions& actions);

    EngineControl* engine_ctrl_;
    std::shared_ptr<config::ConfigManager> config_mgr_;
    health_mon::IHealthMonitor* health_mon_;
    net_discover::INetDiscoveryService* net_discover_;
    diag::Logger* logger_;
    diag::AlertRingBuffer* alerts_;
    RecoveryManagerOptions options_;

    std::mutex lifecycle_mutex_{};
    bool running_ = false;
    config::ConfigManager::SubscriptionId config_sub_id_ = 0;
    health_mon::IHealthMonitor::SubscriptionId health_sub_id_ = 0;
    net_discover::INetDiscoveryService::SubscriptionId discover_sub_id_ = 0;

    mutable std::mutex mutex_{};
    std::mutex actions_mutex_{};
    std::optional<bool> last_executed_pause_{};
    uint64_t last_config_gen_ = 0;
    uint32_t warmup_duration_sec_ = 10;
    bool all_wans_down_paused_ = false;
    std::map<std::string, WanRecoveryEntry> entries_{};
};

}  // namespace jumpup::recovery_mgr
