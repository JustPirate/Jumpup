#include "jumpup/stats/stats.hpp"

#include "jumpup/bw_meter/bw_meter.hpp"
#include "jumpup/common/types.hpp"
#include "jumpup/config/config.hpp"
#include "jumpup/config/config_manager.hpp"
#include "jumpup/diag/alerts.hpp"
#include "jumpup/diag/diagnostics.hpp"
#include "jumpup/health_mon/health_mon.hpp"
#include "jumpup/net_discover/net_discover.hpp"
#include "jumpup/peer_sched/peer_sched.hpp"
#include "jumpup/piece_sched/piece_sched.hpp"
#include "jumpup/platform/interfaces.hpp"
#include "jumpup/platform/platform.hpp"
#include "jumpup/platform/types.hpp"
#include "jumpup/recovery_mgr/recovery_mgr.hpp"
#include "jumpup/verifier/verifier.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

using namespace jumpup;
using namespace jumpup::stats;

platform::PlatformInterfaceInfo make_platform_iface(
    std::string name,
    uint32_t ifindex,
    platform::PlatformInterfaceType type,
    std::string ipv4,
    std::string gw4,
    std::string mac = "02:00:00:00:00:01") {
    platform::PlatformInterfaceInfo info{};
    info.name = std::move(name);
    info.native_id = info.name;
    info.ifindex = ifindex;
    info.type = type;
    info.admin_up = true;
    info.carrier_up = true;
    info.mac_addr = std::move(mac);
    info.mtu = 1500;
    if (!ipv4.empty()) {
        info.ipv4_addrs.push_back({std::move(ipv4), 24});
    }
    if (!gw4.empty()) {
        info.gateway_v4 = std::move(gw4);
    }
    return info;
}

class FakeNetDiscovery final : public platform::INetDiscovery {
public:
    common::Result<std::vector<platform::PlatformInterfaceInfo>>
    enumerate_interfaces() override {
        std::lock_guard<std::mutex> lock(mutex_);
        return common::Result<std::vector<platform::PlatformInterfaceInfo>>::ok(
            interfaces_);
    }

    common::Result<void> start_watch(WatchCallback on_change) override {
        std::lock_guard<std::mutex> lock(mutex_);
        callback_ = std::move(on_change);
        return common::Result<void>::ok();
    }

    void stop_watch() override {
        std::lock_guard<std::mutex> lock(mutex_);
        callback_ = nullptr;
    }

    void set_interfaces(std::vector<platform::PlatformInterfaceInfo> next) {
        std::lock_guard<std::mutex> lock(mutex_);
        interfaces_ = std::move(next);
    }

private:
    std::mutex mutex_{};
    std::vector<platform::PlatformInterfaceInfo> interfaces_{};
    WatchCallback callback_{};
};

class FakeProbeTransport final : public platform::IProbeTransport {
public:
    common::Result<platform::ProbeSample> probe(
        const platform::ProbeTarget&,
        std::string_view iface_native_id,
        uint32_t,
        std::chrono::milliseconds,
        std::string_view) override {
        std::lock_guard<std::mutex> lock(mutex_);
        platform::ProbeSample s{};
        s.timestamp = std::chrono::steady_clock::now();
        if (const auto it = behaviors_.find(std::string(iface_native_id));
            it != behaviors_.end()) {
            s.success = it->second.first;
            s.rtt_ms = it->second.second;
        } else {
            s.success = true;
            s.rtt_ms = 15.0;
        }
        return common::Result<platform::ProbeSample>::ok(std::move(s));
    }

    void set_behavior(std::string iface, bool success, double rtt_ms) {
        std::lock_guard<std::mutex> lock(mutex_);
        behaviors_[std::move(iface)] = {success, rtt_ms};
    }

private:
    std::mutex mutex_{};
    std::map<std::string, std::pair<bool, double>> behaviors_{};
};

class FakeBwCounters final : public platform::IBwCounters {
public:
    common::Result<platform::InterfaceCounters> read_counters(
        std::string_view iface_native_id) override {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& c : counters_) {
            if (c.native_id == iface_native_id) {
                return common::Result<platform::InterfaceCounters>::ok(c);
            }
        }
        return common::Result<platform::InterfaceCounters>::err(
            std::errc::no_such_device, "not found");
    }

    common::Result<std::vector<platform::InterfaceCounters>>
    read_all_counters() override {
        std::lock_guard<std::mutex> lock(mutex_);
        return common::Result<std::vector<platform::InterfaceCounters>>::ok(
            counters_);
    }

    void set_counters(std::vector<platform::InterfaceCounters> next) {
        std::lock_guard<std::mutex> lock(mutex_);
        counters_ = std::move(next);
    }

private:
    std::mutex mutex_{};
    std::vector<platform::InterfaceCounters> counters_{};
};

class FakeEngineControl final : public recovery_mgr::EngineControl {
public:
    void disconnect_peers_on_wan(std::string_view,
                                 const std::vector<std::string>&) override {}
    void sync_wan_network_policy() override {}
    void reannounce_healthy_wans() override {}
    void set_all_wans_down_pause(bool) override {}
};

class FakeEngineStatsProvider final : public IEngineStatsProvider {
public:
    std::vector<TorrentTelemetrySnapshot> torrents_snapshot() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return torrents_;
    }

    std::string libtorrent_version() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return version_;
    }

    std::vector<diag::SocketDiagEntry> active_peer_sockets() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return sockets_;
    }

    void set_torrents(std::vector<TorrentTelemetrySnapshot> next) {
        std::lock_guard<std::mutex> lock(mutex_);
        torrents_ = std::move(next);
    }

    void set_version(std::string version) {
        std::lock_guard<std::mutex> lock(mutex_);
        version_ = std::move(version);
    }

    void set_sockets(std::vector<diag::SocketDiagEntry> sockets) {
        std::lock_guard<std::mutex> lock(mutex_);
        sockets_ = std::move(sockets);
    }

private:
    mutable std::mutex mutex_{};
    std::vector<TorrentTelemetrySnapshot> torrents_{};
    std::string version_ = "2.1.3.0";
    std::vector<diag::SocketDiagEntry> sockets_{};
};

class FakeMptcpProvider final : public IMptcpStatusProvider {
public:
    MptcpStatusSnapshot mptcp_status() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return status_;
    }

    void set_status(MptcpStatusSnapshot next) {
        std::lock_guard<std::mutex> lock(mutex_);
        status_ = std::move(next);
    }

private:
    mutable std::mutex mutex_{};
    MptcpStatusSnapshot status_{};
};

class MockCommandRunner final : public diag::ICommandRunner {
public:
    common::Result<diag::CommandOutput> run(
        const std::vector<std::string>& args,
        std::chrono::milliseconds) override {
        if (!args.empty() && args[0] == "ip" && args.size() >= 3 &&
            args[2] == "rule") {
            return common::Result<diag::CommandOutput>::ok(diag::CommandOutput{
                0,
                "10000:\tfrom all fwmark 0x1002 lookup 1002 proto 208\n",
                ""});
        }
        return common::Result<diag::CommandOutput>::ok(
            diag::CommandOutput{0, "", ""});
    }
};

class FakeRouteController final : public platform::IRouteController {
public:
    common::Result<platform::WanRouteStatus> apply_wan_route(
        const platform::WanRouteSpec&,
        std::vector<std::string>*) override {
        return common::Result<platform::WanRouteStatus>::ok({});
    }
    common::Result<void> remove_wan_route(std::string_view, uint32_t) override {
        return common::Result<void>::ok();
    }
    common::Result<void> teardown() override {
        return common::Result<void>::ok();
    }
    common::Result<std::vector<platform::WanRouteStatus>> status() override {
        platform::WanRouteStatus st{};
        st.native_id = "wan0";
        st.ifindex = 10;
        st.active = true;
        st.link_up = true;
        st.fwmark = 0x100Au;
        st.table_id = 1010u;
        return common::Result<std::vector<platform::WanRouteStatus>>::ok({st});
    }
};

class FakeAntiLeakController final : public platform::IAntiLeakController {
public:
    common::Result<platform::AntileakStatus> sync_antileak(
        const platform::AntileakPolicy&) override {
        return status();
    }
    common::Result<void> disable_interface(std::string_view) override {
        return common::Result<void>::ok();
    }
    common::Result<void> teardown() override {
        return common::Result<void>::ok();
    }
    common::Result<platform::AntileakStatus> status() override {
        platform::AntileakStatus st{};
        st.active = true;
        st.enforced = true;
        st.backend_name = "nftables-mock";
        st.detail = "table inet jumpup_antileak";
        return common::Result<platform::AntileakStatus>::ok(std::move(st));
    }
};

TEST(StatsTest, DefaultAndIdleState) {
    StatsAggregator agg{};
    const auto initial = agg.snapshot();
    EXPECT_EQ(initial.sequence, 0u);
    EXPECT_EQ(initial.status.platform,
              std::string(platform::to_string(platform::current_platform_os())));
    EXPECT_EQ(initial.status.active_torrents, 0u);
    EXPECT_EQ(initial.status.total_torrents, 0u);
    EXPECT_EQ(initial.status.active_peers, 0u);
    EXPECT_DOUBLE_EQ(initial.status.dl_rate, 0.0);
    EXPECT_DOUBLE_EQ(initial.status.ul_rate, 0.0);
    EXPECT_EQ(initial.status.verified_bytes, 0u);
    EXPECT_FALSE(initial.status.mptcp.tunnel_active);
    EXPECT_TRUE(initial.interfaces.empty());
    EXPECT_TRUE(initial.torrents.empty());

    agg.tick();
    const auto after_tick = agg.snapshot();
    EXPECT_EQ(after_tick.sequence, 1u);
    EXPECT_EQ(after_tick.status.active_torrents, 0u);
    EXPECT_EQ(after_tick.status.active_peers, 0u);
    EXPECT_DOUBLE_EQ(after_tick.status.dl_rate, 0.0);
    EXPECT_DOUBLE_EQ(after_tick.status.ul_rate, 0.0);
    EXPECT_EQ(after_tick.status.verified_bytes, 0u);
    EXPECT_FALSE(after_tick.mptcp.tunnel_active);
    EXPECT_FALSE(agg.interface_snapshot("missing").has_value());
    EXPECT_FALSE(agg.torrent_snapshot("missing").has_value());

    const auto diag_snap = agg.diagnostics_snapshot();
    EXPECT_EQ(diag_snap.libtorrent_version, "disabled");
    EXPECT_TRUE(diag_snap.quarantined_ips.empty());
}

TEST(StatsTest, AggregatesMultiWanDiscoveryHealthBwPeerAndPieceSched) {
    config::JumpUpConfig cfg{};
    cfg.health.probe_targets = {"198.51.100.10:80"};
    cfg.interfaces["wan0"].enabled = true;
    cfg.interfaces["wan0"].is_metered = false;
    cfg.interfaces["wan0"].cost_weight = 1.0;
    cfg.interfaces["wan0"].max_peers = 32;
    cfg.interfaces["wan0"].target_peers = 16;

    cfg.interfaces["wan1"].enabled = true;
    cfg.interfaces["wan1"].is_metered = true;
    cfg.interfaces["wan1"].metered_limit_bytes = 25ULL * 1024ULL * 1024ULL;
    cfg.interfaces["wan1"].cost_weight = 3.0;
    cfg.interfaces["wan1"].max_peers = 8;
    cfg.interfaces["wan1"].target_peers = 4;
    cfg.interfaces["wan1"].outbound_only = true;
    cfg.interfaces["wan1"].fwmark = 0x1234u;
    cfg.interfaces["wan1"].table_id = 250u;

    auto cfg_res = config::ConfigManager::create_validated(cfg);
    ASSERT_TRUE(cfg_res.has_value());
    std::shared_ptr<config::ConfigManager> cfg_mgr = std::move(cfg_res.value());

    diag::AlertRingBuffer alerts(64);
    auto fake_nd = std::make_unique<FakeNetDiscovery>();
    FakeNetDiscovery* fake_nd_ptr = fake_nd.get();
    auto wan0 = make_platform_iface("wan0", 10, platform::PlatformInterfaceType::Ethernet,
                                    "10.201.0.2", "10.201.0.1", "02:aa:bb:cc:dd:01");
    wan0.ipv6_addrs.push_back({"fd00:201::2", 64});
    wan0.gateway_v6 = "fd00:201::1";
    auto wan1 = make_platform_iface("wan1", 11, platform::PlatformInterfaceType::Wwan,
                                    "10.202.0.2", "10.202.0.1", "02:aa:bb:cc:dd:02");
    fake_nd_ptr->set_interfaces({wan0, wan1});

    net_discover::NetDiscover discover(std::move(fake_nd), cfg_mgr, nullptr, &alerts);
    ASSERT_TRUE(discover.refresh().has_value());

    auto probe_transport = std::make_shared<FakeProbeTransport>();
    probe_transport->set_behavior("wan0", true, 12.0);
    probe_transport->set_behavior("wan1", true, 48.0);
    health_mon::HealthMonitorOptions h_opts{};
    h_opts.capabilities_override = platform::PlatformCapabilities{
        platform::PlatformOs::Linux, "linux", true, true, true, true, true, false, false, false, false};
    health_mon::HealthMonitor health(probe_transport, cfg_mgr, nullptr, &alerts, h_opts);
    health.on_interfaces_updated({wan0, wan1});
    ASSERT_TRUE(health.probe_once().has_value());
    ASSERT_TRUE(health.probe_once().has_value());

    auto bw_counters = std::make_shared<FakeBwCounters>();
    bw_meter::BwMeter bw(bw_counters, cfg_mgr, nullptr, &alerts);
    bw.on_interfaces_updated({wan0, wan1});

    const auto t0 = std::chrono::steady_clock::now();
    platform::InterfaceCounters c0_0{};
    c0_0.native_id = "wan0";
    c0_0.ifindex = 10;
    c0_0.rx_bytes = 1'000'000ULL;
    c0_0.tx_bytes = 200'000ULL;
    c0_0.timestamp = t0;
    platform::InterfaceCounters c1_0{};
    c1_0.native_id = "wan1";
    c1_0.ifindex = 11;
    c1_0.rx_bytes = 500'000ULL;
    c1_0.tx_bytes = 100'000ULL;
    c1_0.timestamp = t0;
    bw_counters->set_counters({c0_0, c1_0});
    ASSERT_TRUE(bw.sample_once().has_value());

    bw.record_torrent_bytes("wan0", 1'500'000ULL, 100'000ULL);
    bw.record_torrent_bytes("wan1", 400'000ULL, 50'000ULL);

    const auto t1 = t0 + std::chrono::seconds(1);
    platform::InterfaceCounters c0_1 = c0_0;
    c0_1.rx_bytes = 3'000'000ULL;  // 2 MB/s total: 1.5 MB/s torrent + 0.5 MB/s bg
    c0_1.tx_bytes = 350'000ULL;
    c0_1.timestamp = t1;
    platform::InterfaceCounters c1_1 = c1_0;
    c1_1.rx_bytes = 900'000ULL;
    c1_1.tx_bytes = 150'000ULL;
    c1_1.timestamp = t1;
    bw_counters->set_counters({c0_1, c1_1});
    ASSERT_TRUE(bw.sample_once().has_value());

    peer_sched::PeerScheduler peer_sched(cfg_mgr);
    peer_sched.on_interfaces_updated(discover.snapshot());
    peer_sched.on_health_updated(health.snapshot());
    peer_sched.on_bandwidth_updated(bw.snapshot());
    peer_sched.tick();
    ASSERT_TRUE(peer_sched.on_peer_connecting(101, "wan0"));
    peer_sched.on_peer_connected(101, "wan0");
    ASSERT_TRUE(peer_sched.on_peer_connecting(102, "wan1"));

    piece_sched::PieceScheduler piece_sched;
    piece_sched.record_block_finished_rtt("wan0", 22.5);
    piece_sched.record_block_finished_rtt("wan1", 95.0);

    FakeEngineControl engine_ctrl;
    recovery_mgr::RecoveryManager recovery(&engine_ctrl, cfg_mgr, &health, &discover,
                                           nullptr, &alerts);

    StatsDependencies deps{};
    deps.config_mgr = cfg_mgr;
    deps.net_discover = &discover;
    deps.health_mon = &health;
    deps.bw_meter = &bw;
    deps.peer_sched = &peer_sched;
    deps.piece_sched = &piece_sched;
    deps.recovery_mgr = &recovery;
    deps.alerts = &alerts;

    StatsAggregatorOptions opts{};
    opts.capabilities_override = h_opts.capabilities_override;

    StatsAggregator agg(deps, opts);
    agg.tick();

    const auto snap = agg.snapshot();
    ASSERT_EQ(snap.interfaces.size(), 2u);
    EXPECT_EQ(snap.status.total_rx_bytes, 3'000'000ULL + 900'000ULL);
    EXPECT_EQ(snap.status.total_tx_bytes, 350'000ULL + 150'000ULL);

    const auto s_wan0 = agg.interface_snapshot("wan0");
    ASSERT_TRUE(s_wan0.has_value());
    EXPECT_EQ(s_wan0->ifindex, 10u);
    EXPECT_EQ(s_wan0->type, platform::PlatformInterfaceType::Ethernet);
    EXPECT_EQ(s_wan0->mac_addr, "02:aa:bb:cc:dd:01");
    EXPECT_EQ(s_wan0->gateway_v4, "10.201.0.1");
    EXPECT_EQ(s_wan0->gateway_v6, "fd00:201::1");
    ASSERT_EQ(s_wan0->ipv4_addrs.size(), 1u);
    EXPECT_EQ(s_wan0->ipv4_addrs[0], "10.201.0.2");
    ASSERT_EQ(s_wan0->ipv6_addrs.size(), 1u);
    EXPECT_EQ(s_wan0->ipv6_addrs[0], "fd00:201::2");
    EXPECT_TRUE(s_wan0->admin_up);
    EXPECT_TRUE(s_wan0->carrier_up);
    EXPECT_TRUE(s_wan0->is_eligible_wan);
    EXPECT_EQ(s_wan0->state, common::WanState::UP_HEALTHY);
    EXPECT_DOUBLE_EQ(s_wan0->ewma_rtt_ms, 12.0);
    EXPECT_DOUBLE_EQ(s_wan0->ewma_loss, 0.0);
    EXPECT_GT(s_wan0->rx_bps, 0.0);
    EXPECT_GT(s_wan0->tx_bps, 0.0);
    EXPECT_EQ(s_wan0->torrent_rx_bytes, 1'500'000ULL);
    EXPECT_GT(s_wan0->background_rx_bps, 0.0);
    EXPECT_GT(s_wan0->ewma_dl_capacity_mbps, 0.0);
    EXPECT_GE(s_wan0->ul_utilization, 0.0);
    EXPECT_FALSE(s_wan0->metered);
    EXPECT_EQ(s_wan0->max_peers, 32u);
    EXPECT_EQ(s_wan0->target_peers, 16u);
    EXPECT_FALSE(s_wan0->outbound_only);
    EXPECT_EQ(s_wan0->active_peers, 1u);
    EXPECT_EQ(s_wan0->established_peers, 1u);
    EXPECT_EQ(s_wan0->connecting_peers, 0u);
    EXPECT_GT(s_wan0->score, 0.0);
    EXPECT_DOUBLE_EQ(s_wan0->ewma_block_latency_ms, 22.5);
    EXPECT_EQ(s_wan0->fwmark, common::mark_for_ifindex(10).value());
    EXPECT_EQ(s_wan0->table_id, common::table_for_ifindex(10).value());

    const auto s_wan1 = agg.interface_snapshot("wan1");
    ASSERT_TRUE(s_wan1.has_value());
    EXPECT_EQ(s_wan1->type, platform::PlatformInterfaceType::Wwan);
    EXPECT_TRUE(s_wan1->metered);
    EXPECT_EQ(s_wan1->metered_cap_mb, 25u);
    EXPECT_EQ(s_wan1->metered_limit_bytes, 25ULL * 1024ULL * 1024ULL);
    EXPECT_GT(s_wan1->metered_bytes_used, 0u);
    EXPECT_FALSE(s_wan1->metered_cap_reached);
    EXPECT_DOUBLE_EQ(s_wan1->cost_weight, 3.0);
    EXPECT_EQ(s_wan1->max_peers, 8u);
    EXPECT_EQ(s_wan1->target_peers, 4u);
    EXPECT_TRUE(s_wan1->outbound_only);
    EXPECT_EQ(s_wan1->active_peers, 1u);
    EXPECT_EQ(s_wan1->connecting_peers, 1u);
    EXPECT_DOUBLE_EQ(s_wan1->ewma_block_latency_ms, 95.0);
    EXPECT_EQ(s_wan1->fwmark, 0x1234u);
    EXPECT_EQ(s_wan1->table_id, 250u);
}

TEST(StatsTest, HotplugRemovalAndDisabledStateSync) {
    auto cfg_res = config::ConfigManager::create_validated(config::JumpUpConfig{});
    ASSERT_TRUE(cfg_res.has_value());
    std::shared_ptr<config::ConfigManager> cfg_mgr = std::move(cfg_res.value());

    auto fake_nd = std::make_unique<FakeNetDiscovery>();
    FakeNetDiscovery* fake_nd_ptr = fake_nd.get();
    auto wan0 = make_platform_iface("wan0", 10, platform::PlatformInterfaceType::Ethernet,
                                    "10.201.0.2", "10.201.0.1");
    auto wan1 = make_platform_iface("wan1", 11, platform::PlatformInterfaceType::Virtual,
                                    "10.202.0.2", "10.202.0.1");
    fake_nd_ptr->set_interfaces({wan0, wan1});

    net_discover::NetDiscover discover(std::move(fake_nd), cfg_mgr);
    ASSERT_TRUE(discover.refresh().has_value());

    auto probe_transport = std::make_shared<FakeProbeTransport>();
    health_mon::HealthMonitor health(probe_transport, cfg_mgr);
    health.on_interfaces_updated({wan0, wan1});
    ASSERT_TRUE(health.probe_once().has_value());
    ASSERT_TRUE(health.probe_once().has_value());

    FakeEngineControl engine_ctrl;
    recovery_mgr::RecoveryManager recovery(&engine_ctrl, cfg_mgr, &health, &discover);
    recovery.seed_interfaces(discover.snapshot());
    recovery.seed_health(health.snapshot());

    StatsDependencies deps{};
    deps.config_mgr = cfg_mgr;
    deps.net_discover = &discover;
    deps.health_mon = &health;
    deps.recovery_mgr = &recovery;

    StatsAggregator agg(deps);
    agg.tick();
    ASSERT_EQ(agg.interfaces_snapshot().size(), 2u);
    EXPECT_EQ(agg.interface_snapshot("wan0")->state, common::WanState::UP_HEALTHY);
    EXPECT_EQ(agg.interface_snapshot("wan1")->state, common::WanState::UP_HEALTHY);

    // Hotplug removal of wan1
    fake_nd_ptr->set_interfaces({wan0});
    ASSERT_TRUE(discover.refresh().has_value());
    agg.tick();
    EXPECT_EQ(agg.interfaces_snapshot().size(), 1u);
    EXPECT_FALSE(agg.interface_snapshot("wan1").has_value());

    // Disable wan0 via ConfigManager -> immediate DISABLED_BY_USER on next tick()
    config::InterfacePolicyPatch disable_patch{};
    disable_patch.enabled = false;
    ASSERT_TRUE(cfg_mgr->update_interface_policy("wan0", disable_patch).has_value());
    agg.tick();

    const auto s_wan0 = agg.interface_snapshot("wan0");
    ASSERT_TRUE(s_wan0.has_value());
    EXPECT_FALSE(s_wan0->enabled);
    EXPECT_FALSE(s_wan0->is_eligible_wan);
    EXPECT_EQ(s_wan0->state, common::WanState::DISABLED_BY_USER);
}

TEST(StatsTest, EngineVerifierReconciliationAndMonotonicVerifiedBytes) {
    diag::AlertRingBuffer alerts(64);
    verifier::Verifier verifier(&alerts);

    verifier::TorrentVerifySpec spec1{};
    spec1.torrent_id = "aaaa1111";
    spec1.name = "ubuntu.iso";
    spec1.protocol = verifier::TorrentHashProtocol::V1Sha1;
    spec1.total_payload_bytes = 65536;
    spec1.piece_length = 16384;
    spec1.num_pieces = 4;
    verifier.register_torrent(spec1);
    verifier.on_piece_finished("aaaa1111", 0);
    verifier.on_piece_finished("aaaa1111", 1);  // 32768 verified bytes

    verifier::TorrentVerifySpec spec2{};
    spec2.torrent_id = "bbbb2222";
    spec2.name = "arch.iso";
    spec2.protocol = verifier::TorrentHashProtocol::V2Sha256;
    spec2.total_payload_bytes = 32768;
    spec2.piece_length = 16384;
    spec2.num_pieces = 2;
    verifier.register_torrent(spec2);
    verifier.on_piece_finished("bbbb2222", 0);  // 16384 verified bytes
    verifier.on_hash_failed("bbbb2222", 1);

    FakeEngineStatsProvider engine;
    TorrentTelemetrySnapshot t1{};
    t1.id = "aaaa1111";
    t1.infohash = "aaaa1111";
    t1.name = "ubuntu.iso";
    t1.state = "downloading";
    t1.save_dir = "/tmp/dl";
    t1.progress = 0.5;
    t1.total_bytes = 65536;
    t1.verified_bytes = 16384;  // Lower than verifier's 32768 (e.g. during pause)
    t1.dl_rate = 102400.0;
    t1.ul_rate = 10240.0;
    t1.active_peers = 3;
    t1.peers_by_wan = {{"wan0", 2}, {"wan1", 1}};
    t1.paused = false;

    TorrentTelemetrySnapshot t2{};
    t2.id = "bbbb2222";
    t2.infohash = "bbbb2222";
    t2.name = "arch.iso";
    t2.state = "paused";
    t2.save_dir = "/tmp/dl";
    t2.progress = 0.5;
    t2.total_bytes = 32768;
    t2.verified_bytes = 0;  // Engine reports 0 while paused; verifier holds 16384
    t2.dl_rate = 0.0;
    t2.ul_rate = 0.0;
    t2.active_peers = 0;
    t2.paused = true;

    engine.set_torrents({t1, t2});

    StatsDependencies deps{};
    deps.verifier = &verifier;
    deps.engine_provider = &engine;
    deps.alerts = &alerts;

    StatsAggregator agg(deps);
    agg.tick();

    const auto snap = agg.snapshot();
    EXPECT_EQ(snap.status.total_torrents, 2u);
    EXPECT_EQ(snap.status.active_torrents, 1u);
    EXPECT_EQ(snap.status.active_peers, 3u);
    EXPECT_DOUBLE_EQ(snap.status.dl_rate, 102400.0);
    EXPECT_DOUBLE_EQ(snap.status.ul_rate, 10240.0);
    EXPECT_EQ(snap.status.verified_bytes, 32768ULL + 16384ULL);

    const auto got_t1 = agg.torrent_snapshot("aaaa1111");
    ASSERT_TRUE(got_t1.has_value());
    EXPECT_EQ(got_t1->verified_bytes, 32768ULL);

    const auto got_t2 = agg.torrent_snapshot("bbbb2222");
    ASSERT_TRUE(got_t2.has_value());
    EXPECT_EQ(got_t2->verified_bytes, 16384ULL);
    EXPECT_EQ(got_t2->hash_fail_count, 1u);

    // Removing all torrents resets global torrent metrics to 0.
    engine.set_torrents({});
    agg.tick();
    const auto empty_st = agg.status_snapshot();
    EXPECT_EQ(empty_st.total_torrents, 0u);
    EXPECT_EQ(empty_st.active_torrents, 0u);
    EXPECT_EQ(empty_st.active_peers, 0u);
    EXPECT_DOUBLE_EQ(empty_st.dl_rate, 0.0);
    EXPECT_DOUBLE_EQ(empty_st.ul_rate, 0.0);
    EXPECT_EQ(empty_st.verified_bytes, 0u);
}

TEST(StatsTest, MptcpProviderAndConfigFallback) {
    config::JumpUpConfig cfg{};
    cfg.mptcp.enabled = true;
    cfg.mptcp.vps_host = "198.51.100.10";
    cfg.mptcp.vps_port = 19045;
    cfg.mptcp.path_manager = "userspace";
    cfg.mptcp.fwmark = 0x2000u;

    auto cfg_res = config::ConfigManager::create_validated(cfg);
    ASSERT_TRUE(cfg_res.has_value());
    std::shared_ptr<config::ConfigManager> cfg_mgr = std::move(cfg_res.value());

    StatsDependencies deps{};
    deps.config_mgr = cfg_mgr;

    StatsAggregatorOptions opts{};
    opts.capabilities_override = platform::PlatformCapabilities{
        platform::PlatformOs::Linux, "linux", true, true, true, true, true, true, true, true, false};

    StatsAggregator agg(deps, opts);
    agg.tick();

    const auto fallback = agg.mptcp_snapshot();
    EXPECT_TRUE(fallback.supported);
    EXPECT_TRUE(fallback.enabled);
    EXPECT_FALSE(fallback.tunnel_active);
    EXPECT_EQ(fallback.vps_host, "198.51.100.10");
    EXPECT_EQ(fallback.vps_port, 19045u);
    EXPECT_EQ(fallback.path_manager, "userspace");
    EXPECT_EQ(fallback.fwmark, 0x2000u);

    FakeMptcpProvider mptcp_provider;
    MptcpStatusSnapshot active_mptcp = fallback;
    active_mptcp.tunnel_active = true;
    mptcp_provider.set_status(active_mptcp);
    agg.set_mptcp_provider(&mptcp_provider);
    agg.tick();

    const auto overridden = agg.mptcp_snapshot();
    EXPECT_TRUE(overridden.tunnel_active);
    EXPECT_TRUE(agg.status_snapshot().mptcp.tunnel_active);
}

TEST(StatsTest, DiagnosticsAndAlertsIntegration) {
    diag::AlertRingBuffer alerts(32);
    for (int i = 0; i < 6; ++i) {
        alerts.push_alert(diag::AlertSeverity::Warning, "verifier", "HASH_FAIL",
                          "bad block " + std::to_string(i), "wan0");
    }

    verifier::Verifier verifier(&alerts);
    verifier.on_piece_failed_from_peer("t1", 0, "203.0.113.99");
    verifier.on_piece_failed_from_peer("t1", 1, "203.0.113.99");

    piece_sched::PieceScheduler piece_sched;
    piece_sched.record_block_finished_rtt("wan0", 14.0);

    FakeEngineControl engine_ctrl;
    recovery_mgr::RecoveryManager recovery(&engine_ctrl);

    auto cfg_res = config::ConfigManager::create_validated(config::JumpUpConfig{});
    ASSERT_TRUE(cfg_res.has_value());
    peer_sched::PeerScheduler peer_sched(std::move(cfg_res.value()));

    FakeRouteController route_ctrl;
    FakeAntiLeakController antileak_ctrl;
    auto runner = std::make_shared<MockCommandRunner>();
    diag::DiagnosticCollector collector(&alerts, &route_ctrl, &antileak_ctrl, runner);

    FakeEngineStatsProvider engine;
    engine.set_version("2.1.3.0");
    diag::SocketDiagEntry sock{};
    sock.proto = "tcp";
    sock.state = "ESTAB";
    sock.local_addr = "10.201.0.2:41000";
    sock.remote_addr = "198.51.100.10:19050";
    sock.fwmark = 0x100Au;
    engine.set_sockets({sock});

    StatsDependencies deps{};
    deps.alerts = &alerts;
    deps.verifier = &verifier;
    deps.piece_sched = &piece_sched;
    deps.recovery_mgr = &recovery;
    deps.peer_sched = &peer_sched;
    deps.diag_collector = &collector;
    deps.engine_provider = &engine;

    StatsAggregator agg(deps);
    agg.tick();

    const auto bounded_alerts = agg.alerts_snapshot(3);
    EXPECT_EQ(bounded_alerts.size(), 3u);

    const auto diag_snap = agg.diagnostics_snapshot();
    EXPECT_EQ(diag_snap.libtorrent_version, "2.1.3.0");
    EXPECT_EQ(diag_snap.system.firewall.backend_name, "nftables-mock");
    EXPECT_TRUE(diag_snap.system.firewall.enforced);
    ASSERT_EQ(diag_snap.system.sockets.size(), 1u);
    EXPECT_EQ(diag_snap.system.sockets[0].remote_addr, "198.51.100.10:19050");
    ASSERT_EQ(diag_snap.quarantined_ips.size(), 1u);
    EXPECT_EQ(diag_snap.quarantined_ips[0], "203.0.113.99");
    ASSERT_EQ(diag_snap.peer_strikes.size(), 1u);
    ASSERT_EQ(diag_snap.wan_block_latency.size(), 1u);
    EXPECT_EQ(diag_snap.wan_block_latency[0].ifname, "wan0");
}

TEST(StatsTest, ConcurrentReadersAndTickWriterThreadSafety) {
    auto cfg_res = config::ConfigManager::create_validated(config::JumpUpConfig{});
    ASSERT_TRUE(cfg_res.has_value());
    std::shared_ptr<config::ConfigManager> cfg_mgr = std::move(cfg_res.value());

    diag::AlertRingBuffer alerts(128);
    verifier::Verifier verifier(&alerts);
    FakeEngineStatsProvider engine;
    FakeMptcpProvider mptcp;

    TorrentTelemetrySnapshot t{};
    t.id = "deadbeef";
    t.infohash = "deadbeef";
    t.name = "stress.iso";
    t.dl_rate = 1000.0;
    t.ul_rate = 500.0;
    t.active_peers = 2;
    t.peers_by_wan = {{"wan0", 2}};
    engine.set_torrents({t});

    StatsDependencies deps{};
    deps.config_mgr = cfg_mgr;
    deps.verifier = &verifier;
    deps.alerts = &alerts;
    deps.engine_provider = &engine;
    deps.mptcp_provider = &mptcp;

    StatsAggregator agg(deps);
    agg.tick();

    std::atomic<bool> stop{false};
    std::vector<std::thread> readers;
    for (int i = 0; i < 4; ++i) {
        readers.emplace_back([&]() {
            while (!stop.load(std::memory_order_relaxed)) {
                const auto s = agg.snapshot();
                EXPECT_GE(s.status.dl_rate, 0.0);
                EXPECT_FALSE(std::isnan(s.status.dl_rate));
                (void)agg.status_snapshot();
                (void)agg.interfaces_snapshot();
                (void)agg.torrents_snapshot();
                (void)agg.alerts_snapshot(10);
            }
        });
    }

    for (int iter = 0; iter < 150; ++iter) {
        if (iter % 3 == 0) {
            agg.set_engine_provider(nullptr);
            agg.set_mptcp_provider(nullptr);
        } else {
            agg.set_engine_provider(&engine);
            agg.set_mptcp_provider(&mptcp);
        }
        alerts.push_alert(diag::AlertSeverity::Info, "test", "TICK", "msg");
        agg.tick();
    }

    stop.store(true, std::memory_order_relaxed);
    for (auto& th : readers) {
        th.join();
    }

    EXPECT_GE(agg.snapshot().sequence, 150u);
}

class StubHealthMonitor final : public health_mon::IHealthMonitor {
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
        return healths_;
    }
    std::optional<health_mon::InterfaceHealth> interface_health(
        std::string_view key) const override {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& h : healths_) {
            if (h.ifname == key || h.native_id == key) {
                return h;
            }
        }
        return std::nullopt;
    }
    SubscriptionId subscribe(health_mon::HealthTransitionCallback) override {
        return 1;
    }
    SubscriptionId subscribe_detailed(health_mon::DetailedHealthCallback) override {
        return 1;
    }
    void unsubscribe(SubscriptionId) override {}

    void set_healths(std::vector<health_mon::InterfaceHealth> next) {
        std::lock_guard<std::mutex> lock(mutex_);
        healths_ = std::move(next);
    }

private:
    mutable std::mutex mutex_{};
    std::vector<health_mon::InterfaceHealth> healths_{};
};

class StubBwMeter final : public bw_meter::IBwMeter {
public:
    common::Result<void> start() override { return common::Result<void>::ok(); }
    void stop() override {}
    common::Result<std::vector<bw_meter::InterfaceBandwidth>>
    sample_once() override {
        return common::Result<std::vector<bw_meter::InterfaceBandwidth>>::ok(
            snapshot());
    }
    std::vector<bw_meter::InterfaceBandwidth> snapshot() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return bws_;
    }
    std::optional<bw_meter::InterfaceBandwidth> interface_snapshot(
        std::string_view key) const override {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& b : bws_) {
            if (b.ifname == key || b.native_id == key) {
                return b;
            }
        }
        return std::nullopt;
    }
    void record_torrent_bytes(std::string_view, uint64_t, uint64_t) override {}
    void on_interfaces_updated(
        const std::vector<platform::PlatformInterfaceInfo>&) override {}
    void reset_metered_usage(std::string_view) override {}

    void set_bws(std::vector<bw_meter::InterfaceBandwidth> next) {
        std::lock_guard<std::mutex> lock(mutex_);
        bws_ = std::move(next);
    }

private:
    mutable std::mutex mutex_{};
    std::vector<bw_meter::InterfaceBandwidth> bws_{};
};

TEST(StatsTest, NetDiscoverNullptrCoalescesSplitNativeIdAndIfname) {
    auto cfg_res = config::ConfigManager::create_validated(config::JumpUpConfig{});
    ASSERT_TRUE(cfg_res.has_value());
    std::shared_ptr<config::ConfigManager> cfg_mgr = std::move(cfg_res.value());

    const std::string guid = "{11111111-2222-3333-4444-555555555555}";

    // Case 1: HealthMonitor has (guid, "Wi-Fi"), BwMeter has ("", "Wi-Fi").
    StubHealthMonitor health;
    health_mon::InterfaceHealth h{};
    h.native_id = guid;
    h.ifname = "Wi-Fi";
    h.state = common::WanState::UP_HEALTHY;
    h.ewma_rtt_ms = 14.5;
    health.set_healths({h});

    StubBwMeter bw;
    bw_meter::InterfaceBandwidth b{};
    b.native_id = "";
    b.ifname = "Wi-Fi";
    b.total_rx_bytes = 5'000'000ULL;
    b.total_tx_bytes = 1'200'000ULL;
    b.rx_bps = 250'000.0;
    bw.set_bws({b});

    StatsDependencies deps{};
    deps.config_mgr = cfg_mgr;
    deps.net_discover = nullptr;
    deps.health_mon = &health;
    deps.bw_meter = &bw;

    StatsAggregator agg(deps);
    agg.tick();

    auto snap = agg.snapshot();
    ASSERT_EQ(snap.interfaces.size(), 1u);
    EXPECT_EQ(snap.status.total_rx_bytes, 5'000'000ULL);
    EXPECT_EQ(snap.status.total_tx_bytes, 1'200'000ULL);
    EXPECT_EQ(snap.interfaces[0].ifname, "Wi-Fi");
    EXPECT_EQ(snap.interfaces[0].native_id, guid);
    EXPECT_EQ(snap.interfaces[0].state, common::WanState::UP_HEALTHY);
    EXPECT_DOUBLE_EQ(snap.interfaces[0].rx_bps, 250'000.0);
    EXPECT_TRUE(agg.interface_snapshot("Wi-Fi").has_value());
    EXPECT_TRUE(agg.interface_snapshot(guid).has_value());

    // Case 2: Reverse order — HealthMonitor has ("", "Wi-Fi"), BwMeter has (guid, "Wi-Fi").
    h.native_id = "";
    h.ifname = "Wi-Fi";
    health.set_healths({h});
    b.native_id = guid;
    b.ifname = "Wi-Fi";
    bw.set_bws({b});

    agg.tick();
    snap = agg.snapshot();
    ASSERT_EQ(snap.interfaces.size(), 1u);
    EXPECT_EQ(snap.status.total_rx_bytes, 5'000'000ULL);
    EXPECT_EQ(snap.interfaces[0].ifname, "Wi-Fi");
    EXPECT_EQ(snap.interfaces[0].native_id, guid);

    // Case 3: Transitive merge across HealthMonitor(guid, ""), BwMeter("", "Wi-Fi"),
    // and PeerScheduler(guid, "Wi-Fi").
    h.native_id = guid;
    h.ifname = "";
    health.set_healths({h});
    b.native_id = "";
    b.ifname = "Wi-Fi";
    bw.set_bws({b});

    peer_sched::PeerScheduler peer_sched(cfg_mgr);
    platform::PlatformInterfaceInfo pi{};
    pi.name = "Wi-Fi";
    pi.native_id = guid;
    pi.ifindex = 7;
    pi.admin_up = true;
    pi.carrier_up = true;
    pi.ipv4_addrs.push_back({"10.201.0.2", 24});
    pi.gateway_v4 = "10.201.0.1";
    net_discover::DiscoveredInterface di{};
    di.platform_info = pi;
    di.is_eligible_wan = true;
    peer_sched.on_interfaces_updated({di});
    peer_sched.on_health_updated({h});
    peer_sched.tick();

    deps.peer_sched = &peer_sched;
    StatsAggregator agg2(deps);
    agg2.tick();
    snap = agg2.snapshot();
    ASSERT_EQ(snap.interfaces.size(), 1u);
    EXPECT_EQ(snap.status.total_rx_bytes, 5'000'000ULL);
    EXPECT_EQ(snap.interfaces[0].ifname, "Wi-Fi");
    EXPECT_EQ(snap.interfaces[0].native_id, guid);
}

TEST(StatsTest, MeteredCapReachedFollowsAuthoritativeConfigLimit) {
    config::JumpUpConfig cfg{};
    cfg.interfaces["wwan0"].enabled = true;
    cfg.interfaces["wwan0"].is_metered = true;
    cfg.interfaces["wwan0"].metered_limit_bytes = 1'048'576ULL;  // 1 MiB

    auto cfg_res = config::ConfigManager::create_validated(cfg);
    ASSERT_TRUE(cfg_res.has_value());
    std::shared_ptr<config::ConfigManager> cfg_mgr = std::move(cfg_res.value());

    StubBwMeter bw;
    bw_meter::InterfaceBandwidth b{};
    b.native_id = "wwan0";
    b.ifname = "wwan0";
    b.is_metered = true;
    b.metered_limit_bytes = 1'048'576ULL;
    b.metered_bytes_used = 1'048'576ULL;
    b.metered_cap_reached = true;
    bw.set_bws({b});

    StatsDependencies deps{};
    deps.config_mgr = cfg_mgr;
    deps.bw_meter = &bw;

    StatsAggregator agg(deps);
    agg.tick();

    auto iface = agg.interface_snapshot("wwan0");
    ASSERT_TRUE(iface.has_value());
    EXPECT_TRUE(iface->metered_cap_reached);

    // Raise limit in ConfigManager to 2 MiB while BwMeter still holds stale cap_reached=true.
    config::InterfacePolicyPatch raise_patch{};
    raise_patch.metered_limit_bytes = 2'097'152ULL;
    ASSERT_TRUE(cfg_mgr->update_interface_policy("wwan0", raise_patch).has_value());

    agg.tick();
    iface = agg.interface_snapshot("wwan0");
    ASSERT_TRUE(iface.has_value());
    EXPECT_EQ(iface->metered_limit_bytes, 2'097'152ULL);
    EXPECT_EQ(iface->metered_bytes_used, 1'048'576ULL);
    EXPECT_FALSE(iface->metered_cap_reached);

    // Lowering limit back to used (or below) restores metered_cap_reached=true.
    config::InterfacePolicyPatch lower_patch{};
    lower_patch.metered_limit_bytes = 1'048'576ULL;
    ASSERT_TRUE(cfg_mgr->update_interface_policy("wwan0", lower_patch).has_value());

    agg.tick();
    iface = agg.interface_snapshot("wwan0");
    ASSERT_TRUE(iface.has_value());
    EXPECT_TRUE(iface->metered_cap_reached);

    // Disabling metered clears metered_cap_reached even if stale flag is true.
    config::InterfacePolicyPatch unmeter_patch{};
    unmeter_patch.is_metered = false;
    unmeter_patch.metered_limit_bytes = 0ULL;
    ASSERT_TRUE(cfg_mgr->update_interface_policy("wwan0", unmeter_patch).has_value());

    agg.tick();
    iface = agg.interface_snapshot("wwan0");
    ASSERT_TRUE(iface.has_value());
    EXPECT_FALSE(iface->metered_cap_reached);
}

TEST(StatsTest, ConcurrentTickWritersSerializeCleanly) {
    StatsAggregator agg{};
    std::vector<std::thread> writers;
    for (int t = 0; t < 4; ++t) {
        writers.emplace_back([&]() {
            for (int i = 0; i < 50; ++i) {
                agg.tick();
            }
        });
    }
    for (auto& th : writers) {
        th.join();
    }
    EXPECT_EQ(agg.snapshot().sequence, 200u);
}

}  // namespace
