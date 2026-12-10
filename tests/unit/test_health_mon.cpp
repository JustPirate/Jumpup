#include "jumpup/health_mon/health_mon.hpp"

#include "jumpup/config/config_manager.hpp"
#include "jumpup/diag/alerts.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace jumpup;
using namespace jumpup::health_mon;

platform::PlatformInterfaceInfo make_wan(
    std::string name,
    uint32_t ifindex,
    bool admin_up = true,
    bool carrier_up = true,
    std::vector<platform::IpPrefix> v4 = {{"10.201.0.2", 24}},
    std::vector<platform::IpPrefix> v6 = {}) {
    platform::PlatformInterfaceInfo info{};
    info.name = name;
    info.native_id = name;
    info.ifindex = ifindex;
    info.type = platform::PlatformInterfaceType::Virtual;
    info.admin_up = admin_up;
    info.carrier_up = carrier_up;
    info.ipv4_addrs = std::move(v4);
    info.ipv6_addrs = std::move(v6);
    return info;
}

class FakeProbeTransport final : public platform::IProbeTransport {
public:
    struct RecordedCall {
        platform::ProbeTarget target{};
        std::string iface_native_id{};
        uint32_t fwmark = 0;
        std::string source_ip{};
    };

    struct Behavior {
        bool success = true;
        double rtt_ms = 12.0;
        int err_no = 0;
        std::string error_message{};
        uint32_t delay_ms = 0;
    };

    common::Result<platform::ProbeSample> probe(
        const platform::ProbeTarget& target,
        std::string_view iface_native_id,
        uint32_t fwmark,
        std::chrono::milliseconds,
        std::string_view source_ip) override {
        Behavior beh;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            calls_.push_back(RecordedCall{
                target,
                std::string(iface_native_id),
                fwmark,
                std::string(source_ip),
            });
            const std::string key =
                std::string(iface_native_id) + "|" + target.host;
            if (const auto it = per_target_.find(key);
                it != per_target_.end()) {
                beh = it->second;
            } else if (const auto iit =
                           per_iface_.find(std::string(iface_native_id));
                       iit != per_iface_.end()) {
                beh = iit->second;
            }
        }
        if (beh.delay_ms > 0u) {
            std::this_thread::sleep_for(std::chrono::milliseconds(beh.delay_ms));
        }

        platform::ProbeSample s{};
        s.success = beh.success;
        s.rtt_ms = beh.rtt_ms;
        s.err_no = beh.err_no;
        s.error_message = beh.error_message;
        s.timestamp = std::chrono::steady_clock::now();
        return common::Result<platform::ProbeSample>::ok(std::move(s));
    }

    void set_iface_behavior(const std::string& ifname, Behavior b) {
        std::lock_guard<std::mutex> lock(mutex_);
        per_iface_[ifname] = std::move(b);
    }

    void set_target_behavior(const std::string& ifname,
                             const std::string& host,
                             Behavior b) {
        std::lock_guard<std::mutex> lock(mutex_);
        per_target_[ifname + "|" + host] = std::move(b);
    }

    std::vector<RecordedCall> calls() {
        std::lock_guard<std::mutex> lock(mutex_);
        return calls_;
    }

    void clear_calls() {
        std::lock_guard<std::mutex> lock(mutex_);
        calls_.clear();
    }

private:
    std::mutex mutex_{};
    std::map<std::string, Behavior> per_iface_{};
    std::map<std::string, Behavior> per_target_{};
    std::vector<RecordedCall> calls_{};
};

TEST(HealthMonTest, ParseProbeTargetSpecProtocolsAndPorts) {
    {
        const auto r = parse_probe_target_spec("http://198.51.100.10:19010/ok");
        ASSERT_TRUE(r.has_value());
        EXPECT_EQ(r.value().protocol, platform::ProbeProtocol::HttpGet);
        EXPECT_EQ(r.value().host, "198.51.100.10");
        EXPECT_EQ(r.value().port, 19010u);
        EXPECT_EQ(r.value().path, "/ok");
        EXPECT_EQ(r.value().family, platform::AddressFamily::IPv4);
    }
    {
        const auto r = parse_probe_target_spec("httphead://1.1.1.1/health");
        ASSERT_TRUE(r.has_value());
        EXPECT_EQ(r.value().protocol, platform::ProbeProtocol::HttpHead);
        EXPECT_EQ(r.value().port, 80u);
        EXPECT_EQ(r.value().path, "/health");
    }
    {
        const auto r = parse_probe_target_spec("198.51.100.10:19010");
        ASSERT_TRUE(r.has_value());
        EXPECT_EQ(r.value().protocol, platform::ProbeProtocol::HttpGet);
        EXPECT_EQ(r.value().port, 19010u);
    }
    {
        const auto r = parse_probe_target_spec("1.1.1.1:80");
        ASSERT_TRUE(r.has_value());
        EXPECT_EQ(r.value().protocol, platform::ProbeProtocol::HttpGet);
        EXPECT_EQ(r.value().port, 80u);
    }
    {
        const auto r = parse_probe_target_spec("127.0.0.1:8080");
        ASSERT_TRUE(r.has_value());
        EXPECT_EQ(r.value().protocol, platform::ProbeProtocol::HttpGet);
        EXPECT_EQ(r.value().port, 8080u);
    }
    {
        const auto r = parse_probe_target_spec("9.9.9.9:53");
        ASSERT_TRUE(r.has_value());
        EXPECT_EQ(r.value().protocol, platform::ProbeProtocol::DnsUdp);
        EXPECT_EQ(r.value().port, 53u);
    }
    {
        const auto r = parse_probe_target_spec("[2606:4700:4700::1111]:9000");
        ASSERT_TRUE(r.has_value());
        EXPECT_EQ(r.value().protocol, platform::ProbeProtocol::TcpConnect);
        EXPECT_EQ(r.value().host, "2606:4700:4700::1111");
        EXPECT_EQ(r.value().port, 9000u);
        EXPECT_EQ(r.value().family, platform::AddressFamily::IPv6);
    }
    {
        const auto r = parse_probe_target_spec("tcp://10.0.0.1:19801");
        ASSERT_TRUE(r.has_value());
        EXPECT_EQ(r.value().protocol, platform::ProbeProtocol::TcpConnect);
        EXPECT_EQ(r.value().port, 19801u);
    }
    {
        const auto r = parse_probe_target_spec("dns://8.8.8.8/example.org");
        ASSERT_TRUE(r.has_value());
        EXPECT_EQ(r.value().protocol, platform::ProbeProtocol::DnsUdp);
        EXPECT_EQ(r.value().port, 53u);
        EXPECT_EQ(r.value().dns_qname, "example.org");
    }
    {
        const auto r = parse_probe_target_spec("icmp://1.1.1.1");
        ASSERT_TRUE(r.has_value());
        EXPECT_EQ(r.value().protocol, platform::ProbeProtocol::IcmpEcho);
        EXPECT_EQ(r.value().port, 0u);
    }
    EXPECT_FALSE(parse_probe_target_spec("").has_value());
    EXPECT_FALSE(parse_probe_target_spec("tcp://1.1.1.1").has_value());
    EXPECT_FALSE(parse_probe_target_spec("ftp://1.1.1.1").has_value());
    EXPECT_FALSE(parse_probe_target_spec("1.1.1.1:99999").has_value());
}

TEST(HealthMonTest, InitialStartupOutageWarmupAndDegradedHysteresis) {
    config::JumpUpConfig cfg_data{};
    cfg_data.health.probe_targets = {"198.51.100.10:19010"};
    cfg_data.health.degraded_rtt_ms = 100;
    cfg_data.health.degraded_loss = 0.15;
    cfg_data.health.down_failures = 3;
    cfg_data.health.recovery_successes = 2;
    cfg_data.scheduler.warmup_duration_sec = 1;

    auto cfg = std::make_shared<config::ConfigManager>(cfg_data);
    auto transport = std::make_shared<FakeProbeTransport>();
    diag::AlertRingBuffer alerts(64);

    HealthMonitorOptions opts{};
    opts.degraded_hysteresis_samples = 2;
    opts.warmup_duration_override_ms = 60;

    HealthMonitor mon(transport, cfg, nullptr, &alerts, opts);

    std::vector<std::pair<common::WanState, common::WanState>> transitions;
    const auto sub = mon.subscribe(
        [&](std::string_view, common::WanState o, common::WanState n) {
            transitions.emplace_back(o, n);
        });

    auto lo = make_wan("lo", 1, true, true, {{"127.0.0.1", 8}});
    lo.type = platform::PlatformInterfaceType::Loopback;
    mon.on_interfaces_updated({make_wan("wan0", 3), lo});
    // Loopback must never be tracked/probed unless enabled.
    EXPECT_FALSE(mon.interface_health("lo").has_value());

    // Initial startup: !has_had_outage -> DOWN -> UP_HEALTHY directly after recovery_successes (2)
    transport->set_iface_behavior("wan0", {true, 10.0, 0, "", 0});
    ASSERT_TRUE(mon.probe_once());
    EXPECT_EQ(mon.interface_health("wan0")->state, common::WanState::DOWN);
    ASSERT_TRUE(mon.probe_once());
    EXPECT_EQ(mon.interface_health("wan0")->state, common::WanState::UP_HEALTHY);

    // Single high-RTT sample must NOT flip to DEGRADED (hysteresis = 2).
    // With alpha=0.3: 10*0.7 + 400*0.3 = 127ms (> 100ms).
    transport->set_iface_behavior("wan0", {true, 400.0, 0, "", 0});
    ASSERT_TRUE(mon.probe_once());
    EXPECT_EQ(mon.interface_health("wan0")->state, common::WanState::UP_HEALTHY);

    // Second high-RTT sample crosses degraded_hysteresis_samples -> DEGRADED
    ASSERT_TRUE(mon.probe_once());
    EXPECT_EQ(mon.interface_health("wan0")->state, common::WanState::DEGRADED);
    EXPECT_LT(mon.interface_health("wan0")->stability_score, 1.0);

    // Recover RTT below 0.85 * 100 = 85ms for >= 2 consecutive successes
    transport->set_iface_behavior("wan0", {true, 5.0, 0, "", 0});
    for (int i = 0; i < 6; ++i) {
        ASSERT_TRUE(mon.probe_once());
    }
    EXPECT_EQ(mon.interface_health("wan0")->state, common::WanState::UP_HEALTHY);

    // 3 consecutive failures -> DOWN
    transport->set_iface_behavior(
        "wan0", {false, 0.0, 110, "timeout", 0});
    ASSERT_TRUE(mon.probe_once());
    ASSERT_TRUE(mon.probe_once());
    ASSERT_TRUE(mon.probe_once());
    EXPECT_EQ(mon.interface_health("wan0")->state, common::WanState::DOWN);

    // Recovery after outage: 2 successes -> WARMUP -> wait 60ms -> UP_HEALTHY
    transport->set_iface_behavior("wan0", {true, 10.0, 0, "", 0});
    ASSERT_TRUE(mon.probe_once());
    ASSERT_TRUE(mon.probe_once());
    EXPECT_EQ(mon.interface_health("wan0")->state, common::WanState::WARMUP);

    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    ASSERT_TRUE(mon.probe_once());
    EXPECT_EQ(mon.interface_health("wan0")->state, common::WanState::UP_HEALTHY);

    ASSERT_GE(transitions.size(), 6u);
    mon.unsubscribe(sub);
}

TEST(HealthMonTest, DisabledAndLinkDownInterfacesNeverProbed) {
    config::JumpUpConfig cfg_data{};
    cfg_data.health.probe_targets = {"198.51.100.10:19010"};
    cfg_data.interfaces["wan2"].enabled = false;

    auto cfg = std::make_shared<config::ConfigManager>(cfg_data);
    auto transport = std::make_shared<FakeProbeTransport>();
    HealthMonitor mon(transport, cfg);

    mon.on_interfaces_updated({
        make_wan("wan0", 3, true, true),
        make_wan("wan1", 4, true, false),  // carrier down
        make_wan("wan2", 5, true, true),   // disabled by user
    });

    EXPECT_EQ(mon.interface_health("wan2")->state,
              common::WanState::DISABLED_BY_USER);
    EXPECT_EQ(mon.interface_health("wan1")->state, common::WanState::DOWN);

    ASSERT_TRUE(mon.probe_once());
    const auto calls = transport->calls();
    ASSERT_EQ(calls.size(), 1u);
    EXPECT_EQ(calls[0].iface_native_id, "wan0");

    // Dynamically disable wan0 via ConfigManager
    transport->clear_calls();
    config::InterfacePolicyPatch p{};
    p.enabled = false;
    ASSERT_TRUE(cfg->update_interface_policy("wan0", p));
    EXPECT_EQ(mon.interface_health("wan0")->state,
              common::WanState::DISABLED_BY_USER);

    ASSERT_TRUE(mon.probe_once());
    EXPECT_TRUE(transport->calls().empty());
}

TEST(HealthMonTest, SourceIpFamilyMatchingFwmarkGatingAndFallbackTarget) {
    config::JumpUpConfig cfg_data{};
    cfg_data.health.probe_targets = {
        "198.51.100.10:19010",
        "[fd00:9999::10]:19010",
    };
    cfg_data.health.recovery_successes = 1;

    auto cfg = std::make_shared<config::ConfigManager>(cfg_data);
    auto transport = std::make_shared<FakeProbeTransport>();

    // Elevated + fwmark supported -> should pass deterministic fwmark
    platform::PlatformCapabilities elevated_caps{};
    elevated_caps.fwmark_supported = true;
    elevated_caps.has_elevation = true;

    HealthMonitorOptions opts{};
    opts.use_fwmark_when_elevated = true;
    opts.capabilities_override = elevated_caps;

    HealthMonitor mon(transport, cfg, nullptr, nullptr, opts);

    auto dual = make_wan("wan0", 3, true, true, {{"10.201.0.2", 24}},
                         {{"fe80::1", 64}, {"fd00:201::2", 64}});
    auto v6only =
        make_wan("v6wan", 4, true, true, {}, {{"fd00:202::2", 64}});

    mon.on_interfaces_updated({dual, v6only});

    // Primary IPv4 target fails on wan0, fallback IPv6 target succeeds
    transport->set_target_behavior("wan0", "198.51.100.10",
                                   {false, 0.0, 111, "refused", 0});
    transport->set_target_behavior("wan0", "fd00:9999::10",
                                   {true, 8.0, 0, "", 0});
    transport->set_target_behavior("v6wan", "fd00:9999::10",
                                   {true, 9.0, 0, "", 0});

    ASSERT_TRUE(mon.probe_once());
    EXPECT_EQ(mon.interface_health("wan0")->state, common::WanState::UP_HEALTHY);
    EXPECT_EQ(mon.interface_health("v6wan")->state,
              common::WanState::UP_HEALTHY);

    const auto calls = transport->calls();
    bool saw_wan0_v4 = false;
    bool saw_wan0_v6 = false;
    bool saw_v6wan_v6 = false;
    for (const auto& c : calls) {
        if (c.iface_native_id == "wan0" && c.target.host == "198.51.100.10") {
            saw_wan0_v4 = true;
            EXPECT_EQ(c.source_ip, "10.201.0.2");
            EXPECT_EQ(c.fwmark, 0x1003u);
        } else if (c.iface_native_id == "wan0" &&
                   c.target.host == "fd00:9999::10") {
            saw_wan0_v6 = true;
            EXPECT_EQ(c.source_ip, "fd00:201::2");  // skipped fe80::1
            EXPECT_EQ(c.fwmark, 0x1003u);
        } else if (c.iface_native_id == "v6wan") {
            // IPv4 target skipped cleanly without calling transport
            EXPECT_EQ(c.target.host, "fd00:9999::10");
            saw_v6wan_v6 = true;
            EXPECT_EQ(c.source_ip, "fd00:202::2");
            EXPECT_EQ(c.fwmark, 0x1004u);
        }
    }
    EXPECT_TRUE(saw_wan0_v4 && saw_wan0_v6 && saw_v6wan_v6);

    // Now test unprivileged capabilities -> fwmark must be 0
    transport->clear_calls();
    platform::PlatformCapabilities unpriv_caps{};
    unpriv_caps.fwmark_supported = true;
    unpriv_caps.has_elevation = false;
    HealthMonitorOptions unpriv_opts{};
    unpriv_opts.capabilities_override = unpriv_caps;
    HealthMonitor mon_unpriv(transport, cfg, nullptr, nullptr, unpriv_opts);
    mon_unpriv.on_interfaces_updated({dual});
    ASSERT_TRUE(mon_unpriv.probe_once());
    for (const auto& c : transport->calls()) {
        EXPECT_EQ(c.fwmark, 0u);
    }
}

TEST(HealthMonTest, ConcurrentInterfaceProbingDoesNotSerializeStalledWan) {
    config::JumpUpConfig cfg_data{};
    cfg_data.health.probe_targets = {"198.51.100.10:19010"};
    cfg_data.health.recovery_successes = 1;

    auto cfg = std::make_shared<config::ConfigManager>(cfg_data);
    auto transport = std::make_shared<FakeProbeTransport>();
    transport->set_iface_behavior("wan0", {false, 0.0, 110, "timeout", 180});
    transport->set_iface_behavior("wan1", {true, 5.0, 0, "", 180});

    HealthMonitor mon(transport, cfg);
    mon.on_interfaces_updated({make_wan("wan0", 3), make_wan("wan1", 4)});

    const auto t0 = std::chrono::steady_clock::now();
    ASSERT_TRUE(mon.probe_once());
    const auto elapsed_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0)
            .count();
    // Both 180ms probes run concurrently; total time should be < 320ms
    EXPECT_LT(elapsed_ms, 330);
    EXPECT_EQ(mon.interface_health("wan1")->state, common::WanState::UP_HEALTHY);
}

TEST(HealthMonTest, ActiveWanDisableThenReenableEntersWarmup) {
    config::JumpUpConfig cfg_data{};
    cfg_data.health.probe_targets = {"198.51.100.10:19010"};
    cfg_data.health.recovery_successes = 1;
    cfg_data.scheduler.warmup_duration_sec = 1;

    auto cfg = std::make_shared<config::ConfigManager>(cfg_data);
    auto transport = std::make_shared<FakeProbeTransport>();
    transport->set_iface_behavior("wan0", {true, 5.0, 0, "", 0});

    HealthMonitorOptions opts{};
    opts.warmup_duration_override_ms = 80;
    HealthMonitor mon(transport, cfg, nullptr, nullptr, opts);
    mon.on_interfaces_updated({make_wan("wan0", 3)});

    ASSERT_TRUE(mon.probe_once());
    ASSERT_EQ(mon.interface_health("wan0")->state, common::WanState::UP_HEALTHY);

    config::InterfacePolicyPatch disable_patch{};
    disable_patch.enabled = false;
    ASSERT_TRUE(cfg->update_interface_policy("wan0", disable_patch));
    EXPECT_EQ(mon.interface_health("wan0")->state,
              common::WanState::DISABLED_BY_USER);

    config::InterfacePolicyPatch enable_patch{};
    enable_patch.enabled = true;
    ASSERT_TRUE(cfg->update_interface_policy("wan0", enable_patch));
    EXPECT_EQ(mon.interface_health("wan0")->state, common::WanState::DOWN);

    ASSERT_TRUE(mon.probe_once());
    EXPECT_EQ(mon.interface_health("wan0")->state, common::WanState::WARMUP);

    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    ASSERT_TRUE(mon.probe_once());
    EXPECT_EQ(mon.interface_health("wan0")->state, common::WanState::UP_HEALTHY);
}

TEST(HealthMonTest, TransitionVisibilityGatedUntilEmitOutputsCompletes) {
    config::JumpUpConfig cfg_data{};
    cfg_data.health.probe_targets = {"198.51.100.10:19010"};
    cfg_data.health.down_failures = 2;
    cfg_data.health.recovery_successes = 1;

    auto cfg = std::make_shared<config::ConfigManager>(cfg_data);
    auto transport = std::make_shared<FakeProbeTransport>();
    transport->set_iface_behavior("wan0", {true, 5.0, 0, "", 0});

    HealthMonitor mon(transport, cfg);
    mon.on_interfaces_updated({make_wan("wan0", 3)});
    ASSERT_TRUE(mon.probe_once());
    ASSERT_EQ(mon.interface_health("wan0")->state, common::WanState::UP_HEALTHY);

    std::promise<void> entered_cb_promise;
    auto entered_cb_future = entered_cb_promise.get_future();
    std::promise<void> release_cb_promise;
    auto release_cb_future = release_cb_promise.get_future().share();
    std::atomic<bool> saw_down_on_emitting_thread{false};
    std::atomic<bool> saw_down_snapshot_on_emitting_thread{false};

    const auto sub = mon.subscribe_detailed(
        [&](const HealthTransitionEvent& ev) {
            if (ev.ifname != "wan0" || ev.new_state != common::WanState::DOWN) {
                return;
            }
            const auto ih = mon.interface_health("wan0");
            saw_down_on_emitting_thread.store(
                ih.has_value() && ih->state == common::WanState::DOWN);
            for (const auto& h : mon.snapshot()) {
                if (h.ifname == "wan0" && h.state == common::WanState::DOWN) {
                    saw_down_snapshot_on_emitting_thread.store(true);
                }
            }
            entered_cb_promise.set_value();
            (void)release_cb_future.wait_for(std::chrono::seconds(5));
        });

    transport->set_iface_behavior("wan0", {false, 0.0, 110, "timeout", 0});
    ASSERT_TRUE(mon.probe_once());
    ASSERT_EQ(mon.interface_health("wan0")->state, common::WanState::UP_HEALTHY);

    common::Result<void> second_probe_res = common::Result<void>::ok();
    std::thread probe_thread([&]() { second_probe_res = mon.probe_once(); });

    ASSERT_EQ(entered_cb_future.wait_for(std::chrono::seconds(5)),
              std::future_status::ready);

    // While emit_outputs() is still running (e.g., RecoveryManager draining sockets),
    // external threads reading snapshot()/interface_health() must still see UP_HEALTHY.
    const auto ext_during = mon.interface_health("wan0");
    ASSERT_TRUE(ext_during.has_value());
    EXPECT_EQ(ext_during->state, common::WanState::UP_HEALTHY);
    bool ext_snap_still_healthy = false;
    for (const auto& h : mon.snapshot()) {
        if (h.ifname == "wan0") {
            ext_snap_still_healthy = (h.state == common::WanState::UP_HEALTHY);
        }
    }
    EXPECT_TRUE(ext_snap_still_healthy);

    release_cb_promise.set_value();
    probe_thread.join();
    ASSERT_TRUE(second_probe_res.has_value());

    EXPECT_TRUE(saw_down_on_emitting_thread.load());
    EXPECT_TRUE(saw_down_snapshot_on_emitting_thread.load());

    const auto ext_after = mon.interface_health("wan0");
    ASSERT_TRUE(ext_after.has_value());
    EXPECT_EQ(ext_after->state, common::WanState::DOWN);
    bool ext_snap_now_down = false;
    for (const auto& h : mon.snapshot()) {
        if (h.ifname == "wan0") {
            ext_snap_now_down = (h.state == common::WanState::DOWN);
        }
    }
    EXPECT_TRUE(ext_snap_now_down);

    mon.unsubscribe(sub);
}

TEST(HealthMonTest, SkipsLinkLocalOnlyInterfaceAndNeverFallsBackToFe80) {
    config::JumpUpConfig cfg_data{};
    cfg_data.health.probe_targets = {
        "198.51.100.10:19010",
        "[fd00:9999::10]:19010",
    };
    cfg_data.health.recovery_successes = 1;

    auto cfg = std::make_shared<config::ConfigManager>(cfg_data);
    auto transport = std::make_shared<FakeProbeTransport>();
    HealthMonitor mon(transport, cfg);

    auto veth_ll = make_wan("veth_ll", 3, true, true, {}, {{"fe80::1", 64}});
    auto wan0_v4_ll6 = make_wan("wan0", 4, true, true, {{"10.201.0.2", 24}},
                                {{"fe80::2", 64}});

    mon.on_interfaces_updated({veth_ll, wan0_v4_ll6});
    ASSERT_TRUE(mon.probe_once());

    const auto calls = transport->calls();
    ASSERT_EQ(calls.size(), 1u);
    EXPECT_EQ(calls[0].iface_native_id, "wan0");
    EXPECT_EQ(calls[0].target.host, "198.51.100.10");
    EXPECT_EQ(calls[0].source_ip, "10.201.0.2");
    for (const auto& c : calls) {
        EXPECT_NE(c.iface_native_id, "veth_ll");
        EXPECT_EQ(c.source_ip.rfind("fe80:", 0), std::string::npos);
    }

    const auto ll_health = mon.interface_health("veth_ll");
    ASSERT_TRUE(ll_health.has_value());
    EXPECT_EQ(ll_health->state, common::WanState::DOWN);
    EXPECT_EQ(ll_health->total_probes, 0u);

    // Adding a usable non-link-local IPv6 address enables probing with that IP.
    transport->clear_calls();
    veth_ll.ipv6_addrs.push_back({"fd00:201::2", 64});
    mon.on_interfaces_updated({veth_ll, wan0_v4_ll6});
    ASSERT_TRUE(mon.probe_once());

    bool saw_veth_ll_v6 = false;
    for (const auto& c : transport->calls()) {
        EXPECT_EQ(c.source_ip.rfind("fe80:", 0), std::string::npos);
        if (c.iface_native_id == "veth_ll") {
            saw_veth_ll_v6 = true;
            EXPECT_EQ(c.target.host, "fd00:9999::10");
            EXPECT_EQ(c.source_ip, "fd00:201::2");
        }
    }
    EXPECT_TRUE(saw_veth_ll_v6);
    EXPECT_EQ(mon.interface_health("veth_ll")->state,
              common::WanState::UP_HEALTHY);
}

}  // namespace
