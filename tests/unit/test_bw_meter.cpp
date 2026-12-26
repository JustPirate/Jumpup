#include "jumpup/bw_meter/bw_meter.hpp"

#include "jumpup/config/config_manager.hpp"
#include "jumpup/diag/alerts.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace jumpup;
using namespace jumpup::bw_meter;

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
            std::errc::no_such_device, "interface not found");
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

platform::InterfaceCounters make_cnt(
    std::string id,
    uint32_t ifindex,
    uint64_t rx_bytes,
    uint64_t tx_bytes,
    std::chrono::steady_clock::time_point ts) {
    platform::InterfaceCounters c{};
    c.native_id = std::move(id);
    c.ifindex = ifindex;
    c.rx_bytes = rx_bytes;
    c.tx_bytes = tx_bytes;
    c.timestamp = ts;
    return c;
}

TEST(BwMeterTest, CounterDeltaWrapAndResetWithoutUnderflow) {
    EXPECT_EQ(compute_counter_delta(1000, 2500, 0.5), 1500u);
    // Genuine 32-bit wraparound
    EXPECT_EQ(compute_counter_delta(0xFFFFFF00ULL, 0x100ULL, 0.5), 512u);
    // 64-bit reset -> 0 (no underflow)
    EXPECT_EQ(compute_counter_delta(0x100000500ULL, 100ULL, 0.5), 0u);
    // Sub-32-bit driver reset -> 0 (not misclassified as 32-bit wrap)
    EXPECT_EQ(compute_counter_delta(5000000ULL, 100ULL, 0.5), 0u);

    auto counters = std::make_shared<FakeBwCounters>();
    auto cfg = std::make_shared<config::ConfigManager>();
    BwMeter meter(counters, cfg);

    const auto t0 = std::chrono::steady_clock::now();
    counters->set_counters({make_cnt("wan0", 3, 10'000'000ULL, 1'000'000ULL, t0)});
    ASSERT_TRUE(meter.sample_once());

    // Simulate interface delete + recreate (ifindex 3 -> 7, counters reset to 0)
    const auto t1 = t0 + std::chrono::milliseconds(500);
    counters->set_counters({make_cnt("wan0", 7, 500ULL, 100ULL, t1)});
    const auto s1 = meter.sample_once();
    ASSERT_TRUE(s1);
    const auto wan0 = meter.interface_snapshot("wan0");
    ASSERT_TRUE(wan0.has_value());
    EXPECT_EQ(wan0->ifindex, 7u);
    EXPECT_GE(wan0->rx_bps, 0.0);
    EXPECT_LT(wan0->rx_bps, 1.0e12);
    EXPECT_EQ(wan0->rx_bps, 0.0);

    // Zero/tiny dt guard must not divide by zero
    const auto t_tiny = t1 + std::chrono::microseconds(100);
    counters->set_counters({make_cnt("wan0", 7, 250'500ULL, 100ULL, t_tiny)});
    ASSERT_TRUE(meter.sample_once());
    EXPECT_EQ(meter.interface_snapshot("wan0")->rx_bps, 0.0);
}

TEST(BwMeterTest, GoodputSeparationCapacityCalibrationAndIdlePreservation) {
    config::JumpUpConfig cfg_data{};
    cfg_data.scheduler.initial_capacity_mbps = 10.0;
    cfg_data.scheduler.ewma_alpha = 0.5;

    auto cfg = std::make_shared<config::ConfigManager>(cfg_data);
    auto counters = std::make_shared<FakeBwCounters>();
    BwMeter meter(counters, cfg);

    const auto t0 = std::chrono::steady_clock::now();
    counters->set_counters({make_cnt("wan0", 3, 0, 0, t0)});
    ASSERT_TRUE(meter.sample_once());

    auto snap = meter.interface_snapshot("wan0");
    ASSERT_TRUE(snap.has_value());
    EXPECT_DOUBLE_EQ(snap->ewma_dl_capacity_mbps, 10.0);

    // 1 second interval: total kernel RX = 5 MB (40 Mbps), torrent RX = 3 MB (24 Mbps),
    // background OS RX = 2 MB (16 Mbps). Total TX = 1 MB (8 Mbps), torrent TX = 0.
    meter.record_torrent_bytes("wan0", 3'000'000ULL, 0ULL);
    const auto t1 = t0 + std::chrono::seconds(1);
    counters->set_counters(
        {make_cnt("wan0", 3, 5'000'000ULL, 1'000'000ULL, t1)});
    ASSERT_TRUE(meter.sample_once());

    snap = meter.interface_snapshot("wan0");
    ASSERT_TRUE(snap.has_value());
    EXPECT_NEAR(snap->rx_bps, 40.0e6, 1.0);
    EXPECT_NEAR(snap->torrent_rx_bps, 24.0e6, 1.0);
    EXPECT_NEAR(snap->background_rx_bps, 16.0e6, 1.0);
    EXPECT_EQ(snap->torrent_rx_bytes, 3'000'000ULL);
    // EWMA DL capacity: 0.5 * 40 + 0.5 * 10 = 25 Mbps
    EXPECT_NEAR(snap->ewma_dl_capacity_mbps, 25.0, 1e-6);
    // Available DL: 25 - 16 = 9 Mbps
    EXPECT_NEAR(snap->available_dl_mbps, 9.0, 1e-6);
    // EWMA UL capacity: 0.5 * 8 + 0.5 * 10 = 9 Mbps; ul_utilization = min(1, 8/9)
    EXPECT_NEAR(snap->ewma_ul_capacity_mbps, 9.0, 1e-6);
    EXPECT_NEAR(snap->ul_utilization, 8.0 / 9.0, 1e-6);

    // Idle interval must preserve learned EWMA capacity (not decay to 0!)
    const auto t2 = t1 + std::chrono::seconds(1);
    counters->set_counters(
        {make_cnt("wan0", 3, 5'000'000ULL, 1'000'000ULL, t2)});
    ASSERT_TRUE(meter.sample_once());
    snap = meter.interface_snapshot("wan0");
    ASSERT_TRUE(snap.has_value());
    EXPECT_DOUBLE_EQ(snap->rx_bps, 0.0);
    EXPECT_NEAR(snap->ewma_dl_capacity_mbps, 25.0, 1e-6);
    EXPECT_NEAR(snap->available_dl_mbps, 25.0, 1e-6);
    EXPECT_DOUBLE_EQ(snap->ul_utilization, 0.0);
}

TEST(BwMeterTest, MeteredQuotaAlertAndReset) {
    config::JumpUpConfig cfg_data{};
    cfg_data.interfaces["wwan0"].is_metered = true;
    cfg_data.interfaces["wwan0"].metered_limit_bytes = 1000;

    auto cfg = std::make_shared<config::ConfigManager>(cfg_data);
    auto counters = std::make_shared<FakeBwCounters>();
    diag::AlertRingBuffer alerts(32);
    BwMeter meter(counters, cfg, nullptr, &alerts);

    const auto t0 = std::chrono::steady_clock::now();
    counters->set_counters({make_cnt("wwan0", 5, 0, 0, t0)});
    ASSERT_TRUE(meter.sample_once());
    EXPECT_FALSE(meter.interface_snapshot("wwan0")->metered_cap_reached);

    const auto t1 = t0 + std::chrono::seconds(1);
    counters->set_counters({make_cnt("wwan0", 5, 700, 400, t1)});
    ASSERT_TRUE(meter.sample_once());

    auto snap = meter.interface_snapshot("wwan0");
    ASSERT_TRUE(snap.has_value());
    EXPECT_EQ(snap->metered_bytes_used, 1100u);
    EXPECT_TRUE(snap->metered_cap_reached);
    EXPECT_EQ(alerts.size(), 1u);

    // Subsequent sample must not spam duplicate cap alert
    const auto t2 = t1 + std::chrono::seconds(1);
    counters->set_counters({make_cnt("wwan0", 5, 900, 500, t2)});
    ASSERT_TRUE(meter.sample_once());
    EXPECT_EQ(alerts.size(), 1u);

    meter.reset_metered_usage("wwan0");
    snap = meter.interface_snapshot("wwan0");
    EXPECT_EQ(snap->metered_bytes_used, 0u);
    EXPECT_FALSE(snap->metered_cap_reached);
}

TEST(BwMeterTest, ConcurrentSamplingTorrentRecordingAndConfigUpdates) {
    auto cfg = std::make_shared<config::ConfigManager>();
    auto counters = std::make_shared<FakeBwCounters>();
    const auto base = std::chrono::steady_clock::now();
    counters->set_counters({make_cnt("wan0", 3, 1000, 1000, base)});

    BwMeterOptions opts{};
    opts.sample_interval_ms = 20;
    BwMeter meter(counters, cfg, nullptr, nullptr, opts);
    ASSERT_TRUE(meter.start());

    std::atomic<bool> stop_flag{false};
    std::thread recorder([&]() {
        while (!stop_flag.load(std::memory_order_acquire)) {
            meter.record_torrent_bytes("wan0", 4096, 1024);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    });

    std::thread updater([&]() {
        uint64_t bytes = 2000;
        for (int i = 0; i < 15; ++i) {
            bytes += 50000;
            counters->set_counters({make_cnt(
                "wan0", 3, bytes, bytes / 2, std::chrono::steady_clock::now())});
            config::InterfacePolicyPatch p{};
            p.is_metered = (i % 2 == 0);
            p.metered_limit_bytes = 10'000'000ULL;
            (void)cfg->update_interface_policy("wan0", p);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        stop_flag.store(true, std::memory_order_release);
    });

    updater.join();
    recorder.join();
    meter.stop();

    const auto snap = meter.interface_snapshot("wan0");
    ASSERT_TRUE(snap.has_value());
    EXPECT_GT(snap->torrent_rx_bytes, 0u);
}

#if defined(__linux__)
TEST(BwMeterLinuxLiveTest, ReadsKernelCountersWithoutError) {
    auto cfg = std::make_shared<config::ConfigManager>();
    BwMeterOptions opts{};
    opts.include_loopback = true;
    auto meter_res = BwMeter::create(cfg, nullptr, nullptr, opts);
    ASSERT_TRUE(meter_res.has_value()) << meter_res.error().message;
    auto& meter = *meter_res.value();

    const auto snap_res = meter.sample_once();
    ASSERT_TRUE(snap_res.has_value()) << snap_res.error().message;
    const auto lo = meter.interface_snapshot("lo");
    ASSERT_TRUE(lo.has_value());
    EXPECT_EQ(lo->ifname, "lo");
}
#endif

TEST(BwMeterTest, SkipsExcludedLoopbackAndUntrackedCountersWhenKnownInterfacesSet) {
    auto cfg = std::make_shared<config::ConfigManager>();
    auto counters = std::make_shared<FakeBwCounters>();
    BwMeterOptions opts{};
    opts.include_loopback = false;
    BwMeter meter(counters, cfg, nullptr, nullptr, opts);

    platform::PlatformInterfaceInfo wan0{};
    wan0.native_id = "{WIN-WAN-GUID}";
    wan0.name = "Ethernet";
    wan0.ifindex = 3;
    wan0.type = platform::PlatformInterfaceType::Ethernet;

    platform::PlatformInterfaceInfo win_lo{};
    win_lo.native_id = "{WIN-LOOPBACK-GUID}";
    win_lo.name = "Loopback Pseudo-Interface 1";
    win_lo.ifindex = 1;
    win_lo.type = platform::PlatformInterfaceType::Loopback;

    meter.on_interfaces_updated({wan0, win_lo});

    const auto t0 = std::chrono::steady_clock::now();
    counters->set_counters({
        make_cnt("{WIN-WAN-GUID}", 3, 1000, 500, t0),
        make_cnt("{WIN-LOOPBACK-GUID}", 1, 9000, 9000, t0),
        make_cnt("{EXCLUDED-GUID}", 9, 4000, 4000, t0),
    });
    const auto snap = meter.sample_once();
    ASSERT_TRUE(snap.has_value()) << snap.error().message;
    ASSERT_EQ(snap.value().size(), 1u);
    EXPECT_EQ(snap.value()[0].native_id, "{WIN-WAN-GUID}");
    EXPECT_EQ(snap.value()[0].ifname, "Ethernet");
    EXPECT_FALSE(meter.interface_snapshot("{WIN-LOOPBACK-GUID}").has_value());
    EXPECT_FALSE(meter.interface_snapshot("{EXCLUDED-GUID}").has_value());
}

}  // namespace
