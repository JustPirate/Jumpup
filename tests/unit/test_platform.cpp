#include "jumpup/common/types.hpp"
#include "jumpup/platform/interfaces.hpp"
#include "jumpup/platform/platform.hpp"
#include "jumpup/platform/types.hpp"

#ifdef __linux__
#include "jumpup/route/route_manager.hpp"
#include "platform/linux/linux_internal.hpp"
#endif

#include <gtest/gtest.h>

#if !defined(_WIN32)
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#ifdef __linux__
#include <charconv>
#include <filesystem>
#include <fstream>
#include <linux/if.h>
#include <linux/rtnetlink.h>
#include <sys/wait.h>
#endif

namespace {

using namespace jumpup::common;
using namespace jumpup::platform;

#if !defined(_WIN32)
struct FdCloser {
    int fd = -1;
    explicit FdCloser(int f = -1) noexcept : fd(f) {}
    ~FdCloser() {
        if (fd >= 0) {
            ::close(fd);
        }
    }
    FdCloser(const FdCloser&) = delete;
    FdCloser& operator=(const FdCloser&) = delete;
};

#ifdef __linux__
bool linux_can_set_so_mark() noexcept {
    // On Linux >= 5.17, either CAP_NET_ADMIN (12) or CAP_NET_RAW (13) permits
    // setsockopt(SO_MARK) (for example, inside default root Docker containers).
    std::ifstream status("/proc/self/status");
    if (status.is_open()) {
        std::string line;
        while (std::getline(status, line)) {
            if (line.rfind("CapEff:", 0) == 0) {
                std::string_view sv(line);
                sv.remove_prefix(7);
                while (!sv.empty() &&
                       (sv.front() == ' ' || sv.front() == '\t')) {
                    sv.remove_prefix(1);
                }
                while (!sv.empty() &&
                       (sv.back() == ' ' || sv.back() == '\t' ||
                        sv.back() == '\r')) {
                    sv.remove_suffix(1);
                }
                uint64_t cap_eff = 0;
                const auto [ptr, ec] = std::from_chars(
                    sv.data(), sv.data() + sv.size(), cap_eff, 16);
                if (ec == std::errc{} && ptr == sv.data() + sv.size()) {
                    constexpr uint64_t kCapNetAdminBit = (uint64_t{1} << 12);
                    constexpr uint64_t kCapNetRawBit = (uint64_t{1} << 13);
                    return (cap_eff & (kCapNetAdminBit | kCapNetRawBit)) != 0;
                }
                break;
            }
        }
    }
    return ::geteuid() == 0;
}
#endif

inline int create_cloexec_socket(int domain, int type, int protocol) noexcept {
#if defined(SOCK_CLOEXEC)
    return ::socket(domain, type | SOCK_CLOEXEC, protocol);
#else
    const int fd = ::socket(domain, type, protocol);
    if (fd >= 0) {
        const int flags = ::fcntl(fd, F_GETFD, 0);
        if (flags >= 0) {
            (void)::fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
        }
    }
    return fd;
#endif
}
#endif

// -----------------------------------------------------------------------------
// 1. PlatformTypesTest
// -----------------------------------------------------------------------------

TEST(PlatformTypesTest, EnumToStringAndDefaultStructs) {
    EXPECT_EQ(to_string(PlatformOs::Linux), "linux");
    EXPECT_EQ(to_string(PlatformOs::Windows), "windows");
    EXPECT_EQ(to_string(PlatformOs::MacOs), "macos");
    EXPECT_EQ(to_string(PlatformOs::Unknown), "unknown");
    EXPECT_EQ(to_string(static_cast<PlatformOs>(99)), "unknown");

#if defined(__linux__)
    EXPECT_EQ(current_platform_os(), PlatformOs::Linux);
#elif defined(_WIN32)
    EXPECT_EQ(current_platform_os(), PlatformOs::Windows);
#elif defined(__APPLE__)
    EXPECT_EQ(current_platform_os(), PlatformOs::MacOs);
#endif

    EXPECT_EQ(to_string(PlatformInterfaceType::Ethernet), "Ethernet");
    EXPECT_EQ(to_string(PlatformInterfaceType::Wifi), "Wifi");
    EXPECT_EQ(to_string(PlatformInterfaceType::UsbTether), "UsbTether");
    EXPECT_EQ(to_string(PlatformInterfaceType::Wwan), "Wwan");
    EXPECT_EQ(to_string(PlatformInterfaceType::Virtual), "Virtual");
    EXPECT_EQ(to_string(PlatformInterfaceType::Loopback), "Loopback");
    EXPECT_EQ(to_string(PlatformInterfaceType::Unknown), "Unknown");
    EXPECT_EQ(to_string(static_cast<PlatformInterfaceType>(99)), "Unknown");

    EXPECT_EQ(to_string(AddressFamily::Any), "Any");
    EXPECT_EQ(to_string(AddressFamily::IPv4), "IPv4");
    EXPECT_EQ(to_string(AddressFamily::IPv6), "IPv6");
    EXPECT_EQ(to_string(static_cast<AddressFamily>(99)), "Any");

    EXPECT_EQ(to_string(NetworkEventKind::LinkAdded), "LinkAdded");
    EXPECT_EQ(to_string(NetworkEventKind::LinkUpdated), "LinkUpdated");
    EXPECT_EQ(to_string(NetworkEventKind::LinkRemoved), "LinkRemoved");
    EXPECT_EQ(to_string(NetworkEventKind::AddressChanged), "AddressChanged");
    EXPECT_EQ(to_string(NetworkEventKind::RouteChanged), "RouteChanged");
    EXPECT_EQ(to_string(NetworkEventKind::Resync), "Resync");
    EXPECT_EQ(to_string(static_cast<NetworkEventKind>(99)), "Resync");

    EXPECT_EQ(to_string(ProbeProtocol::TcpConnect), "TcpConnect");
    EXPECT_EQ(to_string(ProbeProtocol::HttpHead), "HttpHead");
    EXPECT_EQ(to_string(ProbeProtocol::HttpGet), "HttpGet");
    EXPECT_EQ(to_string(ProbeProtocol::DnsUdp), "DnsUdp");
    EXPECT_EQ(to_string(ProbeProtocol::IcmpEcho), "IcmpEcho");
    EXPECT_EQ(to_string(static_cast<ProbeProtocol>(99)), "TcpConnect");

    const PlatformInterfaceInfo info1{};
    const PlatformInterfaceInfo info2{};
    EXPECT_EQ(info1, info2);
    EXPECT_EQ(info1.type, PlatformInterfaceType::Unknown);
    EXPECT_FALSE(info1.admin_up);
    EXPECT_FALSE(info1.carrier_up);

    const ProbeTarget pt1{};
    const ProbeTarget pt2{};
    EXPECT_EQ(pt1, pt2);
    EXPECT_EQ(pt1.protocol, ProbeProtocol::TcpConnect);
    EXPECT_EQ(pt1.path, "/");
    EXPECT_EQ(pt1.dns_qname, "example.com");

    EXPECT_EQ(InterfaceCounters{}, InterfaceCounters{});
    EXPECT_EQ(WanRouteSpec{}, WanRouteSpec{});
    EXPECT_EQ(AntileakPolicy{}, AntileakPolicy{});
    EXPECT_EQ(PlatformCapabilities{}, PlatformCapabilities{});
}

// -----------------------------------------------------------------------------
// 2. PlatformNativeIdTest
// -----------------------------------------------------------------------------

TEST(PlatformNativeIdTest, ValidatesPosixIfnamesAndWindowsGuids) {
    for (const std::string_view ok_id :
         {"lo", "wlan0", "eth0.100", "br-0fe7", "veth_jumpup_123"}) {
        EXPECT_TRUE(is_valid_native_id(ok_id, PlatformOs::Linux)) << ok_id;
        EXPECT_TRUE(validate_native_id(ok_id, PlatformOs::MacOs).has_value())
            << ok_id;
        EXPECT_TRUE(is_valid_native_id(ok_id, PlatformOs::Unknown)) << ok_id;
        EXPECT_FALSE(is_valid_native_id(ok_id, PlatformOs::Windows)) << ok_id;
    }

    const std::string_view bad_posix[] = {
        "",        "1234567890123456", ".",      "..",
        "../lo",   "eth0/1",           "eth 0",  "eth;id",
        "eth\\0",  "\x01",             "\x7f"};
    for (const std::string_view bad_id : bad_posix) {
        EXPECT_FALSE(is_valid_native_id(bad_id, PlatformOs::Linux));
        const auto res = validate_native_id(bad_id, PlatformOs::Linux);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error().err_no, EINVAL);
    }

    const std::string_view good_guid =
        "{12345678-1234-1234-1234-1234567890AB}";
    EXPECT_TRUE(is_valid_native_id(good_guid, PlatformOs::Windows));
    EXPECT_TRUE(is_valid_native_id(good_guid, PlatformOs::Unknown));
    EXPECT_FALSE(is_valid_native_id(good_guid, PlatformOs::Linux));

    for (const std::string_view bad_guid :
         {"12345678-1234-1234-1234-1234567890AB",
          "{12345678-1234-1234-1234-1234567890A}",
          "{12345678_1234-1234-1234-1234567890AB}",
          "{GGGGGGGG-1234-1234-1234-1234567890AB}",
          "{12345678-1234-1234-1234-1234567890ABC}"}) {
        EXPECT_FALSE(is_valid_native_id(bad_guid, PlatformOs::Windows))
            << bad_guid;
    }

    // Interface policy keys accept strict native_ids plus sanitized OS display names.
    for (const std::string_view ok_policy_key :
         std::initializer_list<std::string_view>{
             "lo",
             "wlan0",
             "en0",
             "Wi-Fi",
             good_guid,
             "Ethernet 2",
             "Local Area Connection* 10",
             "USB 10/100/1000 LAN",
             "vEthernet (Default Switch)"}) {
        EXPECT_TRUE(is_valid_interface_policy_key(ok_policy_key))
            << ok_policy_key;
        EXPECT_TRUE(validate_interface_policy_key(ok_policy_key).has_value())
            << ok_policy_key;
    }

    for (const std::string_view bad_policy_key :
         {"",
          "   ",
          "../bad",
          "eth0;drop",
          "1234567890123456",
          "averylongifname123",
          "/Ethernet 2",
          "Ethernet\\2",
          "Ethernet..2",
          "Ethernet\x01 2",
          "Ethernet\x7f 2"}) {
        EXPECT_FALSE(is_valid_interface_policy_key(bad_policy_key))
            << bad_policy_key;
        const auto res = validate_interface_policy_key(bad_policy_key);
        ASSERT_FALSE(res.has_value()) << bad_policy_key;
        EXPECT_EQ(res.error().err_no, EINVAL) << bad_policy_key;
    }
}

// -----------------------------------------------------------------------------
// 3. PlatformLinuxClassifyTest
// -----------------------------------------------------------------------------

TEST(PlatformLinuxClassifyTest, ClassifiesSysfsPropsAndParsesU64) {
    {
        LinuxInterfaceSysfsProps p{};
        p.ifname = "lo";
        p.arp_type = 772;
        EXPECT_EQ(classify_linux_interface_props(p),
                  PlatformInterfaceType::Loopback);
    }
    {
        LinuxInterfaceSysfsProps p{};
        p.ifname = "wlan0";
        p.has_wireless_dir = true;
        EXPECT_EQ(classify_linux_interface_props(p),
                  PlatformInterfaceType::Wifi);
    }
    {
        // USB Wi-Fi dongle must classify as Wifi, not UsbTether
        LinuxInterfaceSysfsProps p{};
        p.ifname = "wlx001122334455";
        p.devtype = "wlan";
        p.subsystem = "usb";
        EXPECT_EQ(classify_linux_interface_props(p),
                  PlatformInterfaceType::Wifi);
    }
    {
        LinuxInterfaceSysfsProps p{};
        p.ifname = "wwan0";
        p.driver = "qmi_wwan";
        EXPECT_EQ(classify_linux_interface_props(p),
                  PlatformInterfaceType::Wwan);
        p.driver = "cdc_mbim";
        EXPECT_EQ(classify_linux_interface_props(p),
                  PlatformInterfaceType::Wwan);
        p.driver = "";
        p.arp_type = 519;
        EXPECT_EQ(classify_linux_interface_props(p),
                  PlatformInterfaceType::Wwan);
    }
    {
        LinuxInterfaceSysfsProps p{};
        p.ifname = "usb0";
        p.driver = "rndis_host";
        EXPECT_EQ(classify_linux_interface_props(p),
                  PlatformInterfaceType::UsbTether);
        p.driver = "ipheth";
        EXPECT_EQ(classify_linux_interface_props(p),
                  PlatformInterfaceType::UsbTether);
        p.driver = "";
        EXPECT_EQ(classify_linux_interface_props(p),
                  PlatformInterfaceType::UsbTether);
    }
    {
        // USB-to-Ethernet adapter classifies as Ethernet
        LinuxInterfaceSysfsProps p{};
        p.ifname = "enx00e04c680001";
        p.subsystem = "usb";
        p.driver = "r8152";
        p.arp_type = 1;
        EXPECT_EQ(classify_linux_interface_props(p),
                  PlatformInterfaceType::Ethernet);
    }
    {
        LinuxInterfaceSysfsProps p{};
        p.ifname = "docker0";
        p.is_bridge = true;
        EXPECT_EQ(classify_linux_interface_props(p),
                  PlatformInterfaceType::Virtual);

        LinuxInterfaceSysfsProps tun{};
        tun.ifname = "wg0";
        tun.is_tun_tap = true;
        EXPECT_EQ(classify_linux_interface_props(tun),
                  PlatformInterfaceType::Virtual);

        LinuxInterfaceSysfsProps veth{};
        veth.ifname = "veth1";
        veth.driver = "veth";
        EXPECT_EQ(classify_linux_interface_props(veth),
                  PlatformInterfaceType::Virtual);

        LinuxInterfaceSysfsProps none_arp{};
        none_arp.ifname = "custom0";
        none_arp.arp_type = 65534;
        EXPECT_EQ(classify_linux_interface_props(none_arp),
                  PlatformInterfaceType::Virtual);
    }
    {
        LinuxInterfaceSysfsProps p{};
        p.ifname = "eth0";
        p.arp_type = 1;
        EXPECT_EQ(classify_linux_interface_props(p),
                  PlatformInterfaceType::Ethernet);
    }
    {
        LinuxInterfaceSysfsProps p{};
        p.ifname = "mystery0";
        p.arp_type = 0;
        EXPECT_EQ(classify_linux_interface_props(p),
                  PlatformInterfaceType::Unknown);
    }

    EXPECT_EQ(parse_sysfs_u64("0\n").value(), 0u);
    EXPECT_EQ(parse_sysfs_u64("  123456789\r\n").value(), 123456789u);
    EXPECT_EQ(parse_sysfs_u64("18446744073709551615").value(),
              std::numeric_limits<uint64_t>::max());
    EXPECT_FALSE(parse_sysfs_u64("").has_value());
    EXPECT_FALSE(parse_sysfs_u64("   \n").has_value());
    EXPECT_FALSE(parse_sysfs_u64("-1").has_value());
    EXPECT_FALSE(parse_sysfs_u64("18446744073709551616").has_value());
    EXPECT_FALSE(parse_sysfs_u64("12abc").has_value());
}

// -----------------------------------------------------------------------------
// 4. PlatformCapabilitiesAndFactoriesTest
// -----------------------------------------------------------------------------

TEST(PlatformCapabilitiesAndFactoriesTest, CoreFactoriesAndCapabilitiesMatch) {
    const auto caps = platform_capabilities();
    auto binder_res = create_socket_binder();
    ASSERT_TRUE(binder_res.has_value()) << binder_res.error().message;
    ASSERT_NE(binder_res.value(), nullptr);
    EXPECT_EQ(caps, binder_res.value()->capabilities());

#ifdef __linux__
    EXPECT_EQ(caps.os, PlatformOs::Linux);
    EXPECT_EQ(caps.os_name, "linux");
    EXPECT_TRUE(caps.pbr_supported);
    EXPECT_TRUE(caps.antileak_supported);
    EXPECT_TRUE(caps.fwmark_supported);
    EXPECT_TRUE(caps.per_connect_hook_supported);
    EXPECT_TRUE(caps.socket_bind_supported);
    EXPECT_TRUE(caps.requires_elevation_for_routes);
    EXPECT_TRUE(caps.requires_elevation_for_antileak);
#elif defined(_WIN32)
    EXPECT_EQ(caps.os, PlatformOs::Windows);
    EXPECT_EQ(caps.os_name, "windows");
    EXPECT_FALSE(caps.pbr_supported);
    EXPECT_TRUE(caps.antileak_supported);
    EXPECT_FALSE(caps.fwmark_supported);
    EXPECT_FALSE(caps.per_connect_hook_supported);
    EXPECT_TRUE(caps.socket_bind_supported);
#elif defined(__APPLE__)
    EXPECT_EQ(caps.os, PlatformOs::MacOs);
    EXPECT_EQ(caps.os_name, "macos");
    EXPECT_FALSE(caps.pbr_supported);
    EXPECT_TRUE(caps.antileak_supported);
    EXPECT_FALSE(caps.fwmark_supported);
    EXPECT_FALSE(caps.per_connect_hook_supported);
    EXPECT_TRUE(caps.socket_bind_supported);
#endif

    auto disc_res = create_net_discovery();
    ASSERT_TRUE(disc_res.has_value()) << disc_res.error().message;
    EXPECT_NE(disc_res.value(), nullptr);

    auto probe_res = create_probe_transport();
    ASSERT_TRUE(probe_res.has_value()) << probe_res.error().message;
    EXPECT_NE(probe_res.value(), nullptr);

    auto bw_res = create_bw_counters();
    ASSERT_TRUE(bw_res.has_value()) << bw_res.error().message;
    EXPECT_NE(bw_res.value(), nullptr);
}

// -----------------------------------------------------------------------------
// 5. PlatformNetDiscoveryTest
// -----------------------------------------------------------------------------

TEST(PlatformNetDiscoveryTest, EnumeratesLoopbackAndManagesWatchLifecycle) {
    auto disc_res = create_net_discovery();
    ASSERT_TRUE(disc_res.has_value()) << disc_res.error().message;
    auto& disc = *disc_res.value();

    const auto ifaces_res = disc.enumerate_interfaces();
    ASSERT_TRUE(ifaces_res.has_value()) << ifaces_res.error().message;
    const auto& ifaces = ifaces_res.value();
    ASSERT_FALSE(ifaces.empty());

    const auto lo_it = std::find_if(ifaces.begin(), ifaces.end(),
                                    [](const PlatformInterfaceInfo& info) {
#if defined(__linux__)
                                        return info.native_id == "lo";
#elif defined(__APPLE__)
                                        return info.native_id == "lo0";
#else
                                        return info.type == PlatformInterfaceType::Loopback;
#endif
                                    });
    ASSERT_NE(lo_it, ifaces.end());
    EXPECT_TRUE(is_valid_native_id(lo_it->native_id, current_platform_os()));
    EXPECT_FALSE(lo_it->name.empty());
#if defined(__linux__)
    EXPECT_EQ(lo_it->name, "lo");
#elif defined(__APPLE__)
    EXPECT_EQ(lo_it->name, "lo0");
#endif
    EXPECT_GT(lo_it->ifindex, 0u);
    EXPECT_EQ(lo_it->type, PlatformInterfaceType::Loopback);
    if (lo_it->admin_up) {
        const bool has_v4_lo =
            std::any_of(lo_it->ipv4_addrs.begin(), lo_it->ipv4_addrs.end(),
                        [](const IpPrefix& p) {
                            return p.address == "127.0.0.1";
                        });
        EXPECT_TRUE(has_v4_lo);
    }

    const auto empty_cb_res = disc.start_watch(nullptr);
    ASSERT_FALSE(empty_cb_res.has_value());
    EXPECT_EQ(empty_cb_res.error().err_no, EINVAL);

    const auto start_res = disc.start_watch([](const NetworkChangeEvent&) {});
    ASSERT_TRUE(start_res.has_value()) << start_res.error().message;

    const auto dup_res = disc.start_watch([](const NetworkChangeEvent&) {});
    ASSERT_FALSE(dup_res.has_value());
    EXPECT_EQ(dup_res.error().err_no, EALREADY);

    disc.stop_watch();
    disc.stop_watch();
}

#ifdef __linux__
TEST(PlatformNetDiscoveryTest, ConcurrentStartStopWatchStress) {
    auto disc_res = create_net_discovery();
    ASSERT_TRUE(disc_res.has_value()) << disc_res.error().message;
    auto& disc = *disc_res.value();

    std::atomic<uint64_t> events_seen{0};
    std::atomic<bool> unexpected_err{false};
    constexpr int kIterations = 120;

    std::vector<std::thread> workers;
    for (int t = 0; t < 2; ++t) {
        workers.emplace_back([&]() {
            for (int i = 0; i < kIterations; ++i) {
                const auto r = disc.start_watch(
                    [&](const NetworkChangeEvent&) {
                        events_seen.fetch_add(1, std::memory_order_relaxed);
                    });
                if (!r.has_value() && r.error().err_no != EALREADY) {
                    unexpected_err.store(true, std::memory_order_relaxed);
                }
            }
        });
        workers.emplace_back([&]() {
            for (int i = 0; i < kIterations; ++i) {
                disc.stop_watch();
            }
        });
    }
    workers.emplace_back([&]() {
        for (int i = 0; i < 20; ++i) {
            const auto e = disc.enumerate_interfaces();
            if (!e.has_value()) {
                unexpected_err.store(true, std::memory_order_relaxed);
            }
        }
    });

    for (auto& w : workers) {
        w.join();
    }
    disc.stop_watch();
    EXPECT_FALSE(unexpected_err.load());

    // Watcher must remain cleanly restartable after stress.
    const auto post_start = disc.start_watch([](const NetworkChangeEvent&) {});
    ASSERT_TRUE(post_start.has_value()) << post_start.error().message;
    disc.stop_watch();
}
#endif  // __linux__

// -----------------------------------------------------------------------------
// 6. PlatformBwCountersTest
// -----------------------------------------------------------------------------

TEST(PlatformBwCountersTest, ReadsLoopbackAndAllAndRejectsInvalidNames) {
    auto bw_res = create_bw_counters();
    ASSERT_TRUE(bw_res.has_value()) << bw_res.error().message;
    auto& bw = *bw_res.value();

    auto disc_res = create_net_discovery();
    ASSERT_TRUE(disc_res.has_value()) << disc_res.error().message;
    const auto ifaces_res = disc_res.value()->enumerate_interfaces();
    ASSERT_TRUE(ifaces_res.has_value()) << ifaces_res.error().message;
    const auto lo_iface = std::find_if(
        ifaces_res.value().begin(), ifaces_res.value().end(),
        [](const PlatformInterfaceInfo& info) {
            return info.type == PlatformInterfaceType::Loopback;
        });
    ASSERT_NE(lo_iface, ifaces_res.value().end());
    const std::string& lo_id = lo_iface->native_id;
#if defined(__linux__)
    EXPECT_EQ(lo_id, "lo");
#elif defined(__APPLE__)
    EXPECT_EQ(lo_id, "lo0");
#endif

    const auto lo_res = bw.read_counters(lo_id);
    ASSERT_TRUE(lo_res.has_value()) << lo_res.error().message;
    EXPECT_EQ(lo_res.value().native_id, lo_id);
    EXPECT_GT(lo_res.value().ifindex, 0u);
    EXPECT_NE(lo_res.value().timestamp,
              std::chrono::steady_clock::time_point{});

    const auto all_res = bw.read_all_counters();
    ASSERT_TRUE(all_res.has_value()) << all_res.error().message;
    const auto all_lo = std::find_if(
        all_res.value().begin(), all_res.value().end(),
        [&](const InterfaceCounters& c) { return c.native_id == lo_id; });
    ASSERT_NE(all_lo, all_res.value().end());
    EXPECT_EQ(all_lo->ifindex, lo_res.value().ifindex);

    for (const std::string_view bad :
         {"", "../all", "eth0/rx_bytes", "eth0;drop", "1234567890123456"}) {
        const auto r = bw.read_counters(bad);
        ASSERT_FALSE(r.has_value()) << bad;
        EXPECT_EQ(r.error().err_no, EINVAL) << bad;
    }

#if defined(_WIN32)
    const auto missing =
        bw.read_counters("{00000000-0000-0000-0000-000000000000}");
    ASSERT_FALSE(missing.has_value());
    EXPECT_NE(missing.error().err_no, 0);
#else
    const auto missing = bw.read_counters("nonexistent_j0");
    ASSERT_FALSE(missing.has_value());
    EXPECT_EQ(missing.error().err_no, ENODEV);
#endif
}

// -----------------------------------------------------------------------------
// 7. PlatformSocketBinderTest & 8. PlatformProbeTransportTest (POSIX sockets)
// -----------------------------------------------------------------------------

#if !defined(_WIN32)

TEST(PlatformSocketBinderTest, ValidatesArgumentsAndBindsLoopbackSafely) {
    auto binder_res = create_socket_binder();
    ASSERT_TRUE(binder_res.has_value()) << binder_res.error().message;
    auto& binder = *binder_res.value();

    PlatformInterfaceInfo iface{};
    iface.name = "Wi-Fi";
    iface.native_id = "wlan0";
    EXPECT_EQ(binder.format_libtorrent_device_id(iface), "wlan0");
    iface.native_id.clear();
    EXPECT_EQ(binder.format_libtorrent_device_id(iface), "Wi-Fi");

#if defined(__APPLE__)
    constexpr std::string_view kLoopbackIf = "lo0";
#else
    constexpr std::string_view kLoopbackIf = "lo";
#endif

    const auto bad_fd = binder.bind_socket_to_interface(
        kInvalidNativeSocket, AddressFamily::IPv4, kLoopbackIf, 0u, "");
    ASSERT_FALSE(bad_fd.has_value());
    EXPECT_EQ(bad_fd.error().err_no, EBADF);

    FdCloser sock(create_cloexec_socket(AF_INET, SOCK_DGRAM, 0));
    ASSERT_GE(sock.fd, 0);

    const auto empty_args = binder.bind_socket_to_interface(
        static_cast<NativeSocket>(sock.fd), AddressFamily::IPv4, "", 0u, "");
    ASSERT_FALSE(empty_args.has_value());
    EXPECT_EQ(empty_args.error().err_no, EINVAL);

    const auto bad_iface = binder.bind_socket_to_interface(
        static_cast<NativeSocket>(sock.fd), AddressFamily::IPv4, "../bad", 0u,
        "");
    ASSERT_FALSE(bad_iface.has_value());
    EXPECT_EQ(bad_iface.error().err_no, EINVAL);

    const auto bad_ip = binder.bind_socket_to_interface(
        static_cast<NativeSocket>(sock.fd), AddressFamily::IPv4, "", 0u,
        "not_an_ip");
    ASSERT_FALSE(bad_ip.has_value());
    EXPECT_EQ(bad_ip.error().err_no, EINVAL);

    const auto mismatch_ip = binder.bind_socket_to_interface(
        static_cast<NativeSocket>(sock.fd), AddressFamily::IPv4, "", 0u, "::1");
    ASSERT_FALSE(mismatch_ip.has_value());
    EXPECT_EQ(mismatch_ip.error().err_no, EINVAL);

    const auto bind_ip_res = binder.bind_socket_to_interface(
        static_cast<NativeSocket>(sock.fd), AddressFamily::IPv4, "", 0u,
        "127.0.0.1");
    EXPECT_TRUE(bind_ip_res.has_value()) << bind_ip_res.error().message;

    FdCloser sock_lo(create_cloexec_socket(AF_INET, SOCK_DGRAM, 0));
    ASSERT_GE(sock_lo.fd, 0);
    const auto bind_lo = binder.bind_socket_to_interface(
        static_cast<NativeSocket>(sock_lo.fd), AddressFamily::IPv4, kLoopbackIf,
        0u, "");
    if (!bind_lo.has_value()) {
        EXPECT_TRUE(bind_lo.error().err_no == EPERM ||
                    bind_lo.error().err_no == EACCES)
            << bind_lo.error().message;
    }

#ifdef __linux__
    if (binder.capabilities().fwmark_supported &&
        !binder.capabilities().has_elevation && !linux_can_set_so_mark()) {
        FdCloser sock_mark(create_cloexec_socket(AF_INET, SOCK_DGRAM, 0));
        ASSERT_GE(sock_mark.fd, 0);
        const auto mark_res = binder.bind_socket_to_interface(
            static_cast<NativeSocket>(sock_mark.fd), AddressFamily::IPv4, "",
            0x1001u, "");
#ifdef __linux__
        if (linux_can_set_so_mark()) {
            EXPECT_TRUE(mark_res.has_value()) << mark_res.error().message;
        } else {
            ASSERT_FALSE(mark_res.has_value());
            EXPECT_EQ(mark_res.error().err_no, EPERM);
        }
#else
        ASSERT_FALSE(mark_res.has_value());
        EXPECT_EQ(mark_res.error().err_no, EPERM);
#endif
    }
#endif
}

// -----------------------------------------------------------------------------
// 8. PlatformProbeTransportTest
// -----------------------------------------------------------------------------

TEST(PlatformProbeTransportTest, ValidatesInputsAndProbesLoopbackTcpAndHttp) {
    auto probe_res = create_probe_transport();
    ASSERT_TRUE(probe_res.has_value()) << probe_res.error().message;
    auto& transport = *probe_res.value();

    // Validation error paths
    {
        ProbeTarget t{};
        t.protocol = ProbeProtocol::TcpConnect;
        t.host = "";
        t.port = 80;
        const auto r = transport.probe(t, "", 0u, std::chrono::milliseconds(500));
        ASSERT_FALSE(r.has_value());
        EXPECT_EQ(r.error().err_no, EINVAL);
    }
    {
        ProbeTarget t{};
        t.protocol = ProbeProtocol::TcpConnect;
        t.host = "127.0.0.1";
        t.port = 80;
        const auto r = transport.probe(t, "", 0u, std::chrono::milliseconds(0));
        ASSERT_FALSE(r.has_value());
        EXPECT_EQ(r.error().err_no, EINVAL);
    }
    {
        ProbeTarget t{};
        t.protocol = ProbeProtocol::TcpConnect;
        t.host = "127.0.0.1";
        t.port = 80;
        const auto r =
            transport.probe(t, "../lo", 0u, std::chrono::milliseconds(500));
        ASSERT_FALSE(r.has_value());
        EXPECT_EQ(r.error().err_no, EINVAL);
    }
    {
        ProbeTarget t{};
        t.protocol = ProbeProtocol::TcpConnect;
        t.host = "127.0.0.1";
        t.port = 0;
        const auto r = transport.probe(t, "", 0u, std::chrono::milliseconds(500));
        ASSERT_FALSE(r.has_value());
        EXPECT_EQ(r.error().err_no, EINVAL);
    }
    {
        ProbeTarget t{};
        t.protocol = ProbeProtocol::DnsUdp;
        t.host = "127.0.0.1";
        t.port = 5353;
        t.dns_qname = "bad..name";
        const auto r = transport.probe(t, "", 0u, std::chrono::milliseconds(500));
        ASSERT_FALSE(r.has_value());
        EXPECT_EQ(r.error().err_no, EINVAL);
    }

    // Local TCP listening socket on 127.0.0.1:0
    FdCloser listen_fd(create_cloexec_socket(AF_INET, SOCK_STREAM, 0));
    ASSERT_GE(listen_fd.fd, 0);
    struct sockaddr_in sa {};
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sa.sin_port = 0;
    ASSERT_EQ(::bind(listen_fd.fd, reinterpret_cast<struct sockaddr*>(&sa),
                     sizeof(sa)),
              0);
    ASSERT_EQ(::listen(listen_fd.fd, 8), 0);

    socklen_t sa_len = sizeof(sa);
    ASSERT_EQ(::getsockname(listen_fd.fd, reinterpret_cast<struct sockaddr*>(&sa),
                            &sa_len),
              0);
    const uint16_t port = ntohs(sa.sin_port);
    ASSERT_GT(port, 0u);

    // Handle 2 connections: 1 for TcpConnect, 1 for HttpHead
    std::thread server_thread([fd = listen_fd.fd]() {
        for (int i = 0; i < 2; ++i) {
            const int client = ::accept(fd, nullptr, nullptr);
            if (client < 0) {
                break;
            }
#if defined(SO_NOSIGPIPE)
            int nosig = 1;
            (void)::setsockopt(client, SOL_SOCKET, SO_NOSIGPIPE, &nosig,
                               sizeof(nosig));
#endif
            if (i == 1) {
                char req_buf[512]{};
                (void)::recv(client, req_buf, sizeof(req_buf), 0);
                static constexpr char kResp[] =
                    "HTTP/1.1 204 No Content\r\n"
                    "Content-Length: 0\r\n"
                    "Connection: close\r\n\r\n";
#if defined(MSG_NOSIGNAL)
                const int send_flags = MSG_NOSIGNAL;
#else
                const int send_flags = 0;
#endif
                (void)::send(client, kResp, sizeof(kResp) - 1, send_flags);
            }
            ::close(client);
        }
    });

    {
        ProbeTarget t{};
        t.protocol = ProbeProtocol::TcpConnect;
        t.host = "127.0.0.1";
        t.port = port;
        t.family = AddressFamily::IPv4;
        const auto r =
            transport.probe(t, "", 0u, std::chrono::milliseconds(2000));
        ASSERT_TRUE(r.has_value()) << r.error().message;
        EXPECT_TRUE(r.value().success) << r.value().error_message;
        EXPECT_GE(r.value().rtt_ms, 0.0);
    }
    {
        ProbeTarget t{};
        t.protocol = ProbeProtocol::HttpHead;
        t.host = "127.0.0.1";
        t.port = port;
        t.path = "/health";
        t.family = AddressFamily::IPv4;
        const auto r =
            transport.probe(t, "", 0u, std::chrono::milliseconds(2000));
        ASSERT_TRUE(r.has_value()) << r.error().message;
        EXPECT_TRUE(r.value().success) << r.value().error_message;
        EXPECT_EQ(r.value().http_status, 204u);
        EXPECT_GE(r.value().rtt_ms, 0.0);
    }

    server_thread.join();
}

#ifdef __linux__
TEST(PlatformCapabilitiesAndFactoriesTest,
     ReportsUnprivilegedWhenEuidZeroWithoutCapNetAdmin) {
    if (std::getenv("JUMPUP_TEST_CAP_ELEV_CHILD") != nullptr) {
        EXPECT_EQ(::geteuid(), 0u);
        const auto caps = platform_capabilities();
        EXPECT_FALSE(caps.has_elevation);
        return;
    }

    // Probe whether unshare -Ur + setpriv is permitted in this environment.
    {
        const pid_t probe_pid = ::fork();
        ASSERT_GE(probe_pid, 0);
        if (probe_pid == 0) {
            ::execlp("unshare", "unshare", "-Ur", "setpriv",
                     "--bounding-set=-all", "--inh-caps=-all",
                     "--ambient-caps=-all", "/bin/true", nullptr);
            ::_exit(127);
        }
        int probe_status = 0;
        ASSERT_EQ(::waitpid(probe_pid, &probe_status, 0), probe_pid);
        if (!WIFEXITED(probe_status) || WEXITSTATUS(probe_status) != 0) {
            GTEST_SKIP() << "unshare -Ur setpriv unsupported or restricted on host";
        }
    }

    std::error_code ec;
    const std::filesystem::path self_exe =
        std::filesystem::read_symlink("/proc/self/exe", ec);
    ASSERT_FALSE(ec);
    ASSERT_FALSE(self_exe.empty());

    const pid_t pid = ::fork();
    ASSERT_GE(pid, 0);
    if (pid == 0) {
        ::setenv("JUMPUP_TEST_CAP_ELEV_CHILD", "1", 1);
        ::execlp(
            "unshare", "unshare", "-Ur", "setpriv", "--bounding-set=-all",
            "--inh-caps=-all", "--ambient-caps=-all", "--", self_exe.c_str(),
            "--gtest_filter="
            "PlatformCapabilitiesAndFactoriesTest."
            "ReportsUnprivilegedWhenEuidZeroWithoutCapNetAdmin",
            nullptr);
        ::_exit(127);
    }

    int status = 0;
    ASSERT_EQ(::waitpid(pid, &status, 0), pid);
    ASSERT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 0);
}
#endif

#endif  // !defined(_WIN32)

// -----------------------------------------------------------------------------
// 9. PlatformLinuxRouteAndAntiLeakAdapterTest
// -----------------------------------------------------------------------------

#ifdef __linux__

class FakePalNetlinkClient final : public jumpup::route::INetlinkClient {
public:
    std::vector<jumpup::route::LinkInfo> links{};
    std::vector<jumpup::route::RouteSpec> routes_v4{};
    std::vector<jumpup::route::RouteSpec> routes_v6{};
    std::vector<jumpup::route::RuleSpec> rules_v4{};
    std::vector<jumpup::route::RuleSpec> rules_v6{};

    Result<std::vector<jumpup::route::LinkInfo>> list_links() override {
        return Result<std::vector<jumpup::route::LinkInfo>>::ok(links);
    }
    Result<std::vector<jumpup::route::RouteSpec>> list_routes(
        int family) override {
        return Result<std::vector<jumpup::route::RouteSpec>>::ok(
            family == AF_INET6 ? routes_v6 : routes_v4);
    }
    Result<std::vector<jumpup::route::RuleSpec>> list_rules(
        int family) override {
        return Result<std::vector<jumpup::route::RuleSpec>>::ok(
            family == AF_INET6 ? rules_v6 : rules_v4);
    }
    Result<void> send_route(uint16_t type,
                            uint16_t flags,
                            const jumpup::route::RouteSpec& spec) override {
        (void)flags;
        auto& vec = (spec.family == AF_INET6) ? routes_v6 : routes_v4;
        if (type == RTM_DELROUTE) {
            std::erase_if(vec, [&](const jumpup::route::RouteSpec& r) {
                return r.table_id == spec.table_id && r.dst_len == spec.dst_len &&
                       r.dst == spec.dst && r.oif_index == spec.oif_index &&
                       r.protocol == spec.protocol;
            });
            return Result<void>::ok();
        }
        std::erase_if(vec, [&](const jumpup::route::RouteSpec& r) {
            return r.table_id == spec.table_id && r.dst_len == spec.dst_len &&
                   r.dst == spec.dst;
        });
        vec.push_back(spec);
        return Result<void>::ok();
    }
    Result<void> send_rule(uint16_t type,
                           uint16_t flags,
                           const jumpup::route::RuleSpec& spec) override {
        (void)flags;
        auto& vec = (spec.family == AF_INET6) ? rules_v6 : rules_v4;
        if (type == RTM_DELRULE) {
            std::erase_if(vec, [&](const jumpup::route::RuleSpec& r) {
                return r.table_id == spec.table_id &&
                       r.priority == spec.priority &&
                       r.fwmark == spec.fwmark && r.src == spec.src &&
                       r.protocol == spec.protocol;
            });
            return Result<void>::ok();
        }
        vec.push_back(spec);
        return Result<void>::ok();
    }
};

class FakePalNftablesClient final : public jumpup::route::INftablesClient {
public:
    std::optional<std::string> current_json{};

    Result<std::optional<std::string>> list_antileak_json() override {
        return Result<std::optional<std::string>>::ok(current_json);
    }
    Result<void> execute_script(std::string_view script) override {
        if (script.find("table inet jumpup_antileak {") != std::string::npos) {
            current_json =
                R"({"nftables":[{"table":{"family":"inet","name":"jumpup_antileak"}},{"chain":{"family":"inet","table":"jumpup_antileak","name":"output","hook":"output"}}]})";
        } else {
            current_json.reset();
        }
        return Result<void>::ok();
    }
};

class FakePalSysctlClient final : public jumpup::route::ISysctlClient {
public:
    std::map<std::string, int, std::less<>> values{
        {"/proc/sys/net/ipv4/conf/all/rp_filter", 2}};

    Result<int> read_int(std::string_view path) override {
        const auto it = values.find(path);
        if (it == values.end()) {
            return Result<int>::err(ENOENT, "missing sysctl");
        }
        return Result<int>::ok(it->second);
    }
    Result<void> write_int(std::string_view path, int value) override {
        values[std::string(path)] = value;
        return Result<void>::ok();
    }
};

TEST(PlatformLinuxRouteAndAntiLeakAdapterTest,
     ManagesRoutesAndAntileakViaRouteManagerWithoutLibnftables) {
    const auto null_rc =
        jumpup::platform::detail::create_linux_route_controller(nullptr);
    ASSERT_FALSE(null_rc.has_value());
    EXPECT_EQ(null_rc.error().err_no, EINVAL);

    const auto null_ac =
        jumpup::platform::detail::create_linux_antileak_controller(nullptr);
    ASSERT_FALSE(null_ac.has_value());
    EXPECT_EQ(null_ac.error().err_no, EINVAL);

    auto nl = std::make_unique<FakePalNetlinkClient>();
    nl->links = {{2, "wan0", IFF_UP}, {3, "wan1", IFF_UP}};
    auto nft = std::make_unique<FakePalNftablesClient>();
    auto sysctl = std::make_unique<FakePalSysctlClient>();

    auto mgr = std::make_shared<jumpup::route::RouteManager>(
        std::move(nl), std::move(nft), std::move(sysctl));
    auto rc_res =
        jumpup::platform::detail::create_linux_route_controller(mgr);
    auto ac_res =
        jumpup::platform::detail::create_linux_antileak_controller(mgr);
    ASSERT_TRUE(rc_res.has_value());
    ASSERT_TRUE(ac_res.has_value());

    auto& rc = *rc_res.value();
    auto& ac = *ac_res.value();

    // Invalid route specs
    {
        WanRouteSpec bad_id{};
        bad_id.native_id = "../wan0";
        const auto r = rc.apply_wan_route(bad_id);
        ASSERT_FALSE(r.has_value());
        EXPECT_EQ(r.error().err_no, EINVAL);
    }
    {
        WanRouteSpec bad_cidr{};
        bad_cidr.native_id = "wan0";
        bad_cidr.ipv4_cidr = IpPrefix{"999.0.0.1", 24};
        const auto r = rc.apply_wan_route(bad_cidr);
        ASSERT_FALSE(r.has_value());
        EXPECT_EQ(r.error().err_no, EINVAL);
    }
    {
        WanRouteSpec bad_gw{};
        bad_gw.native_id = "wan0";
        bad_gw.ipv4_cidr = IpPrefix{"10.201.0.2", 24};
        bad_gw.gateway_v4 = "not_an_ip";
        const auto r = rc.apply_wan_route(bad_gw);
        ASSERT_FALSE(r.has_value());
        EXPECT_EQ(r.error().err_no, EINVAL);
    }

    // Valid apply_wan_route
    WanRouteSpec spec{};
    spec.native_id = "wan0";
    spec.ipv4_cidr = IpPrefix{"10.201.0.2", 24};
    spec.gateway_v4 = "10.201.0.1";
    const auto applied = rc.apply_wan_route(spec);
    ASSERT_TRUE(applied.has_value()) << applied.error().message;
    EXPECT_EQ(applied.value().native_id, "wan0");
    EXPECT_EQ(applied.value().ifindex, 2u);
    EXPECT_EQ(applied.value().fwmark, 0x1002u);
    EXPECT_EQ(applied.value().table_id, 1002u);
    EXPECT_EQ(applied.value().ipv4_rules, 2u);
    EXPECT_EQ(applied.value().ipv4_routes, 2u);

    const auto st_list = rc.status();
    ASSERT_TRUE(st_list.has_value());
    ASSERT_EQ(st_list.value().size(), 1u);
    EXPECT_EQ(st_list.value()[0].fwmark, 0x1002u);

    // sync_antileak validation & apply
    {
        AntileakPolicy bad_p{};
        bad_p.allowed_wans = {AllowedWanBinding{"wan0;drop", "wan0", 2, 0x1002u}};
        const auto r = ac.sync_antileak(bad_p);
        ASSERT_FALSE(r.has_value());
        EXPECT_EQ(r.error().err_no, EINVAL);
    }
    {
        AntileakPolicy bad_d{};
        bad_d.denied_native_ids = {"../wan1"};
        const auto r = ac.sync_antileak(bad_d);
        ASSERT_FALSE(r.has_value());
        EXPECT_EQ(r.error().err_no, EINVAL);
    }

    AntileakPolicy policy{};
    policy.allowed_wans = {AllowedWanBinding{"wan0", "wan0", 2, 0x1002u}};
    policy.denied_native_ids = {"wan1"};
    policy.strict_unmarked = true;
    const auto synced = ac.sync_antileak(policy);
    ASSERT_TRUE(synced.has_value()) << synced.error().message;
    EXPECT_TRUE(synced.value().active);
    EXPECT_TRUE(synced.value().enforced);
    EXPECT_EQ(synced.value().backend_name, "nftables");

    const auto ac_st = ac.status();
    ASSERT_TRUE(ac_st.has_value());
    EXPECT_TRUE(ac_st.value().active);
    EXPECT_TRUE(ac_st.value().enforced);

    // remove_wan_route error & success paths
    EXPECT_EQ(rc.remove_wan_route("", 0).error().err_no, EINVAL);
    EXPECT_EQ(rc.remove_wan_route("../wan0", 0).error().err_no, EINVAL);
    EXPECT_EQ(rc.remove_wan_route("", 999999u).error().err_no, ENODEV);
    ASSERT_TRUE(rc.remove_wan_route("wan0", 0).has_value());

    // disable_interface
    EXPECT_EQ(ac.disable_interface("wan0;bad").error().err_no, EINVAL);
    ASSERT_TRUE(ac.disable_interface("wan0").has_value());

    // teardown clears state cleanly
    ASSERT_TRUE(rc.teardown().has_value());
    const auto after_td_rc = rc.status();
    ASSERT_TRUE(after_td_rc.has_value());
    EXPECT_TRUE(after_td_rc.value().empty());
    const auto after_td_ac = ac.status();
    ASSERT_TRUE(after_td_ac.has_value());
    EXPECT_FALSE(after_td_ac.value().active);
}

TEST(PlatformProbeTransportTest,
     UnprivilegedLinuxProbeRetriesWithoutFwmarkOnLoopback) {
    auto binder_res = create_socket_binder();
    ASSERT_TRUE(binder_res.has_value()) << binder_res.error().message;
    auto& binder = *binder_res.value();

    auto probe_res = create_probe_transport();
    ASSERT_TRUE(probe_res.has_value()) << probe_res.error().message;
    auto& transport = *probe_res.value();

    // Confirm LinuxSocketBinder remains strict when lacking SO_MARK capability.
    if (!binder.capabilities().has_elevation && !linux_can_set_so_mark()) {
        FdCloser raw_sock(create_cloexec_socket(AF_INET, SOCK_STREAM, 0));
        ASSERT_GE(raw_sock.fd, 0);
        const auto bind_res = binder.bind_socket_to_interface(
            static_cast<NativeSocket>(raw_sock.fd), AddressFamily::IPv4, "lo",
            0x1001u, "127.0.0.1");
        ASSERT_FALSE(bind_res.has_value());
        EXPECT_EQ(bind_res.error().err_no, EPERM);
    }

    FdCloser listen_fd(create_cloexec_socket(AF_INET, SOCK_STREAM, 0));
    ASSERT_GE(listen_fd.fd, 0);
    struct sockaddr_in sa {};
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sa.sin_port = 0;
    ASSERT_EQ(
        ::bind(listen_fd.fd, reinterpret_cast<struct sockaddr*>(&sa), sizeof(sa)),
        0);
    ASSERT_EQ(::listen(listen_fd.fd, 8), 0);

    socklen_t sa_len = sizeof(sa);
    ASSERT_EQ(::getsockname(listen_fd.fd,
                            reinterpret_cast<struct sockaddr*>(&sa), &sa_len),
              0);
    const uint16_t port = ntohs(sa.sin_port);
    ASSERT_GT(port, 0u);

    std::thread server_thread([fd = listen_fd.fd]() {
        for (int i = 0; i < 2; ++i) {
            const int client = ::accept(fd, nullptr, nullptr);
            if (client < 0) {
                break;
            }
            ::close(client);
        }
    });

    ProbeTarget t{};
    t.protocol = ProbeProtocol::TcpConnect;
    t.host = "127.0.0.1";
    t.port = port;
    t.family = AddressFamily::IPv4;

    // Case 1: iface_native_id="lo" + source_ip="127.0.0.1" + non-zero fwmark
    {
        const auto r = transport.probe(
            t, "lo", 0x1001u, std::chrono::milliseconds(2000), "127.0.0.1");
        ASSERT_TRUE(r.has_value()) << r.error().message;
        EXPECT_TRUE(r.value().success) << r.value().error_message;
    }

    // Case 2: source_ip="127.0.0.1" only + non-zero fwmark
    {
        const auto r = transport.probe(
            t, "", 0x1001u, std::chrono::milliseconds(2000), "127.0.0.1");
        ASSERT_TRUE(r.has_value()) << r.error().message;
        EXPECT_TRUE(r.value().success) << r.value().error_message;
    }

    server_thread.join();
}

#endif  // __linux__

TEST(PlatformTypesTest, RejectsNonUsableWanIpv4Addresses) {
    std::string norm;
    EXPECT_FALSE(is_usable_wan_ipv4("0.0.0.0", &norm));
    EXPECT_FALSE(is_usable_wan_ipv4("0.1.2.3", &norm));
    EXPECT_FALSE(is_usable_wan_ipv4("169.254.1.10", &norm));
    EXPECT_FALSE(is_usable_wan_ipv4("224.0.0.1", &norm));
    EXPECT_FALSE(is_usable_wan_ipv4("239.255.255.250", &norm));
    EXPECT_FALSE(is_usable_wan_ipv4("255.255.255.255", &norm));
    EXPECT_TRUE(is_usable_wan_ipv4("127.0.0.1", &norm));
    EXPECT_TRUE(is_usable_wan_ipv4("192.168.1.10", &norm));
    EXPECT_EQ(norm, "192.168.1.10");
    EXPECT_TRUE(is_usable_wan_ipv4("100.64.0.1", &norm));
    EXPECT_TRUE(is_usable_wan_ipv4("198.51.100.10", &norm));
}

}  // namespace
