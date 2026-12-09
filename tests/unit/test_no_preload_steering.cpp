#include "jumpup/engine/engine.hpp"

#include "jumpup/common/types.hpp"
#include "jumpup/config/config.hpp"
#include "jumpup/config/config_manager.hpp"
#include "jumpup/diag/alerts.hpp"
#include "jumpup/diag/logger.hpp"
#include "jumpup/health_mon/health_mon.hpp"
#include "jumpup/net_discover/net_discover.hpp"
#include "jumpup/peer_sched/peer_sched.hpp"
#include "jumpup/platform/interfaces.hpp"
#include "jumpup/platform/types.hpp"
#include "jumpup/steer/steer_policy_bridge.hpp"

#include <gtest/gtest.h>
#include <libtorrent/create_torrent.hpp>
#include <libtorrent/torrent_info.hpp>

#include <arpa/inet.h>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <net/if.h>
#include <netinet/in.h>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {

using namespace jumpup;
using namespace jumpup::engine;

class ScopedDir {
public:
    explicit ScopedDir(std::filesystem::path p) : path_(std::move(p)) {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
        std::filesystem::create_directories(path_, ec);
    }

    ~ScopedDir() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }

    ScopedDir(const ScopedDir&) = delete;
    ScopedDir& operator=(const ScopedDir&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const noexcept {
        return path_;
    }

private:
    std::filesystem::path path_;
};

struct SharedDiscoveryState {
    std::mutex mu{};
    std::vector<platform::PlatformInterfaceInfo> ifaces{};
    platform::INetDiscovery::WatchCallback cb{};

    void set_interfaces(std::vector<platform::PlatformInterfaceInfo> next) {
        platform::INetDiscovery::WatchCallback watch;
        {
            std::lock_guard<std::mutex> lock(mu);
            ifaces = std::move(next);
            watch = cb;
        }
        if (watch) {
            platform::NetworkChangeEvent ev{};
            ev.kind = platform::NetworkEventKind::Resync;
            ev.snapshot = ifaces;
            watch(ev);
        }
    }

    std::vector<platform::PlatformInterfaceInfo> get_interfaces() {
        std::lock_guard<std::mutex> lock(mu);
        return ifaces;
    }
};

class FakeDiscovery final : public platform::INetDiscovery {
public:
    explicit FakeDiscovery(std::shared_ptr<SharedDiscoveryState> st)
        : st_(std::move(st)) {}

    common::Result<std::vector<platform::PlatformInterfaceInfo>>
    enumerate_interfaces() override {
        return common::Result<std::vector<platform::PlatformInterfaceInfo>>::ok(
            st_->get_interfaces());
    }

    common::Result<void> start_watch(WatchCallback on_change) override {
        std::lock_guard<std::mutex> lock(st_->mu);
        st_->cb = std::move(on_change);
        return common::Result<void>::ok();
    }

    void stop_watch() override {
        std::lock_guard<std::mutex> lock(st_->mu);
        st_->cb = nullptr;
    }

private:
    std::shared_ptr<SharedDiscoveryState> st_;
};

class FakeProbeTransport final : public platform::IProbeTransport {
public:
    common::Result<platform::ProbeSample> probe(const platform::ProbeTarget&,
                                              std::string_view,
                                              uint32_t,
                                              std::chrono::milliseconds,
                                              std::string_view) override {
        platform::ProbeSample s{};
        s.success = true;
        s.rtt_ms = 5.0;
        s.timestamp = std::chrono::steady_clock::now();
        return common::Result<platform::ProbeSample>::ok(std::move(s));
    }
};

class MockAntiLeakController final : public platform::IAntiLeakController {
public:
    common::Result<platform::AntileakStatus> sync_antileak(
        const platform::AntileakPolicy& policy) override {
        std::lock_guard<std::mutex> lock(mu);
        last_policy = policy;
        ++sync_calls;
        platform::AntileakStatus st{};
        st.active = true;
        st.enforced = true;
        st.backend_name = "mock";
        st.policy = policy;
        return common::Result<platform::AntileakStatus>::ok(std::move(st));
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
        st.backend_name = "mock";
        return common::Result<platform::AntileakStatus>::ok(std::move(st));
    }

    std::mutex mu{};
    platform::AntileakPolicy last_policy{};
    int sync_calls = 0;
};

platform::PlatformInterfaceInfo make_wan_iface(
    std::string name,
    uint32_t ifindex,
    std::string ipv4,
    std::string ipv6 = {}) {
    platform::PlatformInterfaceInfo info{};
    info.name = std::move(name);
    info.native_id = info.name;
    info.ifindex = ifindex;
    info.type = platform::PlatformInterfaceType::Ethernet;
    info.admin_up = true;
    info.carrier_up = true;
    info.mtu = 1500;
    info.mac_addr = "02:00:00:00:00:01";
    if (!ipv4.empty()) {
        info.ipv4_addrs.push_back({std::move(ipv4), 24});
        info.gateway_v4 = "127.0.0.1";
    }
    if (!ipv6.empty()) {
        info.ipv6_addrs.push_back({std::move(ipv6), 64});
    }
    return info;
}

sockaddr_in make_v4(const char* ip, uint16_t port) {
    sockaddr_in sin{};
    sin.sin_family = AF_INET;
    sin.sin_port = htons(port);
    EXPECT_EQ(::inet_pton(AF_INET, ip, &sin.sin_addr), 1);
    return sin;
}

sockaddr_in6 make_v6(const char* ip, uint16_t port) {
    sockaddr_in6 sin6{};
    sin6.sin6_family = AF_INET6;
    sin6.sin6_port = htons(port);
    EXPECT_EQ(::inet_pton(AF_INET6, ip, &sin6.sin6_addr), 1);
    return sin6;
}

std::vector<char> make_test_torrent_bytes(const std::filesystem::path& root) {
    const auto file_path = root / "payload" / "sample.bin";
    std::filesystem::create_directories(file_path.parent_path());
    {
        std::ofstream ofs(file_path, std::ios::binary);
        const std::string data(16384, 'A');
        ofs.write(data.data(), static_cast<std::streamsize>(data.size()));
    }
    auto fs = lt::list_files((root / "payload").string());
    lt::create_torrent ct(std::move(fs), 16384, lt::create_torrent::v1_only);
    ct.add_tracker("http://198.51.100.77:8080/announce", 0);
    ct.add_tracker("udp://198.51.100.78:6969/announce", 1);
    ct.add_node({"198.51.100.79", 6881});
    lt::set_piece_hashes(ct, root.string());
    return ct.generate_buf();
}

void assert_no_ld_preload() {
    ::unsetenv("LD_PRELOAD");
    ::unsetenv("JUMPUP_STEER_POLICY");
    ::unsetenv("JUMPUP_STEER_DISABLE");
    const char* preload = std::getenv("LD_PRELOAD");
    ASSERT_TRUE(preload == nullptr ||
                std::string_view(preload).find("jumpup_steer") ==
                    std::string_view::npos);
}

TEST(NoPreloadSteeringTest,
     ZeroWanDenialBindModeSourceIpAndStrictUnmarkedClamp) {
    assert_no_ld_preload();

    const ScopedDir dir(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "no_preload_zero_bind");

    config::JumpUpConfig cfg{};
    cfg.general.save_dir = (dir.path() / "dl").string();
    cfg.general.listen_port = 0;
    cfg.general.enable_dht = true;
    cfg.general.dht_bootstrap_nodes = {"198.51.100.90:6881"};
    cfg.general.strict_unmarked = true;
    cfg.health.probe_interval_ms = 60000;
    cfg.health.probe_timeout_ms = 500;
    cfg.health.down_failures = 1;
    cfg.health.recovery_successes = 1;
    auto cfg_mgr = std::make_shared<config::ConfigManager>(cfg);

    diag::Logger logger;
    diag::AlertRingBuffer alerts(32);
    auto disc_state = std::make_shared<SharedDiscoveryState>();
    net_discover::NetDiscover net_disc(
        std::make_unique<FakeDiscovery>(disc_state), cfg_mgr, &logger, &alerts);
    ASSERT_TRUE(net_disc.start().has_value());

    health_mon::HealthMonitorOptions hm_opts{};
    hm_opts.capabilities_override = platform::PlatformCapabilities{
        .os = platform::PlatformOs::Linux,
        .os_name = "linux",
        .has_elevation = false,
    };
    health_mon::HealthMonitor health_mon(
        std::make_shared<FakeProbeTransport>(), cfg_mgr, &logger, &alerts,
        hm_opts);
    peer_sched::PeerScheduler peer_sched(cfg_mgr, &logger);
    MockAntiLeakController anti_ctrl;

    steer::SteerPolicyBridge bridge;
    bridge.set_mode(steer::SteerMode::Bind);
    bridge.set_allow_unpriv_fallback(true);
    bridge.set_deny_when_no_eligible(true);
    ASSERT_TRUE(bridge.install_in_process());

    EngineDependencies deps{};
    deps.config_mgr = cfg_mgr;
    deps.net_discover = &net_disc;
    deps.health_mon = &health_mon;
    deps.peer_sched = &peer_sched;
    deps.antileak_ctrl = &anti_ctrl;
    deps.logger = &logger;
    deps.alerts = &alerts;
    deps.steer_bridge = &bridge;

    EngineOptions eopts{};
    eopts.disable_disk_io = true;
    eopts.resolve_tracker_hostnames = false;
    eopts.allow_strict_unmarked = false;

    TorrentEngine engine(deps, eopts);
    ASSERT_TRUE(engine.start().has_value());

    // 1. strict_unmarked must be clamped to false with a one-time alert.
    {
        std::lock_guard<std::mutex> lk(anti_ctrl.mu);
        EXPECT_GE(anti_ctrl.sync_calls, 1);
        EXPECT_FALSE(anti_ctrl.last_policy.strict_unmarked);
    }
    engine.sync_wan_network_policy();
    {
        const auto recent = alerts.recent_alerts();
        int clamp_alerts = 0;
        for (const auto& a : recent) {
            if (a.message.find("strict_unmarked requires SO_MARK") !=
                std::string::npos) {
                ++clamp_alerts;
            }
        }
        EXPECT_EQ(clamp_alerts, 1);
    }

    // 2. 0 WANs -> non-loopback TCP & UDP connects fail immediately with ENETUNREACH.
    EXPECT_EQ(engine.current_listen_interfaces(), "127.0.0.1:0");
    EXPECT_TRUE(engine.current_outgoing_interfaces().empty());

    const auto peer_dst = make_v4("198.51.100.10", 6881);
    for (int stype : {SOCK_STREAM, SOCK_DGRAM}) {
        const int fd = ::socket(AF_INET, stype | SOCK_NONBLOCK, 0);
        ASSERT_GE(fd, 0);
        errno = 0;
        EXPECT_EQ(::connect(fd, reinterpret_cast<const sockaddr*>(&peer_dst),
                            sizeof(peer_dst)),
                  -1);
        EXPECT_EQ(errno, ENETUNREACH);
        ::close(fd);
    }

    // 3. Bring up an active WAN ("lo" / 127.0.0.1 so kernel bind succeeds rootless).
    const auto lo_wan = make_wan_iface("lo", 1, "127.0.0.1");
    disc_state->set_interfaces({lo_wan});
    health_mon.on_interfaces_updated({lo_wan});
    ASSERT_TRUE(health_mon.probe_once().has_value());
    peer_sched.on_interfaces_updated(net_disc.snapshot());
    peer_sched.on_health_updated(health_mon.snapshot());
    engine.sync_wan_network_policy();

    EXPECT_NE(engine.current_listen_interfaces().find("127.0.0.1:"),
              std::string::npos);

    // Outgoing connect under SteerMode::Bind binds SO_BINDTODEVICE="lo" and
    // local source IP 127.0.0.1 without LD_PRELOAD and without CAP_NET_ADMIN.
    for (int stype : {SOCK_STREAM, SOCK_DGRAM}) {
        const int fd = ::socket(AF_INET, stype | SOCK_NONBLOCK, 0);
        ASSERT_GE(fd, 0);
        errno = 0;
        const int rc = ::connect(
            fd, reinterpret_cast<const sockaddr*>(&peer_dst), sizeof(peer_dst));
        if (rc == -1) {
            EXPECT_NE(errno, ENETUNREACH);
            EXPECT_NE(errno, EPERM);
        }

        char dev[IFNAMSIZ]{};
        socklen_t dlen = sizeof(dev);
        ASSERT_EQ(::getsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, dev, &dlen), 0);
        EXPECT_STREQ(dev, "lo");

        sockaddr_in loc{};
        socklen_t llen = sizeof(loc);
        ASSERT_EQ(::getsockname(fd, reinterpret_cast<sockaddr*>(&loc), &llen),
                  0);
        char ip_buf[INET_ADDRSTRLEN]{};
        ASSERT_NE(::inet_ntop(AF_INET, &loc.sin_addr, ip_buf, sizeof(ip_buf)),
                  nullptr);
        EXPECT_STREQ(ip_buf, "127.0.0.1");
        ::close(fd);
    }

    engine.stop();
    bridge.uninstall_in_process();
    net_disc.stop();
}

TEST(NoPreloadSteeringTest,
     TrackerDhtDirectPolicyBindPolicyAndLoopbackRelayHandoff) {
    assert_no_ld_preload();

    const ScopedDir dir(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "no_preload_relay_trk");

    // Local loopback relay listener simulating MptcpManager's local relay.
    const int relay_listen = ::socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_GE(relay_listen, 0);
    const int one = 1;
    ASSERT_EQ(
        ::setsockopt(relay_listen, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one)),
        0);
    const auto lo_addr = make_v4("127.0.0.1", 0);
    ASSERT_EQ(::bind(relay_listen, reinterpret_cast<const sockaddr*>(&lo_addr),
                     sizeof(lo_addr)),
              0);
    ASSERT_EQ(::listen(relay_listen, 4), 0);
    sockaddr_in bound_relay{};
    socklen_t blen = sizeof(bound_relay);
    ASSERT_EQ(::getsockname(relay_listen,
                            reinterpret_cast<sockaddr*>(&bound_relay), &blen),
              0);
    const uint16_t relay_port = ntohs(bound_relay.sin_port);
    ASSERT_NE(relay_port, 0u);

    config::JumpUpConfig cfg{};
    cfg.general.save_dir = (dir.path() / "dl").string();
    cfg.general.listen_port = 0;
    cfg.general.enable_dht = true;
    cfg.general.dht_bootstrap_nodes = {"198.51.100.90:6881"};
    cfg.health.probe_interval_ms = 60000;
    cfg.health.probe_timeout_ms = 500;
    cfg.health.down_failures = 1;
    cfg.health.recovery_successes = 1;
    auto cfg_mgr = std::make_shared<config::ConfigManager>(cfg);

    diag::Logger logger;
    diag::AlertRingBuffer alerts(32);
    auto disc_state = std::make_shared<SharedDiscoveryState>();
    const auto wan0 = make_wan_iface("wan0", 10, "198.51.100.2", "fd00:9999::10");
    const auto wan1 = make_wan_iface("wan1", 11, "203.0.113.2");
    disc_state->set_interfaces({wan0, wan1});

    net_discover::NetDiscover net_disc(
        std::make_unique<FakeDiscovery>(disc_state), cfg_mgr, &logger, &alerts);
    ASSERT_TRUE(net_disc.start().has_value());

    health_mon::HealthMonitorOptions hm_opts{};
    hm_opts.capabilities_override = platform::PlatformCapabilities{
        .os = platform::PlatformOs::Linux,
        .os_name = "linux",
        .has_elevation = false,
    };
    health_mon::HealthMonitor health_mon(
        std::make_shared<FakeProbeTransport>(), cfg_mgr, &logger, &alerts,
        hm_opts);
    health_mon.on_interfaces_updated({wan0, wan1});
    ASSERT_TRUE(health_mon.probe_once().has_value());

    peer_sched::PeerScheduler peer_sched(cfg_mgr, &logger);
    peer_sched.on_interfaces_updated(net_disc.snapshot());
    peer_sched.on_health_updated(health_mon.snapshot());

    steer::SteerPolicyBridge bridge;
    bridge.set_mode(steer::SteerMode::Bind);
    bridge.set_allow_unpriv_fallback(true);
    bridge.set_deny_when_no_eligible(true);
    ASSERT_TRUE(bridge.install_in_process());

    std::mutex redir_mu;
    uint64_t reg_key = 0;
    uint16_t reg_client_port = 0;
    std::string reg_ip;
    uint16_t reg_port = 0;
    uint64_t closed_key = 0;

    EngineDependencies deps{};
    deps.config_mgr = cfg_mgr;
    deps.net_discover = &net_disc;
    deps.health_mon = &health_mon;
    deps.peer_sched = &peer_sched;
    deps.logger = &logger;
    deps.alerts = &alerts;
    deps.steer_bridge = &bridge;
    deps.active_mptcp_relay_port_provider =
        [relay_port]() -> std::optional<uint16_t> { return relay_port; };
    deps.on_mptcp_redirect_register = [&](uint64_t key,
                                          uint16_t cport,
                                          std::string orig_ip,
                                          uint16_t orig_port) {
        std::lock_guard<std::mutex> lk(redir_mu);
        reg_key = key;
        reg_client_port = cport;
        reg_ip = std::move(orig_ip);
        reg_port = orig_port;
    };
    deps.on_mptcp_redirect_close = [&](uint64_t key) {
        std::lock_guard<std::mutex> lk(redir_mu);
        closed_key = key;
    };

    EngineOptions eopts{};
    eopts.disable_disk_io = true;
    eopts.resolve_tracker_hostnames = false;
    eopts.listen_interfaces_override = "127.0.0.1:0";
    eopts.allow_strict_unmarked = false;

    TorrentEngine engine(deps, eopts);
    ASSERT_TRUE(engine.start().has_value());

    // Add torrent with HTTP tracker, UDP tracker, and DHT node.
    const auto tbytes = make_test_torrent_bytes(dir.path() / "src_torrent");
    const auto add_res = engine.add_torrent_bytes(tbytes);
    ASSERT_TRUE(add_res.has_value()) << add_res.error().message;

    // 1. TrackerEndpointSet records HTTP tracker, UDP tracker, torrent DHT node,
    //    and bootstrap DHT node.
    EXPECT_TRUE(engine.tracker_endpoints().contains("198.51.100.77", 8080));
    EXPECT_TRUE(engine.tracker_endpoints().contains("198.51.100.78", 6969));
    EXPECT_TRUE(engine.tracker_endpoints().contains("198.51.100.79", 6881));
    EXPECT_TRUE(engine.tracker_endpoints().contains("198.51.100.90", 6881));

    // 2. SteerPolicyBridge::evaluate(HookKind::Connect) routes HTTP/UDP trackers
    //    and DHT over a direct single-WAN path (never MPTCP relay).
    {
        const auto http_trk = make_v4("198.51.100.77", 8080);
        const auto dec = bridge.evaluate(
            reinterpret_cast<const sockaddr*>(&http_trk), sizeof(http_trk),
            steer::HookKind::Connect, steer::SteerProtocol::Tcp);
        EXPECT_TRUE(dec.allow);
        EXPECT_FALSE(dec.bypass);
        EXPECT_FALSE(dec.redirect);
        EXPECT_FALSE(dec.ifname.empty());
        EXPECT_FALSE(dec.bind_ip.empty());
    }
    {
        const auto udp_trk = make_v4("198.51.100.78", 6969);
        const auto dec = bridge.evaluate(
            reinterpret_cast<const sockaddr*>(&udp_trk), sizeof(udp_trk),
            steer::HookKind::Connect, steer::SteerProtocol::Udp);
        EXPECT_TRUE(dec.allow);
        EXPECT_FALSE(dec.bypass);
        EXPECT_FALSE(dec.redirect);
        EXPECT_FALSE(dec.ifname.empty());
        EXPECT_FALSE(dec.bind_ip.empty());
    }
    {
        const auto dht_ep = make_v4("198.51.100.90", 6881);
        const auto dec = bridge.evaluate(
            reinterpret_cast<const sockaddr*>(&dht_ep), sizeof(dht_ep),
            steer::HookKind::Connect, steer::SteerProtocol::Udp);
        EXPECT_TRUE(dec.allow);
        EXPECT_FALSE(dec.bypass);
        EXPECT_FALSE(dec.redirect);
        EXPECT_FALSE(dec.ifname.empty());
        EXPECT_FALSE(dec.bind_ip.empty());
    }

    // 3. SteerPolicyBridge::evaluate(HookKind::Bind) maps WAN IPv4 and IPv6
    //    bind addresses to their owning WAN interface for Bind steering.
    {
        const auto bind_v4 = make_v4("198.51.100.2", 6881);
        const auto dec = bridge.evaluate(
            reinterpret_cast<const sockaddr*>(&bind_v4), sizeof(bind_v4),
            steer::HookKind::Bind, steer::SteerProtocol::Udp);
        EXPECT_TRUE(dec.allow);
        EXPECT_FALSE(dec.bypass);
        EXPECT_EQ(dec.ifname, "wan0");
        EXPECT_EQ(dec.mark, 0x100au);
    }
    {
        const auto bind_v6 = make_v6("fd00:9999::10", 6881);
        const auto dec = bridge.evaluate(
            reinterpret_cast<const sockaddr*>(&bind_v6), sizeof(bind_v6),
            steer::HookKind::Bind, steer::SteerProtocol::Udp);
        EXPECT_TRUE(dec.allow);
        EXPECT_FALSE(dec.bypass);
        EXPECT_EQ(dec.ifname, "wan0");
        EXPECT_EQ(dec.mark, 0x100au);
    }

    // 4. Outgoing TCP peer connect to non-loopback 198.51.100.55:6881 is
    //    redirected in-process (without LD_PRELOAD) to local relay_port, and
    //    ::close() fires on_mptcp_redirect_close.
    const int pfd = ::socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_GE(pfd, 0);
    const auto ext_peer = make_v4("198.51.100.55", 6881);
    ASSERT_EQ(::connect(pfd, reinterpret_cast<const sockaddr*>(&ext_peer),
                        sizeof(ext_peer)),
              0)
        << std::strerror(errno);

    sockaddr_in acc_addr{};
    socklen_t alen = sizeof(acc_addr);
    const int acc_fd = ::accept(
        relay_listen, reinterpret_cast<sockaddr*>(&acc_addr), &alen);
    ASSERT_GE(acc_fd, 0) << std::strerror(errno);
    const uint16_t accepted_port = ntohs(acc_addr.sin_port);
    {
        std::lock_guard<std::mutex> lk(redir_mu);
        EXPECT_NE(reg_key, 0u);
        EXPECT_EQ(reg_client_port, accepted_port);
        EXPECT_EQ(reg_ip, "198.51.100.55");
        EXPECT_EQ(reg_port, 6881u);
    }
    ::close(acc_fd);
    ::close(pfd);
    {
        std::lock_guard<std::mutex> lk(redir_mu);
        EXPECT_EQ(closed_key, reg_key);
    }

    engine.stop();
    bridge.uninstall_in_process();
    net_disc.stop();
    ::close(relay_listen);
}

TEST(NoPreloadSteeringTest, InitialStartPopulatesWanBindingsBeforeSessionBind) {
    assert_no_ld_preload();

    const ScopedDir dir(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "no_preload_init_bind");
    const auto steer_log_path = dir.path() / "steer_init.log";
    ::setenv("JUMPUP_STEER_LOG", steer_log_path.c_str(), 1);

    config::JumpUpConfig cfg{};
    cfg.general.save_dir = (dir.path() / "dl").string();
    cfg.general.listen_port = 0;
    cfg.general.enable_dht = false;
    cfg.health.probe_interval_ms = 60000;
    cfg.health.probe_timeout_ms = 500;
    cfg.health.down_failures = 1;
    cfg.health.recovery_successes = 1;
    auto cfg_mgr = std::make_shared<config::ConfigManager>(cfg);

    diag::Logger logger;
    diag::AlertRingBuffer alerts(32);
    auto disc_state = std::make_shared<SharedDiscoveryState>();
    const auto wan_lo = make_wan_iface("lo", 1, "198.51.100.2");
    disc_state->set_interfaces({wan_lo});

    net_discover::NetDiscover net_disc(
        std::make_unique<FakeDiscovery>(disc_state), cfg_mgr, &logger, &alerts);
    ASSERT_TRUE(net_disc.start().has_value());

    health_mon::HealthMonitorOptions hm_opts{};
    hm_opts.capabilities_override = platform::PlatformCapabilities{
        .os = platform::PlatformOs::Linux,
        .os_name = "linux",
        .has_elevation = false,
    };
    health_mon::HealthMonitor health_mon(
        std::make_shared<FakeProbeTransport>(), cfg_mgr, &logger, &alerts,
        hm_opts);
    health_mon.on_interfaces_updated({wan_lo});
    ASSERT_TRUE(health_mon.probe_once().has_value());

    peer_sched::PeerScheduler peer_sched(cfg_mgr, &logger);
    peer_sched.on_interfaces_updated(net_disc.snapshot());
    peer_sched.on_health_updated(health_mon.snapshot());

    steer::SteerPolicyBridge bridge;
    bridge.set_mode(steer::SteerMode::Bind);
    bridge.set_allow_unpriv_fallback(true);
    bridge.set_deny_when_no_eligible(true);
    ASSERT_TRUE(bridge.install_in_process());

    class PreSessionCheckAntiLeak final : public platform::IAntiLeakController {
    public:
        explicit PreSessionCheckAntiLeak(const steer::SteerPolicyBridge& b)
            : bridge_(b) {}

        common::Result<platform::AntileakStatus> sync_antileak(
            const platform::AntileakPolicy& policy) override {
            std::lock_guard<std::mutex> lock(mu);
            ++calls;
            if (calls == 1) {
                const auto bind_v4 = make_v4("198.51.100.2", 6881);
                first_bind_decision = bridge_.evaluate(
                    reinterpret_cast<const sockaddr*>(&bind_v4),
                    sizeof(bind_v4), steer::HookKind::Bind,
                    steer::SteerProtocol::Tcp);
            }
            platform::AntileakStatus st{};
            st.active = true;
            st.enforced = true;
            st.backend_name = "mock";
            st.policy = policy;
            return common::Result<platform::AntileakStatus>::ok(std::move(st));
        }

        common::Result<void> disable_interface(std::string_view) override {
            return common::Result<void>::ok();
        }
        common::Result<void> teardown() override {
            return common::Result<void>::ok();
        }
        common::Result<platform::AntileakStatus> status() override {
            return common::Result<platform::AntileakStatus>::ok({});
        }

        const steer::SteerPolicyBridge& bridge_;
        std::mutex mu{};
        int calls = 0;
        std::optional<steer::BridgeDecision> first_bind_decision{};
    };

    PreSessionCheckAntiLeak anti_check(bridge);

    EngineDependencies deps{};
    deps.config_mgr = cfg_mgr;
    deps.net_discover = &net_disc;
    deps.health_mon = &health_mon;
    deps.peer_sched = &peer_sched;
    deps.antileak_ctrl = &anti_check;
    deps.logger = &logger;
    deps.alerts = &alerts;
    deps.steer_bridge = &bridge;

    EngineOptions eopts{};
    eopts.disable_disk_io = true;
    eopts.resolve_tracker_hostnames = false;
    eopts.allow_strict_unmarked = false;

    TorrentEngine engine(deps, eopts);
    ASSERT_TRUE(engine.start().has_value());

    // 1. Verify wan_bindings_ was populated BEFORE lt::session construction
    //    (captured during the initial sync_antileak call in start()).
    {
        std::lock_guard<std::mutex> lk(anti_check.mu);
        ASSERT_TRUE(anti_check.first_bind_decision.has_value());
        EXPECT_TRUE(anti_check.first_bind_decision->allow);
        EXPECT_FALSE(anti_check.first_bind_decision->bypass);
        EXPECT_EQ(anti_check.first_bind_decision->ifname, "lo");
        EXPECT_EQ(anti_check.first_bind_decision->mark, 0x1001u);
    }

    // 2. Verify libtorrent's initial listen_interfaces bind() hit shim.cpp and
    //    logged HookKind::Bind steering for 198.51.100.2 -> iface=lo.
    std::string log_contents;
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (std::chrono::steady_clock::now() < deadline) {
        std::ifstream ifs(steer_log_path);
        if (ifs.is_open()) {
            log_contents.assign(std::istreambuf_iterator<char>(ifs),
                                std::istreambuf_iterator<char>());
            if (log_contents.find("bind 198.51.100.2:") != std::string::npos) {
                break;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    EXPECT_NE(log_contents.find("bind 198.51.100.2:"), std::string::npos)
        << log_contents;
    EXPECT_NE(log_contents.find("iface=lo mode=bind"), std::string::npos)
        << log_contents;

    engine.stop();
    bridge.uninstall_in_process();
    net_disc.stop();
    ::unsetenv("JUMPUP_STEER_LOG");
}

}  // namespace
