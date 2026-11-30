#include "jumpup/net_discover/net_discover.hpp"

#include "jumpup/config/config_manager.hpp"
#include "jumpup/diag/alerts.hpp"
#include "jumpup/diag/diagnostics.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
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

}  // namespace
