#pragma once

#include "jumpup/common/types.hpp"
#include "jumpup/config/config_manager.hpp"
#include "jumpup/diag/alerts.hpp"
#include "jumpup/diag/logger.hpp"
#include "jumpup/health_mon/types.hpp"
#include "jumpup/platform/interfaces.hpp"
#include "jumpup/platform/types.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace jumpup::health_mon {

using HealthTransitionCallback = std::function<void(
    std::string_view ifname,
    common::WanState old_state,
    common::WanState new_state)>;
using DetailedHealthCallback =
    std::function<void(const HealthTransitionEvent&)>;

struct HealthMonitorOptions {
    bool include_loopback = false;
    double rtt_ewma_alpha = 0.3;
    double loss_ewma_alpha = 0.3;
    uint32_t degraded_hysteresis_samples = 2;
    std::optional<uint32_t> warmup_duration_override_ms{};
    bool use_fwmark_when_elevated = true;
    std::optional<platform::PlatformCapabilities> capabilities_override{};
    bool run_initial_probe_on_start = true;
};

class IHealthMonitor {
public:
    using SubscriptionId = uint64_t;

    virtual ~IHealthMonitor() = default;

    [[nodiscard]] virtual common::Result<void> start() = 0;
    virtual void stop() = 0;

    virtual void on_interfaces_updated(
        const std::vector<platform::PlatformInterfaceInfo>& interfaces) = 0;

    [[nodiscard]] virtual common::Result<void> probe_once() = 0;

    [[nodiscard]] virtual std::vector<InterfaceHealth> snapshot() const = 0;
    [[nodiscard]] virtual std::optional<InterfaceHealth> interface_health(
        std::string_view ifname_or_native_id) const = 0;

    [[nodiscard]] virtual SubscriptionId subscribe(
        HealthTransitionCallback cb) = 0;
    [[nodiscard]] virtual SubscriptionId subscribe_detailed(
        DetailedHealthCallback cb) = 0;
    virtual void unsubscribe(SubscriptionId id) = 0;
};

class HealthMonitor final : public IHealthMonitor {
public:
    HealthMonitor(
        std::shared_ptr<platform::IProbeTransport> transport,
        std::shared_ptr<config::ConfigManager> config_mgr,
        diag::Logger* logger = nullptr,
        diag::AlertRingBuffer* alerts = nullptr,
        HealthMonitorOptions options = {},
        std::shared_ptr<platform::INetDiscovery> discovery = nullptr);

    ~HealthMonitor() override;

    HealthMonitor(const HealthMonitor&) = delete;
    HealthMonitor& operator=(const HealthMonitor&) = delete;
    HealthMonitor(HealthMonitor&&) = delete;
    HealthMonitor& operator=(HealthMonitor&&) = delete;

    [[nodiscard]] static common::Result<std::unique_ptr<HealthMonitor>> create(
        std::shared_ptr<config::ConfigManager> config_mgr,
        diag::Logger* logger = nullptr,
        diag::AlertRingBuffer* alerts = nullptr,
        HealthMonitorOptions options = {});

    [[nodiscard]] common::Result<void> start() override;
    void stop() override;

    void on_interfaces_updated(
        const std::vector<platform::PlatformInterfaceInfo>& interfaces) override;

    [[nodiscard]] common::Result<void> probe_once() override;

    [[nodiscard]] std::vector<InterfaceHealth> snapshot() const override;
    [[nodiscard]] std::optional<InterfaceHealth> interface_health(
        std::string_view ifname_or_native_id) const override;

    [[nodiscard]] SubscriptionId subscribe(
        HealthTransitionCallback cb) override;
    [[nodiscard]] SubscriptionId subscribe_detailed(
        DetailedHealthCallback cb) override;
    void unsubscribe(SubscriptionId id) override;

private:
    struct InterfaceTrack {
        platform::PlatformInterfaceInfo info{};
        config::InterfacePolicyConfig policy{};
        InterfaceHealth health{};
        bool has_had_outage = false;
        bool has_rtt_sample = false;
        std::size_t target_cursor = 0;
    };

    struct PendingAlert {
        diag::AlertSeverity severity = diag::AlertSeverity::Info;
        std::string code{};
        std::string message{};
        std::string ifname{};
    };

    struct PendingOutputs {
        std::vector<HealthTransitionEvent> transitions{};
        std::vector<PendingAlert> alerts{};
    };

    void handle_config_event(const config::ConfigChangeEvent& ev);
    void probe_loop();
    void rebuild_targets_locked();

    static void record_transition(
        InterfaceTrack& track,
        common::WanState next_state,
        std::string reason,
        std::chrono::steady_clock::time_point now,
        diag::AlertSeverity alert_severity,
        std::string alert_code,
        std::string alert_msg,
        PendingOutputs& out);

    void emit_outputs(const PendingOutputs& out);
    void sync_published_healths_locked();
    [[nodiscard]] bool is_emitting_on_this_thread_locked() const;
    void begin_emit_outputs_locked();
    void end_emit_outputs();

    struct EmitScope {
        HealthMonitor& self;
        bool active = false;
        ~EmitScope() {
            if (active) {
                self.end_emit_outputs();
            }
        }
    };

    std::shared_ptr<platform::IProbeTransport> transport_;
    std::shared_ptr<config::ConfigManager> config_mgr_;
    diag::Logger* logger_;
    diag::AlertRingBuffer* alerts_;
    HealthMonitorOptions options_;
    std::shared_ptr<platform::INetDiscovery> discovery_;

    std::mutex lifecycle_mutex_{};
    bool running_ = false;
    std::atomic<bool> stop_requested_{false};
    config::ConfigManager::SubscriptionId config_sub_id_ = 0;

    std::mutex wake_mutex_{};
    std::condition_variable wake_cv_{};
    std::thread probe_thread_{};

    std::mutex probe_mutex_{};
    mutable std::mutex state_mutex_{};
    config::JumpUpConfig cached_config_{};
    uint64_t last_seen_config_gen_ = 0;
    std::vector<platform::ProbeTarget> parsed_targets_{};
    std::map<std::string, InterfaceTrack> tracks_{};
    std::map<std::string, InterfaceHealth> published_healths_{};
    std::vector<std::thread::id> emitting_threads_{};

    mutable std::mutex sub_mutex_{};
    SubscriptionId next_sub_id_ = 1;
    std::map<SubscriptionId, HealthTransitionCallback> simple_subs_{};
    std::map<SubscriptionId, DetailedHealthCallback> detailed_subs_{};
};

}  // namespace jumpup::health_mon
