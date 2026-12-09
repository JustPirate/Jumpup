#pragma once

#include "jumpup/common/types.hpp"
#include "jumpup/config/config.hpp"
#include "jumpup/config/config_manager.hpp"
#include "jumpup/diag/alerts.hpp"
#include "jumpup/diag/diagnostics.hpp"
#include "jumpup/diag/logger.hpp"
#include "jumpup/health_mon/health_mon.hpp"
#include "jumpup/net_discover/net_discover.hpp"
#include "jumpup/stats/stats.hpp"

#include <atomic>
#include <chrono>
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

namespace jumpup::mptcp {

struct MptcpOptions {
    std::chrono::milliseconds probe_interval{2000};
    std::chrono::milliseconds probe_timeout{1500};
    uint32_t rule_priority = 20000;
    bool manage_kernel_endpoints = true;
    bool start_local_relay = true;
    std::string relay_bind_ip = "127.0.0.1";
    uint16_t relay_port = 0;  // 0 = ephemeral
    bool allow_unpriv_fallback = true;
    std::function<void()> on_fwmark_rules_changed{};
};

struct MptcpEndpointSpec {
    std::string ifname{};
    std::string ip{};
    bool is_ipv6 = false;
    uint8_t id = 0;
    uint32_t table_id = 0;

    bool operator==(const MptcpEndpointSpec&) const = default;
};

struct MptcpProbeResult {
    bool reachable = false;
    bool mptcp_capable = false;
    bool socks5_supported = false;
    uint8_t subflows = 0;
    int err_no = 0;
    std::string error{};

    bool operator==(const MptcpProbeResult&) const = default;
};

class IMptcpNetlinkOps {
public:
    virtual ~IMptcpNetlinkOps() = default;

    [[nodiscard]] virtual bool is_kernel_mptcp_enabled() const = 0;
    [[nodiscard]] virtual std::string read_path_manager() const = 0;

    [[nodiscard]] virtual common::Result<void> sync_fwmark_rule(
        uint32_t fwmark,
        uint32_t table_id,
        uint32_t priority,
        bool ipv4,
        bool ipv6) = 0;

    [[nodiscard]] virtual common::Result<void> remove_fwmark_rule(
        uint32_t fwmark,
        uint32_t priority) = 0;

    [[nodiscard]] virtual common::Result<void> sync_mptcp_endpoints(
        const std::vector<MptcpEndpointSpec>& endpoints,
        uint8_t max_subflows) = 0;

    [[nodiscard]] virtual common::Result<void> flush_mptcp_endpoints() = 0;

    virtual void set_primary_bind_context(std::string_view ifname,
                                          std::string_view ipv4,
                                          std::string_view ipv6) {
        (void)ifname;
        (void)ipv4;
        (void)ipv6;
    }

    [[nodiscard]] virtual MptcpProbeResult probe_vps_mptcp(
        std::string_view host,
        uint16_t port,
        uint32_t fwmark,
        std::chrono::milliseconds timeout,
        bool check_socks5 = false) = 0;
};

[[nodiscard]] std::unique_ptr<IMptcpNetlinkOps> create_default_mptcp_ops(
    diag::Logger* logger = nullptr,
    std::shared_ptr<diag::ICommandRunner> cmd_runner = nullptr,
    bool allow_unpriv_fallback = true);

class MptcpManager final : public stats::IMptcpStatusProvider {
public:
    MptcpManager(std::shared_ptr<config::ConfigManager> config_mgr,
                 net_discover::INetDiscoveryService* net_discover,
                 health_mon::IHealthMonitor* health_mon,
                 diag::Logger* logger = nullptr,
                 diag::AlertRingBuffer* alerts = nullptr,
                 std::unique_ptr<IMptcpNetlinkOps> ops = nullptr,
                 MptcpOptions opts = {});

    ~MptcpManager() override;

    MptcpManager(const MptcpManager&) = delete;
    MptcpManager& operator=(const MptcpManager&) = delete;
    MptcpManager(MptcpManager&&) = delete;
    MptcpManager& operator=(MptcpManager&&) = delete;

    [[nodiscard]] common::Result<void> start();
    void stop();
    void tick();
    void on_config_changed(const config::MptcpConfig& cfg);
    void sync_now();

    [[nodiscard]] stats::MptcpStatusSnapshot mptcp_status() const override;
    [[nodiscard]] uint16_t local_relay_port() const noexcept;
    [[nodiscard]] std::optional<uint32_t> active_fwmark() const noexcept;
    [[nodiscard]] bool tunnel_active() const noexcept;

    void register_redirect(uint64_t sockfd_key,
                           uint16_t client_port,
                           std::string orig_ip,
                           uint16_t orig_port);
    void unregister_redirect(uint64_t sockfd_key);

private:
    struct RedirectEntry {
        uint64_t sockfd_key = 0;
        uint16_t client_port = 0;
        std::string orig_ip{};
        uint16_t orig_port = 0;
        std::chrono::steady_clock::time_point expiry{};
    };

    struct ActiveWanCandidate {
        std::string ifname{};
        std::string ipv4{};
        std::string ipv6{};
        uint32_t ifindex = 0;
        uint32_t table_id = 0;
        bool is_metered = false;
        double cost_weight = 1.0;
        uint64_t link_speed_bps = 0;
        double stability_score = 1.0;
        double ewma_rtt_ms = 0.0;
    };

    void probe_loop();
    void sync_internal(bool force_probe);
    void deactivate_locked(const config::MptcpConfig& cfg,
                           bool kernel_supported,
                           bool emit_fallback_alert,
                           std::string_view alert_reason);
    void set_tunnel_active_state(bool active,
                                 bool emit_fallback_alert,
                                 std::string_view reason);

    std::vector<ActiveWanCandidate> collect_active_wans() const;
    static std::optional<ActiveWanCandidate> select_primary_wan(
        const std::vector<ActiveWanCandidate>& wans);
    static std::vector<MptcpEndpointSpec> build_endpoint_specs(
        const std::vector<ActiveWanCandidate>& wans);

    bool ensure_relay_started(const config::MptcpConfig& cfg);
    void stop_relay();

    void sweep_expired_redirects_locked(
        std::chrono::steady_clock::time_point now);
    std::optional<RedirectEntry> pop_redirect_for_port(uint16_t client_port);

    struct RelayImpl;

    std::shared_ptr<config::ConfigManager> config_mgr_;
    net_discover::INetDiscoveryService* net_discover_;
    health_mon::IHealthMonitor* health_mon_;
    diag::Logger* logger_;
    diag::AlertRingBuffer* alerts_;
    std::unique_ptr<IMptcpNetlinkOps> ops_;
    MptcpOptions opts_;

    std::mutex lifecycle_mutex_{};
    bool running_ = false;
    std::atomic<bool> stop_requested_{false};
    config::ConfigManager::SubscriptionId config_sub_id_ = 0;
    net_discover::INetDiscoveryService::SubscriptionId discover_sub_id_ = 0;
    health_mon::IHealthMonitor::SubscriptionId health_sub_id_ = 0;

    std::mutex wake_mutex_{};
    std::condition_variable wake_cv_{};
    std::atomic<bool> wan_dirty_{false};
    std::thread probe_thread_{};

    std::mutex sync_mutex_{};
    mutable std::mutex state_mutex_{};
    config::MptcpConfig cfg_{};
    bool has_last_sync_ = false;
    config::MptcpConfig last_synced_cfg_{};
    std::chrono::steady_clock::time_point last_probe_at_{};
    std::vector<MptcpEndpointSpec> last_synced_endpoints_{};
    uint8_t last_synced_max_subflows_ = 0;
    bool rules_installed_ = false;
    uint32_t installed_fwmark_ = 0;
    uint32_t installed_table_id_ = 0;
    bool installed_ipv4_ = false;
    bool installed_ipv6_ = false;
    bool endpoints_installed_ = false;
    bool socks5_probed_for_endpoint_ = false;
    std::atomic<bool> socks5_supported_{false};
    std::atomic<bool> tunnel_active_{false};
    std::atomic<bool> kernel_supported_{false};
    std::atomic<uint32_t> active_fwmark_val_{0};
    std::atomic<uint32_t> consecutive_relay_failures_{0};
    bool fallback_alert_emitted_ = false;

    mutable std::mutex redirect_mutex_{};
    std::map<uint16_t, RedirectEntry> redirects_by_port_{};
    std::map<uint64_t, uint16_t> port_by_sockfd_{};

    std::mutex relay_lifecycle_mutex_{};
    std::atomic<uint16_t> relay_port_{0};
    std::unique_ptr<RelayImpl> relay_{};

    mutable std::mutex upstream_cfg_mutex_{};
    std::string relay_vps_host_{};
    uint16_t relay_vps_port_ = 0;
    uint32_t relay_fwmark_ = 0x2000u;
    std::string relay_primary_ifname_{};
    std::string relay_primary_ipv4_{};
    std::string relay_primary_ipv6_{};
};

}  // namespace jumpup::mptcp
