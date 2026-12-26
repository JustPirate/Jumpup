#pragma once

#include "jumpup/common/types.hpp"
#include "jumpup/config/config_manager.hpp"
#include "jumpup/diag/alerts.hpp"
#include "jumpup/diag/diagnostics.hpp"
#include "jumpup/diag/logger.hpp"
#include "jumpup/net_discover/types.hpp"
#include "jumpup/platform/interfaces.hpp"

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

namespace jumpup::net_discover {

struct NetDiscoveryOptions {
    uint32_t poll_interval_ms = 5000;
    bool include_loopback = false;
    bool detect_host_manager = true;
    bool run_initial_refresh_on_start = true;
    std::string systemd_netif_links_dir = "/run/systemd/netif/links";
    std::string nm_devices_dir = "/run/NetworkManager/devices";
};

class INetDiscoveryService {
public:
    using SubscriptionId = uint64_t;
    using DiscoveryCallback = std::function<void(const NetDiscoveryEvent&)>;

    virtual ~INetDiscoveryService() = default;

    [[nodiscard]] virtual common::Result<void> start() = 0;
    virtual void stop() = 0;

    [[nodiscard]] virtual common::Result<std::vector<DiscoveredInterface>>
    refresh() = 0;

    [[nodiscard]] virtual std::vector<DiscoveredInterface> snapshot() const = 0;

    [[nodiscard]] virtual std::optional<DiscoveredInterface> find_interface(
        std::string_view name_or_native_id) const = 0;

    [[nodiscard]] virtual NetworkBackendManager host_manager() const noexcept = 0;

    [[nodiscard]] virtual SubscriptionId subscribe(DiscoveryCallback cb) = 0;
    virtual void unsubscribe(SubscriptionId id) = 0;
};

class NetDiscover final : public INetDiscoveryService {
public:
    NetDiscover(std::unique_ptr<platform::INetDiscovery> platform_discovery,
                std::shared_ptr<config::ConfigManager> config_mgr,
                diag::Logger* logger = nullptr,
                diag::AlertRingBuffer* alerts = nullptr,
                std::shared_ptr<diag::ICommandRunner> cmd_runner = nullptr,
                NetDiscoveryOptions options = {});

    ~NetDiscover() override;

    NetDiscover(const NetDiscover&) = delete;
    NetDiscover& operator=(const NetDiscover&) = delete;
    NetDiscover(NetDiscover&&) = delete;
    NetDiscover& operator=(NetDiscover&&) = delete;

    [[nodiscard]] static common::Result<std::unique_ptr<NetDiscover>> create(
        std::shared_ptr<config::ConfigManager> config_mgr,
        diag::Logger* logger = nullptr,
        diag::AlertRingBuffer* alerts = nullptr,
        NetDiscoveryOptions options = {});

    [[nodiscard]] common::Result<void> start() override;
    void stop() override;

    [[nodiscard]] common::Result<std::vector<DiscoveredInterface>>
    refresh() override;

    [[nodiscard]] std::vector<DiscoveredInterface> snapshot() const override;

    [[nodiscard]] std::optional<DiscoveredInterface> find_interface(
        std::string_view name_or_native_id) const override;

    [[nodiscard]] NetworkBackendManager host_manager() const noexcept override;

    [[nodiscard]] SubscriptionId subscribe(DiscoveryCallback cb) override;
    void unsubscribe(SubscriptionId id) override;

private:
    struct PendingNotification {
        NetDiscoveryEvent event{};
    };

    struct CachedV4Gateway {
        std::string gateway{};
        std::string addr{};
        uint8_t prefix_len = 0;
    };

    struct CachedV6Prefix {
        std::string addr{};
        uint8_t prefix_len = 0;
    };

    struct CachedV6Gateway {
        std::string gateway{};
        bool is_link_local = false;
        std::vector<CachedV6Prefix> associated_prefixes{};
    };

    struct CachedInterfaceGateways {
        std::optional<CachedV4Gateway> v4{};
        std::optional<CachedV6Gateway> v6{};
    };

    void handle_platform_event(const platform::NetworkChangeEvent& ev);
    void handle_config_event(const config::ConfigChangeEvent& ev);
    void poll_loop();

    void apply_gateway_cache_locked(const std::string& key,
                                    platform::PlatformInterfaceInfo& info);

    struct HostManagerDetection {
        NetworkBackendManager manager = NetworkBackendManager::Unknown;
        bool networkd_same_netns = false;
    };

    HostManagerDetection detect_host_manager_state() const;
    InterfaceManagerInfo inspect_interface_manager(
        const platform::PlatformInterfaceInfo& info,
        NetworkBackendManager host_mgr) const;

    std::vector<PendingNotification> reconcile_snapshot_locked(
        const std::vector<platform::PlatformInterfaceInfo>& raw_interfaces,
        NetworkBackendManager host_mgr,
        bool is_initial_sync,
        std::optional<DiscoveryEventKind> hint_kind,
        std::string_view hint_native_id);

    std::vector<DiscoveredInterface> build_snapshot_locked() const;
    void emit_notifications(const std::vector<PendingNotification>& notes);

    std::unique_ptr<platform::INetDiscovery> platform_discovery_;
    std::shared_ptr<config::ConfigManager> config_mgr_;
    diag::Logger* logger_;
    diag::AlertRingBuffer* alerts_;
    std::shared_ptr<diag::ICommandRunner> cmd_runner_;
    NetDiscoveryOptions options_;

    std::mutex lifecycle_mutex_{};
    bool running_ = false;
    std::atomic<bool> stop_requested_{false};
    std::atomic<bool> initial_emitted_{true};
    std::thread::id start_thread_id_{};
    config::ConfigManager::SubscriptionId config_sub_id_ = 0;

    std::mutex wake_mutex_{};
    std::condition_variable wake_cv_{};
    std::thread poll_thread_{};

    mutable std::mutex state_mutex_{};
    config::JumpUpConfig cached_config_{};
    uint64_t last_seen_config_gen_ = 0;
    std::atomic<NetworkBackendManager> host_manager_{
        NetworkBackendManager::Unknown};
    std::atomic<bool> networkd_same_netns_{false};
    std::map<std::string, DiscoveredInterface> interfaces_{};
    std::map<std::string, CachedInterfaceGateways> cached_gateways_{};
    uint64_t sequence_ = 0;

    mutable std::mutex sub_mutex_{};
    SubscriptionId next_sub_id_ = 1;
    std::map<SubscriptionId, DiscoveryCallback> subscribers_{};
};

}  // namespace jumpup::net_discover
