#include "jumpup/net_discover/net_discover.hpp"

#include "jumpup/config/config_manager.hpp"
#include "jumpup/diag/alerts.hpp"
#include "jumpup/diag/diagnostics.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using namespace jumpup;
using namespace jumpup::net_discover;

platform::PlatformInterfaceInfo make_iface(
    std::string name,
    uint32_t ifindex,
    platform::PlatformInterfaceType type,
    bool admin_up = true,
    bool carrier_up = true,
    std::string ipv4 = "10.201.0.2",
    std::string gw4 = "10.201.0.1") {
    platform::PlatformInterfaceInfo info{};
    info.name = name;
    info.native_id = name;
    info.ifindex = ifindex;
    info.type = type;
    info.admin_up = admin_up;
    info.carrier_up = carrier_up;
    if (!ipv4.empty()) {
        info.ipv4_addrs.push_back({ipv4, 24});
    }
    if (!gw4.empty()) {
        info.gateway_v4 = gw4;
    }
    info.mac_addr = "02:00:00:00:00:01";
    info.mtu = 1500;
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
        watching_ = true;
        return common::Result<void>::ok();
    }

    void stop_watch() override {
        WatchCallback old_cb;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            watching_ = false;
            old_cb = std::move(callback_);
            callback_ = nullptr;
        }
    }

    void set_interfaces(std::vector<platform::PlatformInterfaceInfo> next) {
        std::lock_guard<std::mutex> lock(mutex_);
        interfaces_ = std::move(next);
    }

    void emit(const platform::NetworkChangeEvent& ev) {
        WatchCallback cb;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!watching_ || !callback_) {
                return;
            }
            cb = callback_;
        }
        cb(ev);
    }

private:
    std::mutex mutex_{};
    std::vector<platform::PlatformInterfaceInfo> interfaces_{};
    WatchCallback callback_{};
    bool watching_ = false;
};

class FakeCommandRunner final : public diag::ICommandRunner {
public:
    diag::CommandOutput nm_output{1, "inactive\n", ""};
    diag::CommandOutput networkd_output{1, "inactive\n", ""};
    diag::CommandOutput networkctl_output{0, "", ""};

    common::Result<diag::CommandOutput> run(
        const std::vector<std::string>& args,
        std::chrono::milliseconds) override {
        if (args.size() >= 3u && args[0] == "systemctl" &&
            args[1] == "is-active") {
            if (args[2] == "NetworkManager") {
                return common::Result<diag::CommandOutput>::ok(nm_output);
            }
            if (args[2] == "systemd-networkd") {
                return common::Result<diag::CommandOutput>::ok(
                    networkd_output);
            }
        }
        if (args.size() >= 2u && args[0] == "networkctl" &&
            args[1] == "status") {
            return common::Result<diag::CommandOutput>::ok(networkctl_output);
        }
        return common::Result<diag::CommandOutput>::ok(
            diag::CommandOutput{1, "", ""});
    }
};

TEST(NetDiscoverTest, InitialEnumerationClassifiesAndFiltersLoopback) {
    auto fake_plat = std::make_unique<FakeNetDiscovery>();
    fake_plat->set_interfaces({
        make_iface("lo", 1, platform::PlatformInterfaceType::Loopback, true,
                   true, "127.0.0.1", ""),
        make_iface("eth0", 2, platform::PlatformInterfaceType::Ethernet, true,
                   true, "192.168.1.10", "192.168.1.1"),
        make_iface("wlan0", 3, platform::PlatformInterfaceType::Wifi, true,
                   false, "192.168.2.10", "192.168.2.1"),
        make_iface("wan0", 4, platform::PlatformInterfaceType::Virtual, true,
                   true, "10.201.0.2", "10.201.0.1"),
        make_iface("usb0", 5, platform::PlatformInterfaceType::UsbTether, true,
                   true, "172.20.10.2", "172.20.10.1"),
        make_iface("wwan0", 6, platform::PlatformInterfaceType::Wwan, true,
                   true, "10.10.0.2", "10.10.0.1"),
    });

    auto cfg = std::make_shared<config::ConfigManager>();
    auto cmd = std::make_shared<FakeCommandRunner>();
    NetDiscoveryOptions opts{};
    opts.poll_interval_ms = 0;
    opts.include_loopback = false;
    opts.detect_host_manager = false;

    NetDiscover disc(std::move(fake_plat), cfg, nullptr, nullptr, cmd, opts);
    ASSERT_TRUE(disc.start());

    const auto snap = disc.snapshot();
    EXPECT_EQ(snap.size(), 5u);
    EXPECT_FALSE(disc.find_interface("lo").has_value());

    const auto wan0 = disc.find_interface("wan0");
    ASSERT_TRUE(wan0.has_value());
    EXPECT_EQ(wan0->platform_info.type,
              platform::PlatformInterfaceType::Virtual);
    EXPECT_TRUE(wan0->is_eligible_wan);

    const auto wlan0 = disc.find_interface("wlan0");
    ASSERT_TRUE(wlan0.has_value());
    EXPECT_FALSE(wlan0->is_eligible_wan);  // carrier_up == false

    disc.stop();
}

TEST(NetDiscoverTest, WatchEventsEmitAddedUpdatedAddressRemoved) {
    auto fake_plat = std::make_unique<FakeNetDiscovery>();
    auto* raw_plat = fake_plat.get();
    auto wan0 =
        make_iface("wan0", 3, platform::PlatformInterfaceType::Virtual);
    raw_plat->set_interfaces({wan0});

    auto cfg = std::make_shared<config::ConfigManager>();
    auto cmd = std::make_shared<FakeCommandRunner>();
    diag::AlertRingBuffer alerts(32);

    NetDiscoveryOptions opts{};
    opts.poll_interval_ms = 0;
    opts.detect_host_manager = false;

    NetDiscover disc(std::move(fake_plat), cfg, nullptr, &alerts, cmd, opts);

    std::vector<DiscoveryEventKind> seen_kinds;
    std::mutex ev_mu;
    const auto sub_id = disc.subscribe([&](const NetDiscoveryEvent& ev) {
        std::lock_guard<std::mutex> lock(ev_mu);
        seen_kinds.push_back(ev.kind);
        // Verify callback does not deadlock when calling snapshot().
        (void)disc.snapshot();
    });

    ASSERT_TRUE(disc.start());

    // Add wan1
    auto wan1 = make_iface("wan1", 4, platform::PlatformInterfaceType::Virtual,
                           true, true, "10.202.0.2", "10.202.0.1");
    platform::NetworkChangeEvent add_ev{};
    add_ev.kind = platform::NetworkEventKind::LinkAdded;
    add_ev.native_id = "wan1";
    add_ev.ifindex = 4;
    add_ev.snapshot = {wan0, wan1};
    raw_plat->emit(add_ev);

    // Address change on wan0
    auto wan0_addr = wan0;
    wan0_addr.ipv4_addrs = {{"10.201.0.99", 24}};
    platform::NetworkChangeEvent addr_ev{};
    addr_ev.kind = platform::NetworkEventKind::AddressChanged;
    addr_ev.native_id = "wan0";
    addr_ev.ifindex = 3;
    addr_ev.snapshot = {wan0_addr, wan1};
    raw_plat->emit(addr_ev);

    // Carrier drop on wan0
    auto wan0_down = wan0_addr;
    wan0_down.carrier_up = false;
    platform::NetworkChangeEvent down_ev{};
    down_ev.kind = platform::NetworkEventKind::LinkUpdated;
    down_ev.native_id = "wan0";
    down_ev.ifindex = 3;
    down_ev.snapshot = {wan0_down, wan1};
    raw_plat->emit(down_ev);

    // Remove wan1
    platform::NetworkChangeEvent rem_ev{};
    rem_ev.kind = platform::NetworkEventKind::LinkRemoved;
    rem_ev.native_id = "wan1";
    rem_ev.ifindex = 4;
    rem_ev.snapshot = {wan0_down};
    raw_plat->emit(rem_ev);

    {
        std::lock_guard<std::mutex> lock(ev_mu);
        ASSERT_GE(seen_kinds.size(), 5u);
        EXPECT_EQ(seen_kinds[0], DiscoveryEventKind::InitialSync);
        EXPECT_EQ(seen_kinds[1], DiscoveryEventKind::InterfaceAdded);
        EXPECT_EQ(seen_kinds[2], DiscoveryEventKind::AddressChanged);
        EXPECT_EQ(seen_kinds[3], DiscoveryEventKind::InterfaceUpdated);
        EXPECT_EQ(seen_kinds[4], DiscoveryEventKind::InterfaceRemoved);
    }

    const auto final_wan0 = disc.find_interface("wan0");
    ASSERT_TRUE(final_wan0.has_value());
    EXPECT_FALSE(final_wan0->is_eligible_wan);
    EXPECT_EQ(final_wan0->platform_info.ipv4_addrs.at(0).address,
              "10.201.0.99");
    EXPECT_FALSE(disc.find_interface("wan1").has_value());

    disc.unsubscribe(sub_id);
    disc.stop();
}

TEST(NetDiscoverTest, ConfigPolicyUpdateAndConcurrentGenerationSafety) {
    auto fake_plat = std::make_unique<FakeNetDiscovery>();
    fake_plat->set_interfaces({
        make_iface("wan0", 3, platform::PlatformInterfaceType::Virtual),
    });

    auto cfg = std::make_shared<config::ConfigManager>();
    auto cmd = std::make_shared<FakeCommandRunner>();
    NetDiscoveryOptions opts{};
    opts.poll_interval_ms = 0;
    opts.detect_host_manager = false;

    NetDiscover disc(std::move(fake_plat), cfg, nullptr, nullptr, cmd, opts);
    ASSERT_TRUE(disc.start());

    config::InterfacePolicyPatch disable_patch{};
    disable_patch.enabled = false;
    disable_patch.fwmark = 0x1555u;
    disable_patch.table_id = 1555u;
    ASSERT_TRUE(cfg->update_interface_policy("wan0", disable_patch));

    auto d = disc.find_interface("wan0");
    ASSERT_TRUE(d.has_value());
    EXPECT_FALSE(d->policy.enabled);
    EXPECT_FALSE(d->is_eligible_wan);
    EXPECT_EQ(d->effective_fwmark, 0x1555u);
    EXPECT_EQ(d->effective_table_id, 1555u);

    // Hammer concurrent policy writes and ensure final state settles cleanly.
    std::vector<std::thread> writers;
    for (int t = 0; t < 4; ++t) {
        writers.emplace_back([&cfg, t]() {
            for (int i = 0; i < 25; ++i) {
                config::InterfacePolicyPatch p{};
                p.max_peers = static_cast<uint32_t>(10 + t * 10 + i);
                (void)cfg->update_interface_policy("wan0", p);
            }
        });
    }
    for (auto& w : writers) {
        w.join();
    }

    config::InterfacePolicyPatch final_patch{};
    final_patch.enabled = true;
    final_patch.max_peers = 88;
    ASSERT_TRUE(cfg->update_interface_policy("wan0", final_patch));

    d = disc.find_interface("wan0");
    ASSERT_TRUE(d.has_value());
    EXPECT_TRUE(d->policy.enabled);
    EXPECT_EQ(d->policy.max_peers, 88u);
    EXPECT_TRUE(d->is_eligible_wan);

    disc.stop();
}

TEST(NetDiscoverTest, HostManagerDetectionAndPermissionFallback) {
    auto cfg = std::make_shared<config::ConfigManager>();
    NetDiscoveryOptions opts{};
    opts.poll_interval_ms = 0;
    opts.detect_host_manager = true;

#if defined(__linux__)
    {
        auto fake_plat = std::make_unique<FakeNetDiscovery>();
        auto cmd = std::make_shared<FakeCommandRunner>();
        cmd->nm_output = {0, "active\n", ""};
        cmd->networkd_output = {3, "inactive\n", ""};
        NetDiscover disc(std::move(fake_plat), cfg, nullptr, nullptr, cmd,
                         opts);
        ASSERT_TRUE(disc.start());
        EXPECT_EQ(disc.host_manager(), NetworkBackendManager::NetworkManager);
        disc.stop();
    }
    {
        auto fake_plat = std::make_unique<FakeNetDiscovery>();
        auto cmd = std::make_shared<FakeCommandRunner>();
        cmd->nm_output = {1, "", "Failed to connect to bus: Operation not permitted\n"};
        cmd->networkd_output = {1, "", "Operation not permitted\n"};
        NetDiscover disc(std::move(fake_plat), cfg, nullptr, nullptr, cmd,
                         opts);
        ASSERT_TRUE(disc.start());
        EXPECT_EQ(disc.host_manager(), NetworkBackendManager::Unknown);
        disc.stop();
    }
#else
    {
        auto fake_plat = std::make_unique<FakeNetDiscovery>();
        auto cmd = std::make_shared<FakeCommandRunner>();
        NetDiscover disc(std::move(fake_plat), cfg, nullptr, nullptr, cmd,
                         opts);
        ASSERT_TRUE(disc.start());
        EXPECT_EQ(disc.host_manager(), NetworkBackendManager::OsNative);
        disc.stop();
    }
#endif
}

TEST(NetDiscoverTest, ConcurrentStartRefreshStopUnderSanitizers) {
    auto fake_plat = std::make_unique<FakeNetDiscovery>();
    auto* raw_plat = fake_plat.get();
    raw_plat->set_interfaces({
        make_iface("wan0", 3, platform::PlatformInterfaceType::Virtual),
    });

    auto cfg = std::make_shared<config::ConfigManager>();
    auto cmd = std::make_shared<FakeCommandRunner>();
    NetDiscoveryOptions opts{};
    opts.poll_interval_ms = 20;
    opts.detect_host_manager = false;

    NetDiscover disc(std::move(fake_plat), cfg, nullptr, nullptr, cmd, opts);
    ASSERT_TRUE(disc.start());

    std::atomic<bool> stop_flag{false};
    std::thread emitter([&]() {
        uint32_t seq = 0;
        while (!stop_flag.load(std::memory_order_acquire)) {
            auto w0 = make_iface("wan0", 3,
                                 platform::PlatformInterfaceType::Virtual);
            w0.mtu = 1400u + (seq++ % 100u);
            platform::NetworkChangeEvent ev{};
            ev.kind = platform::NetworkEventKind::LinkUpdated;
            ev.native_id = "wan0";
            ev.ifindex = 3;
            ev.info = w0;
            raw_plat->emit(ev);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    });

    std::thread reader([&]() {
        while (!stop_flag.load(std::memory_order_acquire)) {
            (void)disc.snapshot();
            (void)disc.refresh();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    stop_flag.store(true, std::memory_order_release);
    emitter.join();
    reader.join();
    disc.stop();
}

TEST(NetDiscoverTest, GatewayCacheRestoresSameSubnetAcrossDownUpRefreshAndWatch) {
    auto fake_plat = std::make_unique<FakeNetDiscovery>();
    auto* raw_plat = fake_plat.get();

    auto wan0 = make_iface("wan0", 3, platform::PlatformInterfaceType::Virtual,
                           true, true, "10.201.0.2", "10.201.0.1");
    wan0.ipv6_addrs = {{"fd00:201::2", 64}, {"fe80::2", 64}};
    wan0.gateway_v6 = "fd00:201::1";

    auto wan1 = make_iface("wan1", 4, platform::PlatformInterfaceType::Virtual,
                           true, true, "10.202.0.2", "10.202.0.1");
    wan1.ipv6_addrs = {{"fd00:202::2", 64}, {"fe80::202", 64}};
    wan1.gateway_v6 = "fe80::1";

    raw_plat->set_interfaces({wan0, wan1});

    auto cfg = std::make_shared<config::ConfigManager>();
    auto cmd = std::make_shared<FakeCommandRunner>();
    NetDiscoveryOptions opts{};
    opts.poll_interval_ms = 0;
    opts.detect_host_manager = false;

    NetDiscover disc(std::move(fake_plat), cfg, nullptr, nullptr, cmd, opts);
    ASSERT_TRUE(disc.start());

    // Simulate link down via refresh(): OS flushes main-table gateways and
    // temporarily leaves only link-local IPv6 or no IPv4.
    auto wan0_down = wan0;
    wan0_down.admin_up = false;
    wan0_down.carrier_up = false;
    wan0_down.ipv4_addrs.clear();
    wan0_down.ipv6_addrs = {{"fe80::2", 64}};
    wan0_down.gateway_v4.reset();
    wan0_down.gateway_v6.reset();

    auto wan1_down = wan1;
    wan1_down.admin_up = false;
    wan1_down.carrier_up = false;
    wan1_down.gateway_v4.reset();
    wan1_down.gateway_v6.reset();

    raw_plat->set_interfaces({wan0_down, wan1_down});
    ASSERT_TRUE(disc.refresh().has_value());

    // While IPv4/global-IPv6 are absent on wan0, gateways are not injected.
    auto d0_down = disc.find_interface("wan0");
    ASSERT_TRUE(d0_down.has_value());
    EXPECT_FALSE(d0_down->platform_info.gateway_v4.has_value());
    EXPECT_FALSE(d0_down->platform_info.gateway_v6.has_value());

    // wan1 still has same-subnet addresses while down -> cached gateways kept.
    auto d1_down = disc.find_interface("wan1");
    ASSERT_TRUE(d1_down.has_value());
    EXPECT_EQ(d1_down->platform_info.gateway_v4, "10.202.0.1");
    EXPECT_EQ(d1_down->platform_info.gateway_v6, "fe80::1");

    // Link comes back up on same subnet with empty OS gateways (via refresh()).
    auto wan0_up = wan0;
    wan0_up.ipv4_addrs = {{"10.201.0.50", 24}};
    wan0_up.ipv6_addrs = {{"fd00:201::50", 64}, {"fe80::2", 64}};
    wan0_up.gateway_v4.reset();
    wan0_up.gateway_v6.reset();

    raw_plat->set_interfaces({wan0_up, wan1_down});
    const auto ref = disc.refresh();
    ASSERT_TRUE(ref.has_value());
    const auto d0_up = disc.find_interface("wan0");
    ASSERT_TRUE(d0_up.has_value());
    EXPECT_EQ(d0_up->platform_info.gateway_v4, "10.201.0.1");
    EXPECT_EQ(d0_up->platform_info.gateway_v6, "fd00:201::1");

    // Verify WatchCallback ev.info path also restores cached gateways on down->up.
    auto wan1_up = wan1;
    wan1_up.gateway_v4.reset();
    wan1_up.gateway_v6.reset();
    platform::NetworkChangeEvent ev{};
    ev.kind = platform::NetworkEventKind::LinkUpdated;
    ev.native_id = "wan1";
    ev.ifindex = 4;
    ev.info = wan1_up;
    raw_plat->emit(ev);

    const auto d1_up = disc.find_interface("wan1");
    ASSERT_TRUE(d1_up.has_value());
    EXPECT_EQ(d1_up->platform_info.gateway_v4, "10.202.0.1");
    EXPECT_EQ(d1_up->platform_info.gateway_v6, "fe80::1");

    // Removing wan1 clears cached_gateways_; when wan1 returns with empty OS
    // gateways on the same subnet, no stale gateway may be injected.
    raw_plat->set_interfaces({wan0});
    ASSERT_TRUE(disc.refresh().has_value());
    EXPECT_FALSE(disc.find_interface("wan1").has_value());

    raw_plat->set_interfaces({wan0, wan1_up});
    ASSERT_TRUE(disc.refresh().has_value());
    const auto d1_readded = disc.find_interface("wan1");
    ASSERT_TRUE(d1_readded.has_value());
    EXPECT_FALSE(d1_readded->platform_info.gateway_v4.has_value());
    EXPECT_FALSE(d1_readded->platform_info.gateway_v6.has_value());

    disc.stop();
}

TEST(NetDiscoverTest, GatewayCacheDoesNotLeakAcrossDifferentSubnets) {
    auto fake_plat = std::make_unique<FakeNetDiscovery>();
    auto* raw_plat = fake_plat.get();

    auto wan0 = make_iface("wan0", 3, platform::PlatformInterfaceType::Virtual,
                           true, true, "10.201.0.2", "10.201.0.1");
    wan0.ipv6_addrs = {{"fd00:201::2", 64}, {"fe80::2", 64}};
    wan0.gateway_v6 = "fd00:201::1";

    auto wan1 = make_iface("wan1", 4, platform::PlatformInterfaceType::Virtual,
                           true, true, "10.202.0.2", "10.202.0.1");
    wan1.ipv6_addrs = {{"fd00:202::2", 64}, {"fe80::202", 64}};
    wan1.gateway_v6 = "fe80::1";

    raw_plat->set_interfaces({wan0, wan1});

    auto cfg = std::make_shared<config::ConfigManager>();
    auto cmd = std::make_shared<FakeCommandRunner>();
    NetDiscoveryOptions opts{};
    opts.poll_interval_ms = 0;
    opts.detect_host_manager = false;

    NetDiscover disc(std::move(fake_plat), cfg, nullptr, nullptr, cmd, opts);
    ASSERT_TRUE(disc.start());

    // Move wan0 to a completely different subnet via refresh() with empty gw.
    auto wan0_moved = wan0;
    wan0_moved.ipv4_addrs = {{"10.99.0.2", 24}};
    wan0_moved.ipv6_addrs = {{"fd00:99::2", 64}, {"fe80::2", 64}};
    wan0_moved.gateway_v4.reset();
    wan0_moved.gateway_v6.reset();
    raw_plat->set_interfaces({wan0_moved, wan1});
    ASSERT_TRUE(disc.refresh().has_value());

    const auto d0_moved = disc.find_interface("wan0");
    ASSERT_TRUE(d0_moved.has_value());
    EXPECT_FALSE(d0_moved->platform_info.gateway_v4.has_value());
    EXPECT_FALSE(d0_moved->platform_info.gateway_v6.has_value());

    // Even if wan0 later gets 10.201.0.2/24 again without a gateway, the cleared
    // old cache entry must not resurrect.
    auto wan0_back = wan0;
    wan0_back.gateway_v4.reset();
    wan0_back.gateway_v6.reset();
    raw_plat->set_interfaces({wan0_back, wan1});
    ASSERT_TRUE(disc.refresh().has_value());
    const auto d0_back = disc.find_interface("wan0");
    ASSERT_TRUE(d0_back.has_value());
    EXPECT_FALSE(d0_back->platform_info.gateway_v4.has_value());
    EXPECT_FALSE(d0_back->platform_info.gateway_v6.has_value());

    // Move wan1 (which had a link-local fe80::1 gateway tied to fd00:202::/64)
    // to a different global IPv6 subnet via WatchCallback ev.info.
    auto wan1_moved = wan1;
    wan1_moved.ipv4_addrs = {{"10.99.1.2", 24}};
    wan1_moved.ipv6_addrs = {{"fd00:99:1::2", 64}, {"fe80::202", 64}};
    wan1_moved.gateway_v4.reset();
    wan1_moved.gateway_v6.reset();
    platform::NetworkChangeEvent ev{};
    ev.kind = platform::NetworkEventKind::AddressChanged;
    ev.native_id = "wan1";
    ev.ifindex = 4;
    ev.info = wan1_moved;
    raw_plat->emit(ev);

    const auto d1_moved = disc.find_interface("wan1");
    ASSERT_TRUE(d1_moved.has_value());
    EXPECT_FALSE(d1_moved->platform_info.gateway_v4.has_value());
    EXPECT_FALSE(d1_moved->platform_info.gateway_v6.has_value());

    disc.stop();
}

TEST(NetDiscoverTest, GatewayCacheLeavesNoGatewayInterfacesEmptyAndUpdatesExplicit) {
    auto fake_plat = std::make_unique<FakeNetDiscovery>();
    auto* raw_plat = fake_plat.get();

    auto nogw = make_iface("veth_nogw", 5,
                           platform::PlatformInterfaceType::Virtual, true, true,
                           "10.205.0.2", "");
    nogw.ipv6_addrs = {{"fd00:205::2", 64}};

    auto wan0 = make_iface("wan0", 3, platform::PlatformInterfaceType::Virtual,
                           true, true, "10.201.0.2", "10.201.0.1");
    wan0.ipv6_addrs = {{"fd00:201::2", 64}};
    wan0.gateway_v6 = "fd00:201::1";

    auto ppp0 = make_iface("ppp0", 6, platform::PlatformInterfaceType::Wwan,
                           true, true, "", "10.206.0.1");
    ppp0.ipv4_addrs = {{"10.206.0.2", 32}};

    raw_plat->set_interfaces({nogw, wan0, ppp0});

    auto cfg = std::make_shared<config::ConfigManager>();
    auto cmd = std::make_shared<FakeCommandRunner>();
    NetDiscoveryOptions opts{};
    opts.poll_interval_ms = 0;
    opts.detect_host_manager = false;

    NetDiscover disc(std::move(fake_plat), cfg, nullptr, nullptr, cmd, opts);
    ASSERT_TRUE(disc.start());

    // veth_nogw down->up keeps std::nullopt gateways.
    auto nogw_down = nogw;
    nogw_down.admin_up = false;
    nogw_down.carrier_up = false;
    raw_plat->set_interfaces({nogw_down, wan0, ppp0});
    ASSERT_TRUE(disc.refresh().has_value());
    raw_plat->set_interfaces({nogw, wan0, ppp0});
    ASSERT_TRUE(disc.refresh().has_value());

    const auto d_nogw = disc.find_interface("veth_nogw");
    ASSERT_TRUE(d_nogw.has_value());
    EXPECT_FALSE(d_nogw->platform_info.gateway_v4.has_value());
    EXPECT_FALSE(d_nogw->platform_info.gateway_v6.has_value());

    // Explicit new gateway updates the cache for wan0.
    auto wan0_new_gw = wan0;
    wan0_new_gw.gateway_v4 = "10.201.0.254";
    wan0_new_gw.gateway_v6 = "fd00:201::254";
    platform::NetworkChangeEvent gw_ev{};
    gw_ev.kind = platform::NetworkEventKind::RouteChanged;
    gw_ev.native_id = "wan0";
    gw_ev.ifindex = 3;
    gw_ev.info = wan0_new_gw;
    raw_plat->emit(gw_ev);

    auto wan0_empty_gw = wan0;
    wan0_empty_gw.gateway_v4.reset();
    wan0_empty_gw.gateway_v6.reset();
    platform::NetworkChangeEvent up_ev{};
    up_ev.kind = platform::NetworkEventKind::LinkUpdated;
    up_ev.native_id = "wan0";
    up_ev.ifindex = 3;
    up_ev.info = wan0_empty_gw;
    raw_plat->emit(up_ev);

    const auto d_wan0 = disc.find_interface("wan0");
    ASSERT_TRUE(d_wan0.has_value());
    EXPECT_EQ(d_wan0->platform_info.gateway_v4, "10.201.0.254");
    EXPECT_EQ(d_wan0->platform_info.gateway_v6, "fd00:201::254");

    // /32 point-to-point restores for exact same /32 addr and rejects changed /32.
    auto ppp0_same = ppp0;
    ppp0_same.gateway_v4.reset();
    raw_plat->set_interfaces({nogw, wan0_empty_gw, ppp0_same});
    ASSERT_TRUE(disc.refresh().has_value());
    auto d_ppp0 = disc.find_interface("ppp0");
    ASSERT_TRUE(d_ppp0.has_value());
    EXPECT_EQ(d_ppp0->platform_info.gateway_v4, "10.206.0.1");

    auto ppp0_diff = ppp0_same;
    ppp0_diff.ipv4_addrs = {{"10.206.0.99", 32}};
    raw_plat->set_interfaces({nogw, wan0_empty_gw, ppp0_diff});
    ASSERT_TRUE(disc.refresh().has_value());
    d_ppp0 = disc.find_interface("ppp0");
    ASSERT_TRUE(d_ppp0.has_value());
    EXPECT_FALSE(d_ppp0->platform_info.gateway_v4.has_value());

    // stop() clears cached gateways across discovery sessions.
    disc.stop();
    raw_plat->set_interfaces({wan0_empty_gw});
    ASSERT_TRUE(disc.start());
    const auto d_wan0_restarted = disc.find_interface("wan0");
    ASSERT_TRUE(d_wan0_restarted.has_value());
    EXPECT_FALSE(d_wan0_restarted->platform_info.gateway_v4.has_value());
    EXPECT_FALSE(d_wan0_restarted->platform_info.gateway_v6.has_value());

    disc.stop();
}

TEST(NetDiscoverTest, UnusableAddressesIneligibleUntilUsableWanAddressAdded) {
    config::InterfacePolicyConfig enabled_policy{};
    enabled_policy.enabled = true;

    // Bare UP virtual interface with no addresses (even with a gateway) is ineligible.
    auto veth0 = make_iface("veth0", 7, platform::PlatformInterfaceType::Virtual,
                            true, true, "", "10.201.0.1");
    veth0.gateway_v6 = "fd00:201::1";
    EXPECT_FALSE(is_interface_eligible_wan(veth0, enabled_policy));

    // Each unusable IPv6 address alone keeps the interface ineligible.
    const std::vector<std::string> unusable_v6 = {
        "fe80::1",
        "fe80::1%veth0",
        "::",
        "::1",
        "ff02::1",
    };
    for (const auto& addr : unusable_v6) {
        auto info = veth0;
        info.ipv6_addrs.push_back({addr, 64});
        EXPECT_FALSE(is_interface_eligible_wan(info, enabled_policy))
            << "Expected ineligible for IPv6 " << addr;
    }

    // Unspecified IPv4 alone is ineligible.
    {
        auto info = veth0;
        info.ipv4_addrs.push_back({"0.0.0.0", 24});
        EXPECT_FALSE(is_interface_eligible_wan(info, enabled_policy));
    }

    // All unusable addresses combined remain ineligible.
    auto veth0_unusable = veth0;
    veth0_unusable.ipv4_addrs.push_back({"0.0.0.0", 24});
    for (const auto& addr : unusable_v6) {
        veth0_unusable.ipv6_addrs.push_back({addr, 64});
    }
    EXPECT_FALSE(is_interface_eligible_wan(veth0_unusable, enabled_policy));

    // Adding a usable IPv6 or IPv4 address flips eligibility to true.
    {
        auto with_v6 = veth0_unusable;
        with_v6.ipv6_addrs.push_back({"fd00:201::2", 64});
        EXPECT_TRUE(is_interface_eligible_wan(with_v6, enabled_policy));
    }
    {
        auto with_v4 = veth0_unusable;
        with_v4.ipv4_addrs.push_back({"10.201.0.2", 24});
        EXPECT_TRUE(is_interface_eligible_wan(with_v4, enabled_policy));
    }

    // Verify NetDiscover snapshot tracks eligibility transitions across refresh().
    auto fake_plat = std::make_unique<FakeNetDiscovery>();
    auto* raw_plat = fake_plat.get();
    raw_plat->set_interfaces({veth0_unusable});

    auto cfg = std::make_shared<config::ConfigManager>();
    auto cmd = std::make_shared<FakeCommandRunner>();
    NetDiscoveryOptions opts{};
    opts.poll_interval_ms = 0;
    opts.detect_host_manager = false;

    NetDiscover disc(std::move(fake_plat), cfg, nullptr, nullptr, cmd, opts);
    ASSERT_TRUE(disc.start());

    auto assert_snap_eligible = [&](bool expected) {
        const auto snap = disc.snapshot();
        ASSERT_EQ(snap.size(), 1u);
        EXPECT_EQ(snap[0].platform_info.name, "veth0");
        EXPECT_EQ(snap[0].is_eligible_wan, expected);
        const auto found = disc.find_interface("veth0");
        ASSERT_TRUE(found.has_value());
        EXPECT_EQ(found->is_eligible_wan, expected);
    };

    assert_snap_eligible(false);

    auto veth0_with_v6 = veth0_unusable;
    veth0_with_v6.ipv6_addrs.push_back({"fd00:201::2", 64});
    raw_plat->set_interfaces({veth0_with_v6});
    ASSERT_TRUE(disc.refresh().has_value());
    assert_snap_eligible(true);

    raw_plat->set_interfaces({veth0_unusable});
    ASSERT_TRUE(disc.refresh().has_value());
    assert_snap_eligible(false);

    auto veth0_with_v4 = veth0_unusable;
    veth0_with_v4.ipv4_addrs.push_back({"10.201.0.2", 24});
    raw_plat->set_interfaces({veth0_with_v4});
    ASSERT_TRUE(disc.refresh().has_value());
    assert_snap_eligible(true);

    disc.stop();
}

#if defined(__linux__)
TEST(NetDiscoverLinuxLiveTest, EnumeratesRealKernelInterfaces) {
    auto cfg = std::make_shared<config::ConfigManager>();
    NetDiscoveryOptions opts{};
    opts.poll_interval_ms = 0;
    opts.include_loopback = true;
    opts.detect_host_manager = true;

    auto disc_res = NetDiscover::create(cfg, nullptr, nullptr, opts);
    ASSERT_TRUE(disc_res.has_value()) << disc_res.error().message;
    auto& disc = *disc_res.value();

    ASSERT_TRUE(disc.start());
    const auto lo = disc.find_interface("lo");
    ASSERT_TRUE(lo.has_value());
    EXPECT_EQ(lo->platform_info.type,
              platform::PlatformInterfaceType::Loopback);
    EXPECT_FALSE(lo->is_eligible_wan);
    disc.stop();
}
#endif

TEST(NetDiscoverTest, VirtualInterfaceRequiresGatewayOrExplicitPbrPolicy) {
    config::InterfacePolicyConfig enabled_policy{};
    enabled_policy.enabled = true;

    // Docker bridge / unmanaged veth with usable IPv4/IPv6 but no gateway is ineligible.
    auto docker_br = make_iface("br-0fe737d7d7f0", 12,
                                platform::PlatformInterfaceType::Virtual, true,
                                true, "172.18.0.1", "");
    EXPECT_FALSE(is_interface_eligible_wan(docker_br, enabled_policy));

    auto docker0 = make_iface("docker0", 13,
                              platform::PlatformInterfaceType::Virtual, true,
                              true, "172.17.0.1", "");
    docker0.ipv6_addrs.push_back({"fd00:17::1", 64});
    EXPECT_FALSE(is_interface_eligible_wan(docker0, enabled_policy));

    // Virtual interface with IPv4 gateway is eligible.
    auto veth_v4gw = docker_br;
    veth_v4gw.gateway_v4 = "172.18.0.254";
    EXPECT_TRUE(is_interface_eligible_wan(veth_v4gw, enabled_policy));

    // Virtual interface with IPv6 gateway is eligible.
    auto veth_v6gw = docker0;
    veth_v6gw.gateway_v6 = "fd00:17::254";
    EXPECT_TRUE(is_interface_eligible_wan(veth_v6gw, enabled_policy));

    // Virtual interface without gateway but with explicit table_id or fwmark is eligible.
    config::InterfacePolicyConfig with_table = enabled_policy;
    with_table.table_id = 1012u;
    EXPECT_TRUE(is_interface_eligible_wan(docker_br, with_table));

    config::InterfacePolicyConfig with_mark = enabled_policy;
    with_mark.fwmark = 0x100cu;
    EXPECT_TRUE(is_interface_eligible_wan(docker_br, with_mark));

    // Non-virtual interfaces (e.g. Ethernet) remain eligible even without a gateway.
    auto eth_nogw = make_iface("eth0", 2,
                               platform::PlatformInterfaceType::Ethernet, true,
                               true, "192.168.1.10", "");
    EXPECT_TRUE(is_interface_eligible_wan(eth_nogw, enabled_policy));
}

#if defined(__linux__)
struct ScopedTempNetifDir {
    std::filesystem::path root;
    ScopedTempNetifDir() {
        const auto unique =
            std::chrono::steady_clock::now().time_since_epoch().count();
        root = std::filesystem::temp_directory_path() /
               ("jumpup_nd_test_" + std::to_string(unique));
        std::filesystem::create_directories(root / "netif_links");
        std::filesystem::create_directories(root / "nm_devices");
    }
    ~ScopedTempNetifDir() {
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    }
};

void write_text_file(const std::filesystem::path& path,
                     const std::string& content) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    ASSERT_TRUE(out.is_open()) << path;
    out << content;
}

TEST(NetDiscoverTest,
     SystemdNetworkdInspectsAdminAndOperStateWithoutIfnameAndRespectsNetns) {
    ScopedTempNetifDir tmp;
    // Real systemd-networkd /run/systemd/netif/links/<ifindex> files do not
    // include IFNAME; managed links report ADMIN_STATE=configured/configuring,
    // while unmanaged links report ADMIN_STATE=unmanaged.
    write_text_file(
        tmp.root / "netif_links" / "367",
        "# This is private data. Do not parse.\n"
        "ADMIN_STATE=configured\n"
        "OPER_STATE=routable\n"
        "CARRIER_STATE=carrier\n");
    write_text_file(
        tmp.root / "netif_links" / "3",
        "# This is private data. Do not parse.\n"
        "ADMIN_STATE=unmanaged\n"
        "OPER_STATE=routable\n");
    write_text_file(
        tmp.root / "nm_devices" / "3",
        "managed=true\n"
        "dhcp4.ip_address=192.168.1.5\n");

    // 1. Both NetworkManager + systemd-networkd active in same netns:
    //    ju-sd0 (367) is managed by networkd; wlan0 (3) is managed by NM only.
    {
        auto fake_plat = std::make_unique<FakeNetDiscovery>();
        auto sd_iface = make_iface("ju-sd0", 367,
                                   platform::PlatformInterfaceType::Ethernet,
                                   true, true, "10.222.0.1", "");
        auto nm_iface = make_iface("wlan0", 3,
                                   platform::PlatformInterfaceType::Wifi, true,
                                   true, "192.168.1.5", "192.168.1.1");
        fake_plat->set_interfaces({sd_iface, nm_iface});

        auto cmd = std::make_shared<FakeCommandRunner>();
        cmd->nm_output = {0, "active\n", ""};
        cmd->networkd_output = {0, "active\n", ""};
        cmd->networkctl_output = {0, "", ""};

        auto cfg = std::make_shared<config::ConfigManager>();
        NetDiscoveryOptions opts{};
        opts.poll_interval_ms = 0;
        opts.detect_host_manager = true;
        opts.run_initial_refresh_on_start = false;
        opts.systemd_netif_links_dir = (tmp.root / "netif_links").string();
        opts.nm_devices_dir = (tmp.root / "nm_devices").string();

        NetDiscover disc(std::move(fake_plat), cfg, nullptr, nullptr, cmd,
                         opts);
        auto snap_res = disc.refresh();
        ASSERT_TRUE(snap_res.has_value());
        EXPECT_EQ(disc.host_manager(), NetworkBackendManager::Both);

        const auto sd = disc.find_interface("ju-sd0");
        ASSERT_TRUE(sd.has_value());
        EXPECT_TRUE(sd->manager_info.managed_by_networkd);
        EXPECT_FALSE(sd->manager_info.managed_by_nm);
        EXPECT_EQ(sd->manager_info.state_detail, "routable");

        const auto nm = disc.find_interface("wlan0");
        ASSERT_TRUE(nm.has_value());
        EXPECT_FALSE(nm->manager_info.managed_by_networkd);
        EXPECT_TRUE(nm->manager_info.managed_by_nm);
        EXPECT_EQ(nm->manager_info.state_detail, "managed");
    }

    // 2. Different network namespace: networkctl status fails -> host netif
    //    files must not mislabel netns interfaces with identical ifindex.
    {
        auto fake_plat = std::make_unique<FakeNetDiscovery>();
        fake_plat->set_interfaces({make_iface(
            "wan0", 367, platform::PlatformInterfaceType::Ethernet, true, true,
            "10.201.0.2", "10.201.0.1")});

        auto cmd = std::make_shared<FakeCommandRunner>();
        cmd->nm_output = {1, "inactive\n", ""};
        cmd->networkd_output = {0, "active\n", ""};
        cmd->networkctl_output = {
            1,
            "",
            "networkctl must be invoked in same network namespace as "
            "systemd-networkd.service.\n"};

        auto cfg = std::make_shared<config::ConfigManager>();
        NetDiscoveryOptions opts{};
        opts.poll_interval_ms = 0;
        opts.detect_host_manager = true;
        opts.run_initial_refresh_on_start = false;
        opts.systemd_netif_links_dir = (tmp.root / "netif_links").string();
        opts.nm_devices_dir = (tmp.root / "nm_devices").string();

        NetDiscover disc(std::move(fake_plat), cfg, nullptr, nullptr, cmd,
                         opts);
        auto snap_res = disc.refresh();
        ASSERT_TRUE(snap_res.has_value());
        EXPECT_EQ(disc.host_manager(), NetworkBackendManager::SystemdNetworkd);

        const auto wan = disc.find_interface("wan0");
        ASSERT_TRUE(wan.has_value());
        EXPECT_FALSE(wan->manager_info.managed_by_networkd);
        EXPECT_EQ(wan->manager_info.state_detail, "unmanaged");
    }
}
#endif

}  // namespace
