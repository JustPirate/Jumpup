#pragma once

#include "jumpup/bw_meter/types.hpp"
#include "jumpup/common/types.hpp"
#include "jumpup/config/config_manager.hpp"
#include "jumpup/diag/alerts.hpp"
#include "jumpup/diag/logger.hpp"
#include "jumpup/platform/interfaces.hpp"
#include "jumpup/platform/types.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace jumpup::bw_meter {

struct BwMeterOptions {
    uint32_t sample_interval_ms = 500;
    bool include_loopback = false;
    double min_active_bps_for_capacity = 1000.0;
};

class IBwMeter {
public:
    virtual ~IBwMeter() = default;

    [[nodiscard]] virtual common::Result<void> start() = 0;
    virtual void stop() = 0;

    [[nodiscard]] virtual common::Result<std::vector<InterfaceBandwidth>>
    sample_once() = 0;

    [[nodiscard]] virtual std::vector<InterfaceBandwidth> snapshot() const = 0;

    [[nodiscard]] virtual std::optional<InterfaceBandwidth> interface_snapshot(
        std::string_view ifname_or_native_id) const = 0;

    virtual void record_torrent_bytes(std::string_view ifname,
                                      uint64_t rx_delta,
                                      uint64_t tx_delta) = 0;

    virtual void on_interfaces_updated(
        const std::vector<platform::PlatformInterfaceInfo>& interfaces) = 0;

    virtual void reset_metered_usage(std::string_view ifname) = 0;
};

class BwMeter final : public IBwMeter {
public:
    BwMeter(std::shared_ptr<platform::IBwCounters> counters,
            std::shared_ptr<config::ConfigManager> config_mgr,
            diag::Logger* logger = nullptr,
            diag::AlertRingBuffer* alerts = nullptr,
            BwMeterOptions options = {});

    ~BwMeter() override;

    BwMeter(const BwMeter&) = delete;
    BwMeter& operator=(const BwMeter&) = delete;
    BwMeter(BwMeter&&) = delete;
    BwMeter& operator=(BwMeter&&) = delete;

    [[nodiscard]] static common::Result<std::unique_ptr<BwMeter>> create(
        std::shared_ptr<config::ConfigManager> config_mgr,
        diag::Logger* logger = nullptr,
        diag::AlertRingBuffer* alerts = nullptr,
        BwMeterOptions options = {});

    [[nodiscard]] common::Result<void> start() override;
    void stop() override;

    [[nodiscard]] common::Result<std::vector<InterfaceBandwidth>>
    sample_once() override;

    [[nodiscard]] std::vector<InterfaceBandwidth> snapshot() const override;

    [[nodiscard]] std::optional<InterfaceBandwidth> interface_snapshot(
        std::string_view ifname_or_native_id) const override;

    void record_torrent_bytes(std::string_view ifname,
                              uint64_t rx_delta,
                              uint64_t tx_delta) override;

    void on_interfaces_updated(
        const std::vector<platform::PlatformInterfaceInfo>& interfaces) override;

    void reset_metered_usage(std::string_view ifname) override;

private:
    struct InterfaceTrack {
        InterfaceBandwidth bw{};
        bool has_baseline = false;
        uint32_t prev_ifindex = 0;
        uint64_t prev_raw_rx = 0;
        uint64_t prev_raw_tx = 0;
        std::chrono::steady_clock::time_point prev_ts{};
        uint64_t pending_torrent_rx = 0;
        uint64_t pending_torrent_tx = 0;
        bool cap_alert_emitted = false;
    };

    struct PendingAlert {
        diag::AlertSeverity severity = diag::AlertSeverity::Warning;
        std::string code{};
        std::string message{};
        std::string ifname{};
    };

    void handle_config_event(const config::ConfigChangeEvent& ev);
    void sample_loop();
    std::string resolve_track_key_locked(std::string_view name_or_id) const;
    void apply_policy_to_track_locked(InterfaceTrack& track) const;
    std::vector<InterfaceBandwidth> build_snapshot_locked() const;
    void emit_alerts(const std::vector<PendingAlert>& alerts_to_emit);

    std::shared_ptr<platform::IBwCounters> counters_;
    std::shared_ptr<config::ConfigManager> config_mgr_;
    diag::Logger* logger_;
    diag::AlertRingBuffer* alerts_;
    BwMeterOptions options_;

    std::mutex lifecycle_mutex_{};
    bool running_ = false;
    std::atomic<bool> stop_requested_{false};
    config::ConfigManager::SubscriptionId config_sub_id_ = 0;

    std::mutex wake_mutex_{};
    std::condition_variable wake_cv_{};
    std::thread sample_thread_{};

    mutable std::mutex state_mutex_{};
    config::JumpUpConfig cached_config_{};
    uint64_t last_seen_config_gen_ = 0;
    bool has_known_interfaces_ = false;
    std::map<std::string, platform::PlatformInterfaceInfo> known_interfaces_{};
    std::map<std::string, InterfaceTrack> tracks_{};
};

}  // namespace jumpup::bw_meter
