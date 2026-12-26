#include "jumpup/peer_sched/peer_sched.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace jumpup;
using namespace jumpup::peer_sched;

net_discover::DiscoveredInterface make_disc(
    std::string ifname,
    uint32_t ifindex,
    std::string ipv4 = "10.201.0.2",
    std::string ipv6 = "fd00:201::2",
    bool eligible = true,
    config::InterfacePolicyConfig policy = {}) {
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
    if (!ipv6.empty()) {
        d.platform_info.ipv6_addrs.push_back({ipv6, 64});
    }
    d.policy = policy;
    d.effective_fwmark = 0x1000u + ifindex;
    d.effective_table_id = 1000u + ifindex;
    d.is_eligible_wan = eligible;
    return d;
}

health_mon::InterfaceHealth make_health(std::string ifname,
                                        uint32_t ifindex,
                                        common::WanState state,
                                        double rtt_ms = 20.0,
                                        double loss = 0.0,
                                        double stability = 1.0) {
    health_mon::InterfaceHealth h{};
    h.ifname = ifname;
    h.native_id = ifname;
    h.ifindex = ifindex;
    h.state = state;
    h.ewma_rtt_ms = rtt_ms;
    h.ewma_loss = loss;
    h.stability_score = stability;
    return h;
}

bw_meter::InterfaceBandwidth make_bw(std::string ifname,
                                     uint32_t ifindex,
                                     double dl_mbps,
                                     double ul_util = 0.0,
                                     bool metered_cap_reached = false) {
    bw_meter::InterfaceBandwidth b{};
    b.ifname = ifname;
    b.native_id = ifname;
    b.ifindex = ifindex;
    b.ewma_dl_capacity_mbps = dl_mbps;
    b.ul_utilization = ul_util;
    b.metered_cap_reached = metered_cap_reached;
    return b;
}

TEST(PeerSchedTest, ComputesExactSpec43ScoresAndWarmupMultiplier) {
    auto cfg = std::make_shared<config::ConfigManager>();
    PeerSchedulerOptions opts{};
    opts.rng_seed = 42;
    PeerScheduler sched(cfg, nullptr, opts);

    config::InterfacePolicyConfig pol0{};
    pol0.cost_weight = 1.0;
    pol0.max_peers = 64;
    pol0.target_peers = 16;

    config::InterfacePolicyConfig pol1 = pol0;
    pol1.cost_weight = 2.0;

    sched.on_interfaces_updated({
        make_disc("wan0", 3, "10.201.0.2", "", true, pol0),
        make_disc("wan1", 4, "10.202.0.2", "", true, pol1),
    });

    // Cold-start initial_capacity_mbps = 10.0 before bw sample
    sched.on_health_updated({
        make_health("wan0", 3, common::WanState::UP_HEALTHY, 100.0, 0.05, 0.8),
        make_health("wan1", 4, common::WanState::WARMUP, 100.0, 0.05, 0.8),
    });

    // wan0 expected: 10.0 * (1 - 5*0.05=0.75) * (1/(1+1)=0.5) * 0.8 * 1.0 * 1.0 / 1.0 = 3.0
    EXPECT_NEAR(sched.score_interface("wan0"), 3.0, 1e-6);

    // wan1 expected: same base (3.0) / cost_weight (2.0) * WARMUP (0.25) = 0.375
    EXPECT_NEAR(sched.score_interface("wan1"), 0.375, 1e-6);
    EXPECT_LE(sched.score_interface("wan1"), 0.5 * sched.score_interface("wan0"));

    // First bandwidth sample immediately calibrates cold-start capacity to 4.8:
    // 20.0 * 0.75 * 0.5 * 0.8 * (1 - 0.2 = 0.8) * 1.0 / 1.0 = 4.8
    sched.on_bandwidth_updated({
        make_bw("wan0", 3, 20.0, 0.2),
    });
    EXPECT_NEAR(sched.score_interface("wan0"), 4.8, 1e-6);

    // Subsequent bandwidth sample smooths via EWMA alpha=0.3 on tick():
    // raw_score = 40.0 * 0.75 * 0.5 * 0.8 * 0.8 = 9.6
    // tick() EWMA = 0.3 * 9.6 + 0.7 * 4.8 = 2.88 + 3.36 = 6.24
    sched.on_bandwidth_updated({
        make_bw("wan0", 3, 40.0, 0.2),
    });
    sched.tick();
    EXPECT_NEAR(sched.score_interface("wan0"), 6.24, 1e-6);
}

TEST(PeerSchedTest, ImmediatelyDropsScoreToZeroOnGatesAndCapReached) {
    auto cfg = std::make_shared<config::ConfigManager>();
    PeerScheduler sched(cfg);

    config::InterfacePolicyConfig pol{};
    pol.is_metered = true;
    pol.max_peers = 2;
    pol.target_peers = 2;
    sched.on_interfaces_updated({make_disc("wan0", 3, "10.201.0.2", "", true, pol)});
    sched.on_health_updated({make_health("wan0", 3, common::WanState::UP_HEALTHY, 10.0, 0.0, 1.0)});
    EXPECT_GT(sched.score_interface("wan0"), 0.0);

    // DEGRADED drops score to 0.0 immediately (T1-F13-03), while single-WAN
    // fallback still allows selection when no UP_HEALTHY/WARMUP WAN exists.
    health_mon::HealthTransitionEvent deg{};
    deg.ifname = "wan0";
    deg.native_id = "wan0";
    deg.old_state = common::WanState::UP_HEALTHY;
    deg.new_state = common::WanState::DEGRADED;
    deg.health = make_health("wan0", 3, common::WanState::DEGRADED, 250.0, 0.3, 0.8);
    sched.on_health_transition(deg);
    EXPECT_DOUBLE_EQ(sched.score_interface("wan0"), 0.0);
    const auto deg_fallback = sched.select_interface_for_new_peer();
    ASSERT_TRUE(deg_fallback.has_value());
    EXPECT_EQ(deg_fallback->ifname, "wan0");
    EXPECT_EQ(deg_fallback->state, common::WanState::DEGRADED);

    // Recover to UP_HEALTHY
    deg.old_state = common::WanState::DEGRADED;
    deg.new_state = common::WanState::UP_HEALTHY;
    deg.health = make_health("wan0", 3, common::WanState::UP_HEALTHY, 10.0, 0.0, 1.0);
    sched.on_health_transition(deg);
    EXPECT_GT(sched.score_interface("wan0"), 0.0);

    // metered_cap_reached -> 0.0 immediately
    sched.on_bandwidth_updated({make_bw("wan0", 3, 50.0, 0.0, true)});
    EXPECT_DOUBLE_EQ(sched.score_interface("wan0"), 0.0);
    EXPECT_FALSE(sched.select_interface_for_new_peer().has_value());

    sched.on_bandwidth_updated({make_bw("wan0", 3, 50.0, 0.0, false)});
    EXPECT_GT(sched.score_interface("wan0"), 0.0);

    // active_peers >= max_peers -> 0.0 immediately (T1-F13-04, T2-F13-02)
    EXPECT_TRUE(sched.on_peer_connecting(101, "wan0"));
    EXPECT_GT(sched.score_interface("wan0"), 0.0);
    EXPECT_TRUE(sched.on_peer_connecting(102, "wan0"));
    EXPECT_DOUBLE_EQ(sched.score_interface("wan0"), 0.0);
    EXPECT_FALSE(sched.on_peer_connecting(103, "wan0"));

    // Closing one restores eligibility
    sched.on_peer_closed(101);
    EXPECT_GT(sched.score_interface("wan0"), 0.0);

    // Disabling via ConfigManager -> 0.0 immediately
    config::InterfacePolicyPatch p{};
    p.enabled = false;
    ASSERT_TRUE(cfg->update_interface_policy("wan0", p));
    EXPECT_DOUBLE_EQ(sched.score_interface("wan0"), 0.0);
}

TEST(PeerSchedTest, TracksConnectingVsEstablishedTtlAndPinningWithoutSwitching) {
    auto cfg = std::make_shared<config::ConfigManager>();
    PeerSchedulerOptions opts{};
    opts.connecting_ttl = std::chrono::milliseconds(500);
    PeerScheduler sched(cfg, nullptr, opts);

    sched.on_interfaces_updated({
        make_disc("wan0", 3, "10.201.0.2"),
        make_disc("wan1", 4, "10.202.0.2"),
    });
    sched.on_health_updated({
        make_health("wan0", 3, common::WanState::UP_HEALTHY),
        make_health("wan1", 4, common::WanState::UP_HEALTHY),
    });

    const auto t0 = std::chrono::steady_clock::now();
    ASSERT_TRUE(sched.on_peer_connecting(1, "wan0", t0));
    ASSERT_TRUE(sched.on_peer_connecting(2, "wan0", t0));
    sched.on_peer_connected(2, "wan1");  // Must stay pinned to wan0!
    EXPECT_EQ(sched.pinned_interface(2), "wan0");

    // Mutate cost_weight (T2-F13-03): pinned connection stays on wan0
    config::InterfacePolicyPatch p{};
    p.cost_weight = 5.0;
    ASSERT_TRUE(cfg->update_interface_policy("wan0", p));
    EXPECT_EQ(sched.pinned_interface(2), "wan0");

    auto snap0 = sched.interface_snapshot("wan0");
    ASSERT_TRUE(snap0.has_value());
    EXPECT_EQ(snap0->connecting_peers, 1u);
    EXPECT_EQ(snap0->established_peers, 1u);
    EXPECT_EQ(snap0->active_peers, 2u);

    // Advance past connecting_ttl -> conn 1 pruned, established conn 2 preserved
    sched.tick(t0 + std::chrono::milliseconds(600));
    snap0 = sched.interface_snapshot("wan0");
    ASSERT_TRUE(snap0.has_value());
    EXPECT_EQ(snap0->connecting_peers, 0u);
    EXPECT_EQ(snap0->established_peers, 1u);
    EXPECT_EQ(sched.pinned_interface(1), std::nullopt);
    EXPECT_EQ(sched.pinned_interface(2), "wan0");
}

TEST(PeerSchedTest, WeightedSelectionAndNonMeteredTrackerDhtPreference) {
    auto cfg = std::make_shared<config::ConfigManager>();
    PeerSchedulerOptions opts{};
    opts.rng_seed = 12345;
    PeerScheduler sched(cfg, nullptr, opts);

    config::InterfacePolicyConfig metered{};
    metered.is_metered = true;
    metered.cost_weight = 1.0;

    config::InterfacePolicyConfig unmetered{};
    unmetered.is_metered = false;
    unmetered.cost_weight = 1.0;

    sched.on_interfaces_updated({
        make_disc("wan0", 3, "10.201.0.2", "", true, metered),
        make_disc("wan1", 4, "10.202.0.2", "fd00:202::2", true, unmetered),
    });
    sched.on_health_updated({
        make_health("wan0", 3, common::WanState::UP_HEALTHY, 10.0, 0.0, 1.0),
        make_health("wan1", 4, common::WanState::UP_HEALTHY, 10.0, 0.0, 1.0),
    });
    sched.on_bandwidth_updated({
        make_bw("wan0", 3, 90.0),
        make_bw("wan1", 4, 10.0),
    });

    // Tracker/DHT prefers non-metered wan1 even though metered wan0 has higher throughput
    const auto trk = sched.select_interface_for_tracker_or_dht(platform::AddressFamily::IPv4);
    ASSERT_TRUE(trk.has_value());
    EXPECT_EQ(trk->ifname, "wan1");
    EXPECT_EQ(trk->bind_ip, "10.202.0.2");

    // IPv6 peer must only choose wan1 (wan0 has no IPv6 address)
    const auto v6 = sched.select_interface_for_new_peer(
        PeerTarget{"fd00:9999::1", 6881, platform::AddressFamily::IPv6, false});
    ASSERT_TRUE(v6.has_value());
    EXPECT_EQ(v6->ifname, "wan1");
    EXPECT_EQ(v6->bind_ip, "fd00:202::2");

    // Weighted random distribution across wan0 (90) vs wan1 (10) -> ~9:1
    int c0 = 0;
    int c1 = 0;
    for (int i = 0; i < 400; ++i) {
        const auto s = sched.select_interface_for_new_peer(
            PeerTarget{"198.51.100.10", 6881, platform::AddressFamily::IPv4, false});
        ASSERT_TRUE(s.has_value());
        if (s->ifname == "wan0") {
            ++c0;
        } else if (s->ifname == "wan1") {
            ++c1;
        }
    }
    EXPECT_GT(c0, c1 * 4);
    EXPECT_GT(c1, 10);
}

#if defined(__linux__)
TEST(PeerSchedTest, BridgesToSteerPolicyBridgeAndAvoidsDoubleWarmupMultiply) {
    auto cfg = std::make_shared<config::ConfigManager>();
    PeerSchedulerOptions opts{};
    opts.rng_seed = 7;
    // Simulate RecoveryManager progressive warmup factor (0.25 at start)
    opts.warmup_factor_provider = [](std::string_view ifname,
                                     std::chrono::steady_clock::time_point) -> std::optional<double> {
        if (ifname == "wan0") {
            return 0.25;
        }
        return std::nullopt;
    };
    PeerScheduler sched(cfg, nullptr, opts);

    sched.on_interfaces_updated({make_disc("wan0", 3, "10.201.0.2", "")});
    sched.on_health_updated({
        make_health("wan0", 3, common::WanState::WARMUP, 0.0, 0.0, 1.0),
    });
    sched.tick();

    // Base score = 10.0 * 1 * 1 * 1 * 1 * 1 / 1 = 10.0 -> with 0.25 warmup = 2.5 (NOT 0.625!)
    EXPECT_NEAR(sched.score_interface("wan0"), 2.5, 1e-6);

#if defined(__linux__)
    steer::SteerPolicyBridge bridge;
    bridge.set_resolver(sched.make_steer_resolver());

    steer::SteerRequest req{};
    req.hook = steer::HookKind::Connect;
    req.family = steer::AddressFamily::IPv4;
    req.addr_str = "198.51.100.10";
    req.port = 19201;
    req.sockfd_key = 777;

    const auto dec = bridge.evaluate(req);
    EXPECT_TRUE(dec.allow);
    EXPECT_FALSE(dec.bypass);
    EXPECT_EQ(dec.ifname, "wan0");
    EXPECT_EQ(dec.mark, 0x1003u);
    EXPECT_EQ(dec.bind_ip, "10.201.0.2");
    EXPECT_EQ(sched.pinned_interface(777), "wan0");

    // Disable wan0 -> bridge denies outbound connect with ENETUNREACH
    config::InterfacePolicyPatch p{};
    p.enabled = false;
    ASSERT_TRUE(cfg->update_interface_policy("wan0", p));

    steer::SteerRequest req2 = req;
    req2.sockfd_key = 778;
    const auto dec2 = bridge.evaluate(req2);
    EXPECT_FALSE(dec2.allow);
    EXPECT_EQ(dec2.deny_errno, ENETUNREACH);
#endif
}
#endif  // defined(__linux__)

TEST(PeerSchedTest, SubtractsBackgroundTrafficAndAppliesClampingFloors) {
    auto cfg = std::make_shared<config::ConfigManager>();
    PeerScheduler sched(cfg);

    config::InterfacePolicyConfig pol{};
    pol.target_peers = 0;  // Must clamp denominator to 1 without div-by-zero
    pol.max_peers = 64;
    sched.on_interfaces_updated({
        make_disc("wan0", 3, "10.201.0.2", "", true, pol),
        make_disc("wan1", 4, "10.202.0.2", "", true, pol),
    });
    sched.on_health_updated({
        make_health("wan0", 3, common::WanState::UP_HEALTHY, 0.0, 0.0, 1.0),
        make_health("wan1", 4, common::WanState::UP_HEALTHY, 0.0, 0.0, 1.0),
    });

    // Background RX reduces B_avail,i: 20.0 Mbps - 15.0 Mbps = 5.0 Mbps
    auto bw0 = make_bw("wan0", 3, 20.0, 0.0, false);
    bw0.background_rx_bps = 15.0e6;
    // Complete saturation floors available DL at 0.05 Mbps
    auto bw1 = make_bw("wan1", 4, 20.0, 0.0, false);
    bw1.background_rx_bps = 25.0e6;
    sched.on_bandwidth_updated({bw0, bw1});

    EXPECT_NEAR(sched.score_interface("wan0"), 5.0, 1e-6);
    EXPECT_NEAR(sched.score_interface("wan1"), 0.05, 1e-6);
    EXPECT_NEAR(sched.interface_snapshot("wan0")->ewma_dl_capacity_mbps, 5.0, 1e-6);
    EXPECT_NEAR(sched.interface_snapshot("wan1")->ewma_dl_capacity_mbps, 0.05, 1e-6);

    // loss_factor clamps at 0.05 (>= 0.20 loss) and ul_headroom clamps at 0.1 (>= 0.90 util)
    auto cfg_raw = cfg->snapshot();
    cfg_raw.scheduler.ewma_alpha = 1.0;
    cfg_raw.interfaces["wan0"] = pol;
    cfg_raw.interfaces["wan1"] = pol;
    ASSERT_TRUE(cfg->replace_config(cfg_raw).has_value());
    sched.on_health_updated({
        make_health("wan0", 3, common::WanState::UP_HEALTHY, 0.0, 0.25, 1.0),
        make_health("wan1", 4, common::WanState::UP_HEALTHY, 0.0, 0.90, 1.0),
    });
    auto bw_sat0 = make_bw("wan0", 3, 100.0, 0.95, false);
    auto bw_sat1 = make_bw("wan1", 4, 100.0, 1.00, false);
    sched.on_bandwidth_updated({bw_sat0, bw_sat1});
    sched.tick();

    // Expected: 100.0 * 0.05 * 1.0 * 1.0 * 0.1 * 1.0 / 1.0 = 0.5
    EXPECT_NEAR(sched.score_interface("wan0"), 0.5, 1e-6);
    EXPECT_NEAR(sched.score_interface("wan1"), 0.5, 1e-6);

    // target_peers == 0 still applies concurrency penalty 1 / (1 + 1/1) = 0.5
    EXPECT_TRUE(sched.on_peer_connecting(1, "wan0"));
    sched.tick();
    EXPECT_NEAR(sched.score_interface("wan0"), 0.25, 1e-6);
}

TEST(PeerSchedTest, ClearWanPeersDisappearedInterfaceAndMeteredToggleReset) {
    auto cfg = std::make_shared<config::ConfigManager>();
    PeerScheduler sched(cfg);

    config::InterfacePolicyConfig pol{};
    pol.is_metered = true;
    pol.max_peers = 2;
    pol.target_peers = 2;
    ASSERT_TRUE(cfg->update_interface_policy("wan0", [&]() {
        config::InterfacePolicyPatch p;
        p.is_metered = true;
        p.max_peers = 2;
        p.target_peers = 2;
        return p;
    }()));

    const auto d0 = make_disc("wan0", 3, "10.201.0.2", "", true, pol);
    const auto d1 = make_disc("wan1", 4, "10.202.0.2", "", true);
    sched.on_interfaces_updated({d0, d1});
    sched.on_health_updated({
        make_health("wan0", 3, common::WanState::UP_HEALTHY, 0.0, 0.0, 1.0),
        make_health("wan1", 4, common::WanState::UP_HEALTHY, 0.0, 0.0, 1.0),
    });

    // Reach max_peers on wan0 (1 connecting + 1 established) -> score = 0.0
    ASSERT_TRUE(sched.on_peer_connecting(10, "wan0"));
    ASSERT_TRUE(sched.on_peer_connecting(11, "wan0"));
    sched.on_peer_connected(11, "wan0");
    EXPECT_DOUBLE_EQ(sched.score_interface("wan0"), 0.0);

    // clear_wan_peers() clears both connecting and established and restores score
    sched.clear_wan_peers("wan0");
    auto snap0 = sched.interface_snapshot("wan0");
    ASSERT_TRUE(snap0.has_value());
    EXPECT_EQ(snap0->connecting_peers, 0u);
    EXPECT_EQ(snap0->established_peers, 0u);
    EXPECT_EQ(sched.pinned_interface(10), std::nullopt);
    EXPECT_EQ(sched.pinned_interface(11), std::nullopt);
    EXPECT_GT(sched.score_interface("wan0"), 0.0);

    // Metered cap reached on wan0, then ConfigManager toggles is_metered = false -> immediately clears cap!
    auto bw0 = make_bw("wan0", 3, 20.0, 0.0, true);
    bw0.is_metered = true;
    sched.on_bandwidth_updated({bw0});
    EXPECT_DOUBLE_EQ(sched.score_interface("wan0"), 0.0);

    config::InterfacePolicyPatch unmeter{};
    unmeter.is_metered = false;
    ASSERT_TRUE(cfg->update_interface_policy("wan0", unmeter));
    EXPECT_GT(sched.score_interface("wan0"), 0.0);
    EXPECT_FALSE(sched.interface_snapshot("wan0")->metered_cap_reached);

    // Disappearing interface in on_interfaces_updated() removes wan1 and prunes its connections
    ASSERT_TRUE(sched.on_peer_connecting(20, "wan1"));
    EXPECT_EQ(sched.pinned_interface(20), "wan1");
    sched.on_interfaces_updated({d0});
    EXPECT_FALSE(sched.interface_snapshot("wan1").has_value());
    EXPECT_EQ(sched.pinned_interface(20), std::nullopt);
}

TEST(PeerSchedTest, TrackerAndDhtFallbackTiersAndEmptyReturnsNullopt) {
    auto cfg = std::make_shared<config::ConfigManager>();
    PeerScheduler sched(cfg);

    config::InterfacePolicyConfig metered{};
    metered.is_metered = true;
    config::InterfacePolicyConfig unmetered{};
    unmetered.is_metered = false;

    sched.on_interfaces_updated({
        make_disc("wan0", 3, "10.201.0.2", "", true, unmetered),
        make_disc("wan1", 4, "10.202.0.2", "", true, metered),
    });

    // Tier 2: WARMUP non-metered beats UP_HEALTHY metered
    sched.on_health_updated({
        make_health("wan0", 3, common::WanState::WARMUP),
        make_health("wan1", 4, common::WanState::UP_HEALTHY),
    });
    auto sel = sched.select_interface_for_tracker_or_dht(platform::AddressFamily::IPv4);
    ASSERT_TRUE(sel.has_value());
    EXPECT_EQ(sel->ifname, "wan0");

    // Tier 3: when wan0 is DOWN, UP_HEALTHY metered wan1 is selected
    sched.on_health_updated({
        make_health("wan0", 3, common::WanState::DOWN),
        make_health("wan1", 4, common::WanState::UP_HEALTHY),
    });
    sel = sched.select_interface_for_tracker_or_dht(platform::AddressFamily::IPv4);
    ASSERT_TRUE(sel.has_value());
    EXPECT_EQ(sel->ifname, "wan1");

    // Tier 4: WARMUP metered wan1 is selected as last resort
    sched.on_health_updated({
        make_health("wan0", 3, common::WanState::DOWN),
        make_health("wan1", 4, common::WanState::WARMUP),
    });
    sel = sched.select_interface_for_tracker_or_dht(platform::AddressFamily::IPv4);
    ASSERT_TRUE(sel.has_value());
    EXPECT_EQ(sel->ifname, "wan1");

    // Tier 5: when only DEGRADED non-metered wan0 exists (wan1 is DOWN),
    // fallback selects DEGRADED wan0 instead of returning nullopt.
    sched.on_health_updated({
        make_health("wan0", 3, common::WanState::DEGRADED),
        make_health("wan1", 4, common::WanState::DOWN),
    });
    sel = sched.select_interface_for_tracker_or_dht(platform::AddressFamily::IPv4);
    ASSERT_TRUE(sel.has_value());
    EXPECT_EQ(sel->ifname, "wan0");
    EXPECT_EQ(sel->state, common::WanState::DEGRADED);
    const auto peer_deg = sched.select_interface_for_new_peer();
    ASSERT_TRUE(peer_deg.has_value());
    EXPECT_EQ(peer_deg->ifname, "wan0");

    // Tier 6: DEGRADED metered wan1 when wan0 is DOWN.
    sched.on_health_updated({
        make_health("wan0", 3, common::WanState::DOWN),
        make_health("wan1", 4, common::WanState::DEGRADED),
    });
    sel = sched.select_interface_for_tracker_or_dht(platform::AddressFamily::IPv4);
    ASSERT_TRUE(sel.has_value());
    EXPECT_EQ(sel->ifname, "wan1");
    EXPECT_EQ(sel->state, common::WanState::DEGRADED);

    // 0 eligible (all DOWN) -> nullopt
    sched.on_health_updated({
        make_health("wan0", 3, common::WanState::DOWN),
        make_health("wan1", 4, common::WanState::DOWN),
    });
    EXPECT_FALSE(sched.select_interface_for_tracker_or_dht(platform::AddressFamily::IPv4).has_value());
    EXPECT_FALSE(sched.select_interface_for_new_peer().has_value());
}

TEST(PeerSchedTest, DegradedFallbackAvoidedWhenHealthyOrWarmupExists) {
    auto cfg = std::make_shared<config::ConfigManager>();
    PeerSchedulerOptions opts{};
    opts.rng_seed = 42;
    PeerScheduler sched(cfg, nullptr, opts);

    config::InterfacePolicyPatch wwan_patch{};
    wwan_patch.is_metered = true;
    wwan_patch.metered_limit_bytes = 1000u;
    wwan_patch.max_peers = 4u;
    ASSERT_TRUE(cfg->update_interface_policy("wwan0", wwan_patch));

    config::InterfacePolicyConfig unmetered{};
    unmetered.is_metered = false;
    unmetered.max_peers = 4;
    config::InterfacePolicyConfig metered{};
    metered.is_metered = true;
    metered.metered_limit_bytes = 1000u;
    metered.max_peers = 4;

    sched.on_interfaces_updated({
        make_disc("wlan0", 3, "10.201.0.2", "", true, unmetered),
        make_disc("wwan0", 4, "10.202.0.2", "", true, metered),
    });

    // 1. wlan0 DEGRADED + wwan0 UP_HEALTHY -> DEGRADED wlan0 gets 0 selections.
    sched.on_health_updated({
        make_health("wlan0", 3, common::WanState::DEGRADED, 180.0, 0.0, 0.9),
        make_health("wwan0", 4, common::WanState::UP_HEALTHY, 40.0, 0.0, 1.0),
    });
    EXPECT_DOUBLE_EQ(sched.score_interface("wlan0"), 0.0);
    EXPECT_GT(sched.score_interface("wwan0"), 0.0);
    for (int i = 0; i < 100; ++i) {
        const auto p = sched.select_interface_for_new_peer(
            PeerTarget{"198.51.100.10", 6881, platform::AddressFamily::IPv4, false});
        ASSERT_TRUE(p.has_value());
        EXPECT_EQ(p->ifname, "wwan0");
    }
    const auto trk_healthy =
        sched.select_interface_for_tracker_or_dht(platform::AddressFamily::IPv4);
    ASSERT_TRUE(trk_healthy.has_value());
    EXPECT_EQ(trk_healthy->ifname, "wwan0");

    // 2. wlan0 DEGRADED + wwan0 WARMUP -> DEGRADED wlan0 still gets 0 selections.
    sched.on_health_updated({
        make_health("wlan0", 3, common::WanState::DEGRADED, 180.0, 0.0, 0.9),
        make_health("wwan0", 4, common::WanState::WARMUP, 40.0, 0.0, 1.0),
    });
    for (int i = 0; i < 100; ++i) {
        const auto p = sched.select_interface_for_new_peer(
            PeerTarget{"198.51.100.10", 6881, platform::AddressFamily::IPv4, false});
        ASSERT_TRUE(p.has_value());
        EXPECT_EQ(p->ifname, "wwan0");
    }
    const auto trk_warmup =
        sched.select_interface_for_tracker_or_dht(platform::AddressFamily::IPv4);
    ASSERT_TRUE(trk_warmup.has_value());
    EXPECT_EQ(trk_warmup->ifname, "wwan0");

    // 3. Both DEGRADED -> fallback succeeds for peers, tracker/DHT prefers non-metered Tier 5.
    sched.on_health_updated({
        make_health("wlan0", 3, common::WanState::DEGRADED, 160.0, 0.0, 0.9),
        make_health("wwan0", 4, common::WanState::DEGRADED, 190.0, 0.0, 0.9),
    });
    EXPECT_DOUBLE_EQ(sched.score_interface("wlan0"), 0.0);
    EXPECT_DOUBLE_EQ(sched.score_interface("wwan0"), 0.0);
    const auto peer_both_deg = sched.select_interface_for_new_peer(
        PeerTarget{"198.51.100.10", 6881, platform::AddressFamily::IPv4, false});
    ASSERT_TRUE(peer_both_deg.has_value());
    EXPECT_EQ(peer_both_deg->state, common::WanState::DEGRADED);
    const auto trk_both_deg =
        sched.select_interface_for_tracker_or_dht(platform::AddressFamily::IPv4);
    ASSERT_TRUE(trk_both_deg.has_value());
    EXPECT_EQ(trk_both_deg->ifname, "wlan0");

    // 4. metered_cap_reached on DEGRADED wwan0 + DISABLED_BY_USER on wlan0 -> nullopt.
    auto bw_cap = make_bw("wwan0", 4, 10.0, 0.0, true);
    bw_cap.is_metered = true;
    bw_cap.metered_bytes_used = 1500u;
    bw_cap.metered_limit_bytes = 1000u;
    sched.on_bandwidth_updated({bw_cap});
    config::InterfacePolicyPatch dis{};
    dis.enabled = false;
    ASSERT_TRUE(cfg->update_interface_policy("wlan0", dis));
    EXPECT_FALSE(sched.select_interface_for_new_peer().has_value());
    EXPECT_FALSE(
        sched.select_interface_for_tracker_or_dht(platform::AddressFamily::IPv4)
            .has_value());
}

#if defined(__linux__)
TEST(PeerSchedTest, RePinsStaleConnectionWhenOldWanBecomesDegraded) {
    auto cfg = std::make_shared<config::ConfigManager>();
    PeerSchedulerOptions opts{};
    opts.rng_seed = 99;
    PeerScheduler sched(cfg, nullptr, opts);

    sched.on_interfaces_updated({
        make_disc("eth0", 2, "10.201.0.2", ""),
        make_disc("wwan0", 3, "10.202.0.2", ""),
    });
    sched.on_health_updated({
        make_health("eth0", 2, common::WanState::UP_HEALTHY, 10.0, 0.0, 1.0),
        make_health("wwan0", 3, common::WanState::UP_HEALTHY, 40.0, 0.0, 1.0),
    });

    constexpr uint64_t kConnKey = 555;
    ASSERT_TRUE(sched.on_peer_connecting(kConnKey, "eth0"));
    EXPECT_EQ(sched.pinned_interface(kConnKey), "eth0");
    EXPECT_EQ(sched.interface_snapshot("eth0")->connecting_peers, 1u);
    EXPECT_EQ(sched.interface_snapshot("wwan0")->connecting_peers, 0u);

    auto resolver = sched.make_steer_resolver();
    steer::SteerRequest req{};
    req.hook = steer::HookKind::Connect;
    req.family = steer::AddressFamily::IPv4;
    req.addr_str = "198.51.100.10";
    req.port = 6881;
    req.sockfd_key = kConnKey;

    // Repeated connect lookup while eth0 is healthy stays pinned with no double-counting.
    const auto d1 = resolver(req);
    ASSERT_TRUE(d1.has_value());
    EXPECT_EQ(d1->ifname, "eth0");
    EXPECT_EQ(sched.interface_snapshot("eth0")->connecting_peers, 1u);

    // Transition eth0 -> DEGRADED; resolver must evict stale pin and re-pin to wwan0.
    health_mon::HealthTransitionEvent deg{};
    deg.ifname = "eth0";
    deg.native_id = "eth0";
    deg.old_state = common::WanState::UP_HEALTHY;
    deg.new_state = common::WanState::DEGRADED;
    deg.health = make_health("eth0", 2, common::WanState::DEGRADED, 300.0, 0.5, 0.5);
    sched.on_health_transition(deg);

    const auto d2 = resolver(req);
    ASSERT_TRUE(d2.has_value());
    EXPECT_EQ(d2->ifname, "wwan0");
    EXPECT_EQ(d2->mark, 0x1003u);
    EXPECT_EQ(d2->bind_ip, "10.202.0.2");
    EXPECT_EQ(sched.pinned_interface(kConnKey), "wwan0");
    EXPECT_EQ(sched.interface_snapshot("eth0")->connecting_peers, 0u);
    EXPECT_EQ(sched.interface_snapshot("wwan0")->connecting_peers, 1u);

    // If wwan0 drops DOWN, stale pin is evicted and resolver falls back to
    // remaining DEGRADED eth0 (since 0 UP_HEALTHY/WARMUP WANs exist).
    deg.ifname = "wwan0";
    deg.native_id = "wwan0";
    deg.new_state = common::WanState::DOWN;
    deg.health = make_health("wwan0", 3, common::WanState::DOWN);
    sched.on_health_transition(deg);

    const auto d3 = resolver(req);
    ASSERT_TRUE(d3.has_value());
    EXPECT_EQ(d3->ifname, "eth0");
    EXPECT_EQ(sched.pinned_interface(kConnKey), "eth0");
    EXPECT_EQ(sched.interface_snapshot("wwan0")->connecting_peers, 0u);
    EXPECT_EQ(sched.interface_snapshot("eth0")->connecting_peers, 1u);

    // Once eth0 also drops DOWN, stale pin is evicted and resolver returns nullopt.
    deg.ifname = "eth0";
    deg.native_id = "eth0";
    deg.new_state = common::WanState::DOWN;
    deg.health = make_health("eth0", 2, common::WanState::DOWN);
    sched.on_health_transition(deg);

    const auto d4 = resolver(req);
    EXPECT_FALSE(d4.has_value());
    EXPECT_EQ(sched.pinned_interface(kConnKey), std::nullopt);
    EXPECT_EQ(sched.interface_snapshot("eth0")->connecting_peers, 0u);
}

TEST(PeerSchedTest, EnforcesMaxPeersAtomicallyUnderConcurrentMakeSteerResolver) {
    auto cfg = std::make_shared<config::ConfigManager>();
    PeerSchedulerOptions opts{};
    opts.rng_seed = 77;
    PeerScheduler sched(cfg, nullptr, opts);

    config::InterfacePolicyConfig pol{};
    pol.max_peers = 2;
    pol.target_peers = 2;
    sched.on_interfaces_updated({make_disc("wan0", 3, "10.201.0.2", "", true, pol)});
    sched.on_health_updated({make_health("wan0", 3, common::WanState::UP_HEALTHY)});

    auto resolver = sched.make_steer_resolver();

    constexpr int kThreads = 16;
    constexpr int kRounds = 50;

    struct Barrier {
        explicit Barrier(int count) : total(count), waiting(0), generation(0) {}
        void arrive_and_wait() {
            std::unique_lock<std::mutex> lk(mu);
            const int gen = generation;
            if (++waiting == total) {
                waiting = 0;
                ++generation;
                cv.notify_all();
            } else {
                cv.wait(lk, [&]() { return gen != generation; });
            }
        }
        int total;
        int waiting;
        int generation;
        std::mutex mu;
        std::condition_variable cv;
    };

    Barrier start_round(kThreads + 1);
    Barrier end_round(kThreads + 1);
    std::atomic<bool> stop{false};
    std::vector<uint8_t> allowed_flags(kThreads, 0);
    std::atomic<int> round_idx{0};

    std::vector<std::thread> workers;
    workers.reserve(kThreads);
    for (int t = 0; t < kThreads; ++t) {
        workers.emplace_back([&, t]() {
            while (true) {
                start_round.arrive_and_wait();
                if (stop.load(std::memory_order_acquire)) {
                    break;
                }
                const int r = round_idx.load(std::memory_order_acquire);
                const uint64_t key =
                    static_cast<uint64_t>(r) * 100u + static_cast<uint64_t>(t) + 1u;
                steer::SteerRequest req{};
                req.hook = steer::HookKind::Connect;
                req.family = steer::AddressFamily::IPv4;
                req.addr_str = "198.51.100.10";
                req.port = 6881;
                req.sockfd_key = key;
                const auto dec = resolver(req);
                allowed_flags[static_cast<std::size_t>(t)] =
                    (dec.has_value() && dec->allow) ? 1u : 0u;
                end_round.arrive_and_wait();
            }
        });
    }

    for (int r = 0; r < kRounds; ++r) {
        round_idx.store(r, std::memory_order_release);
        std::fill(allowed_flags.begin(), allowed_flags.end(), 0);
        start_round.arrive_and_wait();
        end_round.arrive_and_wait();

        uint32_t allowed = 0;
        for (int t = 0; t < kThreads; ++t) {
            const uint64_t key =
                static_cast<uint64_t>(r) * 100u + static_cast<uint64_t>(t) + 1u;
            if (allowed_flags[static_cast<std::size_t>(t)] != 0u) {
                ++allowed;
                EXPECT_EQ(sched.pinned_interface(key), "wan0");
            } else {
                EXPECT_EQ(sched.pinned_interface(key), std::nullopt);
            }
        }
        EXPECT_EQ(allowed, 2u) << "round=" << r;
        const auto snap = sched.interface_snapshot("wan0");
        ASSERT_TRUE(snap.has_value());
        EXPECT_EQ(snap->connecting_peers, allowed) << "round=" << r;

        for (int t = 0; t < kThreads; ++t) {
            if (allowed_flags[static_cast<std::size_t>(t)] != 0u) {
                steer::SteerRequest close_req{};
                close_req.hook = steer::HookKind::Close;
                close_req.sockfd_key =
                    static_cast<uint64_t>(r) * 100u + static_cast<uint64_t>(t) + 1u;
                (void)resolver(close_req);
            }
        }
        EXPECT_EQ(sched.interface_snapshot("wan0")->connecting_peers, 0u);
    }

    stop.store(true, std::memory_order_release);
    start_round.arrive_and_wait();
    for (auto& w : workers) {
        w.join();
    }
}

TEST(PeerSchedTest, RePinsEstablishedConnectionOnDegradedDisabledAndMeteredCap) {
    auto cfg = std::make_shared<config::ConfigManager>();
    PeerSchedulerOptions opts{};
    opts.rng_seed = 101;
    PeerScheduler sched(cfg, nullptr, opts);

    config::InterfacePolicyConfig pol_eth{};
    pol_eth.is_metered = false;
    config::InterfacePolicyConfig pol_wwan{};
    pol_wwan.is_metered = true;

    sched.on_interfaces_updated({
        make_disc("eth0", 2, "10.201.0.2", "", true, pol_eth),
        make_disc("wwan0", 3, "10.202.0.2", "", true, pol_wwan),
    });
    sched.on_health_updated({
        make_health("eth0", 2, common::WanState::UP_HEALTHY, 10.0, 0.0, 1.0),
        make_health("wwan0", 3, common::WanState::UP_HEALTHY, 30.0, 0.0, 1.0),
    });

    constexpr uint64_t kConnKey = 888;
    ASSERT_TRUE(sched.on_peer_connecting(kConnKey, "eth0"));
    sched.on_peer_connected(kConnKey, "eth0");
    EXPECT_EQ(sched.interface_snapshot("eth0")->connecting_peers, 0u);
    EXPECT_EQ(sched.interface_snapshot("eth0")->established_peers, 1u);
    EXPECT_EQ(sched.pinned_interface(kConnKey), "eth0");

    auto resolver = sched.make_steer_resolver();
    steer::SteerRequest req{};
    req.hook = steer::HookKind::Connect;
    req.family = steer::AddressFamily::IPv4;
    req.addr_str = "198.51.100.10";
    req.port = 6881;
    req.sockfd_key = kConnKey;

    // 1. Established eth0 -> DEGRADED: evicts established pin, decrements established_peers, re-pins to wwan0
    health_mon::HealthTransitionEvent deg{};
    deg.ifname = "eth0";
    deg.native_id = "eth0";
    deg.old_state = common::WanState::UP_HEALTHY;
    deg.new_state = common::WanState::DEGRADED;
    deg.health = make_health("eth0", 2, common::WanState::DEGRADED, 300.0, 0.5, 0.5);
    sched.on_health_transition(deg);

    const auto d1 = resolver(req);
    ASSERT_TRUE(d1.has_value());
    EXPECT_EQ(d1->ifname, "wwan0");
    EXPECT_EQ(sched.pinned_interface(kConnKey), "wwan0");
    EXPECT_EQ(sched.interface_snapshot("eth0")->established_peers, 0u);
    EXPECT_EQ(sched.interface_snapshot("wwan0")->connecting_peers, 1u);

    // Promote to Established on wwan0 and restore eth0 -> UP_HEALTHY
    sched.on_peer_connected(kConnKey, "wwan0");
    EXPECT_EQ(sched.interface_snapshot("wwan0")->connecting_peers, 0u);
    EXPECT_EQ(sched.interface_snapshot("wwan0")->established_peers, 1u);

    deg.old_state = common::WanState::DEGRADED;
    deg.new_state = common::WanState::UP_HEALTHY;
    deg.health = make_health("eth0", 2, common::WanState::UP_HEALTHY, 10.0, 0.0, 1.0);
    sched.on_health_transition(deg);

    // 2. Established wwan0 -> metered_cap_reached: evicts established pin, re-pins to eth0
    auto bw_wwan = make_bw("wwan0", 3, 25.0, 0.0, true);
    bw_wwan.is_metered = true;
    sched.on_bandwidth_updated({bw_wwan});

    const auto d2 = resolver(req);
    ASSERT_TRUE(d2.has_value());
    EXPECT_EQ(d2->ifname, "eth0");
    EXPECT_EQ(sched.pinned_interface(kConnKey), "eth0");
    EXPECT_EQ(sched.interface_snapshot("wwan0")->established_peers, 0u);
    EXPECT_EQ(sched.interface_snapshot("eth0")->connecting_peers, 1u);

    // Promote to Established on eth0 and clear wwan0 metered cap
    sched.on_peer_connected(kConnKey, "eth0");
    EXPECT_EQ(sched.interface_snapshot("eth0")->established_peers, 1u);
    bw_wwan.metered_cap_reached = false;
    sched.on_bandwidth_updated({bw_wwan});

    // 3. Established eth0 -> DISABLED_BY_USER via ConfigManager: evicts established pin, re-pins to wwan0
    config::InterfacePolicyPatch disable_eth{};
    disable_eth.enabled = false;
    ASSERT_TRUE(cfg->update_interface_policy("eth0", disable_eth));

    const auto d3 = resolver(req);
    ASSERT_TRUE(d3.has_value());
    EXPECT_EQ(d3->ifname, "wwan0");
    EXPECT_EQ(sched.pinned_interface(kConnKey), "wwan0");
    EXPECT_EQ(sched.interface_snapshot("eth0")->established_peers, 0u);
    EXPECT_EQ(sched.interface_snapshot("wwan0")->connecting_peers, 1u);
}
#endif  // defined(__linux__)

TEST(PeerSchedTest, ColdStartSpreadsFirstPeersAcrossComparableEqualWans) {
    for (uint64_t seed = 1; seed <= 20; ++seed) {
        auto cfg = std::make_shared<config::ConfigManager>();
        PeerSchedulerOptions opts{};
        opts.rng_seed = seed;
        PeerScheduler sched(cfg, nullptr, opts);

        sched.on_interfaces_updated({
            make_disc("wan0", 3, "10.201.0.2", ""),
            make_disc("wan1", 4, "10.202.0.2", ""),
        });
        sched.on_health_updated({
            make_health("wan0", 3, common::WanState::UP_HEALTHY, 20.0, 0.0, 1.0),
            make_health("wan1", 4, common::WanState::UP_HEALTHY, 20.0, 0.0, 1.0),
        });

        const auto p1 = sched.select_interface_for_new_peer(
            PeerTarget{"198.51.100.10", 6881, platform::AddressFamily::IPv4, false});
        ASSERT_TRUE(p1.has_value()) << "seed=" << seed;
        ASSERT_TRUE(sched.on_peer_connecting(1, p1->ifname)) << "seed=" << seed;

        const auto p2 = sched.select_interface_for_new_peer(
            PeerTarget{"198.51.100.11", 6881, platform::AddressFamily::IPv4, false});
        ASSERT_TRUE(p2.has_value()) << "seed=" << seed;
        EXPECT_NE(p1->ifname, p2->ifname) << "seed=" << seed;
        ASSERT_TRUE(sched.on_peer_connecting(2, p2->ifname)) << "seed=" << seed;

        EXPECT_EQ(sched.interface_snapshot("wan0")->active_peers, 1u) << "seed=" << seed;
        EXPECT_EQ(sched.interface_snapshot("wan1")->active_peers, 1u) << "seed=" << seed;
    }
}

TEST(PeerSchedTest, DoesNotForceOneToOneForWarmupOrHighCostWans) {
    // 1. WARMUP (0.25x) WAN1 is NOT forced 1:1 ahead of UP_HEALTHY WAN0.
    {
        auto cfg = std::make_shared<config::ConfigManager>();
        PeerSchedulerOptions opts{};
        opts.rng_seed = 42;
        PeerScheduler sched(cfg, nullptr, opts);

        sched.on_interfaces_updated({
            make_disc("wan0", 3, "10.201.0.2", ""),
            make_disc("wan1", 4, "10.202.0.2", ""),
        });
        sched.on_health_updated({
            make_health("wan0", 3, common::WanState::UP_HEALTHY, 0.0, 0.0, 1.0),
            make_health("wan1", 4, common::WanState::WARMUP, 0.0, 0.0, 1.0),
        });

        ASSERT_TRUE(sched.on_peer_connecting(1, "wan0"));

        int c0 = 0;
        int c1 = 0;
        for (int i = 0; i < 200; ++i) {
            const auto sel = sched.select_interface_for_new_peer(
                PeerTarget{"198.51.100.10", 6881, platform::AddressFamily::IPv4, false});
            ASSERT_TRUE(sel.has_value());
            if (sel->ifname == "wan0") {
                ++c0;
            } else if (sel->ifname == "wan1") {
                ++c1;
            }
        }
        EXPECT_GT(c0, c1 * 2);
        EXPECT_GT(c0, 100);
        EXPECT_GT(c1, 0);
    }

    // 2. High cost_weight=5.0 WAN1 is NOT forced 1:1 ahead of UP_HEALTHY WAN0.
    {
        auto cfg = std::make_shared<config::ConfigManager>();
        PeerSchedulerOptions opts{};
        opts.rng_seed = 99;
        PeerScheduler sched(cfg, nullptr, opts);

        config::InterfacePolicyConfig pol0{};
        pol0.cost_weight = 1.0;
        config::InterfacePolicyConfig pol1{};
        pol1.cost_weight = 5.0;

        sched.on_interfaces_updated({
            make_disc("wan0", 3, "10.201.0.2", "", true, pol0),
            make_disc("wan1", 4, "10.202.0.2", "", true, pol1),
        });
        sched.on_health_updated({
            make_health("wan0", 3, common::WanState::UP_HEALTHY, 0.0, 0.0, 1.0),
            make_health("wan1", 4, common::WanState::UP_HEALTHY, 0.0, 0.0, 1.0),
        });

        ASSERT_TRUE(sched.on_peer_connecting(1, "wan0"));

        int c0 = 0;
        int c1 = 0;
        for (int i = 0; i < 200; ++i) {
            const auto sel = sched.select_interface_for_new_peer(
                PeerTarget{"198.51.100.10", 6881, platform::AddressFamily::IPv4, false});
            ASSERT_TRUE(sel.has_value());
            if (sel->ifname == "wan0") {
                ++c0;
            } else if (sel->ifname == "wan1") {
                ++c1;
            }
        }
        EXPECT_GT(c0, c1 * 2);
        EXPECT_GT(c0, 100);
        EXPECT_GT(c1, 0);
    }
}

TEST(PeerSchedTest, SpreadsPeerToColdStartWanEvenWhenFirstWanMeasuredAt40Mbps) {
    // 1. wan0 measured at 40 Mbps with 1 active peer vs wan1 at cold-start 10 Mbps (0 peers,
    //    UP_HEALTHY, equal cost_weight): Peer 2 deterministically spreads to wan1 across seeds.
    for (uint64_t seed = 1; seed <= 20; ++seed) {
        auto cfg = std::make_shared<config::ConfigManager>();
        PeerSchedulerOptions opts{};
        opts.rng_seed = seed;
        PeerScheduler sched(cfg, nullptr, opts);

        sched.on_interfaces_updated({
            make_disc("wan0", 3, "10.201.0.2", ""),
            make_disc("wan1", 4, "10.202.0.2", ""),
        });
        sched.on_health_updated({
            make_health("wan0", 3, common::WanState::UP_HEALTHY, 0.0, 0.0, 1.0),
            make_health("wan1", 4, common::WanState::UP_HEALTHY, 0.0, 0.0, 1.0),
        });
        ASSERT_TRUE(sched.on_peer_connecting(1, "wan0")) << "seed=" << seed;
        sched.on_bandwidth_updated({
            make_bw("wan0", 3, 40.0, 0.0, false),
        });

        const auto p2 = sched.select_interface_for_new_peer(
            PeerTarget{"198.51.100.11", 6881, platform::AddressFamily::IPv4, false});
        ASSERT_TRUE(p2.has_value()) << "seed=" << seed;
        EXPECT_EQ(p2->ifname, "wan1") << "seed=" << seed;
    }

    // 2. When wan1 is in WARMUP, it is NOT forced ahead of 40 Mbps wan0.
    {
        auto cfg = std::make_shared<config::ConfigManager>();
        PeerSchedulerOptions opts{};
        opts.rng_seed = 42;
        PeerScheduler sched(cfg, nullptr, opts);

        sched.on_interfaces_updated({
            make_disc("wan0", 3, "10.201.0.2", ""),
            make_disc("wan1", 4, "10.202.0.2", ""),
        });
        sched.on_health_updated({
            make_health("wan0", 3, common::WanState::UP_HEALTHY, 0.0, 0.0, 1.0),
            make_health("wan1", 4, common::WanState::WARMUP, 0.0, 0.0, 1.0),
        });
        ASSERT_TRUE(sched.on_peer_connecting(1, "wan0"));
        sched.on_bandwidth_updated({
            make_bw("wan0", 3, 40.0, 0.0, false),
        });

        int c0 = 0;
        int c1 = 0;
        for (int i = 0; i < 200; ++i) {
            const auto sel = sched.select_interface_for_new_peer(
                PeerTarget{"198.51.100.11", 6881, platform::AddressFamily::IPv4, false});
            ASSERT_TRUE(sel.has_value());
            if (sel->ifname == "wan0") {
                ++c0;
            } else if (sel->ifname == "wan1") {
                ++c1;
            }
        }
        EXPECT_GT(c0, 160);
        EXPECT_GT(c0, c1 * 5);
    }

    // 3. When wan1 has cost_weight=5.0, it is NOT forced ahead of 40 Mbps wan0.
    {
        auto cfg = std::make_shared<config::ConfigManager>();
        PeerSchedulerOptions opts{};
        opts.rng_seed = 99;
        PeerScheduler sched(cfg, nullptr, opts);

        config::InterfacePolicyConfig pol0{};
        pol0.cost_weight = 1.0;
        config::InterfacePolicyConfig pol1{};
        pol1.cost_weight = 5.0;

        sched.on_interfaces_updated({
            make_disc("wan0", 3, "10.201.0.2", "", true, pol0),
            make_disc("wan1", 4, "10.202.0.2", "", true, pol1),
        });
        sched.on_health_updated({
            make_health("wan0", 3, common::WanState::UP_HEALTHY, 0.0, 0.0, 1.0),
            make_health("wan1", 4, common::WanState::UP_HEALTHY, 0.0, 0.0, 1.0),
        });
        ASSERT_TRUE(sched.on_peer_connecting(1, "wan0"));
        sched.on_bandwidth_updated({
            make_bw("wan0", 3, 40.0, 0.0, false),
        });

        int c0 = 0;
        int c1 = 0;
        for (int i = 0; i < 200; ++i) {
            const auto sel = sched.select_interface_for_new_peer(
                PeerTarget{"198.51.100.11", 6881, platform::AddressFamily::IPv4, false});
            ASSERT_TRUE(sel.has_value());
            if (sel->ifname == "wan0") {
                ++c0;
            } else if (sel->ifname == "wan1") {
                ++c1;
            }
        }
        EXPECT_GT(c0, 160);
        EXPECT_GT(c0, c1 * 5);
    }
}

TEST(PeerSchedTest, TierBFallbackSpreadsPeerToUnestablishedWanWithTransientConnectingPeer) {
    // 1. wan0 has established_peers == 1 and wan1 has connecting_peers == 1, established_peers == 0
    //    (UP_HEALTHY, equal cost_weight): deterministically picks wan1 across seeds.
    for (uint64_t seed = 1; seed <= 20; ++seed) {
        auto cfg = std::make_shared<config::ConfigManager>();
        PeerSchedulerOptions opts{};
        opts.rng_seed = seed;
        PeerScheduler sched(cfg, nullptr, opts);

        sched.on_interfaces_updated({
            make_disc("wan0", 3, "10.201.0.2", ""),
            make_disc("wan1", 4, "10.202.0.2", ""),
        });
        sched.on_health_updated({
            make_health("wan0", 3, common::WanState::UP_HEALTHY, 0.0, 0.0, 1.0),
            make_health("wan1", 4, common::WanState::UP_HEALTHY, 0.0, 0.0, 1.0),
        });
        ASSERT_TRUE(sched.on_peer_connecting(1, "wan0")) << "seed=" << seed;
        sched.on_peer_connected(1, "wan0");
        ASSERT_TRUE(sched.on_peer_connecting(2, "wan1")) << "seed=" << seed;
        sched.on_bandwidth_updated({
            make_bw("wan0", 3, 40.0, 0.0, false),
        });

        ASSERT_EQ(sched.interface_snapshot("wan0")->established_peers, 1u);
        ASSERT_EQ(sched.interface_snapshot("wan1")->connecting_peers, 1u);
        ASSERT_EQ(sched.interface_snapshot("wan1")->established_peers, 0u);

        const auto sel = sched.select_interface_for_new_peer(
            PeerTarget{"198.51.100.11", 6881, platform::AddressFamily::IPv4, false});
        ASSERT_TRUE(sel.has_value()) << "seed=" << seed;
        EXPECT_EQ(sel->ifname, "wan1") << "seed=" << seed;
    }

    // 2. WARMUP wan1 with connecting_peers == 1, established_peers == 0 is NOT forced ahead of wan0.
    {
        auto cfg = std::make_shared<config::ConfigManager>();
        PeerSchedulerOptions opts{};
        opts.rng_seed = 42;
        PeerScheduler sched(cfg, nullptr, opts);

        sched.on_interfaces_updated({
            make_disc("wan0", 3, "10.201.0.2", ""),
            make_disc("wan1", 4, "10.202.0.2", ""),
        });
        sched.on_health_updated({
            make_health("wan0", 3, common::WanState::UP_HEALTHY, 0.0, 0.0, 1.0),
            make_health("wan1", 4, common::WanState::WARMUP, 0.0, 0.0, 1.0),
        });
        ASSERT_TRUE(sched.on_peer_connecting(1, "wan0"));
        sched.on_peer_connected(1, "wan0");
        ASSERT_TRUE(sched.on_peer_connecting(2, "wan1"));
        sched.on_bandwidth_updated({
            make_bw("wan0", 3, 40.0, 0.0, false),
        });

        int c0 = 0;
        int c1 = 0;
        for (int i = 0; i < 200; ++i) {
            const auto sel = sched.select_interface_for_new_peer(
                PeerTarget{"198.51.100.11", 6881, platform::AddressFamily::IPv4, false});
            ASSERT_TRUE(sel.has_value());
            if (sel->ifname == "wan0") {
                ++c0;
            } else if (sel->ifname == "wan1") {
                ++c1;
            }
        }
        EXPECT_GT(c0, 160);
        EXPECT_GT(c0, c1 * 5);
    }

    // 3. cost_weight=5.0 wan1 with connecting_peers == 1, established_peers == 0 is NOT forced ahead of wan0.
    {
        auto cfg = std::make_shared<config::ConfigManager>();
        PeerSchedulerOptions opts{};
        opts.rng_seed = 99;
        PeerScheduler sched(cfg, nullptr, opts);

        config::InterfacePolicyConfig pol0{};
        pol0.cost_weight = 1.0;
        config::InterfacePolicyConfig pol1{};
        pol1.cost_weight = 5.0;

        sched.on_interfaces_updated({
            make_disc("wan0", 3, "10.201.0.2", "", true, pol0),
            make_disc("wan1", 4, "10.202.0.2", "", true, pol1),
        });
        sched.on_health_updated({
            make_health("wan0", 3, common::WanState::UP_HEALTHY, 0.0, 0.0, 1.0),
            make_health("wan1", 4, common::WanState::UP_HEALTHY, 0.0, 0.0, 1.0),
        });
        ASSERT_TRUE(sched.on_peer_connecting(1, "wan0"));
        sched.on_peer_connected(1, "wan0");
        ASSERT_TRUE(sched.on_peer_connecting(2, "wan1"));
        sched.on_bandwidth_updated({
            make_bw("wan0", 3, 40.0, 0.0, false),
        });

        int c0 = 0;
        int c1 = 0;
        for (int i = 0; i < 200; ++i) {
            const auto sel = sched.select_interface_for_new_peer(
                PeerTarget{"198.51.100.11", 6881, platform::AddressFamily::IPv4, false});
            ASSERT_TRUE(sel.has_value());
            if (sel->ifname == "wan0") {
                ++c0;
            } else if (sel->ifname == "wan1") {
                ++c1;
            }
        }
        EXPECT_GT(c0, 160);
        EXPECT_GT(c0, c1 * 5);
    }
}

TEST(PeerSchedTest, ConfigLimitUpdateRecomputesMeteredCapReached) {
    config::JumpUpConfig cfg_data{};
    cfg_data.interfaces["wwan0"].is_metered = true;
    cfg_data.interfaces["wwan0"].metered_limit_bytes = 1000u;
    auto cfg = std::make_shared<config::ConfigManager>(cfg_data);
    PeerScheduler sched(cfg);

    sched.on_interfaces_updated({
        make_disc("wwan0", 5, "10.205.0.2", "", true, cfg_data.interfaces["wwan0"]),
    });
    sched.on_health_updated({
        make_health("wwan0", 5, common::WanState::UP_HEALTHY),
    });

    auto bw = make_bw("wwan0", 5, 20.0, 0.0, true);
    bw.is_metered = true;
    bw.metered_bytes_used = 1200u;
    bw.metered_limit_bytes = 1000u;
    sched.on_bandwidth_updated({bw});
    EXPECT_TRUE(sched.interface_snapshot("wwan0")->metered_cap_reached);
    EXPECT_DOUBLE_EQ(sched.score_interface("wwan0"), 0.0);

    // Raising metered_limit_bytes above metered_bytes_used clears cap immediately
    config::InterfacePolicyPatch raise_cap{};
    raise_cap.metered_limit_bytes = 5000u;
    ASSERT_TRUE(cfg->update_interface_policy("wwan0", raise_cap));
    EXPECT_FALSE(sched.interface_snapshot("wwan0")->metered_cap_reached);
    EXPECT_GT(sched.score_interface("wwan0"), 0.0);

    // Lowering metered_limit_bytes below metered_bytes_used sets cap immediately
    config::InterfacePolicyPatch lower_cap{};
    lower_cap.metered_limit_bytes = 900u;
    ASSERT_TRUE(cfg->update_interface_policy("wwan0", lower_cap));
    EXPECT_TRUE(sched.interface_snapshot("wwan0")->metered_cap_reached);
    EXPECT_DOUBLE_EQ(sched.score_interface("wwan0"), 0.0);

    // Setting metered_limit_bytes = 0 (unlimited) clears cap while keeping is_metered=true
    config::InterfacePolicyPatch unlimit{};
    unlimit.metered_limit_bytes = 0u;
    ASSERT_TRUE(cfg->update_interface_policy("wwan0", unlimit));
    EXPECT_FALSE(sched.interface_snapshot("wwan0")->metered_cap_reached);
    EXPECT_GT(sched.score_interface("wwan0"), 0.0);
}

}  // namespace
