#include "jumpup/recovery_mgr/recovery_mgr.hpp"

#include "jumpup/diag/diagnostics.hpp"
#include "jumpup/health_mon/health_mon.hpp"
#include "jumpup/net_discover/net_discover.hpp"
#include "jumpup/peer_sched/peer_sched.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace jumpup;
using namespace jumpup::recovery_mgr;

class MockEngineControl final : public EngineControl {
public:
    struct DisconnectCall {
        std::string ifname{};
        std::vector<std::string> local_ips{};
    };

    void disconnect_peers_on_wan(
        std::string_view ifname,
        const std::vector<std::string>& local_ips) override {
        disconnect_calls.push_back(DisconnectCall{std::string(ifname), local_ips});
        events.push_back("disconnect:" + std::string(ifname));
    }

    void sync_wan_network_policy() override {
        ++sync_calls;
        events.push_back("sync");
    }

    void reannounce_healthy_wans() override {
        ++reannounce_calls;
        events.push_back("reannounce");
    }

    void set_all_wans_down_pause(bool paused) override {
        pause_calls.push_back(paused);
        events.push_back(std::string("pause:") + (paused ? "1" : "0"));
    }

    void reset() {
        disconnect_calls.clear();
        sync_calls = 0;
        reannounce_calls = 0;
        pause_calls.clear();
        events.clear();
    }

    std::vector<DisconnectCall> disconnect_calls{};
    int sync_calls = 0;
    int reannounce_calls = 0;
    std::vector<bool> pause_calls{};
    std::vector<std::string> events{};
};

net_discover::DiscoveredInterface make_disc(std::string ifname,
                                            uint32_t ifindex,
                                            std::string ipv4,
                                            bool enabled = true) {
    net_discover::DiscoveredInterface d{};
    d.platform_info.name = ifname;
    d.platform_info.native_id = ifname;
    d.platform_info.ifindex = ifindex;
    d.platform_info.type = platform::PlatformInterfaceType::Virtual;
    d.platform_info.admin_up = true;
    d.platform_info.carrier_up = true;
    if (!ipv4.empty()) {
        d.platform_info.ipv4_addrs.push_back({ipv4, 24});
    }
    d.policy.enabled = enabled;
    d.effective_fwmark = 0x1000u + ifindex;
    d.effective_table_id = 1000u + ifindex;
    d.is_eligible_wan = enabled;
    return d;
}

health_mon::InterfaceHealth make_health(std::string ifname,
                                        uint32_t ifindex,
                                        common::WanState state) {
    health_mon::InterfaceHealth h{};
    h.ifname = ifname;
    h.native_id = ifname;
    h.ifindex = ifindex;
    h.state = state;
    return h;
}

TEST(RecoveryMgrTest, DegradedPreservesSocketsWhileDownAbortsAndReannounces) {
    auto cfg = std::make_shared<config::ConfigManager>();
    diag::AlertRingBuffer alerts(32);
    MockEngineControl ctrl;

    RecoveryManager mgr(&ctrl, cfg, nullptr, nullptr, nullptr, &alerts);
    mgr.seed_interfaces({
        make_disc("wan0", 3, "10.201.0.2"),
        make_disc("wan1", 4, "10.202.0.2"),
    });
    mgr.seed_health({
        make_health("wan0", 3, common::WanState::UP_HEALTHY),
        make_health("wan1", 4, common::WanState::UP_HEALTHY),
    });

    // DEGRADED must NOT disconnect sockets or pause (T1-F13-03)
    health_mon::HealthTransitionEvent deg{};
    deg.ifname = "wan0";
    deg.native_id = "wan0";
    deg.old_state = common::WanState::UP_HEALTHY;
    deg.new_state = common::WanState::DEGRADED;
    deg.health = make_health("wan0", 3, common::WanState::DEGRADED);
    mgr.on_health_transition(deg);

    EXPECT_TRUE(ctrl.disconnect_calls.empty());
    EXPECT_TRUE(ctrl.pause_calls.empty());
    EXPECT_EQ(ctrl.sync_calls, 1);

    ctrl.reset();

    // DOWN immediately syncs policy, disconnects cached IPs, and reannounces on wan1 (T1-F14-01/02)
    health_mon::HealthTransitionEvent down{};
    down.ifname = "wan0";
    down.native_id = "wan0";
    down.old_state = common::WanState::DEGRADED;
    down.new_state = common::WanState::DOWN;
    down.health = make_health("wan0", 3, common::WanState::DOWN);
    mgr.on_health_transition(down);

    ASSERT_EQ(ctrl.disconnect_calls.size(), 1u);
    EXPECT_EQ(ctrl.disconnect_calls[0].ifname, "wan0");
    ASSERT_EQ(ctrl.disconnect_calls[0].local_ips.size(), 1u);
    EXPECT_EQ(ctrl.disconnect_calls[0].local_ips[0], "10.201.0.2");
    EXPECT_EQ(ctrl.sync_calls, 1);
    EXPECT_EQ(ctrl.reannounce_calls, 1);
    EXPECT_TRUE(ctrl.pause_calls.empty());
    ASSERT_GE(ctrl.events.size(), 3u);
    EXPECT_EQ(ctrl.events[0], "sync");
    EXPECT_EQ(ctrl.events[1], "disconnect:wan0");
    EXPECT_EQ(ctrl.events[2], "reannounce");
    EXPECT_GE(alerts.size(), 1u);
}

TEST(RecoveryMgrTest, IdempotentDisableAllWansDownPauseAndRecovery) {
    auto cfg = std::make_shared<config::ConfigManager>();
    MockEngineControl ctrl;
    RecoveryManager mgr(&ctrl, cfg);

    mgr.seed_interfaces({
        make_disc("wan0", 3, "10.201.0.2"),
        make_disc("wan1", 4, "10.202.0.2"),
    });
    mgr.seed_health({
        make_health("wan0", 3, common::WanState::UP_HEALTHY),
        make_health("wan1", 4, common::WanState::UP_HEALTHY),
    });

    // Disable wan0 via ConfigManager
    config::InterfacePolicyPatch disable_p{};
    disable_p.enabled = false;
    mgr.on_config_event(config::ConfigChangeEvent{
        2,
        [&]() {
            auto s = cfg->snapshot();
            s.interfaces["wan0"].enabled = false;
            return s;
        }(),
        "wan0",
    });
    EXPECT_EQ(ctrl.disconnect_calls.size(), 1u);
    EXPECT_EQ(ctrl.reannounce_calls, 1);
    EXPECT_FALSE(mgr.all_wans_down_paused());

    // Repeated disable (e.g. HealthMonitor emitting DISABLED_BY_USER) is idempotent (T2-F14-01)
    ctrl.reset();
    health_mon::HealthTransitionEvent dis_ev{};
    dis_ev.ifname = "wan0";
    dis_ev.native_id = "wan0";
    dis_ev.old_state = common::WanState::UP_HEALTHY;
    dis_ev.new_state = common::WanState::DISABLED_BY_USER;
    dis_ev.health = make_health("wan0", 3, common::WanState::DISABLED_BY_USER);
    mgr.on_health_transition(dis_ev);
    EXPECT_TRUE(ctrl.disconnect_calls.empty());
    EXPECT_EQ(ctrl.reannounce_calls, 0);

    // Disable remaining wan1 -> 0 active WANs -> set_all_wans_down_pause(true) (T2-F14-02)
    ctrl.reset();
    health_mon::HealthTransitionEvent down1{};
    down1.ifname = "wan1";
    down1.native_id = "wan1";
    down1.old_state = common::WanState::UP_HEALTHY;
    down1.new_state = common::WanState::DOWN;
    down1.health = make_health("wan1", 4, common::WanState::DOWN);
    mgr.on_health_transition(down1);

    EXPECT_TRUE(mgr.all_wans_down_paused());
    ASSERT_EQ(ctrl.pause_calls.size(), 1u);
    EXPECT_TRUE(ctrl.pause_calls[0]);
    EXPECT_EQ(ctrl.reannounce_calls, 0);

    // Recover wan1 -> unpause + reannounce
    ctrl.reset();
    const auto t0 = std::chrono::steady_clock::now();
    health_mon::HealthTransitionEvent rec1{};
    rec1.ifname = "wan1";
    rec1.native_id = "wan1";
    rec1.old_state = common::WanState::DOWN;
    rec1.new_state = common::WanState::WARMUP;
    rec1.health = make_health("wan1", 4, common::WanState::WARMUP);
    rec1.health.warmup_until = t0 + std::chrono::seconds(10);
    mgr.on_health_transition(rec1, t0);

    EXPECT_FALSE(mgr.all_wans_down_paused());
    ASSERT_EQ(ctrl.pause_calls.size(), 1u);
    EXPECT_FALSE(ctrl.pause_calls[0]);
    EXPECT_EQ(ctrl.reannounce_calls, 1);

    // Transitioning DOWN -> DEGRADED while all_wans_down_paused_ must also
    // clear all_wans_down_paused_ so DEGRADED fallback/manual resume works.
    ctrl.reset();
    health_mon::HealthTransitionEvent down2{};
    down2.ifname = "wan1";
    down2.native_id = "wan1";
    down2.old_state = common::WanState::WARMUP;
    down2.new_state = common::WanState::DOWN;
    down2.health = make_health("wan1", 4, common::WanState::DOWN);
    mgr.on_health_transition(down2, t0 + std::chrono::seconds(1));
    ASSERT_TRUE(mgr.all_wans_down_paused());

    ctrl.reset();
    health_mon::HealthTransitionEvent deg_rec{};
    deg_rec.ifname = "wan1";
    deg_rec.native_id = "wan1";
    deg_rec.old_state = common::WanState::DOWN;
    deg_rec.new_state = common::WanState::DEGRADED;
    deg_rec.health = make_health("wan1", 4, common::WanState::DEGRADED);
    mgr.on_health_transition(deg_rec, t0 + std::chrono::seconds(2));
    EXPECT_FALSE(mgr.all_wans_down_paused());
    ASSERT_EQ(ctrl.pause_calls.size(), 1u);
    EXPECT_FALSE(ctrl.pause_calls[0]);
}

TEST(RecoveryMgrTest, InterfaceRemovedAndMeteredCapAndWarmupRamp) {
    config::JumpUpConfig cfg_data{};
    cfg_data.scheduler.warmup_duration_sec = 10;
    auto cfg = std::make_shared<config::ConfigManager>(cfg_data);
    MockEngineControl ctrl;
    RecoveryManager mgr(&ctrl, cfg);

    const auto d0 = make_disc("wan0", 3, "10.201.0.2");
    const auto d1 = make_disc("wan1", 4, "10.202.0.2");
    mgr.seed_interfaces({d0, d1});
    mgr.seed_health({
        make_health("wan0", 3, common::WanState::UP_HEALTHY),
        make_health("wan1", 4, common::WanState::UP_HEALTHY),
    });

    // NetDiscover InterfaceRemoved (M1 Advisory #1) aborts peers with cached IPs
    net_discover::NetDiscoveryEvent rem{};
    rem.kind = net_discover::DiscoveryEventKind::InterfaceRemoved;
    rem.native_id = "wan0";
    rem.interface = d0;
    mgr.on_discovery_event(rem);
    ASSERT_EQ(ctrl.disconnect_calls.size(), 1u);
    EXPECT_EQ(ctrl.disconnect_calls[0].ifname, "wan0");
    ASSERT_EQ(ctrl.disconnect_calls[0].local_ips.size(), 1u);
    EXPECT_EQ(ctrl.disconnect_calls[0].local_ips[0], "10.201.0.2");
    EXPECT_EQ(ctrl.reannounce_calls, 1);

    // Re-add wan0 and bring up -> enters progressive warmup ramp
    ctrl.reset();
    net_discover::NetDiscoveryEvent add{};
    add.kind = net_discover::DiscoveryEventKind::InterfaceAdded;
    add.native_id = "wan0";
    add.interface = d0;
    mgr.on_discovery_event(add);

    const auto t0 = std::chrono::steady_clock::now();
    health_mon::HealthTransitionEvent up_ev{};
    up_ev.ifname = "wan0";
    up_ev.native_id = "wan0";
    up_ev.old_state = common::WanState::DOWN;
    up_ev.new_state = common::WanState::WARMUP;
    up_ev.health = make_health("wan0", 3, common::WanState::WARMUP);
    up_ev.health.warmup_until = t0 + std::chrono::seconds(10);
    mgr.on_health_transition(up_ev, t0);

    EXPECT_TRUE(mgr.is_in_warmup("wan0", t0));
    EXPECT_NEAR(mgr.warmup_weight_factor("wan0", t0), 0.25, 1e-6);
    EXPECT_NEAR(mgr.warmup_weight_factor("wan0", t0 + std::chrono::seconds(2)),
                0.40, 1e-6);
    EXPECT_LE(mgr.warmup_weight_factor("wan0", t0 + std::chrono::seconds(2)),
              0.50);
    EXPECT_NEAR(mgr.warmup_weight_factor("wan0", t0 + std::chrono::seconds(10)),
                1.0, 1e-6);

    // Integration check with PeerScheduler: no double-multiply (0.25 * 0.25)
    peer_sched::PeerScheduler ps(cfg);
    ps.set_warmup_factor_provider(
        [&mgr](std::string_view ifn, std::chrono::steady_clock::time_point now) {
            return std::optional<double>(mgr.warmup_weight_factor(ifn, now));
        });
    ps.on_interfaces_updated({d0, d1});
    ps.on_health_updated({
        make_health("wan0", 3, common::WanState::WARMUP),
        make_health("wan1", 4, common::WanState::UP_HEALTHY),
    });
    ps.tick(t0);
    // wan1 base = 10.0, wan0 = 10.0 * 0.25 = 2.5
    EXPECT_NEAR(ps.score_interface("wan0"), 2.5, 1e-6);
    EXPECT_NEAR(ps.score_interface("wan1"), 10.0, 1e-6);

    // BwMeter metered_cap_reached on wan1 triggers abort + pause if wan0 also down
    ctrl.reset();
    bw_meter::InterfaceBandwidth bw1{};
    bw1.ifname = "wan1";
    bw1.native_id = "wan1";
    bw1.is_metered = true;
    bw1.metered_cap_reached = true;
    mgr.on_bandwidth_snapshot({bw1});
    ASSERT_EQ(ctrl.disconnect_calls.size(), 1u);
    EXPECT_EQ(ctrl.disconnect_calls[0].ifname, "wan1");
    EXPECT_EQ(ctrl.reannounce_calls, 1);

    // Config change of cost_weight on active wan0 syncs policy WITHOUT disconnecting
    ctrl.reset();
    auto next_cfg = cfg->snapshot();
    next_cfg.interfaces["wan0"].cost_weight = 3.0;
    mgr.on_config_event(config::ConfigChangeEvent{5, next_cfg, "wan0"});
    EXPECT_EQ(ctrl.sync_calls, 1);
    EXPECT_TRUE(ctrl.disconnect_calls.empty());
}

TEST(RecoveryMgrTest, WiredConfigNetDiscoverHealthMonDisableReenableAndWarmup) {
    class WiredFakePlatformDiscovery final : public platform::INetDiscovery {
    public:
        common::Result<std::vector<platform::PlatformInterfaceInfo>>
        enumerate_interfaces() override {
            std::lock_guard<std::mutex> lock(mu_);
            return common::Result<std::vector<platform::PlatformInterfaceInfo>>::ok(
                ifaces_);
        }
        common::Result<void> start_watch(WatchCallback) override {
            return common::Result<void>::ok();
        }
        void stop_watch() override {}
        void set_interfaces(std::vector<platform::PlatformInterfaceInfo> next) {
            std::lock_guard<std::mutex> lock(mu_);
            ifaces_ = std::move(next);
        }

    private:
        std::mutex mu_{};
        std::vector<platform::PlatformInterfaceInfo> ifaces_{};
    };

    class WiredFakeProbeTransport final : public platform::IProbeTransport {
    public:
        common::Result<platform::ProbeSample> probe(
            const platform::ProbeTarget&,
            std::string_view,
            uint32_t,
            std::chrono::milliseconds,
            std::string_view) override {
            platform::ProbeSample s{};
            s.success = true;
            s.rtt_ms = 12.0;
            s.timestamp = std::chrono::steady_clock::now();
            return common::Result<platform::ProbeSample>::ok(std::move(s));
        }
    };

    class NoopCmdRunner final : public diag::ICommandRunner {
    public:
        common::Result<diag::CommandOutput> run(
            const std::vector<std::string>&,
            std::chrono::milliseconds) override {
            return common::Result<diag::CommandOutput>::ok(
                diag::CommandOutput{1, "", ""});
        }
    };

    config::JumpUpConfig cfg_data{};
    cfg_data.health.probe_interval_ms = 60000;
    cfg_data.health.recovery_successes = 1;
    cfg_data.scheduler.warmup_duration_sec = 10;
    auto cfg = std::make_shared<config::ConfigManager>(cfg_data);
    diag::AlertRingBuffer alerts(64);
    MockEngineControl ctrl;

    auto plat_disc = std::make_unique<WiredFakePlatformDiscovery>();
    auto* plat_ptr = plat_disc.get();

    auto make_plat_wan = [](std::string name, uint32_t idx, std::string ip) {
        platform::PlatformInterfaceInfo p{};
        p.name = name;
        p.native_id = name;
        p.ifindex = idx;
        p.type = platform::PlatformInterfaceType::Virtual;
        p.admin_up = true;
        p.carrier_up = true;
        p.ipv4_addrs.push_back({ip, 24});
        p.gateway_v4 = ip;
        return p;
    };
    plat_ptr->set_interfaces({
        make_plat_wan("wan0", 3, "10.201.0.2"),
        make_plat_wan("wan1", 4, "10.202.0.2"),
    });

    net_discover::NetDiscoveryOptions nd_opts{};
    nd_opts.poll_interval_ms = 60000;
    nd_opts.detect_host_manager = false;
    nd_opts.run_initial_refresh_on_start = true;
    net_discover::NetDiscover net_disc(
        std::move(plat_disc), cfg, nullptr, &alerts,
        std::make_shared<NoopCmdRunner>(), nd_opts);
    // Start NetDiscover FIRST so NetDiscover holds the lowest ConfigManager subscription ID
    // (matching daemon startup order: NetDiscover -> HealthMonitor -> RecoveryManager).
    ASSERT_TRUE(net_disc.start().has_value());

    health_mon::HealthMonitorOptions hm_opts{};
    hm_opts.use_fwmark_when_elevated = false;
    hm_opts.run_initial_probe_on_start = false;
    auto probe_tx = std::make_shared<WiredFakeProbeTransport>();
    health_mon::HealthMonitor health_mon(
        probe_tx, cfg, nullptr, &alerts, hm_opts);

    RecoveryManager mgr(&ctrl, cfg, &health_mon, &net_disc, nullptr, &alerts);
    ASSERT_TRUE(health_mon.start().has_value());
    mgr.start();

    std::vector<platform::PlatformInterfaceInfo> hm_ifaces;
    for (const auto& di : net_disc.snapshot()) {
        hm_ifaces.push_back(di.platform_info);
    }
    ASSERT_EQ(hm_ifaces.size(), 2u);
    health_mon.on_interfaces_updated(hm_ifaces);
    auto nd_sub = net_disc.subscribe([&](const net_discover::NetDiscoveryEvent&) {
        std::vector<platform::PlatformInterfaceInfo> next;
        for (const auto& di : net_disc.snapshot()) {
            next.push_back(di.platform_info);
        }
        health_mon.on_interfaces_updated(next);
    });
    ASSERT_TRUE(health_mon.probe_once().has_value());
    ASSERT_EQ(health_mon.interface_health("wan0")->state,
              common::WanState::UP_HEALTHY);
    ASSERT_EQ(mgr.interface_snapshot("wan0")->health_state,
              common::WanState::UP_HEALTHY);
    ASSERT_EQ(mgr.interface_snapshot("wan1")->health_state,
              common::WanState::UP_HEALTHY);

    // Disable active wan0 via ConfigManager: must abort sockets & reannounce even though
    // NetDiscover::handle_config_event emits PolicyUpdated before HealthMonitor/RecoveryManager.
    ctrl.reset();
    config::InterfacePolicyPatch disable_p{};
    disable_p.enabled = false;
    ASSERT_TRUE(cfg->update_interface_policy("wan0", disable_p));

    ASSERT_EQ(ctrl.disconnect_calls.size(), 1u);
    EXPECT_EQ(ctrl.disconnect_calls[0].ifname, "wan0");
    ASSERT_EQ(ctrl.disconnect_calls[0].local_ips.size(), 1u);
    EXPECT_EQ(ctrl.disconnect_calls[0].local_ips[0], "10.201.0.2");
    EXPECT_GE(ctrl.sync_calls, 1);
    EXPECT_EQ(ctrl.reannounce_calls, 1);
    EXPECT_FALSE(mgr.all_wans_down_paused());

    bool saw_disable_alert = false;
    for (const auto& al : alerts.recent_alerts()) {
        if (al.code == "wan_disabled_abort" && al.ifname == "wan0") {
            saw_disable_alert = true;
        }
    }
    EXPECT_TRUE(saw_disable_alert);

    // Re-enable wan0 -> HealthMonitor recovers to WARMUP and RecoveryManager emits warmup alert + reannounce
    ctrl.reset();
    config::InterfacePolicyPatch enable_p{};
    enable_p.enabled = true;
    ASSERT_TRUE(cfg->update_interface_policy("wan0", enable_p));
    ASSERT_TRUE(health_mon.probe_once().has_value());

    const auto snap0 = mgr.interface_snapshot("wan0");
    ASSERT_TRUE(snap0.has_value());
    EXPECT_EQ(snap0->health_state, common::WanState::WARMUP);
    EXPECT_TRUE(snap0->in_warmup);
    EXPECT_LT(mgr.warmup_weight_factor("wan0"), 1.0);
    EXPECT_GE(ctrl.reannounce_calls, 1);

    bool saw_warmup_alert = false;
    for (const auto& al : alerts.recent_alerts()) {
        if (al.code == "wan_warmup_recovery" && al.ifname == "wan0") {
            saw_warmup_alert = true;
        }
    }
    EXPECT_TRUE(saw_warmup_alert);

    net_disc.unsubscribe(nd_sub);
    mgr.stop();
    health_mon.stop();
    net_disc.stop();
}

TEST(RecoveryMgrTest, DownToUpHealthyFallbackWarmupAndExpirySnapshot) {
    config::JumpUpConfig cfg_data{};
    cfg_data.scheduler.warmup_duration_sec = 5;
    auto cfg = std::make_shared<config::ConfigManager>(cfg_data);
    diag::AlertRingBuffer alerts(32);
    MockEngineControl ctrl;
    RecoveryManager mgr(&ctrl, cfg, nullptr, nullptr, nullptr, &alerts);

    mgr.seed_interfaces({
        make_disc("wan0", 3, "10.201.0.2"),
        make_disc("wan1", 4, "10.202.0.2"),
    });
    mgr.seed_health({
        make_health("wan0", 3, common::WanState::UP_HEALTHY),
        make_health("wan1", 4, common::WanState::UP_HEALTHY),
    });

    // Transition wan0 to DOWN so has_had_outage = true
    health_mon::HealthTransitionEvent down{};
    down.ifname = "wan0";
    down.native_id = "wan0";
    down.old_state = common::WanState::UP_HEALTHY;
    down.new_state = common::WanState::DOWN;
    down.health = make_health("wan0", 3, common::WanState::DOWN);
    mgr.on_health_transition(down);

    // Direct DOWN -> UP_HEALTHY fallback warmup branch in the past (expired by steady_clock::now())
    const auto expired_t0 =
        std::chrono::steady_clock::now() - std::chrono::seconds(20);
    health_mon::HealthTransitionEvent up_direct{};
    up_direct.ifname = "wan0";
    up_direct.native_id = "wan0";
    up_direct.old_state = common::WanState::DOWN;
    up_direct.new_state = common::WanState::UP_HEALTHY;
    up_direct.health = make_health("wan0", 3, common::WanState::UP_HEALTHY);
    mgr.on_health_transition(up_direct, expired_t0);

    // Warmup alert must be emitted in the fallback branch
    bool saw_warmup_alert = false;
    for (const auto& al : alerts.recent_alerts()) {
        if (al.code == "wan_warmup_recovery" && al.ifname == "wan0") {
            saw_warmup_alert = true;
        }
    }
    EXPECT_TRUE(saw_warmup_alert);

    // At expired_t0 it was in warmup (0.25x), but by steady_clock::now() warmup_until has expired
    EXPECT_TRUE(mgr.is_in_warmup("wan0", expired_t0));
    EXPECT_NEAR(mgr.warmup_weight_factor("wan0", expired_t0), 0.25, 1e-6);
    EXPECT_FALSE(mgr.is_in_warmup("wan0"));
    EXPECT_NEAR(mgr.warmup_weight_factor("wan0"), 1.0, 1e-6);

    const auto snap = mgr.interface_snapshot("wan0");
    ASSERT_TRUE(snap.has_value());
    EXPECT_FALSE(snap->in_warmup);
    bool found_in_all = false;
    for (const auto& s : mgr.snapshots()) {
        if (s.ifname == "wan0") {
            found_in_all = true;
            EXPECT_FALSE(s.in_warmup);
        }
    }
    EXPECT_TRUE(found_in_all);

    // Re-trigger active fallback warmup starting at now -> snapshots must report in_warmup == true
    mgr.on_health_transition(down);
    const auto active_t0 = std::chrono::steady_clock::now();
    mgr.on_health_transition(up_direct, active_t0);
    EXPECT_TRUE(mgr.interface_snapshot("wan0")->in_warmup);
}

TEST(RecoveryMgrTest, ConcurrentPauseAndResumeNeverLeavesStalePauseState) {
    struct SyncAwareEngineControl final : public EngineControl {
        void disconnect_peers_on_wan(
            std::string_view,
            const std::vector<std::string>&) override {}
        void sync_wan_network_policy() override {
            if (on_sync) {
                on_sync();
            }
        }
        void reannounce_healthy_wans() override {}
        void set_all_wans_down_pause(bool paused) override {
            std::lock_guard<std::mutex> lk(mu);
            engine_paused = paused;
            pause_history.push_back(paused);
        }

        std::mutex mu{};
        bool engine_paused = false;
        std::vector<bool> pause_history{};
        std::function<void()> on_sync{};
    };

    auto cfg = std::make_shared<config::ConfigManager>();
    SyncAwareEngineControl ctrl;
    RecoveryManager mgr(&ctrl, cfg);
    mgr.seed_interfaces({make_disc("wan0", 3, "10.201.0.2")});
    mgr.seed_health({make_health("wan0", 3, common::WanState::UP_HEALTHY)});

    std::thread resume_thread;
    std::mutex start_mu;
    bool launched_resume = false;

    health_mon::HealthTransitionEvent down{};
    down.ifname = "wan0";
    down.native_id = "wan0";
    down.old_state = common::WanState::UP_HEALTHY;
    down.new_state = common::WanState::DOWN;
    down.health = make_health("wan0", 3, common::WanState::DOWN);

    health_mon::HealthTransitionEvent up{};
    up.ifname = "wan0";
    up.native_id = "wan0";
    up.old_state = common::WanState::DOWN;
    up.new_state = common::WanState::UP_HEALTHY;
    up.health = make_health("wan0", 3, common::WanState::UP_HEALTHY);

    ctrl.on_sync = [&]() {
        std::lock_guard<std::mutex> lk(start_mu);
        if (!launched_resume) {
            launched_resume = true;
            resume_thread = std::thread([&]() { mgr.on_health_transition(up); });
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    };

    mgr.on_health_transition(down);
    if (resume_thread.joinable()) {
        resume_thread.join();
    }

    EXPECT_FALSE(mgr.all_wans_down_paused());
    std::lock_guard<std::mutex> lk(ctrl.mu);
    EXPECT_FALSE(ctrl.engine_paused);
    ASSERT_FALSE(ctrl.pause_history.empty());
    EXPECT_FALSE(ctrl.pause_history.back());
}

}  // namespace
