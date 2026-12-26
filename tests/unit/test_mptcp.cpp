#include "jumpup/mptcp/mptcp.hpp"

#include "jumpup/config/config_manager.hpp"
#include "jumpup/diag/alerts.hpp"
#include "jumpup/diag/logger.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#if defined(__linux__)
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#ifndef IPPROTO_MPTCP
#define IPPROTO_MPTCP 262
#endif
#endif

namespace {

using namespace jumpup;
using namespace jumpup::mptcp;

class FakeNetDiscovery final : public net_discover::INetDiscoveryService {
public:
    common::Result<void> start() override { return common::Result<void>::ok(); }
    void stop() override {}

    common::Result<std::vector<net_discover::DiscoveredInterface>> refresh()
        override {
        return common::Result<std::vector<net_discover::DiscoveredInterface>>::ok(
            snapshot());
    }

    std::vector<net_discover::DiscoveredInterface> snapshot() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return items_;
    }

    std::optional<net_discover::DiscoveredInterface> find_interface(
        std::string_view name_or_native_id) const override {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& it : items_) {
            if (it.platform_info.native_id == name_or_native_id ||
                it.platform_info.name == name_or_native_id) {
                return it;
            }
        }
        return std::nullopt;
    }

    net_discover::NetworkBackendManager host_manager() const noexcept override {
        return net_discover::NetworkBackendManager::Unmanaged;
    }

    SubscriptionId subscribe(DiscoveryCallback cb) override {
        std::lock_guard<std::mutex> lock(mutex_);
        const SubscriptionId id = next_id_++;
        subs_[id] = std::move(cb);
        return id;
    }

    void unsubscribe(SubscriptionId id) override {
        std::lock_guard<std::mutex> lock(mutex_);
        subs_.erase(id);
    }

    void set_interfaces(std::vector<net_discover::DiscoveredInterface> items) {
        std::map<SubscriptionId, DiscoveryCallback> subs_copy;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            items_ = std::move(items);
            subs_copy = subs_;
        }
        net_discover::NetDiscoveryEvent ev{};
        ev.kind = net_discover::DiscoveryEventKind::RouteChanged;
        ev.snapshot = items_;
        for (const auto& [id, cb] : subs_copy) {
            (void)id;
            cb(ev);
        }
    }

private:
    mutable std::mutex mutex_{};
    std::vector<net_discover::DiscoveredInterface> items_{};
    SubscriptionId next_id_ = 1;
    std::map<SubscriptionId, DiscoveryCallback> subs_{};
};

class FakeHealthMonitor final : public health_mon::IHealthMonitor {
public:
    common::Result<void> start() override { return common::Result<void>::ok(); }
    void stop() override {}
    void on_interfaces_updated(
        const std::vector<platform::PlatformInterfaceInfo>&) override {}
    common::Result<void> probe_once() override {
        return common::Result<void>::ok();
    }

    std::vector<health_mon::InterfaceHealth> snapshot() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<health_mon::InterfaceHealth> out;
        for (const auto& [k, v] : states_) {
            (void)k;
            out.push_back(v);
        }
        return out;
    }

    std::optional<health_mon::InterfaceHealth> interface_health(
        std::string_view ifname_or_native_id) const override {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = states_.find(std::string(ifname_or_native_id));
        if (it == states_.end()) {
            return std::nullopt;
        }
        return it->second;
    }

    SubscriptionId subscribe(health_mon::HealthTransitionCallback cb) override {
        std::lock_guard<std::mutex> lock(mutex_);
        const SubscriptionId id = next_id_++;
        subs_[id] = std::move(cb);
        return id;
    }

    SubscriptionId subscribe_detailed(
        health_mon::DetailedHealthCallback cb) override {
        (void)cb;
        std::lock_guard<std::mutex> lock(mutex_);
        return next_id_++;
    }

    void unsubscribe(SubscriptionId id) override {
        std::lock_guard<std::mutex> lock(mutex_);
        subs_.erase(id);
    }

    void set_state(const std::string& ifname,
                   uint32_t ifindex,
                   common::WanState state,
                   double stability = 1.0,
                   double rtt_ms = 10.0) {
        common::WanState old_state = common::WanState::DOWN;
        std::map<SubscriptionId, health_mon::HealthTransitionCallback> subs_copy;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (const auto it = states_.find(ifname); it != states_.end()) {
                old_state = it->second.state;
            }
            health_mon::InterfaceHealth h{};
            h.ifname = ifname;
            h.native_id = ifname;
            h.ifindex = ifindex;
            h.state = state;
            h.stability_score = stability;
            h.ewma_rtt_ms = rtt_ms;
            states_[ifname] = h;
            subs_copy = subs_;
        }
        if (old_state != state) {
            for (const auto& [id, cb] : subs_copy) {
                (void)id;
                cb(ifname, old_state, state);
            }
        }
    }

private:
    mutable std::mutex mutex_{};
    std::map<std::string, health_mon::InterfaceHealth> states_{};
    SubscriptionId next_id_ = 1;
    std::map<SubscriptionId, health_mon::HealthTransitionCallback> subs_{};
};

class FakeMptcpNetlinkOps final : public IMptcpNetlinkOps {
public:
    struct RuleCall {
        uint32_t fwmark = 0;
        uint32_t table_id = 0;
        uint32_t priority = 0;
        bool ipv4 = false;
        bool ipv6 = false;
    };

    struct ProbeCall {
        std::string host{};
        uint16_t port = 0;
        uint32_t fwmark = 0;
        bool check_socks5 = false;
    };

    bool is_kernel_mptcp_enabled() const override {
        return kernel_enabled.load(std::memory_order_acquire);
    }

    std::string read_path_manager() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return path_manager;
    }

    common::Result<void> sync_fwmark_rule(uint32_t fwmark,
                                          uint32_t table_id,
                                          uint32_t priority,
                                          bool ipv4,
                                          bool ipv6) override {
        std::function<void()> cb;
        bool fail = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            rule_sync_calls.push_back(
                RuleCall{fwmark, table_id, priority, ipv4, ipv6});
            fail = (fail_fwmark != 0u && fwmark == fail_fwmark);
            if (!fail) {
                active_rule = RuleCall{fwmark, table_id, priority, ipv4, ipv6};
            }
            cb = on_sync_fwmark_rule;
        }
        if (cb) {
            cb();
        }
        if (fail) {
            return common::Result<void>::err(EPERM, "simulated sync_fwmark_rule failure");
        }
        return common::Result<void>::ok();
    }

    common::Result<void> remove_fwmark_rule(uint32_t fwmark,
                                            uint32_t priority) override {
        std::function<void()> cb;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            removed_fwmarks.push_back({fwmark, priority});
            if (active_rule.has_value() && active_rule->fwmark == fwmark) {
                active_rule.reset();
            }
            cb = on_remove_fwmark_rule;
        }
        if (cb) {
            cb();
        }
        return common::Result<void>::ok();
    }

    common::Result<void> sync_mptcp_endpoints(
        const std::vector<MptcpEndpointSpec>& endpoints,
        uint8_t max_subflows) override {
        std::lock_guard<std::mutex> lock(mutex_);
        endpoint_sync_calls.push_back(endpoints);
        last_endpoints = endpoints;
        last_max_subflows = max_subflows;
        return common::Result<void>::ok();
    }

    common::Result<void> flush_mptcp_endpoints() override {
        std::lock_guard<std::mutex> lock(mutex_);
        ++flush_calls;
        last_endpoints.clear();
        return common::Result<void>::ok();
    }

    struct PrimaryBindContext {
        std::string ifname{};
        std::string ipv4{};
        std::string ipv6{};
    };

    void set_primary_bind_context(std::string_view ifname,
                                  std::string_view ipv4,
                                  std::string_view ipv6) override {
        std::lock_guard<std::mutex> lock(mutex_);
        primary_bind_calls.push_back(PrimaryBindContext{
            std::string(ifname), std::string(ipv4), std::string(ipv6)});
    }

    MptcpProbeResult probe_vps_mptcp(std::string_view host,
                                     uint16_t port,
                                     uint32_t fwmark,
                                     std::chrono::milliseconds,
                                     bool check_socks5) override {
        std::function<void()> cb;
        MptcpProbeResult res;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            probe_calls.push_back(
                ProbeCall{std::string(host), port, fwmark, check_socks5});
            res = probe_result;
            if (!check_socks5) {
                res.socks5_supported = false;
            }
            cb = on_probe;
        }
        if (cb) {
            cb();
        }
        return res;
    }

    std::atomic<bool> kernel_enabled{true};
    mutable std::mutex mutex_{};
    std::string path_manager = "kernel";
    MptcpProbeResult probe_result{};
    uint32_t fail_fwmark = 0;
    std::function<void()> on_sync_fwmark_rule{};
    std::function<void()> on_remove_fwmark_rule{};
    std::function<void()> on_probe{};
    std::optional<RuleCall> active_rule{};
    std::vector<RuleCall> rule_sync_calls{};
    std::vector<std::pair<uint32_t, uint32_t>> removed_fwmarks{};
    std::vector<std::vector<MptcpEndpointSpec>> endpoint_sync_calls{};
    std::vector<MptcpEndpointSpec> last_endpoints{};
    uint8_t last_max_subflows = 0;
    int flush_calls = 0;
    std::vector<ProbeCall> probe_calls{};
    std::vector<PrimaryBindContext> primary_bind_calls{};
};

net_discover::DiscoveredInterface make_wan(std::string ifname,
                                           uint32_t ifindex,
                                           std::string ip,
                                           uint32_t table_id,
                                           bool metered = false,
                                           double cost_weight = 1.0,
                                           uint64_t link_speed_bps = 100000000ULL,
                                           bool enabled = true) {
    net_discover::DiscoveredInterface d{};
    d.platform_info.name = ifname;
    d.platform_info.native_id = ifname;
    d.platform_info.ifindex = ifindex;
    d.platform_info.type = platform::PlatformInterfaceType::Ethernet;
    d.platform_info.admin_up = true;
    d.platform_info.carrier_up = true;
    d.platform_info.ipv4_addrs = {{std::move(ip), 24}};
    d.platform_info.link_speed_bps = link_speed_bps;
    d.policy.enabled = enabled;
    d.policy.is_metered = metered;
    d.policy.cost_weight = cost_weight;
    d.effective_fwmark = 0x1000u + ifindex;
    d.effective_table_id = table_id;
    d.is_eligible_wan = true;
    return d;
}

TEST(MptcpTest, DisabledConfigStaysInactive) {
    auto cfg_mgr = std::make_shared<config::ConfigManager>();
    FakeNetDiscovery disc;
    FakeHealthMonitor health;
    diag::AlertRingBuffer alerts(32);

    auto ops = std::make_unique<FakeMptcpNetlinkOps>();
    auto* ops_ptr = ops.get();
    ops_ptr->probe_result = {.reachable = true, .mptcp_capable = true};

    disc.set_interfaces({make_wan("wan0", 10, "10.201.0.2", 1010)});
    health.set_state("wan0", 10, common::WanState::UP_HEALTHY);

    MptcpManager mgr(cfg_mgr, &disc, &health, nullptr, &alerts, std::move(ops),
                     MptcpOptions{.start_local_relay = false});
    mgr.sync_now();

    const auto st = mgr.mptcp_status();
    EXPECT_TRUE(st.supported);
    EXPECT_FALSE(st.enabled);
    EXPECT_FALSE(st.tunnel_active);
    EXPECT_FALSE(mgr.tunnel_active());
    EXPECT_EQ(mgr.local_relay_port(), 0u);
    EXPECT_FALSE(mgr.active_fwmark().has_value());
    EXPECT_TRUE(ops_ptr->probe_calls.empty());
    EXPECT_FALSE(ops_ptr->active_rule.has_value());
}

TEST(MptcpTest, EmptyVpsHostOrZeroPortDoesNotActivate) {
    config::JumpUpConfig cfg{};
    cfg.mptcp.enabled = true;
    cfg.mptcp.vps_host = "";
    cfg.mptcp.vps_port = 0;
    auto cfg_mgr = std::make_shared<config::ConfigManager>(cfg);
    FakeNetDiscovery disc;
    FakeHealthMonitor health;

    auto ops = std::make_unique<FakeMptcpNetlinkOps>();
    auto* ops_ptr = ops.get();
    ops_ptr->probe_result = {.reachable = true, .mptcp_capable = true};

    disc.set_interfaces({make_wan("wan0", 10, "10.201.0.2", 1010)});
    health.set_state("wan0", 10, common::WanState::UP_HEALTHY);

    MptcpManager mgr(cfg_mgr, &disc, &health, nullptr, nullptr, std::move(ops),
                     MptcpOptions{.start_local_relay = false});
    mgr.sync_now();

    EXPECT_FALSE(mgr.tunnel_active());
    EXPECT_FALSE(mgr.active_fwmark().has_value());
    EXPECT_EQ(mgr.local_relay_port(), 0u);
    EXPECT_TRUE(ops_ptr->probe_calls.empty());
}

TEST(MptcpTest, KernelDisabledSurfacesUnsupportedAndFallsBack) {
    config::JumpUpConfig cfg{};
    cfg.mptcp.enabled = true;
    cfg.mptcp.vps_host = "198.51.100.10";
    cfg.mptcp.vps_port = 19045;
    auto cfg_mgr = std::make_shared<config::ConfigManager>(cfg);
    FakeNetDiscovery disc;
    FakeHealthMonitor health;

    auto ops = std::make_unique<FakeMptcpNetlinkOps>();
    auto* ops_ptr = ops.get();
    ops_ptr->kernel_enabled.store(false);
    ops_ptr->probe_result = {.reachable = true, .mptcp_capable = true};

    disc.set_interfaces({make_wan("wan0", 10, "10.201.0.2", 1010)});
    health.set_state("wan0", 10, common::WanState::UP_HEALTHY);

    MptcpManager mgr(cfg_mgr, &disc, &health, nullptr, nullptr, std::move(ops),
                     MptcpOptions{.start_local_relay = false});
    mgr.sync_now();

    const auto st = mgr.mptcp_status();
    EXPECT_FALSE(st.supported);
    EXPECT_TRUE(st.enabled);
    EXPECT_FALSE(st.tunnel_active);
    EXPECT_FALSE(mgr.active_fwmark().has_value());
    EXPECT_TRUE(ops_ptr->probe_calls.empty());
}

TEST(MptcpTest, UnreachableVpsAndFallbackFlagRejectAndEmitSingleAlert) {
    config::JumpUpConfig cfg{};
    cfg.mptcp.enabled = true;
    cfg.mptcp.vps_host = "198.51.100.250";
    cfg.mptcp.vps_port = 19999;
    auto cfg_mgr = std::make_shared<config::ConfigManager>(cfg);
    FakeNetDiscovery disc;
    FakeHealthMonitor health;
    diag::AlertRingBuffer alerts(32);

    auto ops = std::make_unique<FakeMptcpNetlinkOps>();
    auto* ops_ptr = ops.get();
    ops_ptr->probe_result = {
        .reachable = false, .mptcp_capable = false, .error = "timed out"};

    disc.set_interfaces({make_wan("wan0", 10, "10.201.0.2", 1010)});
    health.set_state("wan0", 10, common::WanState::UP_HEALTHY);

    MptcpManager mgr(cfg_mgr, &disc, &health, nullptr, &alerts, std::move(ops),
                     MptcpOptions{.probe_interval = std::chrono::milliseconds(0),
                                  .start_local_relay = false});
    mgr.sync_now();
    mgr.sync_now();

    EXPECT_FALSE(mgr.tunnel_active());
    EXPECT_EQ(mgr.active_fwmark(), std::optional<uint32_t>(0x2000u));
    ASSERT_TRUE(ops_ptr->active_rule.has_value());
    EXPECT_EQ(ops_ptr->active_rule->priority, 20000u);
    EXPECT_EQ(ops_ptr->active_rule->fwmark, 0x2000u);
    EXPECT_EQ(ops_ptr->active_rule->table_id, 1010u);

    const auto alert_list = alerts.recent_alerts();
    ASSERT_EQ(alert_list.size(), 1u);
    EXPECT_EQ(alert_list[0].code, "MPTCP_FALLBACK");

    // Now reachable, but plain TCP (MPTCP_INFO_FLAG_FALLBACK -> mptcp_capable = false).
    ops_ptr->probe_result = {
        .reachable = true,
        .mptcp_capable = false,
        .error = "VPS fell back to plain TCP"};
    mgr.sync_now();
    EXPECT_FALSE(mgr.tunnel_active());
    EXPECT_EQ(alerts.recent_alerts().size(), 1u);
}

TEST(MptcpTest, ReachableMptcpProbesSocks5OnceThenZeroPayloadSteadyState) {
    config::JumpUpConfig cfg{};
    cfg.mptcp.enabled = true;
    cfg.mptcp.vps_host = "198.51.100.10";
    cfg.mptcp.vps_port = 19045;
    auto cfg_mgr = std::make_shared<config::ConfigManager>(cfg);
    FakeNetDiscovery disc;
    FakeHealthMonitor health;

    auto ops = std::make_unique<FakeMptcpNetlinkOps>();
    auto* ops_ptr = ops.get();
    ops_ptr->probe_result = {.reachable = true,
                             .mptcp_capable = true,
                             .socks5_supported = true,
                             .subflows = 2};

    disc.set_interfaces({make_wan("wan0", 10, "10.201.0.2", 1010),
                         make_wan("wan1", 11, "10.202.0.2", 1011)});
    health.set_state("wan0", 10, common::WanState::UP_HEALTHY);
    health.set_state("wan1", 11, common::WanState::UP_HEALTHY);

    MptcpManager mgr(cfg_mgr, &disc, &health, nullptr, nullptr, std::move(ops),
                     MptcpOptions{.probe_interval = std::chrono::milliseconds(0),
                                  .start_local_relay = false});
    mgr.sync_now();
    EXPECT_TRUE(mgr.tunnel_active());

    mgr.tick();
    mgr.tick();

    std::lock_guard<std::mutex> lock(ops_ptr->mutex_);
    ASSERT_EQ(ops_ptr->probe_calls.size(), 3u);
    EXPECT_TRUE(ops_ptr->probe_calls[0].check_socks5);
    EXPECT_FALSE(ops_ptr->probe_calls[1].check_socks5);
    EXPECT_FALSE(ops_ptr->probe_calls[2].check_socks5);
}

TEST(MptcpTest, ActiveEndpointsAndPrimaryWanRuleUpdateOnWanTransitions) {
    config::JumpUpConfig cfg{};
    cfg.mptcp.enabled = true;
    cfg.mptcp.vps_host = "198.51.100.10";
    cfg.mptcp.vps_port = 19045;
    auto cfg_mgr = std::make_shared<config::ConfigManager>(cfg);
    FakeNetDiscovery disc;
    FakeHealthMonitor health;

    auto ops = std::make_unique<FakeMptcpNetlinkOps>();
    auto* ops_ptr = ops.get();
    ops_ptr->probe_result = {.reachable = true, .mptcp_capable = true};

    // wan0 is metered/costly (table 1010), wan1 is unmetered/fast (table 1011).
    disc.set_interfaces(
        {make_wan("wan0", 10, "10.201.0.2", 1010, true, 3.0, 50000000ULL),
         make_wan("wan1", 11, "10.202.0.2", 1011, false, 1.0, 200000000ULL)});
    health.set_state("wan0", 10, common::WanState::UP_HEALTHY);
    health.set_state("wan1", 11, common::WanState::UP_HEALTHY);

    MptcpManager mgr(cfg_mgr, &disc, &health, nullptr, nullptr, std::move(ops),
                     MptcpOptions{.start_local_relay = false});
    mgr.sync_now();

    EXPECT_TRUE(mgr.tunnel_active());
    {
        std::lock_guard<std::mutex> lock(ops_ptr->mutex_);
        ASSERT_TRUE(ops_ptr->active_rule.has_value());
        EXPECT_EQ(ops_ptr->active_rule->table_id, 1011u);
        ASSERT_EQ(ops_ptr->last_endpoints.size(), 2u);
        EXPECT_EQ(ops_ptr->last_endpoints[0].ifname, "wan0");
        EXPECT_EQ(ops_ptr->last_endpoints[1].ifname, "wan1");
    }

    // Re-syncing without topology change should NOT flush/re-add endpoints.
    mgr.sync_now();
    {
        std::lock_guard<std::mutex> lock(ops_ptr->mutex_);
        EXPECT_EQ(ops_ptr->endpoint_sync_calls.size(), 1u);
    }

    // wan1 goes DOWN -> rule moves to wan0 (1010), endpoints shrink to wan0.
    health.set_state("wan1", 11, common::WanState::DOWN);
    mgr.sync_now();
    EXPECT_TRUE(mgr.tunnel_active());
    {
        std::lock_guard<std::mutex> lock(ops_ptr->mutex_);
        ASSERT_TRUE(ops_ptr->active_rule.has_value());
        EXPECT_EQ(ops_ptr->active_rule->table_id, 1010u);
        ASSERT_EQ(ops_ptr->last_endpoints.size(), 1u);
        EXPECT_EQ(ops_ptr->last_endpoints[0].ifname, "wan0");
        EXPECT_EQ(ops_ptr->last_endpoints[0].ip, "10.201.0.2");
    }

    // wan0 also goes DOWN -> 0 active WANs -> deactivates & cleans up.
    health.set_state("wan0", 10, common::WanState::DOWN);
    mgr.sync_now();
    EXPECT_FALSE(mgr.tunnel_active());
    EXPECT_FALSE(mgr.active_fwmark().has_value());
    {
        std::lock_guard<std::mutex> lock(ops_ptr->mutex_);
        EXPECT_FALSE(ops_ptr->active_rule.has_value());
        EXPECT_GE(ops_ptr->flush_calls, 1);
    }
}

TEST(MptcpTest, DynamicEnableDisableAndStopCleanup) {
    auto cfg_mgr = std::make_shared<config::ConfigManager>();
    FakeNetDiscovery disc;
    FakeHealthMonitor health;

    auto ops = std::make_unique<FakeMptcpNetlinkOps>();
    auto* ops_ptr = ops.get();
    ops_ptr->probe_result = {.reachable = true, .mptcp_capable = true};

    disc.set_interfaces({make_wan("wan0", 10, "10.201.0.2", 1010)});
    health.set_state("wan0", 10, common::WanState::UP_HEALTHY);

    MptcpManager mgr(cfg_mgr, &disc, &health, nullptr, nullptr, std::move(ops),
                     MptcpOptions{.probe_interval = std::chrono::milliseconds(50),
                                  .start_local_relay = false});
    ASSERT_TRUE(mgr.start().has_value());
    EXPECT_FALSE(mgr.tunnel_active());

    config::MptcpConfig en{};
    en.enabled = true;
    en.vps_host = "198.51.100.10";
    en.vps_port = 19045;
    mgr.on_config_changed(en);
    EXPECT_TRUE(mgr.tunnel_active());
    EXPECT_EQ(mgr.active_fwmark(), std::optional<uint32_t>(0x2000u));

    config::MptcpConfig dis{};
    dis.enabled = false;
    mgr.on_config_changed(dis);
    EXPECT_FALSE(mgr.tunnel_active());
    EXPECT_FALSE(mgr.active_fwmark().has_value());
    {
        std::lock_guard<std::mutex> lock(ops_ptr->mutex_);
        EXPECT_FALSE(ops_ptr->active_rule.has_value());
        EXPECT_GE(ops_ptr->flush_calls, 1);
    }

    mgr.on_config_changed(en);
    EXPECT_TRUE(mgr.tunnel_active());
    mgr.stop();
    EXPECT_FALSE(mgr.tunnel_active());
    EXPECT_FALSE(mgr.active_fwmark().has_value());
    {
        std::lock_guard<std::mutex> lock(ops_ptr->mutex_);
        EXPECT_FALSE(ops_ptr->active_rule.has_value());
    }
}

TEST(MptcpTest, DynamicEnableDisableInvokesFwmarkCallbackBeforeProbe) {
    auto cfg_mgr = std::make_shared<config::ConfigManager>();
    FakeNetDiscovery disc;
    FakeHealthMonitor health;

    auto ops = std::make_unique<FakeMptcpNetlinkOps>();
    auto* ops_ptr = ops.get();
    ops_ptr->probe_result = {.reachable = true, .mptcp_capable = true};

    disc.set_interfaces({make_wan("wan0", 10, "10.201.0.2", 1010)});
    health.set_state("wan0", 10, common::WanState::UP_HEALTHY);

    std::mutex events_mu;
    std::vector<std::string> events;
    std::vector<std::optional<uint32_t>> cb_fwmarks;
    bool antileak_allows_fwmark = false;
    bool probe_saw_antileak_allowed = false;

    ops_ptr->on_sync_fwmark_rule = [&]() {
        std::lock_guard<std::mutex> lk(events_mu);
        events.push_back("sync_fwmark_rule");
    };
    ops_ptr->on_remove_fwmark_rule = [&]() {
        std::lock_guard<std::mutex> lk(events_mu);
        events.push_back("remove_fwmark_rule");
    };

    MptcpManager* mgr_ptr = nullptr;
    ops_ptr->on_probe = [&]() {
        std::lock_guard<std::mutex> lk(events_mu);
        probe_saw_antileak_allowed = antileak_allows_fwmark;
        events.push_back("probe_vps_mptcp");
    };

    MptcpOptions opts{};
    opts.probe_interval = std::chrono::milliseconds(60000);
    opts.start_local_relay = false;
    opts.on_fwmark_rules_changed = [&]() {
        const auto fw = mgr_ptr->active_fwmark();
        std::lock_guard<std::mutex> lk(events_mu);
        antileak_allows_fwmark = fw.has_value() && *fw != 0u;
        cb_fwmarks.push_back(fw);
        events.push_back("on_fwmark_rules_changed");
    };

    MptcpManager mgr(cfg_mgr, &disc, &health, nullptr, nullptr, std::move(ops),
                     opts);
    mgr_ptr = &mgr;
    ASSERT_TRUE(mgr.start().has_value());
    {
        std::lock_guard<std::mutex> lk(events_mu);
        EXPECT_TRUE(cb_fwmarks.empty());
        events.clear();
    }

    // Simulate POST /api/v1/mptcp dynamic enable through ConfigManager.
    config::MptcpPolicyPatch enable_patch{};
    enable_patch.enabled = true;
    enable_patch.vps_host = "198.51.100.10";
    enable_patch.vps_port = 19045;
    enable_patch.fwmark = 0x2000u;
    ASSERT_TRUE(cfg_mgr->update_mptcp_config(enable_patch).has_value());

    EXPECT_TRUE(mgr.tunnel_active());
    EXPECT_EQ(mgr.active_fwmark(), std::optional<uint32_t>(0x2000u));
    {
        std::lock_guard<std::mutex> lk(events_mu);
        EXPECT_TRUE(probe_saw_antileak_allowed);
        ASSERT_EQ(events.size(), 3u);
        EXPECT_EQ(events[0], "sync_fwmark_rule");
        EXPECT_EQ(events[1], "on_fwmark_rules_changed");
        EXPECT_EQ(events[2], "probe_vps_mptcp");
        ASSERT_EQ(cb_fwmarks.size(), 1u);
        EXPECT_EQ(cb_fwmarks[0], std::optional<uint32_t>(0x2000u));
        events.clear();
        cb_fwmarks.clear();
    }

    // Steady-state tick without fwmark/rule changes must not fire callback.
    mgr.tick();
    {
        std::lock_guard<std::mutex> lk(events_mu);
        EXPECT_TRUE(events.empty());
    }

    // Simulate dynamic disable through ConfigManager.
    config::MptcpPolicyPatch disable_patch{};
    disable_patch.enabled = false;
    ASSERT_TRUE(cfg_mgr->update_mptcp_config(disable_patch).has_value());

    EXPECT_FALSE(mgr.tunnel_active());
    EXPECT_FALSE(mgr.active_fwmark().has_value());
    {
        std::lock_guard<std::mutex> lk(events_mu);
        ASSERT_EQ(events.size(), 2u);
        EXPECT_EQ(events[0], "remove_fwmark_rule");
        EXPECT_EQ(events[1], "on_fwmark_rules_changed");
        ASSERT_EQ(cb_fwmarks.size(), 1u);
        EXPECT_FALSE(cb_fwmarks[0].has_value());
        EXPECT_FALSE(antileak_allows_fwmark);
    }

    mgr.stop();
}

#if defined(__linux__)

class LoopbackEchoServer {
public:
    explicit LoopbackEchoServer(int proto = IPPROTO_TCP) {
        listen_fd_ = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, proto);
        if (listen_fd_ < 0 && proto == IPPROTO_MPTCP) {
            listen_fd_ =
                ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP);
        }
        int one = 1;
        ::setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        struct sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        if (::bind(listen_fd_, reinterpret_cast<const struct sockaddr*>(&addr),
                   sizeof(addr)) == 0 &&
            ::listen(listen_fd_, 16) == 0) {
            socklen_t len = sizeof(addr);
            if (::getsockname(listen_fd_,
                              reinterpret_cast<struct sockaddr*>(&addr),
                              &len) == 0) {
                port_ = ntohs(addr.sin_port);
            }
        }
        thread_ = std::thread([this]() { run(); });
    }

    ~LoopbackEchoServer() {
        stop_ = true;
        if (listen_fd_ >= 0) {
            ::shutdown(listen_fd_, SHUT_RDWR);
            ::close(listen_fd_);
            listen_fd_ = -1;
        }
        if (thread_.joinable()) {
            thread_.join();
        }
    }

    uint16_t port() const noexcept { return port_; }

private:
    void run() {
        while (!stop_) {
            struct pollfd pfd{listen_fd_, POLLIN, 0};
            const int rc = ::poll(&pfd, 1, 50);
            if (rc <= 0) {
                continue;
            }
            const int cfd = ::accept(listen_fd_, nullptr, nullptr);
            if (cfd < 0) {
                continue;
            }
            std::array<uint8_t, 1024> buf{};
            while (!stop_) {
                const ssize_t n = ::recv(cfd, buf.data(), buf.size(), 0);
                if (n <= 0) {
                    break;
                }
                ssize_t off = 0;
                while (off < n) {
                    const ssize_t s =
                        ::send(cfd, buf.data() + off,
                               static_cast<std::size_t>(n - off), MSG_NOSIGNAL);
                    if (s <= 0) {
                        break;
                    }
                    off += s;
                }
            }
            ::close(cfd);
        }
    }

    int listen_fd_ = -1;
    uint16_t port_ = 0;
    std::atomic<bool> stop_{false};
    std::thread thread_{};
};

class LoopbackSocks5Server {
public:
    LoopbackSocks5Server() {
        listen_fd_ =
            ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP);
        int one = 1;
        ::setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        struct sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        if (::bind(listen_fd_, reinterpret_cast<const struct sockaddr*>(&addr),
                   sizeof(addr)) == 0 &&
            ::listen(listen_fd_, 16) == 0) {
            socklen_t len = sizeof(addr);
            if (::getsockname(listen_fd_,
                              reinterpret_cast<struct sockaddr*>(&addr),
                              &len) == 0) {
                port_ = ntohs(addr.sin_port);
            }
        }
        thread_ = std::thread([this]() { run(); });
    }

    ~LoopbackSocks5Server() {
        stop_ = true;
        if (listen_fd_ >= 0) {
            ::shutdown(listen_fd_, SHUT_RDWR);
            ::close(listen_fd_);
            listen_fd_ = -1;
        }
        if (thread_.joinable()) {
            thread_.join();
        }
    }

    uint16_t port() const noexcept { return port_; }

    std::pair<std::string, uint16_t> last_target() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return {last_ip_, last_port_};
    }

    int connect_count() const noexcept {
        return connect_count_.load(std::memory_order_acquire);
    }

private:
    static bool recv_exact(int fd, uint8_t* dst, std::size_t n) {
        std::size_t off = 0;
        while (off < n) {
            const ssize_t r = ::recv(fd, dst + off, n - off, 0);
            if (r <= 0) {
                return false;
            }
            off += static_cast<std::size_t>(r);
        }
        return true;
    }

    void run() {
        while (!stop_) {
            struct pollfd pfd{listen_fd_, POLLIN, 0};
            if (::poll(&pfd, 1, 50) <= 0) {
                continue;
            }
            const int cfd = ::accept(listen_fd_, nullptr, nullptr);
            if (cfd < 0) {
                continue;
            }
            std::array<uint8_t, 3> g{};
            if (!recv_exact(cfd, g.data(), 2) || g[0] != 0x05u || g[1] == 0u) {
                ::close(cfd);
                continue;
            }
            std::vector<uint8_t> methods(g[1]);
            if (!recv_exact(cfd, methods.data(), methods.size())) {
                ::close(cfd);
                continue;
            }
            const std::array<uint8_t, 2> g_rep{0x05u, 0x00u};
            (void)::send(cfd, g_rep.data(), g_rep.size(), MSG_NOSIGNAL);

            std::array<uint8_t, 4> hdr{};
            if (!recv_exact(cfd, hdr.data(), 4) || hdr[0] != 0x05u ||
                hdr[1] != 0x01u || hdr[3] != 0x01u) {
                ::close(cfd);
                continue;
            }
            std::array<uint8_t, 6> addr_port{};
            if (!recv_exact(cfd, addr_port.data(), 6)) {
                ::close(cfd);
                continue;
            }
            char ip_buf[INET_ADDRSTRLEN]{};
            ::inet_ntop(AF_INET, addr_port.data(), ip_buf, sizeof(ip_buf));
            const uint16_t tgt_port = static_cast<uint16_t>(
                (static_cast<uint16_t>(addr_port[4]) << 8) | addr_port[5]);
            {
                std::lock_guard<std::mutex> lock(mutex_);
                last_ip_ = ip_buf;
                last_port_ = tgt_port;
            }
            connect_count_.fetch_add(1, std::memory_order_release);

            const std::array<uint8_t, 10> c_rep{
                0x05u, 0x00u, 0x00u, 0x01u, 127u, 0u, 0u, 1u, 0x1Au, 0xE1u};
            (void)::send(cfd, c_rep.data(), c_rep.size(), MSG_NOSIGNAL);

            std::array<uint8_t, 1024> buf{};
            while (!stop_) {
                const ssize_t n = ::recv(cfd, buf.data(), buf.size(), 0);
                if (n <= 0) {
                    break;
                }
                (void)::send(cfd, buf.data(), static_cast<std::size_t>(n),
                             MSG_NOSIGNAL);
            }
            ::close(cfd);
        }
    }

    int listen_fd_ = -1;
    uint16_t port_ = 0;
    std::atomic<bool> stop_{false};
    std::atomic<int> connect_count_{0};
    mutable std::mutex mutex_{};
    std::string last_ip_{};
    uint16_t last_port_ = 0;
    std::thread thread_{};
};

int connect_bound_loopback(uint16_t target_port, uint16_t* out_local_port) {
    const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP);
    if (fd < 0) {
        return -1;
    }
    struct sockaddr_in loc{};
    loc.sin_family = AF_INET;
    loc.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    loc.sin_port = 0;
    if (::bind(fd, reinterpret_cast<const struct sockaddr*>(&loc), sizeof(loc)) <
        0) {
        ::close(fd);
        return -1;
    }
    socklen_t llen = sizeof(loc);
    if (::getsockname(fd, reinterpret_cast<struct sockaddr*>(&loc), &llen) <
        0) {
        ::close(fd);
        return -1;
    }
    if (out_local_port != nullptr) {
        *out_local_port = ntohs(loc.sin_port);
    }

    struct sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    dst.sin_port = htons(target_port);
    if (::connect(fd, reinterpret_cast<const struct sockaddr*>(&dst),
                  sizeof(dst)) < 0) {
        ::close(fd);
        return -1;
    }
    return fd;
}

TEST(MptcpTest, LocalLoopbackRawRelayRoundtrip) {
    LoopbackEchoServer echo_srv(IPPROTO_TCP);
    ASSERT_NE(echo_srv.port(), 0u);

    config::JumpUpConfig cfg{};
    cfg.mptcp.enabled = true;
    cfg.mptcp.vps_host = "127.0.0.1";
    cfg.mptcp.vps_port = echo_srv.port();
    auto cfg_mgr = std::make_shared<config::ConfigManager>(cfg);
    FakeNetDiscovery disc;
    FakeHealthMonitor health;

    auto ops = std::make_unique<FakeMptcpNetlinkOps>();
    ops->probe_result = {.reachable = true,
                         .mptcp_capable = true,
                         .socks5_supported = false};

    disc.set_interfaces({make_wan("lo", 1, "127.0.0.1", 1001)});
    health.set_state("lo", 1, common::WanState::UP_HEALTHY);

    MptcpManager mgr(cfg_mgr, &disc, &health, nullptr, nullptr, std::move(ops),
                     MptcpOptions{.allow_unpriv_fallback = true});
    mgr.sync_now();

    ASSERT_TRUE(mgr.tunnel_active());
    const uint16_t rport = mgr.local_relay_port();
    ASSERT_NE(rport, 0u);

    uint16_t client_port = 0;
    const int cfd = connect_bound_loopback(rport, &client_port);
    ASSERT_GE(cfd, 0);

    const std::string payload = "hello-mptcp-raw";
    ASSERT_EQ(::send(cfd, payload.data(), payload.size(), MSG_NOSIGNAL),
              static_cast<ssize_t>(payload.size()));

    std::string recvd(payload.size(), '\0');
    std::size_t got = 0;
    while (got < recvd.size()) {
        struct pollfd pfd{cfd, POLLIN, 0};
        ASSERT_GT(::poll(&pfd, 1, 2000), 0);
        const ssize_t n = ::recv(cfd, recvd.data() + got, recvd.size() - got, 0);
        ASSERT_GT(n, 0);
        got += static_cast<std::size_t>(n);
    }
    EXPECT_EQ(recvd, payload);
    ::close(cfd);
    mgr.stop();
}

TEST(MptcpTest, RegisterRedirectAndSocks5LoopbackRelayRoundtrip) {
    LoopbackSocks5Server s5_srv;
    ASSERT_NE(s5_srv.port(), 0u);

    config::JumpUpConfig cfg{};
    cfg.mptcp.enabled = true;
    cfg.mptcp.vps_host = "127.0.0.1";
    cfg.mptcp.vps_port = s5_srv.port();
    auto cfg_mgr = std::make_shared<config::ConfigManager>(cfg);
    FakeNetDiscovery disc;
    FakeHealthMonitor health;

    auto ops = std::make_unique<FakeMptcpNetlinkOps>();
    ops->probe_result = {.reachable = true,
                         .mptcp_capable = true,
                         .socks5_supported = true};

    disc.set_interfaces({make_wan("lo", 1, "127.0.0.1", 1001)});
    health.set_state("lo", 1, common::WanState::UP_HEALTHY);

    MptcpManager mgr(cfg_mgr, &disc, &health, nullptr, nullptr, std::move(ops),
                     MptcpOptions{.allow_unpriv_fallback = true});
    mgr.sync_now();

    ASSERT_TRUE(mgr.tunnel_active());
    const uint16_t rport = mgr.local_relay_port();
    ASSERT_NE(rport, 0u);

    // 1. Register redirect, connect, and verify SOCKS5 CONNECT target + echo.
    const int cfd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP);
    ASSERT_GE(cfd, 0);
    struct sockaddr_in loc{};
    loc.sin_family = AF_INET;
    loc.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    loc.sin_port = 0;
    ASSERT_EQ(
        ::bind(cfd, reinterpret_cast<const struct sockaddr*>(&loc), sizeof(loc)),
        0);
    socklen_t llen = sizeof(loc);
    ASSERT_EQ(
        ::getsockname(cfd, reinterpret_cast<struct sockaddr*>(&loc), &llen), 0);
    const uint16_t client_port = ntohs(loc.sin_port);
    mgr.register_redirect(42u, client_port, "198.51.100.55", 6881u);

    struct sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    dst.sin_port = htons(rport);
    ASSERT_EQ(::connect(cfd, reinterpret_cast<const struct sockaddr*>(&dst),
                        sizeof(dst)),
              0);

    const std::string payload = "ping-socks5";
    ASSERT_EQ(::send(cfd, payload.data(), payload.size(), MSG_NOSIGNAL),
              static_cast<ssize_t>(payload.size()));
    std::string recvd(payload.size(), '\0');
    std::size_t got = 0;
    while (got < recvd.size()) {
        struct pollfd pfd{cfd, POLLIN, 0};
        ASSERT_GT(::poll(&pfd, 1, 2000), 0);
        const ssize_t n = ::recv(cfd, recvd.data() + got, recvd.size() - got, 0);
        ASSERT_GT(n, 0);
        got += static_cast<std::size_t>(n);
    }
    EXPECT_EQ(recvd, payload);
    const auto [tgt_ip, tgt_port] = s5_srv.last_target();
    EXPECT_EQ(tgt_ip, "198.51.100.55");
    EXPECT_EQ(tgt_port, 6881u);
    ::close(cfd);

    // 2. Unregister before connect -> relay drops without hitting SOCKS5 upstream.
    const int prev_count = s5_srv.connect_count();
    const int cfd2 = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP);
    ASSERT_GE(cfd2, 0);
    loc.sin_port = 0;
    ASSERT_EQ(
        ::bind(cfd2, reinterpret_cast<const struct sockaddr*>(&loc), sizeof(loc)),
        0);
    ASSERT_EQ(
        ::getsockname(cfd2, reinterpret_cast<struct sockaddr*>(&loc), &llen),
        0);
    const uint16_t cport2 = ntohs(loc.sin_port);
    mgr.register_redirect(99u, cport2, "198.51.100.99", 6882u);
    mgr.unregister_redirect(99u);
    ASSERT_EQ(::connect(cfd2, reinterpret_cast<const struct sockaddr*>(&dst),
                        sizeof(dst)),
              0);
    struct pollfd pfd2{cfd2, POLLIN, 0};
    ASSERT_GT(::poll(&pfd2, 1, 2000), 0);
    std::array<uint8_t, 16> eof_buf{};
    EXPECT_EQ(::recv(cfd2, eof_buf.data(), eof_buf.size(), 0), 0);
    EXPECT_EQ(s5_srv.connect_count(), prev_count);
    ::close(cfd2);

    mgr.stop();
}

TEST(MptcpTest, ConsecutiveRelayFailuresTriggerArchitectureAFallback) {
    // Pick an unused closed port on 127.0.0.1.
    int tmp_fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP);
    ASSERT_GE(tmp_fd, 0);
    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    ASSERT_EQ(::bind(tmp_fd, reinterpret_cast<const struct sockaddr*>(&addr),
                     sizeof(addr)),
              0);
    socklen_t len = sizeof(addr);
    ASSERT_EQ(
        ::getsockname(tmp_fd, reinterpret_cast<struct sockaddr*>(&addr), &len),
        0);
    const uint16_t closed_port = ntohs(addr.sin_port);
    ::close(tmp_fd);

    config::JumpUpConfig cfg{};
    cfg.mptcp.enabled = true;
    cfg.mptcp.vps_host = "127.0.0.1";
    cfg.mptcp.vps_port = closed_port;
    auto cfg_mgr = std::make_shared<config::ConfigManager>(cfg);
    FakeNetDiscovery disc;
    FakeHealthMonitor health;
    diag::AlertRingBuffer alerts(32);

    auto ops = std::make_unique<FakeMptcpNetlinkOps>();
    ops->probe_result = {.reachable = true,
                         .mptcp_capable = true,
                         .socks5_supported = false};

    disc.set_interfaces({make_wan("lo", 1, "127.0.0.1", 1001)});
    health.set_state("lo", 1, common::WanState::UP_HEALTHY);

    MptcpManager mgr(cfg_mgr, &disc, &health, nullptr, &alerts, std::move(ops),
                     MptcpOptions{.allow_unpriv_fallback = true});
    mgr.sync_now();
    ASSERT_TRUE(mgr.tunnel_active());
    const uint16_t rport = mgr.local_relay_port();
    ASSERT_NE(rport, 0u);

    for (int attempt = 0; attempt < 2; ++attempt) {
        uint16_t cport = 0;
        const int cfd = connect_bound_loopback(rport, &cport);
        ASSERT_GE(cfd, 0);
        struct pollfd pfd{cfd, POLLIN, 0};
        (void)::poll(&pfd, 1, 1000);
        ::close(cfd);
    }

    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (mgr.tunnel_active() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    EXPECT_FALSE(mgr.tunnel_active());
    const auto alert_list = alerts.recent_alerts();
    ASSERT_FALSE(alert_list.empty());
    EXPECT_EQ(alert_list[0].code, "MPTCP_FALLBACK");
    mgr.stop();
}

TEST(MptcpTest, RealLinuxProbeDetectsMptcpVsPlainTcpAndZeroPayloadSafety) {
    auto ops = create_default_mptcp_ops(nullptr, nullptr, true);
    if (!ops->is_kernel_mptcp_enabled()) {
        GTEST_SKIP() << "Kernel net.mptcp.enabled != 1; skipping live MPTCP probe test";
    }

    // 1. Plain IPPROTO_TCP server must be rejected via MPTCP_INFO_FLAG_FALLBACK.
    LoopbackEchoServer tcp_srv(IPPROTO_TCP);
    ASSERT_NE(tcp_srv.port(), 0u);
    const auto tcp_res = ops->probe_vps_mptcp(
        "127.0.0.1", tcp_srv.port(), 0u, std::chrono::milliseconds(1000), false);
    EXPECT_TRUE(tcp_res.reachable);
    EXPECT_FALSE(tcp_res.mptcp_capable);

    // 2. Real IPPROTO_MPTCP loopback server with zero-payload probe + SOCKS5 check.
    const int mfd =
        ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_MPTCP);
    ASSERT_GE(mfd, 0);
    int one = 1;
    ::setsockopt(mfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    ASSERT_EQ(
        ::bind(mfd, reinterpret_cast<const struct sockaddr*>(&addr), sizeof(addr)),
        0);
    ASSERT_EQ(::listen(mfd, 8), 0);
    socklen_t alen = sizeof(addr);
    ASSERT_EQ(
        ::getsockname(mfd, reinterpret_cast<struct sockaddr*>(&addr), &alen), 0);
    const uint16_t mport = ntohs(addr.sin_port);

    std::atomic<bool> stop_srv{false};
    std::atomic<int> first_conn_bytes{0};
    std::thread srv_thread([&]() {
        int conn_idx = 0;
        while (!stop_srv) {
            struct pollfd pfd{mfd, POLLIN, 0};
            if (::poll(&pfd, 1, 50) <= 0) {
                continue;
            }
            const int cfd = ::accept(mfd, nullptr, nullptr);
            if (cfd < 0) {
                continue;
            }
            ++conn_idx;
            std::array<uint8_t, 16> buf{};
            struct pollfd cpfd{cfd, POLLIN, 0};
            ssize_t n = 0;
            if (::poll(&cpfd, 1, 300) > 0) {
                n = ::recv(cfd, buf.data(), buf.size(), 0);
            }
            if (conn_idx == 1) {
                first_conn_bytes.store(static_cast<int>(std::max<ssize_t>(0, n)));
            } else if (n >= 3 && buf[0] == 0x05u) {
                const std::array<uint8_t, 2> rep{0x05u, 0x00u};
                (void)::send(cfd, rep.data(), rep.size(), MSG_NOSIGNAL);
            }
            ::close(cfd);
        }
    });

    const auto r_zero = ops->probe_vps_mptcp(
        "127.0.0.1", mport, 0u, std::chrono::milliseconds(1000), false);
    EXPECT_TRUE(r_zero.reachable);
    EXPECT_TRUE(r_zero.mptcp_capable);
    EXPECT_FALSE(r_zero.socks5_supported);
    EXPECT_EQ(first_conn_bytes.load(), 0);

    const auto r_s5 = ops->probe_vps_mptcp(
        "127.0.0.1", mport, 0u, std::chrono::milliseconds(1000), true);
    EXPECT_TRUE(r_s5.reachable);
    EXPECT_TRUE(r_s5.mptcp_capable);
    EXPECT_TRUE(r_s5.socks5_supported);

    stop_srv = true;
    ::shutdown(mfd, SHUT_RDWR);
    ::close(mfd);
    srv_thread.join();
}

TEST(MptcpTest, NetnsLinuxOpsRuleAndEndpointSync) {
    if (std::getenv("JUMPUP_TEST_NETNS_MPTCP") == nullptr) {
        GTEST_SKIP() << "Set JUMPUP_TEST_NETNS_MPTCP=1 inside unshare -Urn "
                        "to run live netns rule/endpoint sync test";
    }
    auto ops = create_default_mptcp_ops(nullptr, nullptr, true);
    ASSERT_TRUE(ops->sync_fwmark_rule(0x2000u, 1010u, 20000u, true, false)
                    .has_value());
    ASSERT_TRUE(ops->sync_fwmark_rule(0x2000u, 1011u, 20000u, true, false)
                    .has_value());
    ASSERT_TRUE(
        ops->sync_mptcp_endpoints(
               {MptcpEndpointSpec{"lo", "127.0.0.1", false, 1u, 1011u}}, 4u)
            .has_value());
    ASSERT_TRUE(ops->flush_mptcp_endpoints().has_value());
    ASSERT_TRUE(ops->remove_fwmark_rule(0x2000u, 20000u).has_value());
}

TEST(MptcpTest, ActiveFwmarkPublishedBeforeSyncFwmarkRuleForConcurrentRouteSync) {
    auto cfg_mgr = std::make_shared<config::ConfigManager>();
    config::MptcpPolicyPatch patch{};
    patch.enabled = true;
    patch.vps_host = "198.51.100.10";
    patch.vps_port = 19045;
    patch.fwmark = 0x2000u;
    ASSERT_TRUE(cfg_mgr->update_mptcp_config(patch).has_value());

    FakeNetDiscovery disc;
    FakeHealthMonitor health;
    disc.set_interfaces({make_wan("wan0", 10, "10.201.0.2", 1010)});
    health.set_state("wan0", 10, common::WanState::UP_HEALTHY);

    auto ops = std::make_unique<FakeMptcpNetlinkOps>();
    auto* ops_ptr = ops.get();
    ops_ptr->probe_result = {.reachable = true, .mptcp_capable = true};

    std::atomic<bool> saw_sync{false};
    std::optional<uint32_t> observed_fwmark_during_sync;
    MptcpManager* mgr_ptr = nullptr;
    ops_ptr->on_sync_fwmark_rule = [&]() {
        if (mgr_ptr != nullptr) {
            observed_fwmark_during_sync = mgr_ptr->active_fwmark();
        }
        saw_sync.store(true, std::memory_order_release);
    };

    MptcpOptions opts{};
    opts.probe_interval = std::chrono::milliseconds(60000);
    opts.start_local_relay = false;

    MptcpManager mgr(cfg_mgr, &disc, &health, nullptr, nullptr, std::move(ops),
                     opts);
    mgr_ptr = &mgr;
    ASSERT_TRUE(mgr.start().has_value());
    mgr.sync_now();

    EXPECT_TRUE(saw_sync.load(std::memory_order_acquire));
    EXPECT_EQ(observed_fwmark_during_sync, std::optional<uint32_t>(0x2000u));
    EXPECT_TRUE(mgr.tunnel_active());
    mgr.stop();
}

TEST(MptcpTest, RecordsPrimaryBindContextOnOpsAndDeactivation) {
    config::JumpUpConfig cfg{};
    cfg.mptcp.enabled = true;
    cfg.mptcp.vps_host = "198.51.100.10";
    cfg.mptcp.vps_port = 19045;
    auto cfg_mgr = std::make_shared<config::ConfigManager>(cfg);
    FakeNetDiscovery disc;
    FakeHealthMonitor health;

    auto ops = std::make_unique<FakeMptcpNetlinkOps>();
    auto* ops_ptr = ops.get();
    ops_ptr->probe_result = {.reachable = true, .mptcp_capable = true};

    auto wan0 = make_wan("wan0", 10, "10.201.0.2", 1010, true, 3.0, 50000000ULL);
    auto wan1 =
        make_wan("wan1", 11, "10.202.0.2", 1011, false, 1.0, 200000000ULL);
    wan1.platform_info.ipv6_addrs.push_back({"2001:db8::2", 64});
    disc.set_interfaces({wan0, wan1});
    health.set_state("wan0", 10, common::WanState::UP_HEALTHY);
    health.set_state("wan1", 11, common::WanState::UP_HEALTHY);

    MptcpManager mgr(cfg_mgr, &disc, &health, nullptr, nullptr, std::move(ops),
                     MptcpOptions{.start_local_relay = false});
    mgr.sync_now();

    {
        std::lock_guard<std::mutex> lock(ops_ptr->mutex_);
        ASSERT_FALSE(ops_ptr->primary_bind_calls.empty());
        const auto& last = ops_ptr->primary_bind_calls.back();
        EXPECT_EQ(last.ifname, "wan1");
        EXPECT_EQ(last.ipv4, "10.202.0.2");
        EXPECT_EQ(last.ipv6, "2001:db8::2");
    }

    health.set_state("wan1", 11, common::WanState::DOWN);
    mgr.sync_now();
    {
        std::lock_guard<std::mutex> lock(ops_ptr->mutex_);
        const auto& last = ops_ptr->primary_bind_calls.back();
        EXPECT_EQ(last.ifname, "wan0");
        EXPECT_EQ(last.ipv4, "10.201.0.2");
        EXPECT_EQ(last.ipv6, "");
    }

    health.set_state("wan0", 10, common::WanState::DOWN);
    mgr.sync_now();
    {
        std::lock_guard<std::mutex> lock(ops_ptr->mutex_);
        const auto& last = ops_ptr->primary_bind_calls.back();
        EXPECT_EQ(last.ifname, "");
        EXPECT_EQ(last.ipv4, "");
        EXPECT_EQ(last.ipv6, "");
    }
}

TEST(MptcpTest, UnprivilegedProbeBindsPrimaryInterfaceAndSkipsMissingFamily) {
    auto ops = create_default_mptcp_ops(nullptr, nullptr, true);
    if (!ops->is_kernel_mptcp_enabled()) {
        GTEST_SKIP()
            << "Kernel net.mptcp.enabled != 1; skipping live MPTCP probe test";
    }

    const int mfd =
        ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_MPTCP);
    ASSERT_GE(mfd, 0);
    int one = 1;
    ::setsockopt(mfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    ASSERT_EQ(
        ::bind(mfd, reinterpret_cast<const struct sockaddr*>(&addr), sizeof(addr)),
        0);
    ASSERT_EQ(::listen(mfd, 8), 0);
    socklen_t alen = sizeof(addr);
    ASSERT_EQ(
        ::getsockname(mfd, reinterpret_cast<struct sockaddr*>(&addr), &alen), 0);
    const uint16_t mport = ntohs(addr.sin_port);

    std::atomic<bool> stop_srv{false};
    std::thread srv_thread([&]() {
        while (!stop_srv) {
            struct pollfd pfd{mfd, POLLIN, 0};
            if (::poll(&pfd, 1, 50) <= 0) {
                continue;
            }
            const int cfd = ::accept(mfd, nullptr, nullptr);
            if (cfd >= 0) {
                ::close(cfd);
            }
        }
    });

    // 1. Primary context with IPv4 ("lo", "127.0.0.1") succeeds even with
    //    non-zero fwmark when unprivileged via SO_BINDTODEVICE + bind(127.0.0.1).
    ops->set_primary_bind_context("lo", "127.0.0.1", "");
    const auto r_ok = ops->probe_vps_mptcp(
        "127.0.0.1", mport, 0x2000u, std::chrono::milliseconds(1000), false);
    EXPECT_TRUE(r_ok.reachable) << r_ok.error;
    EXPECT_TRUE(r_ok.mptcp_capable) << r_ok.error;

    if (::geteuid() != 0) {
        // 2. Primary context missing IPv4 must skip AF_INET instead of leaking
        //    unmarked over main.
        ops->set_primary_bind_context("lo", "", "::1");
        const auto r_no_v4 = ops->probe_vps_mptcp(
            "127.0.0.1", mport, 0x2000u, std::chrono::milliseconds(1000), false);
        EXPECT_FALSE(r_no_v4.reachable);
        EXPECT_EQ(r_no_v4.err_no, EADDRNOTAVAIL);

        // 3. Empty primary context must fail rather than leaking unmarked.
        ops->set_primary_bind_context("", "", "");
        const auto r_empty = ops->probe_vps_mptcp(
            "127.0.0.1", mport, 0x2000u, std::chrono::milliseconds(1000), false);
        EXPECT_FALSE(r_empty.reachable);
        EXPECT_EQ(r_empty.err_no, EPERM);
    }

    stop_srv = true;
    ::shutdown(mfd, SHUT_RDWR);
    ::close(mfd);
    srv_thread.join();
}

TEST(MptcpTest, UnprivilegedRelayRejectsUpstreamWhenPrimaryIpMissingForFamily) {
    if (::geteuid() == 0) {
        GTEST_SKIP() << "Test requires unprivileged SO_MARK EPERM";
    }

    LoopbackEchoServer echo_srv(IPPROTO_TCP);
    ASSERT_NE(echo_srv.port(), 0u);

    config::JumpUpConfig cfg{};
    cfg.mptcp.enabled = true;
    cfg.mptcp.vps_host = "127.0.0.1";
    cfg.mptcp.vps_port = echo_srv.port();
    auto cfg_mgr = std::make_shared<config::ConfigManager>(cfg);
    FakeNetDiscovery disc;
    FakeHealthMonitor health;

    auto ops = std::make_unique<FakeMptcpNetlinkOps>();
    ops->probe_result = {.reachable = true,
                         .mptcp_capable = true,
                         .socks5_supported = false};

    // Provide only an IPv6 address on "lo" so AF_INET upstream (127.0.0.1) has
    // no matching primary IPv4 and must be skipped rather than leaking unmarked.
    auto lo_v6_only = make_wan("lo", 1, "127.0.0.1", 1001);
    lo_v6_only.platform_info.ipv4_addrs.clear();
    lo_v6_only.platform_info.ipv6_addrs.push_back({"::1", 128});
    disc.set_interfaces({lo_v6_only});
    health.set_state("lo", 1, common::WanState::UP_HEALTHY);

    MptcpManager mgr(cfg_mgr, &disc, &health, nullptr, nullptr, std::move(ops),
                     MptcpOptions{.allow_unpriv_fallback = true});
    mgr.sync_now();
    ASSERT_TRUE(mgr.tunnel_active());
    const uint16_t rport = mgr.local_relay_port();
    ASSERT_NE(rport, 0u);

    uint16_t cport = 0;
    const int cfd = connect_bound_loopback(rport, &cport);
    ASSERT_GE(cfd, 0);
    struct pollfd pfd{cfd, POLLIN, 0};
    ASSERT_GT(::poll(&pfd, 1, 2000), 0);
    std::array<uint8_t, 16> buf{};
    EXPECT_EQ(::recv(cfd, buf.data(), buf.size(), 0), 0);
    ::close(cfd);
    mgr.stop();
}

#endif

TEST(MptcpTest, ConcurrentConfigChangeMidProbeDoesNotPoisonSocks5Probe) {
    config::JumpUpConfig cfg{};
    cfg.mptcp.enabled = true;
    cfg.mptcp.vps_host = "127.0.0.1";
    cfg.mptcp.vps_port = 1080;
    cfg.mptcp.fwmark = 0x2000u;
    auto cfg_mgr = std::make_shared<config::ConfigManager>(cfg);
    FakeNetDiscovery disc;
    FakeHealthMonitor health;
    disc.set_interfaces({make_wan("wan0", 2, "10.201.0.2", 200)});
    health.set_state("wan0", 2, common::WanState::UP_HEALTHY);

    auto ops = std::make_unique<FakeMptcpNetlinkOps>();
    auto* ops_ptr = ops.get();
    ops->probe_result = {.reachable = true,
                         .mptcp_capable = true,
                         .socks5_supported = false};

    MptcpManager mgr(cfg_mgr, &disc, &health, nullptr, nullptr, std::move(ops),
                     MptcpOptions{.start_local_relay = false});

    std::thread updater;
    ops_ptr->on_probe = [&]() {
        if (ops_ptr->probe_calls.size() == 1u) {
            config::MptcpConfig next = cfg.mptcp;
            next.vps_port = 1081;
            {
                std::lock_guard<std::mutex> lk(ops_ptr->mutex_);
                ops_ptr->probe_result = {.reachable = true,
                                         .mptcp_capable = true,
                                         .socks5_supported = true};
            }
            updater = std::thread([&mgr, next]() { mgr.on_config_changed(next); });
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
        }
    };

    mgr.sync_now();
    if (updater.joinable()) {
        updater.join();
    }

    ASSERT_GE(ops_ptr->probe_calls.size(), 2u);
    EXPECT_EQ(ops_ptr->probe_calls[1].port, 1081u);
    EXPECT_TRUE(ops_ptr->probe_calls[1].check_socks5);
    EXPECT_TRUE(mgr.tunnel_active());

    // Subsequent sync on 1081 reuses the 1081 SOCKS5 probe result (no re-probe).
    mgr.sync_now();
    ASSERT_GE(ops_ptr->probe_calls.size(), 3u);
    EXPECT_EQ(ops_ptr->probe_calls.back().port, 1081u);
    EXPECT_FALSE(ops_ptr->probe_calls.back().check_socks5);
    mgr.stop();
}

TEST(MptcpTest, FailedRuleSyncOnFwmarkChangeClearsRulesInstalledAndActiveFwmark) {
    config::JumpUpConfig cfg{};
    cfg.mptcp.enabled = true;
    cfg.mptcp.vps_host = "127.0.0.1";
    cfg.mptcp.vps_port = 1080;
    cfg.mptcp.fwmark = 0x2000u;
    auto cfg_mgr = std::make_shared<config::ConfigManager>(cfg);
    FakeNetDiscovery disc;
    FakeHealthMonitor health;
    disc.set_interfaces({make_wan("wan0", 2, "10.201.0.2", 200)});
    health.set_state("wan0", 2, common::WanState::UP_HEALTHY);

    auto ops = std::make_unique<FakeMptcpNetlinkOps>();
    auto* ops_ptr = ops.get();
    ops->probe_result = {.reachable = true,
                         .mptcp_capable = true,
                         .socks5_supported = false};

    MptcpManager mgr(cfg_mgr, &disc, &health, nullptr, nullptr, std::move(ops),
                     MptcpOptions{.start_local_relay = false});
    mgr.sync_now();
    EXPECT_EQ(mgr.active_fwmark(), std::optional<uint32_t>(0x2000u));

    ops_ptr->fail_fwmark = 0x2005u;
    config::MptcpConfig next = cfg.mptcp;
    next.fwmark = 0x2005u;
    mgr.on_config_changed(next);

    EXPECT_FALSE(mgr.active_fwmark().has_value());
    EXPECT_FALSE(ops_ptr->active_rule.has_value());

    // Recovering fwmark sync must retry sync_fwmark_rule because rules_installed_ was cleared.
    ops_ptr->fail_fwmark = 0u;
    const std::size_t calls_before = ops_ptr->rule_sync_calls.size();
    mgr.sync_now();
    EXPECT_GT(ops_ptr->rule_sync_calls.size(), calls_before);
    EXPECT_EQ(mgr.active_fwmark(), std::optional<uint32_t>(0x2005u));
    mgr.stop();
}

}  // namespace
