#include "jumpup/stats/stats.hpp"
#include "jumpup/stats/json.hpp"
#include "jumpup/stats/telemetry_stream.hpp"
#include "jumpup/stats/websocket.hpp"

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

#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#if !defined(_WIN32)
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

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

// ============================================================================
// M3.3-T1: JSON Codec, RFC 6455 WebSocket Codec, and TelemetryStream Tests
// ============================================================================

std::string to_hex(const std::array<uint8_t, 20>& digest) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(digest.size() * 2u);
    for (uint8_t b : digest) {
        out.push_back(kHex[(b >> 4) & 0x0Fu]);
        out.push_back(kHex[b & 0x0Fu]);
    }
    return out;
}

std::vector<uint8_t> encode_masked_client_ws_frame(
    WsOpcode opcode,
    std::string_view payload,
    bool fin = true,
    uint32_t mask_word = 0x37FA213Du) {
    std::vector<uint8_t> frame;
    frame.reserve(14u + payload.size());
    const uint8_t b0 = static_cast<uint8_t>(
        (fin ? 0x80u : 0x00u) | (static_cast<uint8_t>(opcode) & 0x0Fu));
    frame.push_back(b0);

    const std::size_t len = payload.size();
    if (len < 126u) {
        frame.push_back(static_cast<uint8_t>(0x80u | len));
    } else if (len <= 0xFFFFu) {
        frame.push_back(static_cast<uint8_t>(0x80u | 126u));
        frame.push_back(static_cast<uint8_t>((len >> 8) & 0xFFu));
        frame.push_back(static_cast<uint8_t>(len & 0xFFu));
    } else {
        frame.push_back(static_cast<uint8_t>(0x80u | 127u));
        const uint64_t ulen = static_cast<uint64_t>(len);
        for (int shift = 56; shift >= 0; shift -= 8) {
            frame.push_back(static_cast<uint8_t>((ulen >> shift) & 0xFFu));
        }
    }

    const uint8_t mask[4] = {
        static_cast<uint8_t>((mask_word >> 24) & 0xFFu),
        static_cast<uint8_t>((mask_word >> 16) & 0xFFu),
        static_cast<uint8_t>((mask_word >> 8) & 0xFFu),
        static_cast<uint8_t>(mask_word & 0xFFu),
    };
    frame.insert(frame.end(), mask, mask + 4);
    for (std::size_t i = 0; i < len; ++i) {
        frame.push_back(
            static_cast<uint8_t>(static_cast<uint8_t>(payload[i]) ^ mask[i & 3u]));
    }
    return frame;
}

template <typename Pred>
bool wait_until(Pred&& pred, std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (pred()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return pred();
}

#if !defined(_WIN32)

class ScopedFd {
public:
    ScopedFd() noexcept = default;
    explicit ScopedFd(int fd) noexcept : fd_(fd) {}
    ~ScopedFd() { close_now(); }

    ScopedFd(const ScopedFd&) = delete;
    ScopedFd& operator=(const ScopedFd&) = delete;
    ScopedFd(ScopedFd&& other) noexcept : fd_(other.fd_) { other.fd_ = -1; }
    ScopedFd& operator=(ScopedFd&& other) noexcept {
        if (this != &other) {
            close_now();
            fd_ = other.fd_;
            other.fd_ = -1;
        }
        return *this;
    }

    void close_now() noexcept {
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
    }

    [[nodiscard]] int get() const noexcept { return fd_; }
    [[nodiscard]] bool valid() const noexcept { return fd_ >= 0; }

private:
    int fd_ = -1;
};

int connect_tcp_localhost(uint16_t port) {
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (::inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr) != 1) {
        ::close(fd);
        return -1;
    }
    if (::connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) {
        ::close(fd);
        return -1;
    }
    return fd;
}

int connect_unix_socket(const std::string& path) {
    if (path.size() >= sizeof(sockaddr_un::sun_path)) {
        return -1;
    }
    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, path.c_str(), sizeof(addr.sun_path) - 1u);
    if (::connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) {
        ::close(fd);
        return -1;
    }
    return fd;
}

bool send_all_fd(int fd, const void* data, std::size_t len) {
    const auto* ptr = static_cast<const uint8_t*>(data);
    std::size_t sent = 0;
    while (sent < len) {
        const ssize_t rc = ::send(fd, ptr + sent, len - sent, MSG_NOSIGNAL);
        if (rc > 0) {
            sent += static_cast<std::size_t>(rc);
            continue;
        }
        if (rc < 0 && errno == EINTR) {
            continue;
        }
        return false;
    }
    return true;
}

bool recv_http_headers(int fd,
                       std::string& buf,
                       std::string& headers_out,
                       std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (true) {
        const std::size_t pos = buf.find("\r\n\r\n");
        if (pos != std::string::npos) {
            headers_out = buf.substr(0, pos + 4u);
            buf.erase(0, pos + 4u);
            return true;
        }
        const auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now());
        if (rem.count() <= 0) {
            return false;
        }
        pollfd pfd{fd, POLLIN, 0};
        const int prc = ::poll(&pfd, 1, static_cast<int>(rem.count()));
        if (prc <= 0) {
            if (prc < 0 && errno == EINTR) {
                continue;
            }
            return false;
        }
        char tmp[4096]{};
        const ssize_t n = ::recv(fd, tmp, sizeof(tmp), 0);
        if (n > 0) {
            buf.append(tmp, static_cast<std::size_t>(n));
        } else if (n == 0 || (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK)) {
            return false;
        }
    }
}

std::optional<WsFrame> read_ws_frame_from_fd(int fd,
                                             std::string& leftover,
                                             WsFrameDecoder& decoder,
                                             std::chrono::milliseconds timeout) {
    if (!leftover.empty()) {
        decoder.feed(leftover);
        leftover.clear();
    }
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (true) {
        const WsDecodeResult res = decoder.next_frame();
        if (res.status == WsDecodeResult::Status::FrameReady) {
            return res.frame;
        }
        if (res.status == WsDecodeResult::Status::Error) {
            return std::nullopt;
        }
        const auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now());
        if (rem.count() <= 0) {
            return std::nullopt;
        }
        pollfd pfd{fd, POLLIN, 0};
        const int prc = ::poll(&pfd, 1, static_cast<int>(rem.count()));
        if (prc <= 0) {
            if (prc < 0 && errno == EINTR) {
                continue;
            }
            return std::nullopt;
        }
        char tmp[8192]{};
        const ssize_t n = ::recv(fd, tmp, sizeof(tmp), 0);
        if (n > 0) {
            decoder.feed(reinterpret_cast<const uint8_t*>(tmp),
                         static_cast<std::size_t>(n));
        } else if (n == 0 || (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK)) {
            return std::nullopt;
        }
    }
}

std::optional<std::string> read_line_from_fd(int fd,
                                             std::string& buf,
                                             std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (true) {
        const std::size_t nl = buf.find('\n');
        if (nl != std::string::npos) {
            std::string line = buf.substr(0, nl);
            buf.erase(0, nl + 1u);
            return line;
        }
        const auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now());
        if (rem.count() <= 0) {
            return std::nullopt;
        }
        pollfd pfd{fd, POLLIN, 0};
        const int prc = ::poll(&pfd, 1, static_cast<int>(rem.count()));
        if (prc <= 0) {
            if (prc < 0 && errno == EINTR) {
                continue;
            }
            return std::nullopt;
        }
        char tmp[8192]{};
        const ssize_t n = ::recv(fd, tmp, sizeof(tmp), 0);
        if (n > 0) {
            buf.append(tmp, static_cast<std::size_t>(n));
        } else if (n == 0 || (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK)) {
            return std::nullopt;
        }
    }
}

#endif  // !defined(_WIN32)

TEST(StatsTest, JsonCodecRoundtripEscapingAndSurrogates) {
    JsonObject root;
    root.emplace("null_v", nullptr);
    root.emplace("bool_t", true);
    root.emplace("bool_f", false);
    root.emplace("neg_i64", static_cast<int64_t>(-9007199254740993LL));
    root.emplace("pos_u64", static_cast<uint64_t>(18446744073709551615ULL));
    root.emplace("dbl_val", 3.14159);
    root.emplace("dbl_whole", 42.0);
    root.emplace("escaped", std::string("quote:\" slash:\\ bs:\b ff:\f nl:\n cr:\r tab:\t ctrl:\x01\x1f"));

    JsonArray arr;
    arr.emplace_back(nullptr);
    arr.emplace_back(true);
    arr.emplace_back(static_cast<int64_t>(-7));
    arr.emplace_back(static_cast<uint64_t>(99));
    arr.emplace_back(2.5);
    arr.emplace_back("elem");
    JsonObject inner;
    inner.emplace("nested", "ok");
    arr.emplace_back(std::move(inner));
    root.emplace("arr", std::move(arr));

    const JsonValue original(std::move(root));
    const std::string dumped = dump_json(original);

    // Verify control escaping formatting in dump_json.
    EXPECT_NE(dumped.find("quote:\\\" slash:\\\\"), std::string::npos);
    EXPECT_NE(dumped.find("\\b"), std::string::npos);
    EXPECT_NE(dumped.find("\\f"), std::string::npos);
    EXPECT_NE(dumped.find("\\n"), std::string::npos);
    EXPECT_NE(dumped.find("\\r"), std::string::npos);
    EXPECT_NE(dumped.find("\\t"), std::string::npos);
    EXPECT_NE(dumped.find("\\u0001"), std::string::npos);
    EXPECT_NE(dumped.find("\\u001f"), std::string::npos);

    const auto parsed_res = parse_json(dumped);
    ASSERT_TRUE(parsed_res.has_value()) << parsed_res.error().message;
    const JsonValue& parsed = parsed_res.value();
    const auto* obj = parsed.as_object();
    ASSERT_NE(obj, nullptr);
    EXPECT_TRUE(parsed.find("null_v")->is_null());
    EXPECT_EQ(parsed.find("bool_t")->as_bool(), std::optional<bool>(true));
    EXPECT_EQ(parsed.find("bool_f")->as_bool(), std::optional<bool>(false));
    EXPECT_EQ(parsed.find("neg_i64")->as_int64(),
              std::optional<int64_t>(-9007199254740993LL));
    EXPECT_EQ(parsed.find("pos_u64")->as_uint64(),
              std::optional<uint64_t>(18446744073709551615ULL));
    EXPECT_NEAR(parsed.find("dbl_val")->as_double().value_or(0.0), 3.14159, 1e-9);
    EXPECT_DOUBLE_EQ(parsed.find("dbl_whole")->as_double().value_or(0.0), 42.0);
    ASSERT_NE(parsed.find("escaped")->as_string(), nullptr);
    EXPECT_EQ(*parsed.find("escaped")->as_string(),
              "quote:\" slash:\\ bs:\b ff:\f nl:\n cr:\r tab:\t ctrl:\x01\x1f");

    const auto* parsed_arr = parsed.find("arr")->as_array();
    ASSERT_NE(parsed_arr, nullptr);
    ASSERT_EQ(parsed_arr->size(), 7u);
    EXPECT_TRUE((*parsed_arr)[0].is_null());
    EXPECT_EQ((*parsed_arr)[1].as_bool(), std::optional<bool>(true));
    EXPECT_EQ((*parsed_arr)[2].as_int64(), std::optional<int64_t>(-7));
    EXPECT_EQ((*parsed_arr)[3].as_uint64(), std::optional<uint64_t>(99));
    EXPECT_DOUBLE_EQ((*parsed_arr)[4].as_double().value_or(0.0), 2.5);
    EXPECT_EQ(*(*parsed_arr)[5].as_string(), "elem");
    EXPECT_EQ(*(*parsed_arr)[6].find("nested")->as_string(), "ok");

    // UTF-16 surrogate pairs & BMP \uXXXX escapes + escaped '/'.
    const auto unicode_res = parse_json(
        R"({"emoji":"\uD83D\uDE00","bmp":"\u0041\u03B1\u4E2D","slash":"a\/b"})");
    ASSERT_TRUE(unicode_res.has_value()) << unicode_res.error().message;
    const JsonValue& unicode_val = unicode_res.value();
    EXPECT_EQ(*unicode_val.find("emoji")->as_string(), "\xF0\x9F\x98\x80");
    EXPECT_EQ(*unicode_val.find("bmp")->as_string(), "A\xCE\xB1\xE4\xB8\xAD");
    EXPECT_EQ(*unicode_val.find("slash")->as_string(), "a/b");
}

TEST(StatsTest, JsonCodecSanitizesNonFiniteDoubles) {
    JsonObject obj;
    obj.emplace("a", std::numeric_limits<double>::quiet_NaN());
    obj.emplace("b", std::numeric_limits<double>::infinity());
    obj.emplace("c", -std::numeric_limits<double>::infinity());
    obj.emplace("d", -0.0);

    JsonArray arr;
    arr.emplace_back(std::numeric_limits<double>::quiet_NaN());
    arr.emplace_back(std::numeric_limits<double>::infinity());
    obj.emplace("arr", std::move(arr));

    const std::string dumped = dump_json(JsonValue(std::move(obj)));
    EXPECT_EQ(dumped.find("nan"), std::string::npos);
    EXPECT_EQ(dumped.find("NaN"), std::string::npos);
    EXPECT_EQ(dumped.find("inf"), std::string::npos);
    EXPECT_EQ(dumped.find("Inf"), std::string::npos);

    const auto reparsed_res = parse_json(dumped);
    ASSERT_TRUE(reparsed_res.has_value()) << reparsed_res.error().message;
    const JsonValue& reparsed = reparsed_res.value();
    EXPECT_DOUBLE_EQ(reparsed.find("a")->as_double().value_or(-1.0), 0.0);
    EXPECT_DOUBLE_EQ(reparsed.find("b")->as_double().value_or(-1.0), 0.0);
    EXPECT_DOUBLE_EQ(reparsed.find("c")->as_double().value_or(-1.0), 0.0);
    EXPECT_DOUBLE_EQ(reparsed.find("d")->as_double().value_or(-1.0), 0.0);
}

TEST(StatsTest, JsonParserRejectsInvalidInputsAndExcessiveDepth) {
    const std::vector<std::string_view> invalid_inputs = {
        "",
        "   \t\n ",
        "{} trailing",
        "[1, 2] 3",
        "true false",
        "[1, 2,]",
        "{\"a\": 1,}",
        "{a: 1}",
        "{'a': 1}",
        "\"unescaped\nnewline\"",
        "\"unescaped\ttab\"",
        std::string_view("\"unescaped\x01ctrl\"", 16),
        "\"\\u123\"",
        "\"\\u123G\"",
        "\"\\uD800\"",
        "\"\\uD800\\u0041\"",
        "\"\\uDC00\"",
        "\"\\x41\"",
        "NaN",
        "Infinity",
        "-Infinity",
        "[nan]",
        "01",
        "-01",
        "1.",
        "1e",
        "+1",
        "-",
        "{\"a\":}",
        "[1 2]",
    };

    for (const auto bad : invalid_inputs) {
        const auto res = parse_json(bad);
        EXPECT_FALSE(res.has_value()) << "Expected rejection for: " << bad;
    }

    // Nesting depth enforcement for arrays and objects.
    EXPECT_TRUE(parse_json("[[[[]]]]", 4).has_value());
    EXPECT_FALSE(parse_json("[[[[[]]]]]", 4).has_value());

    EXPECT_TRUE(parse_json(R"({"a":{"b":{"c":{"d":1}}}})", 4).has_value());
    EXPECT_FALSE(parse_json(R"({"a":{"b":{"c":{"d":{"e":1}}}}})", 4).has_value());
}

TEST(StatsTest, JsonTelemetryAndConfigSerializers) {
    SystemSnapshot snap{};
    snap.sequence = 7;
    snap.timestamp = std::chrono::system_clock::time_point{
        std::chrono::milliseconds(1700000000123LL)};
    snap.status.platform = "linux";
    snap.status.capabilities = platform::PlatformCapabilities{
        platform::PlatformOs::Linux,
        "linux",
        true,
        true,
        true,
        true,
        true,
        true,
        true,
        true,
        false};
    snap.status.active_torrents = 1;
    snap.status.total_torrents = 2;
    snap.status.active_peers = 5;
    snap.status.dl_rate = 125000.0;
    snap.status.ul_rate = 25000.0;
    snap.status.verified_bytes = 65536ULL;
    snap.status.total_rx_bytes = 200000ULL;
    snap.status.total_tx_bytes = 40000ULL;
    snap.status.all_wans_down_paused = false;
    snap.status.mptcp = MptcpStatusSnapshot{
        true, true, false, "198.51.100.10", 19045, "userspace", 0x2000u};
    snap.mptcp = snap.status.mptcp;

    InterfaceTelemetrySnapshot iface{};
    iface.ifname = "wan0";
    iface.native_id = "wan0";
    iface.ifindex = 10;
    iface.type = platform::PlatformInterfaceType::Ethernet;
    iface.mac_addr = "02:00:00:00:00:10";
    iface.gateway_v4 = "10.0.0.1";
    iface.ipv4_addrs = {"10.0.0.2"};
    iface.admin_up = true;
    iface.carrier_up = true;
    iface.mtu = 1500;
    iface.is_eligible_wan = true;
    iface.enabled = true;
    iface.state = common::WanState::UP_HEALTHY;
    iface.ewma_rtt_ms = 12.5;
    iface.metered = true;
    iface.metered_cap_mb = 50;
    iface.metered_limit_bytes = 50ULL * 1024ULL * 1024ULL;
    iface.metered_bytes_used = 1024ULL;
    iface.cost_weight = 2.0;
    iface.max_peers = 32;
    iface.target_peers = 16;
    iface.fwmark = 0x100Au;
    iface.table_id = 1010u;
    snap.interfaces.push_back(iface);

    TorrentTelemetrySnapshot tor{};
    tor.id = "deadbeef";
    tor.infohash = "deadbeef";
    tor.name = "linux.iso";
    tor.state = "downloading";
    tor.save_dir = "/tmp/downloads";
    tor.progress = 0.5;
    tor.total_bytes = 131072ULL;
    tor.verified_bytes = 65536ULL;
    tor.dl_rate = 125000.0;
    tor.ul_rate = 25000.0;
    tor.active_peers = 5;
    tor.peers_by_wan = {{"wan0", 5}};
    tor.eta_sec = 10;
    tor.paused = false;
    tor.hash_fail_count = 1;
    snap.torrents.push_back(tor);

    diag::AlertEntry alert{};
    alert.id = 42;
    alert.timestamp = snap.timestamp;
    alert.severity = diag::AlertSeverity::Warning;
    alert.component = "health_mon";
    alert.code = "HIGH_RTT";
    alert.message = "RTT elevated";
    alert.ifname = "wan0";
    snap.alerts.push_back(alert);

    const std::string sys_json_str = dump_json(to_json(snap));
    const auto sys_parsed_res = parse_json(sys_json_str);
    ASSERT_TRUE(sys_parsed_res.has_value());
    const JsonValue& sys_parsed = sys_parsed_res.value();
    EXPECT_EQ(sys_parsed.find("sequence")->as_uint64(), std::optional<uint64_t>(7u));
    EXPECT_EQ(sys_parsed.find("timestamp_ms")->as_int64(),
              std::optional<int64_t>(1700000000123LL));
    ASSERT_NE(sys_parsed.find("timestamp")->as_string(), nullptr);
    EXPECT_TRUE(sys_parsed.find("timestamp")->as_string()->ends_with("Z"));

    const JsonValue* status_v = sys_parsed.find("status");
    ASSERT_NE(status_v, nullptr);
    EXPECT_EQ(status_v->find("sequence")->as_uint64(), std::optional<uint64_t>(7u));
    EXPECT_EQ(*status_v->find("platform")->as_string(), "linux");
    EXPECT_EQ(status_v->find("preview_mode"), nullptr);
    EXPECT_EQ(status_v->find("active_torrents")->as_uint64(), std::optional<uint64_t>(1u));
    EXPECT_EQ(status_v->find("total_torrents")->as_uint64(), std::optional<uint64_t>(2u));
    EXPECT_EQ(status_v->find("active_peers")->as_uint64(), std::optional<uint64_t>(5u));
    EXPECT_EQ(status_v->find("verified_bytes")->as_uint64(),
              std::optional<uint64_t>(65536ULL));
    const JsonValue* caps_v = status_v->find("capabilities");
    ASSERT_NE(caps_v, nullptr);
    EXPECT_EQ(*caps_v->find("os")->as_string(), "linux");
    EXPECT_EQ(caps_v->find("mptcp_supported")->as_bool(), std::optional<bool>(true));
    EXPECT_EQ(caps_v->find("has_elevation")->as_bool(), std::optional<bool>(false));

    const auto* ifaces_v = sys_parsed.find("interfaces")->as_array();
    ASSERT_NE(ifaces_v, nullptr);
    ASSERT_EQ(ifaces_v->size(), 1u);
    EXPECT_EQ(*(*ifaces_v)[0].find("ifname")->as_string(), "wan0");
    EXPECT_EQ(*(*ifaces_v)[0].find("name")->as_string(), "wan0");
    EXPECT_EQ(*(*ifaces_v)[0].find("state")->as_string(), "UP_HEALTHY");
    EXPECT_EQ((*ifaces_v)[0].find("metered")->as_bool(), std::optional<bool>(true));
    EXPECT_EQ((*ifaces_v)[0].find("is_metered")->as_bool(), std::optional<bool>(true));
    EXPECT_EQ((*ifaces_v)[0].find("fwmark")->as_uint64(),
              std::optional<uint64_t>(0x100Au));
    EXPECT_EQ((*ifaces_v)[0].find("table_id")->as_uint64(),
              std::optional<uint64_t>(1010u));

    const auto* torrents_v = sys_parsed.find("torrents")->as_array();
    ASSERT_NE(torrents_v, nullptr);
    ASSERT_EQ(torrents_v->size(), 1u);
    EXPECT_EQ(*(*torrents_v)[0].find("id")->as_string(), "deadbeef");
    EXPECT_EQ((*torrents_v)[0].find("peers_by_wan")->find("wan0")->as_uint64(),
              std::optional<uint64_t>(5u));
    EXPECT_EQ((*torrents_v)[0].find("eta_sec")->as_int64(),
              std::optional<int64_t>(10));

    const auto* alerts_v = sys_parsed.find("alerts")->as_array();
    ASSERT_NE(alerts_v, nullptr);
    ASSERT_EQ(alerts_v->size(), 1u);
    EXPECT_EQ((*alerts_v)[0].find("id")->as_uint64(), std::optional<uint64_t>(42u));
    EXPECT_EQ(*(*alerts_v)[0].find("code")->as_string(), "HIGH_RTT");

    const JsonValue* mptcp_v = sys_parsed.find("mptcp");
    ASSERT_NE(mptcp_v, nullptr);
    EXPECT_EQ(*mptcp_v->find("vps_host")->as_string(), "198.51.100.10");
    EXPECT_EQ(mptcp_v->find("vps_port")->as_uint64(), std::optional<uint64_t>(19045u));

    // JumpUpConfig serializer
    config::JumpUpConfig cfg{};
    cfg.general.listen_port = 6881;
    cfg.general.max_download_rate_bps = 1048576;
    cfg.general.max_upload_rate_bps = 524288;
    cfg.general.max_connections = 300;
    cfg.general.max_connections_per_torrent = 60;
    cfg.general.enable_pex = false;
    cfg.general.enable_lsd = true;
    cfg.ui.bind = "127.0.0.1";
    cfg.ui.port = 8080;
    cfg.interfaces["wan0"].enabled = true;
    cfg.interfaces["wan0"].fwmark = 0x100Au;
    cfg.interfaces["wan1"].enabled = false;
    cfg.mptcp.enabled = true;
    cfg.mptcp.vps_host = "203.0.113.5";
    cfg.mptcp.vps_port = 19000;

    const auto cfg_parsed_res = parse_json(dump_json(to_json(cfg)));
    ASSERT_TRUE(cfg_parsed_res.has_value());
    const JsonValue& cfg_parsed = cfg_parsed_res.value();
    EXPECT_EQ(cfg_parsed.find("general")->find("listen_port")->as_uint64(),
              std::optional<uint64_t>(6881u));
    EXPECT_EQ(cfg_parsed.find("general")->find("max_download_rate_bps")->as_int64(),
              std::optional<int64_t>(1048576));
    EXPECT_EQ(cfg_parsed.find("general")->find("max_upload_rate_bps")->as_int64(),
              std::optional<int64_t>(524288));
    EXPECT_EQ(cfg_parsed.find("general")->find("max_connections")->as_int64(),
              std::optional<int64_t>(300));
    EXPECT_EQ(cfg_parsed.find("general")->find("max_connections_per_torrent")->as_int64(),
              std::optional<int64_t>(60));
    EXPECT_EQ(cfg_parsed.find("general")->find("enable_pex")->as_bool(),
              std::optional<bool>(false));
    EXPECT_EQ(cfg_parsed.find("general")->find("enable_lsd")->as_bool(),
              std::optional<bool>(true));
    EXPECT_EQ(*cfg_parsed.find("ui")->find("bind")->as_string(), "127.0.0.1");
    EXPECT_NE(cfg_parsed.find("health"), nullptr);
    EXPECT_NE(cfg_parsed.find("scheduler"), nullptr);
    EXPECT_EQ(cfg_parsed.find("interfaces")->find("wan0")->find("fwmark")->as_uint64(),
              std::optional<uint64_t>(0x100Au));
    EXPECT_TRUE(cfg_parsed.find("interfaces")->find("wan1")->find("fwmark")->is_null());
    EXPECT_EQ(cfg_parsed.find("mptcp")->find("vps_port")->as_uint64(),
              std::optional<uint64_t>(19000u));

    // DiagnosticsTelemetrySnapshot serializer
    DiagnosticsTelemetrySnapshot diag_snap{};
    diag_snap.system.timestamp = snap.timestamp;
    diag_snap.libtorrent_version = "2.1.3.0";
    diag_snap.system.firewall.available = true;
    diag_snap.system.firewall.active = true;
    diag_snap.system.firewall.enforced = true;
    diag_snap.system.firewall.backend_name = "nftables-mock";
    diag_snap.quarantined_ips = {"203.0.113.99"};
    diag_snap.peer_strikes.push_back(
        verifier::PeerStrikeRecord{"203.0.113.99", 3, 1, true});
    diag_snap.wan_block_latency.push_back(
        piece_sched::WanBlockLatencyStats{"wan0", 14.2, 10, 0, 1, true});
    diag_snap.wan_recovery.push_back(
        recovery_mgr::WanRecoverySnapshot{"wan0", "wan0", common::WanState::UP_HEALTHY, true, true, false, false, false, 1.0, {}});
    peer_sched::WanSchedulerSnapshot wsched{};
    wsched.ifname = "wan0";
    wsched.native_id = "wan0";
    wsched.state = common::WanState::UP_HEALTHY;
    wsched.score = 0.9;
    diag_snap.scheduler_wans.push_back(wsched);

    const auto diag_parsed_res = parse_json(dump_json(to_json(diag_snap)));
    ASSERT_TRUE(diag_parsed_res.has_value());
    const JsonValue& diag_parsed = diag_parsed_res.value();
    EXPECT_EQ(*diag_parsed.find("libtorrent_version")->as_string(), "2.1.3.0");
    EXPECT_EQ(*diag_parsed.find("firewall")->find("backend_name")->as_string(),
              "nftables-mock");
    EXPECT_EQ(*(*diag_parsed.find("quarantined_ips")->as_array())[0].as_string(),
              "203.0.113.99");
    EXPECT_EQ((*diag_parsed.find("peer_strikes")->as_array())[0]
                  .find("quarantined")
                  ->as_bool(),
              std::optional<bool>(true));
    EXPECT_EQ(*(*diag_parsed.find("wan_block_latency")->as_array())[0]
                   .find("ifname")
                   ->as_string(),
              "wan0");
    EXPECT_EQ(*(*diag_parsed.find("wan_recovery")->as_array())[0]
                   .find("health_state")
                   ->as_string(),
              "UP_HEALTHY");
    EXPECT_EQ(*(*diag_parsed.find("scheduler_wans")->as_array())[0]
                   .find("ifname")
                   ->as_string(),
              "wan0");
}

TEST(StatsTest, WebSocketSha1Base64AndAcceptVectors) {
    // RFC 3174 / FIPS 180-4 test vectors.
    EXPECT_EQ(to_hex(sha1_digest("")),
              "da39a3ee5e6b4b0d3255bfef95601890afd80709");
    EXPECT_EQ(to_hex(sha1_digest("abc")),
              "a9993e364706816aba3e25717850c26c9cd0d89d");
    EXPECT_EQ(
        to_hex(sha1_digest("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")),
        "84983e441c3bd26ebaae4aa1f95129e5e54670f1");

    const std::string hello = "Hello";
    EXPECT_EQ(base64_encode(nullptr, 0), "");
    EXPECT_EQ(base64_encode(reinterpret_cast<const uint8_t*>(hello.data()),
                            hello.size()),
              "SGVsbG8=");

    // RFC 6455 §1.3 handshake vector.
    EXPECT_EQ(compute_websocket_accept("dGhlIHNhbXBsZSBub25jZQ=="),
              "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");
}

TEST(StatsTest, WebSocketEncodeAndDecodeFrames) {
    // Short (<126), medium (126..65535), and extended (>=65536) server frames.
    const std::string short_payload = "hello";
    const auto short_wire = encode_ws_frame(WsOpcode::Text, short_payload, true);
    ASSERT_EQ(short_wire.size(), 2u + short_payload.size());
    EXPECT_EQ(short_wire[0], 0x81u);
    EXPECT_EQ(short_wire[1], 5u);  // Unmasked (bit 7 == 0)

    const std::string med_payload(300u, 'M');
    const auto med_wire = encode_ws_frame(WsOpcode::Binary, med_payload, true);
    ASSERT_EQ(med_wire.size(), 4u + med_payload.size());
    EXPECT_EQ(med_wire[0], 0x82u);
    EXPECT_EQ(med_wire[1], 126u);
    EXPECT_EQ(med_wire[2], 0x01u);
    EXPECT_EQ(med_wire[3], 0x2Cu);

    const std::string ext_payload(70000u, 'X');
    const auto ext_wire = encode_ws_frame(WsOpcode::Text, ext_payload, true);
    ASSERT_EQ(ext_wire.size(), 10u + ext_payload.size());
    EXPECT_EQ(ext_wire[0], 0x81u);
    EXPECT_EQ(ext_wire[1], 127u);
    EXPECT_EQ(ext_wire[7], 0x01u);
    EXPECT_EQ(ext_wire[8], 0x11u);  // 70000 = 0x11170
    EXPECT_EQ(ext_wire[9], 0x70u);

    // Server frames decode cleanly when masking is not required.
    {
        WsFrameDecoder server_dec(128u * 1024u, false);
        server_dec.feed(short_wire.data(), short_wire.size());
        server_dec.feed(med_wire.data(), med_wire.size());
        server_dec.feed(ext_wire.data(), ext_wire.size());

        const auto f1 = server_dec.next_frame();
        ASSERT_EQ(f1.status, WsDecodeResult::Status::FrameReady);
        EXPECT_EQ(f1.frame->opcode, WsOpcode::Text);
        EXPECT_EQ(f1.frame->payload, short_payload);

        const auto f2 = server_dec.next_frame();
        ASSERT_EQ(f2.status, WsDecodeResult::Status::FrameReady);
        EXPECT_EQ(f2.frame->opcode, WsOpcode::Binary);
        EXPECT_EQ(f2.frame->payload, med_payload);

        const auto f3 = server_dec.next_frame();
        ASSERT_EQ(f3.status, WsDecodeResult::Status::FrameReady);
        EXPECT_EQ(f3.frame->opcode, WsOpcode::Text);
        EXPECT_EQ(f3.frame->payload, ext_payload);
    }

    // Masked client-to-server single frame fed in chunks.
    {
        WsFrameDecoder dec(65536u, true);
        const auto masked_med =
            encode_masked_client_ws_frame(WsOpcode::Text, med_payload, true);
        dec.feed(masked_med.data(), 3u);
        EXPECT_EQ(dec.next_frame().status, WsDecodeResult::Status::NeedMoreData);
        dec.feed(masked_med.data() + 3u, masked_med.size() - 3u);
        const auto res = dec.next_frame();
        ASSERT_EQ(res.status, WsDecodeResult::Status::FrameReady);
        EXPECT_EQ(res.frame->opcode, WsOpcode::Text);
        EXPECT_EQ(res.frame->payload, med_payload);
        EXPECT_TRUE(res.frame->fin);
    }

    // Fragmented continuation frames + interleaved Ping control frame.
    {
        WsFrameDecoder dec(65536u, true);
        const auto frag1 =
            encode_masked_client_ws_frame(WsOpcode::Text, "part1-", false);
        const auto ping =
            encode_masked_client_ws_frame(WsOpcode::Ping, "hb", true);
        const auto frag2 =
            encode_masked_client_ws_frame(WsOpcode::Continuation, "part2-", false);
        const auto frag3 =
            encode_masked_client_ws_frame(WsOpcode::Continuation, "part3", true);

        dec.feed(frag1.data(), frag1.size());
        dec.feed(ping.data(), ping.size());
        dec.feed(frag2.data(), frag2.size());
        dec.feed(frag3.data(), frag3.size());

        const auto r_ping = dec.next_frame();
        ASSERT_EQ(r_ping.status, WsDecodeResult::Status::FrameReady);
        EXPECT_EQ(r_ping.frame->opcode, WsOpcode::Ping);
        EXPECT_EQ(r_ping.frame->payload, "hb");

        const auto r_msg = dec.next_frame();
        ASSERT_EQ(r_msg.status, WsDecodeResult::Status::FrameReady);
        EXPECT_EQ(r_msg.frame->opcode, WsOpcode::Text);
        EXPECT_EQ(r_msg.frame->payload, "part1-part2-part3");
        EXPECT_TRUE(r_msg.frame->fin);
    }

    // Pong and Close control frames.
    {
        WsFrameDecoder dec(65536u, true);
        const auto pong =
            encode_masked_client_ws_frame(WsOpcode::Pong, "pong-ok", true);
        std::string close_payload;
        close_payload.push_back(static_cast<char>((1000 >> 8) & 0xFF));
        close_payload.push_back(static_cast<char>(1000 & 0xFF));
        close_payload.append("normal");
        const auto close_f =
            encode_masked_client_ws_frame(WsOpcode::Close, close_payload, true);

        dec.feed(pong.data(), pong.size());
        dec.feed(close_f.data(), close_f.size());

        const auto r_pong = dec.next_frame();
        ASSERT_EQ(r_pong.status, WsDecodeResult::Status::FrameReady);
        EXPECT_EQ(r_pong.frame->opcode, WsOpcode::Pong);
        EXPECT_EQ(r_pong.frame->payload, "pong-ok");

        const auto r_close = dec.next_frame();
        ASSERT_EQ(r_close.status, WsDecodeResult::Status::FrameReady);
        EXPECT_EQ(r_close.frame->opcode, WsOpcode::Close);
        EXPECT_EQ(r_close.frame->payload, close_payload);
    }

    // Rejection of unmasked client frame (1002).
    {
        WsFrameDecoder dec(65536u, true);
        const auto unmasked = encode_ws_frame(WsOpcode::Text, "bad", true);
        dec.feed(unmasked.data(), unmasked.size());
        const auto err = dec.next_frame();
        EXPECT_EQ(err.status, WsDecodeResult::Status::Error);
        EXPECT_EQ(err.close_code, 1002u);
    }

    // Rejection of oversized frame (> max_frame_bytes -> 1009).
    {
        WsFrameDecoder dec(64u, true);
        const std::string too_big(65u, 'Z');
        const auto masked_big =
            encode_masked_client_ws_frame(WsOpcode::Text, too_big, true);
        dec.feed(masked_big.data(), masked_big.size());
        const auto err = dec.next_frame();
        EXPECT_EQ(err.status, WsDecodeResult::Status::Error);
        EXPECT_EQ(err.close_code, 1009u);
    }
}

TEST(StatsTest, TelemetryStreamInProcessLifecycleAndNotifyNow) {
    StatsAggregator agg{};
    TelemetryStreamOptions opts{};
    opts.push_interval = std::chrono::milliseconds(5000);
    opts.tick_aggregator = true;

    TelemetryStream stream(agg, opts);
    EXPECT_FALSE(stream.is_running());

    // Empty callback returns 0 and is not registered.
    EXPECT_EQ(stream.subscribe({}), 0u);
    EXPECT_EQ(stream.subscriber_count(), 0u);

    std::mutex cb_mutex;
    std::vector<std::pair<uint64_t, std::string>> frames;
    const uint64_t sub1 = stream.subscribe(
        [&](uint64_t seq, const std::string& json_payload) {
            std::lock_guard<std::mutex> lock(cb_mutex);
            frames.emplace_back(seq, json_payload);
        });
    const uint64_t sub2 = stream.subscribe(
        [&](uint64_t, const std::string&) {});
    EXPECT_NE(sub1, 0u);
    EXPECT_NE(sub2, 0u);
    EXPECT_EQ(stream.subscriber_count(), 2u);

    // start() is idempotent.
    ASSERT_TRUE(stream.start().has_value());
    EXPECT_TRUE(stream.is_running());
    ASSERT_TRUE(stream.start().has_value());
    EXPECT_TRUE(stream.is_running());

    const auto initial_json = parse_json(stream.latest_snapshot_json());
    ASSERT_TRUE(initial_json.has_value());
    EXPECT_EQ(initial_json.value().find("status")->find("preview_mode"),
              nullptr);

    // notify_now() immediately triggers a tick + subscriber broadcast.
    stream.notify_now();
    ASSERT_TRUE(wait_until(
        [&]() {
            std::lock_guard<std::mutex> lock(cb_mutex);
            return !frames.empty();
        },
        std::chrono::milliseconds(1000)));

    {
        std::lock_guard<std::mutex> lock(cb_mutex);
        ASSERT_GE(frames.size(), 1u);
        EXPECT_GE(frames[0].first, 1u);
        const auto parsed = parse_json(frames[0].second);
        ASSERT_TRUE(parsed.has_value());
        EXPECT_EQ(parsed.value().find("sequence")->as_uint64(),
                  std::optional<uint64_t>(frames[0].first));
    }

    const auto latest_after = parse_json(stream.latest_snapshot_json());
    ASSERT_TRUE(latest_after.has_value());
    EXPECT_GE(latest_after.value().find("sequence")->as_uint64().value_or(0u), 1u);

    stream.unsubscribe(sub2);
    EXPECT_EQ(stream.subscriber_count(), 1u);
    stream.unsubscribe(sub1);
    EXPECT_EQ(stream.subscriber_count(), 0u);

    // stop() is idempotent, and stream can be restarted cleanly.
    stream.stop();
    EXPECT_FALSE(stream.is_running());
    stream.stop();
    EXPECT_FALSE(stream.is_running());

    ASSERT_TRUE(stream.start().has_value());
    EXPECT_TRUE(stream.is_running());
    stream.stop();
    EXPECT_FALSE(stream.is_running());
}

TEST(StatsTest, TelemetryStreamPartialStartFailureResetsWsPort) {
    StatsAggregator agg{};
    TelemetryStreamOptions opts{};
    opts.enable_ws_server = true;
    opts.ws_bind = "127.0.0.1";
    opts.ws_port = 0;
    opts.enable_ipc_server = true;
    opts.ipc_endpoint = "";  // Invalid: triggers fail_cleanup() after WS bind.

    TelemetryStream stream(agg, opts);
    const auto res = stream.start();
    EXPECT_FALSE(res.has_value());
    EXPECT_FALSE(stream.is_running());
    EXPECT_EQ(stream.ws_port(), 0u);
}

TEST(StatsTest, TelemetryStreamConcurrentNotifyNowDuringStartStopCycles) {
    StatsAggregator agg{};
    TelemetryStreamOptions opts{};
    opts.push_interval = std::chrono::milliseconds(15);
    opts.tick_aggregator = true;

    TelemetryStream stream(agg, opts);
    std::atomic<bool> done{false};

    std::vector<std::thread> notifiers;
    for (int t = 0; t < 4; ++t) {
        notifiers.emplace_back([&]() {
            while (!done.load(std::memory_order_acquire)) {
                stream.notify_now();
                (void)stream.latest_snapshot_json();
                std::this_thread::yield();
            }
        });
    }

    for (int cycle = 0; cycle < 30; ++cycle) {
        ASSERT_TRUE(stream.start().has_value());
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        stream.stop();
        EXPECT_FALSE(stream.is_running());
    }

    std::thread starter([&]() {
        for (int i = 0; i < 20; ++i) {
            (void)stream.start();
            std::this_thread::yield();
        }
    });
    std::thread stopper([&]() {
        for (int i = 0; i < 20; ++i) {
            stream.stop();
            std::this_thread::yield();
        }
    });
    starter.join();
    stopper.join();
    stream.stop();

    done.store(true, std::memory_order_release);
    for (auto& th : notifiers) {
        th.join();
    }
    EXPECT_FALSE(stream.is_running());
}

#if !defined(_WIN32)

TEST(StatsTest, TelemetryStreamStandaloneWebSocketServer) {
    StatsAggregator agg{};
    TelemetryStreamOptions opts{};
    opts.push_interval = std::chrono::milliseconds(80);
    opts.tick_aggregator = true;
    opts.enable_ws_server = true;
    opts.ws_bind = "127.0.0.1";
    opts.ws_port = 0;

    TelemetryStream stream(agg, opts);
    ASSERT_TRUE(stream.start().has_value());
    const uint16_t port = stream.ws_port();
    ASSERT_NE(port, 0u);

    ScopedFd sock(connect_tcp_localhost(port));
    ASSERT_TRUE(sock.valid());

    const std::string client_key = "dGhlIHNhbXBsZSBub25jZQ==";
    const std::string req =
        "GET /api/v1/ws HTTP/1.1\r\n"
        "Host: 127.0.0.1:" +
        std::to_string(port) +
        "\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Key: " +
        client_key +
        "\r\n"
        "Sec-WebSocket-Version: 13\r\n\r\n";
    ASSERT_TRUE(send_all_fd(sock.get(), req.data(), req.size()));

    std::string raw_buf;
    std::string resp_headers;
    ASSERT_TRUE(recv_http_headers(
        sock.get(), raw_buf, resp_headers, std::chrono::milliseconds(2000)));
    EXPECT_NE(resp_headers.find("HTTP/1.1 101 Switching Protocols"),
              std::string::npos)
        << resp_headers;
    EXPECT_NE(resp_headers.find("Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo="),
              std::string::npos)
        << resp_headers;

    WsFrameDecoder client_dec(1024u * 1024u, false);

    // 1. Initial push frame sent immediately upon WS upgrade.
    const auto f_init = read_ws_frame_from_fd(
        sock.get(), raw_buf, client_dec, std::chrono::milliseconds(2000));
    ASSERT_TRUE(f_init.has_value());
    EXPECT_EQ(f_init->opcode, WsOpcode::Text);
    const auto init_json = parse_json(f_init->payload);
    ASSERT_TRUE(init_json.has_value());
    ASSERT_NE(init_json.value().find("sequence"), nullptr);
    ASSERT_NE(init_json.value().find("status"), nullptr);
    ASSERT_NE(init_json.value().find("interfaces"), nullptr);
    ASSERT_NE(init_json.value().find("torrents"), nullptr);
    ASSERT_NE(init_json.value().find("alerts"), nullptr);
    ASSERT_NE(init_json.value().find("mptcp"), nullptr);
    const uint64_t seq0 = init_json.value().find("sequence")->as_uint64().value_or(0u);

    // 2. Periodic push frame arrives with incremented sequence.
    const auto f_periodic = read_ws_frame_from_fd(
        sock.get(), raw_buf, client_dec, std::chrono::milliseconds(2000));
    ASSERT_TRUE(f_periodic.has_value());
    EXPECT_EQ(f_periodic->opcode, WsOpcode::Text);
    const auto per_json = parse_json(f_periodic->payload);
    ASSERT_TRUE(per_json.has_value());
    EXPECT_GT(per_json.value().find("sequence")->as_uint64().value_or(0u), seq0);

    // 3. Ping -> Pong echo.
    const auto ping = encode_masked_client_ws_frame(WsOpcode::Ping, "ping-42");
    ASSERT_TRUE(send_all_fd(sock.get(), ping.data(), ping.size()));
    std::optional<WsFrame> pong_frame;
    for (int tries = 0; tries < 10; ++tries) {
        const auto f = read_ws_frame_from_fd(
            sock.get(), raw_buf, client_dec, std::chrono::milliseconds(1000));
        ASSERT_TRUE(f.has_value());
        if (f->opcode == WsOpcode::Pong) {
            pong_frame = f;
            break;
        }
        EXPECT_EQ(f->opcode, WsOpcode::Text);
    }
    ASSERT_TRUE(pong_frame.has_value());
    EXPECT_EQ(pong_frame->payload, "ping-42");

    // 4. Close handshake & clean disconnect.
    const std::string close_body = {0x03, static_cast<char>(0xE8)};  // 1000
    const auto close_req =
        encode_masked_client_ws_frame(WsOpcode::Close, close_body);
    ASSERT_TRUE(send_all_fd(sock.get(), close_req.data(), close_req.size()));
    std::optional<WsFrame> close_resp;
    for (int tries = 0; tries < 10; ++tries) {
        const auto f = read_ws_frame_from_fd(
            sock.get(), raw_buf, client_dec, std::chrono::milliseconds(1000));
        if (!f.has_value()) {
            break;
        }
        if (f->opcode == WsOpcode::Close) {
            close_resp = f;
            break;
        }
    }
    EXPECT_TRUE(close_resp.has_value());
    sock.close_now();

    EXPECT_TRUE(wait_until(
        [&]() { return stream.subscriber_count() == 0u; },
        std::chrono::milliseconds(1000)));
    stream.stop();
}

TEST(StatsTest, TelemetryStreamUnixIpcMultiClientAndCleanDisconnect) {
    const std::string ipc_path =
        "/tmp/jumpup_stats_ipc_" + std::to_string(static_cast<long>(::getpid())) +
        ".sock";
    ASSERT_LT(ipc_path.size(), 104u);
    (void)::unlink(ipc_path.c_str());

    struct UnlinkGuard {
        std::string path;
        ~UnlinkGuard() {
            if (!path.empty()) {
                (void)::unlink(path.c_str());
            }
        }
    } unlink_guard{ipc_path};

    StatsAggregator agg{};
    TelemetryStreamOptions opts{};
    opts.push_interval = std::chrono::milliseconds(80);
    opts.tick_aggregator = true;
    opts.enable_ipc_server = true;
    opts.ipc_endpoint = ipc_path;

    TelemetryStream stream(agg, opts);
    ASSERT_TRUE(stream.start().has_value());
    EXPECT_EQ(stream.ipc_endpoint(), ipc_path);

    ScopedFd c1(connect_unix_socket(ipc_path));
    ScopedFd c2(connect_unix_socket(ipc_path));
    ASSERT_TRUE(c1.valid());
    ASSERT_TRUE(c2.valid());

    EXPECT_TRUE(wait_until(
        [&]() { return stream.subscriber_count() == 2u; },
        std::chrono::milliseconds(1000)));

    std::string buf1;
    std::string buf2;
    const auto line1_a =
        read_line_from_fd(c1.get(), buf1, std::chrono::milliseconds(2000));
    const auto line2_a =
        read_line_from_fd(c2.get(), buf2, std::chrono::milliseconds(2000));
    ASSERT_TRUE(line1_a.has_value());
    ASSERT_TRUE(line2_a.has_value());

    const auto j1_a = parse_json(*line1_a);
    const auto j2_a = parse_json(*line2_a);
    ASSERT_TRUE(j1_a.has_value());
    ASSERT_TRUE(j2_a.has_value());
    ASSERT_NE(j1_a.value().find("status"), nullptr);
    ASSERT_NE(j2_a.value().find("status"), nullptr);

    // Wait for periodic push to both IPC clients.
    const auto line1_b =
        read_line_from_fd(c1.get(), buf1, std::chrono::milliseconds(2000));
    const auto line2_b =
        read_line_from_fd(c2.get(), buf2, std::chrono::milliseconds(2000));
    ASSERT_TRUE(line1_b.has_value());
    ASSERT_TRUE(line2_b.has_value());

    const auto j1_b = parse_json(*line1_b);
    const auto j2_b = parse_json(*line2_b);
    ASSERT_TRUE(j1_b.has_value());
    ASSERT_TRUE(j2_b.has_value());
    EXPECT_GT(j1_b.value().find("sequence")->as_uint64().value_or(0u),
              j1_a.value().find("sequence")->as_uint64().value_or(0u));
    EXPECT_GT(j2_b.value().find("sequence")->as_uint64().value_or(0u),
              j2_a.value().find("sequence")->as_uint64().value_or(0u));

    // Disconnect one client, verify remaining subscriber count == 1.
    c1.close_now();
    EXPECT_TRUE(wait_until(
        [&]() { return stream.subscriber_count() == 1u; },
        std::chrono::milliseconds(1000)));

    // Disconnect second client, verify subscriber count == 0.
    c2.close_now();
    EXPECT_TRUE(wait_until(
        [&]() { return stream.subscriber_count() == 0u; },
        std::chrono::milliseconds(1000)));

    stream.stop();
}

#endif  // !defined(_WIN32)

TEST(StatsTest, TorrentDetailsSnapshotAndJsonSerialization) {
    class DetailsEngineProvider final : public IEngineStatsProvider {
    public:
        std::vector<TorrentTelemetrySnapshot> torrents_snapshot() const override {
            return {};
        }
        std::string libtorrent_version() const override { return "2.1.3.0"; }
        std::optional<TorrentDetailsSnapshot> torrent_details(
            std::string_view id_or_infohash) const override {
            if (id_or_infohash != "deadbeef") {
                return std::nullopt;
            }
            TorrentDetailsSnapshot d{};
            d.summary.id = "deadbeef";
            d.summary.infohash = "deadbeef";
            d.summary.name = "arch.iso";
            d.summary.state = "downloading";
            d.summary.save_dir = "/downloads";
            d.summary.progress = 0.5;
            d.summary.total_bytes = 2048ULL;
            d.summary.verified_bytes = 1024ULL;
            d.summary.dl_rate = 10000.0;
            d.summary.ul_rate = 2500.0;
            d.summary.peers_by_wan = {{"wan0", 1}, {"wan1", 1}};

            TorrentTrackerSnapshot tr{};
            tr.url = "https://tracker.example.org/announce";
            tr.tier = 0;
            tr.status = "working";
            tr.peers = 12;
            tr.next_announce_sec = 450;
            tr.message = "ok";
            d.trackers.push_back(tr);

            TorrentPeerSnapshot pr{};
            pr.remote_endpoint = "198.51.100.5:51413";
            pr.local_endpoint = "10.0.0.2:41234";
            pr.wan_ifname = "wan0";
            pr.client = "libtorrent/2.1.3";
            pr.proto = "tcp";
            pr.flags = "I D";
            pr.dl_rate = 10000.0;
            pr.ul_rate = 0.0;
            pr.progress = 1.0;
            d.peers.push_back(pr);

            TorrentFileSnapshot fl{};
            fl.index = 0;
            fl.path = "arch/archlinux.iso";
            fl.size_bytes = 2048ULL;
            fl.progress = 0.5;
            fl.priority = 4;
            d.files.push_back(fl);

            return d;
        }
    };

    DetailsEngineProvider eng{};
    StatsDependencies deps{};
    deps.engine_provider = &eng;
    StatsAggregator agg(deps);

    EXPECT_FALSE(agg.torrent_details("missing").has_value());
    const auto details = agg.torrent_details("deadbeef");
    ASSERT_TRUE(details.has_value());
    EXPECT_EQ(details->summary.active_peers, 2u);
    ASSERT_EQ(details->trackers.size(), 1u);
    ASSERT_EQ(details->peers.size(), 1u);
    ASSERT_EQ(details->files.size(), 1u);

    const auto parsed_res = parse_json(dump_json(to_json(*details)));
    ASSERT_TRUE(parsed_res.has_value());
    const JsonValue& j = parsed_res.value();
    EXPECT_EQ(*j.find("summary")->find("id")->as_string(), "deadbeef");
    const auto* tr_arr = j.find("trackers")->as_array();
    ASSERT_NE(tr_arr, nullptr);
    ASSERT_EQ(tr_arr->size(), 1u);
    EXPECT_EQ(*(*tr_arr)[0].find("url")->as_string(),
              "https://tracker.example.org/announce");
    EXPECT_EQ((*tr_arr)[0].find("next_announce_sec")->as_int64(),
              std::optional<int64_t>(450));

    const auto* pr_arr = j.find("peers")->as_array();
    ASSERT_NE(pr_arr, nullptr);
    ASSERT_EQ(pr_arr->size(), 1u);
    EXPECT_EQ(*(*pr_arr)[0].find("wan_ifname")->as_string(), "wan0");
    EXPECT_EQ(*(*pr_arr)[0].find("proto")->as_string(), "tcp");

    const auto* fl_arr = j.find("files")->as_array();
    ASSERT_NE(fl_arr, nullptr);
    ASSERT_EQ(fl_arr->size(), 1u);
    EXPECT_EQ((*fl_arr)[0].find("index")->as_int64(), std::optional<int64_t>(0));
    EXPECT_EQ((*fl_arr)[0].find("priority")->as_int64(), std::optional<int64_t>(4));
    EXPECT_EQ(*(*fl_arr)[0].find("path")->as_string(), "arch/archlinux.iso");

    // Default IEngineStatsProvider::torrent_details() returns nullopt.
    FakeEngineStatsProvider default_eng{};
    EXPECT_FALSE(default_eng.torrent_details("deadbeef").has_value());
}

}  // namespace
