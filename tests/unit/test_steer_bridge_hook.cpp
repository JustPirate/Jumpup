#include "jumpup/steer/steer_policy_bridge.hpp"

#include "jumpup/config/config_manager.hpp"
#include "jumpup/peer_sched/peer_sched.hpp"

#include <arpa/inet.h>
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <gtest/gtest.h>
#include <memory>
#include <mutex>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

using namespace jumpup::steer;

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

TEST(SteerBridgeInProcessHookTest,
     HooksConnectAndBindWithoutLdPreloadOrPolicyEnv) {
    // Ensure env vars are unset so only in-process SteerPolicyBridge drives shim.cpp.
    ::unsetenv("LD_PRELOAD");
    ::unsetenv("JUMPUP_STEER_POLICY");
    ::unsetenv("JUMPUP_STEER_DISABLE");

    SteerPolicyBridge bridge;
    ASSERT_TRUE(bridge.install_in_process());
    ASSERT_TRUE(bridge.is_installed_in_process());

    // Simulate 0 eligible WANs -> outbound non-loopback connect() MUST fail with ENETUNREACH.
    bridge.set_resolver([](const SteerRequest&) -> std::optional<BridgeDecision> {
        return std::nullopt;
    });

    // 1. AF_UNIX socketpair & connect bypasses bridge denial cleanly.
    int unix_fds[2]{-1, -1};
    ASSERT_EQ(::socketpair(AF_UNIX, SOCK_STREAM, 0, unix_fds), 0);
    ::close(unix_fds[0]);
    ::close(unix_fds[1]);

    // 2. 0.0.0.0:0 bind (e.g. local UI/ephemeral bind) bypasses bridge denial cleanly.
    const int srv_fd = ::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
    ASSERT_GE(srv_fd, 0);
    const auto bind_any = make_v4("0.0.0.0", 0);
    ASSERT_EQ(::bind(srv_fd, reinterpret_cast<const sockaddr*>(&bind_any),
                     sizeof(bind_any)),
              0)
        << std::strerror(errno);
    ASSERT_EQ(::listen(srv_fd, 4), 0);
    sockaddr_in bound_srv{};
    socklen_t bound_len = sizeof(bound_srv);
    ASSERT_EQ(::getsockname(srv_fd, reinterpret_cast<sockaddr*>(&bound_srv),
                            &bound_len),
              0);
    const uint16_t srv_port = ntohs(bound_srv.sin_port);
    ASSERT_GT(srv_port, 0u);

    // 3. 127.0.0.1 connect bypasses bridge denial cleanly.
    const int lo_fd = ::socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_GE(lo_fd, 0);
    const auto lo_target = make_v4("127.0.0.1", srv_port);
    EXPECT_EQ(::connect(lo_fd, reinterpret_cast<const sockaddr*>(&lo_target),
                        sizeof(lo_target)),
              0)
        << std::strerror(errno);
    ::close(lo_fd);
    ::close(srv_fd);

    // 4. Outbound connect to 198.51.100.10:19201 is denied immediately with ENETUNREACH.
    const int deny_fd = ::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
    ASSERT_GE(deny_fd, 0);
    const auto ext_target = make_v4("198.51.100.10", 19201);
    errno = 0;
    EXPECT_EQ(::connect(deny_fd, reinterpret_cast<const sockaddr*>(&ext_target),
                        sizeof(ext_target)),
              -1);
    EXPECT_EQ(errno, ENETUNREACH);
    ::close(deny_fd);

    // Custom deny_errno (EACCES) also propagates cleanly.
    bridge.set_default_deny_errno(EACCES);
    const int deny_eacces_fd = ::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
    ASSERT_GE(deny_eacces_fd, 0);
    errno = 0;
    EXPECT_EQ(::connect(deny_eacces_fd,
                        reinterpret_cast<const sockaddr*>(&ext_target),
                        sizeof(ext_target)),
              -1);
    EXPECT_EQ(errno, EACCES);
    ::close(deny_eacces_fd);

    // 5. Source-IP bind_ip pre-connect bind works for IPv4 & v4-mapped IPv6.
    bridge.set_mode(SteerMode::Mark);
    bridge.set_resolver([](const SteerRequest&) -> std::optional<BridgeDecision> {
        return BridgeDecision{
            .allow = true,
            .bypass = false,
            .mark = 0u,
            .bind_ip = "127.0.0.1",
            .ifname = {},
        };
    });

    const int bind_v4_fd = ::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
    ASSERT_GE(bind_v4_fd, 0);
    const int rc_v4 = ::connect(bind_v4_fd,
                                reinterpret_cast<const sockaddr*>(&ext_target),
                                sizeof(ext_target));
    // Non-blocking connect returns 0 or -1(EINPROGRESS/ENETUNREACH depending on route),
    // but getsockname MUST show local source IP 127.0.0.1 bound by shim.cpp!
    (void)rc_v4;
    sockaddr_in local_v4{};
    socklen_t local_v4_len = sizeof(local_v4);
    ASSERT_EQ(::getsockname(bind_v4_fd,
                            reinterpret_cast<sockaddr*>(&local_v4),
                            &local_v4_len),
              0);
    char ip_buf[INET_ADDRSTRLEN]{};
    ASSERT_NE(::inet_ntop(AF_INET, &local_v4.sin_addr, ip_buf, sizeof(ip_buf)),
              nullptr);
    EXPECT_STREQ(ip_buf, "127.0.0.1");
    EXPECT_NE(ntohs(local_v4.sin_port), 0u);
    ::close(bind_v4_fd);

    // V4-mapped IPv6 socket receiving IPv4 bind_ip ("127.0.0.1") converts to ::ffff:127.0.0.1.
    const int bind_v6_fd = ::socket(AF_INET6, SOCK_STREAM | SOCK_NONBLOCK, 0);
    ASSERT_GE(bind_v6_fd, 0);
    const int v6only = 0;
    ASSERT_EQ(::setsockopt(bind_v6_fd, IPPROTO_IPV6, IPV6_V6ONLY, &v6only,
                           sizeof(v6only)),
              0);
    const auto ext_mapped = make_v6("::ffff:198.51.100.10", 19201);
    (void)::connect(bind_v6_fd,
                    reinterpret_cast<const sockaddr*>(&ext_mapped),
                    sizeof(ext_mapped));
    sockaddr_in6 local_v6{};
    socklen_t local_v6_len = sizeof(local_v6);
    ASSERT_EQ(::getsockname(bind_v6_fd,
                            reinterpret_cast<sockaddr*>(&local_v6),
                            &local_v6_len),
              0);
    char ip6_buf[INET6_ADDRSTRLEN]{};
    ASSERT_NE(::inet_ntop(AF_INET6, &local_v6.sin6_addr, ip6_buf,
                          sizeof(ip6_buf)),
              nullptr);
    EXPECT_STREQ(ip6_buf, "::ffff:127.0.0.1");
    ::close(bind_v6_fd);

    // 6. When mark != 0 and elevated (e.g. unshare -Urn), SO_MARK is applied on socket;
    //    when unprivileged, EPERM is returned cleanly rather than silently leaking.
    bridge.set_mode(SteerMode::Mark);
    bridge.set_resolver([](const SteerRequest&) -> std::optional<BridgeDecision> {
        return BridgeDecision{
            .allow = true,
            .bypass = false,
            .mark = 0x1005u,
            .bind_ip = {},
            .ifname = "lo",
        };
    });
    const int mark_fd = ::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
    ASSERT_GE(mark_fd, 0);
    errno = 0;
    const int mark_rc = ::connect(mark_fd,
                                  reinterpret_cast<const sockaddr*>(&ext_target),
                                  sizeof(ext_target));
    if (::geteuid() == 0) {
        uint32_t observed_mark = 0;
        socklen_t mlen = sizeof(observed_mark);
        ASSERT_EQ(::getsockopt(mark_fd, SOL_SOCKET, SO_MARK, &observed_mark, &mlen), 0);
        EXPECT_EQ(observed_mark, 0x1005u);
    } else {
        EXPECT_EQ(mark_rc, -1);
        EXPECT_EQ(errno, EPERM);
    }
    ::close(mark_fd);

    // 7. Uninstall restores non-bridge behavior cleanly.
    bridge.uninstall_in_process();
    EXPECT_FALSE(bridge.is_installed_in_process());
}

TEST(SteerBridgeInProcessHookTest,
     SupportsBothModeBindTableDenialUdpAndPreMarkedBypass) {
    ::unsetenv("LD_PRELOAD");
    ::unsetenv("JUMPUP_STEER_POLICY");
    ::unsetenv("JUMPUP_STEER_DISABLE");

    SteerPolicyBridge bridge;
    ASSERT_TRUE(bridge.install_in_process());
    bridge.set_mode(SteerMode::Both);
    bridge.update_wan_bindings({
        WanBindEntry{"lo", 0x1007u, "10.201.0.2", ""},
    });

    const auto ext_target = make_v4("198.51.100.10", 19201);

    // 1. SteerMode::Both on TCP + UDP connect(): SO_MARK + SO_BINDTODEVICE + bind_ip ("127.0.0.1")
    bridge.set_resolver([](const SteerRequest&) -> std::optional<BridgeDecision> {
        return BridgeDecision{
            .allow = true,
            .bypass = false,
            .mark = 0x1009u,
            .bind_ip = "127.0.0.1",
            .ifname = "lo",
        };
    });

    for (int stype : {SOCK_STREAM, SOCK_DGRAM}) {
        const int fd = ::socket(AF_INET, stype | SOCK_NONBLOCK, 0);
        ASSERT_GE(fd, 0);
        errno = 0;
        const int rc = ::connect(fd, reinterpret_cast<const sockaddr*>(&ext_target),
                                 sizeof(ext_target));
        if (::geteuid() == 0) {
            uint32_t observed_mark = 0;
            socklen_t mlen = sizeof(observed_mark);
            ASSERT_EQ(::getsockopt(fd, SOL_SOCKET, SO_MARK, &observed_mark, &mlen), 0);
            EXPECT_EQ(observed_mark, 0x1009u);

            char dev[IFNAMSIZ]{};
            socklen_t dlen = sizeof(dev);
            ASSERT_EQ(::getsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, dev, &dlen), 0);
            EXPECT_STREQ(dev, "lo");

            sockaddr_in local_v4{};
            socklen_t llen = sizeof(local_v4);
            ASSERT_EQ(::getsockname(fd, reinterpret_cast<sockaddr*>(&local_v4), &llen), 0);
            char ip_buf[INET_ADDRSTRLEN]{};
            ASSERT_NE(::inet_ntop(AF_INET, &local_v4.sin_addr, ip_buf, sizeof(ip_buf)),
                      nullptr);
            EXPECT_STREQ(ip_buf, "127.0.0.1");
        } else {
            EXPECT_EQ(rc, -1);
            EXPECT_EQ(errno, EPERM);
        }
        ::close(fd);
    }

    // 2. In-process bind() on wan_bindings_ IP applies SO_MARK + SO_BINDTODEVICE
    {
        const int bind_fd = ::socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0);
        ASSERT_GE(bind_fd, 0);
        const int freebind = 1;
        (void)::setsockopt(bind_fd, IPPROTO_IP, IP_FREEBIND, &freebind, sizeof(freebind));
        const auto wan_addr = make_v4("10.201.0.2", 0);
        errno = 0;
        const int brc = ::bind(bind_fd, reinterpret_cast<const sockaddr*>(&wan_addr),
                               sizeof(wan_addr));
        if (::geteuid() == 0) {
            EXPECT_EQ(brc, 0) << std::strerror(errno);
            uint32_t observed_mark = 0;
            socklen_t mlen = sizeof(observed_mark);
            ASSERT_EQ(::getsockopt(bind_fd, SOL_SOCKET, SO_MARK, &observed_mark, &mlen), 0);
            EXPECT_EQ(observed_mark, 0x1007u);

            char dev[IFNAMSIZ]{};
            socklen_t dlen = sizeof(dev);
            ASSERT_EQ(::getsockopt(bind_fd, SOL_SOCKET, SO_BINDTODEVICE, dev, &dlen), 0);
            EXPECT_STREQ(dev, "lo");
        } else {
            EXPECT_EQ(brc, -1);
            EXPECT_EQ(errno, EPERM);
        }
        ::close(bind_fd);
    }

    // 3. Pre-marked socket bypasses denial even when resolver returns nullopt
    std::atomic<int> nullopt_resolver_calls{0};
    bridge.set_default_deny_errno(EACCES);
    bridge.set_resolver([&](const SteerRequest&) -> std::optional<BridgeDecision> {
        ++nullopt_resolver_calls;
        return std::nullopt;
    });
    if (::geteuid() == 0) {
        const int pre_fd = ::socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0);
        ASSERT_GE(pre_fd, 0);
        const uint32_t pre_mark = 0x2222u;
        ASSERT_EQ(::setsockopt(pre_fd, SOL_SOCKET, SO_MARK, &pre_mark, sizeof(pre_mark)), 0);
        errno = 0;
        const int rc = ::connect(pre_fd, reinterpret_cast<const sockaddr*>(&ext_target),
                                 sizeof(ext_target));
        EXPECT_EQ(nullopt_resolver_calls.load(), 0);
        EXPECT_NE(errno, EACCES);
        (void)rc;
        uint32_t after_mark = 0;
        socklen_t mlen = sizeof(after_mark);
        ASSERT_EQ(::getsockopt(pre_fd, SOL_SOCKET, SO_MARK, &after_mark, &mlen), 0);
        EXPECT_EQ(after_mark, 0x2222u);
        ::close(pre_fd);
    }
    bridge.set_default_deny_errno(ENETUNREACH);

    // 4. bind() denial when cdec.allow == 0u sets deny_errno and returns -1 (Defect A2)
    bridge.uninstall_in_process();
    auto deny_bind_cb = +[](void*, const JumpUpSteerCRequest* req,
                            JumpUpSteerCDecision* out) {
        std::memset(out, 0, sizeof(*out));
        if (req->hook == 1u) {
            out->allow = 0u;
            out->bypass = 0u;
            out->deny_errno = EACCES;
        } else {
            out->allow = 1u;
            out->bypass = 1u;
        }
    };
    jumpup_steer_bridge_set_callback(deny_bind_cb, nullptr);
    const int deny_bind_fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    ASSERT_GE(deny_bind_fd, 0);
    const auto wan_addr = make_v4("10.201.0.2", 6881);
    errno = 0;
    EXPECT_EQ(::bind(deny_bind_fd, reinterpret_cast<const sockaddr*>(&wan_addr),
                     sizeof(wan_addr)),
              -1);
    EXPECT_EQ(errno, EACCES);
    ::close(deny_bind_fd);
    jumpup_steer_bridge_clear_callback();
}

TEST(SteerBridgeInProcessHookTest,
     CloseHookPreventsFdReuseAliasingWithPeerScheduler) {
    ::unsetenv("LD_PRELOAD");
    ::unsetenv("JUMPUP_STEER_POLICY");
    ::unsetenv("JUMPUP_STEER_DISABLE");

    auto cfg = std::make_shared<jumpup::config::ConfigManager>();
    jumpup::peer_sched::PeerScheduler sched(cfg);

    auto make_wan_disc = [](std::string name, uint32_t idx, bool enabled) {
        jumpup::net_discover::DiscoveredInterface d{};
        d.platform_info.name = name;
        d.platform_info.native_id = name;
        d.platform_info.ifindex = idx;
        d.platform_info.type = jumpup::platform::PlatformInterfaceType::Virtual;
        d.platform_info.admin_up = true;
        d.platform_info.carrier_up = true;
        d.platform_info.ipv4_addrs.push_back({"127.0.0.1", 8});
        d.policy.enabled = enabled;
        d.policy.max_peers = 1;
        d.policy.target_peers = 1;
        d.effective_fwmark = 0x1000u + idx;
        d.is_eligible_wan = true;
        return d;
    };
    auto make_wan_health = [](std::string name, uint32_t idx) {
        jumpup::health_mon::InterfaceHealth h{};
        h.ifname = name;
        h.native_id = name;
        h.ifindex = idx;
        h.state = jumpup::common::WanState::UP_HEALTHY;
        return h;
    };

    sched.on_interfaces_updated({
        make_wan_disc("lo", 1, true),
        make_wan_disc("wan1", 4, false),
    });
    sched.on_health_updated({
        make_wan_health("lo", 1),
        make_wan_health("wan1", 4),
    });

    SteerPolicyBridge bridge;
    bridge.set_mode(SteerMode::Mark);
    bridge.set_resolver(sched.make_steer_resolver());
    ASSERT_TRUE(bridge.install_in_process());

    const auto ext_target = make_v4("198.51.100.10", 6881);
    const int fd1 = ::socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0);
    ASSERT_GE(fd1, 0);
    (void)::connect(fd1, reinterpret_cast<const sockaddr*>(&ext_target),
                    sizeof(ext_target));

    auto snap_lo = sched.interface_snapshot("lo");
    ASSERT_TRUE(snap_lo.has_value());
    EXPECT_EQ(snap_lo->connecting_peers, 1u);

    // Closing fd1 MUST trigger HookKind::Close -> PeerScheduler::on_peer_closed()
    ::close(fd1);
    snap_lo = sched.interface_snapshot("lo");
    ASSERT_TRUE(snap_lo.has_value());
    EXPECT_EQ(snap_lo->connecting_peers, 0u);

    // Disable "lo" (or mark DEGRADED) and enable "wan1", then allocate a new socket reusing fd1
    sched.on_interfaces_updated({
        make_wan_disc("lo", 1, false),
        make_wan_disc("wan1", 4, true),
    });
    sched.on_health_updated({
        make_wan_health("lo", 1),
        make_wan_health("wan1", 4),
    });

    const int fd2 = ::socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0);
    ASSERT_GE(fd2, 0);
    EXPECT_EQ(fd2, fd1);  // Kernel immediately reused the same fd number

    (void)::connect(fd2, reinterpret_cast<const sockaddr*>(&ext_target),
                    sizeof(ext_target));
    if (::geteuid() == 0) {
        uint32_t observed_mark = 0;
        socklen_t mlen = sizeof(observed_mark);
        ASSERT_EQ(::getsockopt(fd2, SOL_SOCKET, SO_MARK, &observed_mark, &mlen), 0);
        EXPECT_EQ(observed_mark, 0x1004u);
    }
    auto snap_wan1 = sched.interface_snapshot("wan1");
    ASSERT_TRUE(snap_wan1.has_value());
    EXPECT_EQ(snap_wan1->connecting_peers, 1u);
    EXPECT_EQ(sched.interface_snapshot("lo")->connecting_peers, 0u);

    ::close(fd2);
    EXPECT_EQ(sched.interface_snapshot("wan1")->connecting_peers, 0u);

    bridge.uninstall_in_process();
}

TEST(SteerBridgeInProcessHookTest,
     EnforcesMaxPeersAtomicallyUnderConcurrentSteeredConnects) {
    ::unsetenv("LD_PRELOAD");
    ::unsetenv("JUMPUP_STEER_POLICY");
    ::unsetenv("JUMPUP_STEER_DISABLE");

    auto cfg = std::make_shared<jumpup::config::ConfigManager>();
    jumpup::peer_sched::PeerScheduler sched(cfg);

    jumpup::net_discover::DiscoveredInterface d{};
    d.platform_info.name = "lo";
    d.platform_info.native_id = "lo";
    d.platform_info.ifindex = 1;
    d.platform_info.type = jumpup::platform::PlatformInterfaceType::Virtual;
    d.platform_info.admin_up = true;
    d.platform_info.carrier_up = true;
    d.platform_info.ipv4_addrs.push_back({"127.0.0.1", 8});
    d.policy.enabled = true;
    d.policy.max_peers = 2;
    d.policy.target_peers = 2;
    d.effective_fwmark = 0x1001u;
    d.is_eligible_wan = true;
    sched.on_interfaces_updated({d});

    jumpup::health_mon::InterfaceHealth h{};
    h.ifname = "lo";
    h.native_id = "lo";
    h.ifindex = 1;
    h.state = jumpup::common::WanState::UP_HEALTHY;
    sched.on_health_updated({h});

    SteerPolicyBridge bridge;
    bridge.set_mode(SteerMode::Mark);
    bridge.set_default_deny_errno(EACCES);
    bridge.set_resolver(sched.make_steer_resolver());
    ASSERT_TRUE(bridge.install_in_process());

    constexpr int kThreads = 16;
    constexpr int kRounds = 25;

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
    Barrier mid_round(kThreads + 1);
    Barrier close_round(kThreads + 1);
    Barrier end_round(kThreads + 1);
    std::atomic<bool> stop{false};
    std::vector<uint8_t> allowed_flags(kThreads, 0);
    std::vector<uint32_t> observed_marks(kThreads, 0);

    const auto ext_target = make_v4("198.51.100.10", 6881);
    const bool is_root = (::geteuid() == 0);

    std::vector<std::thread> workers;
    workers.reserve(kThreads);
    for (int t = 0; t < kThreads; ++t) {
        workers.emplace_back([&, t]() {
            while (true) {
                start_round.arrive_and_wait();
                if (stop.load(std::memory_order_acquire)) {
                    break;
                }
                const int fd = ::socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0);
                uint8_t allowed = 0;
                uint32_t mark = 0;
                if (fd >= 0) {
                    errno = 0;
                    const int rc = ::connect(
                        fd, reinterpret_cast<const sockaddr*>(&ext_target),
                        sizeof(ext_target));
                    const int err = errno;
                    if (!(rc == -1 && err == EACCES)) {
                        allowed = 1;
                        if (is_root) {
                            socklen_t mlen = sizeof(mark);
                            if (::getsockopt(fd, SOL_SOCKET, SO_MARK, &mark, &mlen) != 0) {
                                mark = 0;
                            }
                        }
                    }
                }
                allowed_flags[static_cast<std::size_t>(t)] = allowed;
                observed_marks[static_cast<std::size_t>(t)] = mark;

                mid_round.arrive_and_wait();
                close_round.arrive_and_wait();
                if (fd >= 0) {
                    ::close(fd);
                }
                end_round.arrive_and_wait();
            }
        });
    }

    for (int r = 0; r < kRounds; ++r) {
        std::fill(allowed_flags.begin(), allowed_flags.end(), 0);
        std::fill(observed_marks.begin(), observed_marks.end(), 0);
        start_round.arrive_and_wait();
        mid_round.arrive_and_wait();

        uint32_t allowed_count = 0;
        for (int t = 0; t < kThreads; ++t) {
            if (allowed_flags[static_cast<std::size_t>(t)] != 0u) {
                ++allowed_count;
                if (is_root) {
                    EXPECT_EQ(observed_marks[static_cast<std::size_t>(t)], 0x1001u)
                        << "round=" << r << " thread=" << t;
                }
            }
        }
        EXPECT_EQ(allowed_count, 2u) << "round=" << r;
        const auto snap = sched.interface_snapshot("lo");
        ASSERT_TRUE(snap.has_value());
        EXPECT_EQ(snap->connecting_peers, allowed_count) << "round=" << r;

        close_round.arrive_and_wait();
        end_round.arrive_and_wait();

        EXPECT_EQ(sched.interface_snapshot("lo")->connecting_peers, 0u)
            << "round=" << r;
    }

    stop.store(true, std::memory_order_release);
    start_round.arrive_and_wait();
    for (auto& w : workers) {
        w.join();
    }

    bridge.uninstall_in_process();
}

TEST(SteerBridgeInProcessHookTest,
     AppliesSoMarkOnBindEvenWhenSoBindToDeviceIsPreSet) {
    ::unsetenv("LD_PRELOAD");
    ::unsetenv("JUMPUP_STEER_POLICY");
    ::unsetenv("JUMPUP_STEER_DISABLE");

    SteerPolicyBridge bridge;
    ASSERT_TRUE(bridge.install_in_process());
    bridge.set_mode(SteerMode::Both);
    bridge.set_allow_unpriv_fallback(false);
    bridge.update_wan_bindings({
        WanBindEntry{"lo", 0x1007u, "10.201.0.2", ""},
    });

    const auto wan_addr = make_v4("10.201.0.2", 0);

    // 1. Socket with SO_BINDTODEVICE="lo" pre-set and SO_MARK==0 MUST still go
    //    through SteerPolicyBridge on bind() and apply SO_MARK (or fail EPERM
    //    cleanly when unprivileged with allow_unpriv_fallback=false).
    {
        const int fd = ::socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0);
        ASSERT_GE(fd, 0);
        const int freebind = 1;
        ASSERT_EQ(::setsockopt(fd, IPPROTO_IP, IP_FREEBIND, &freebind, sizeof(freebind)), 0);
        ASSERT_EQ(::setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, "lo", 3), 0);

        uint32_t pre_mark = 99u;
        socklen_t mlen = sizeof(pre_mark);
        ASSERT_EQ(::getsockopt(fd, SOL_SOCKET, SO_MARK, &pre_mark, &mlen), 0);
        EXPECT_EQ(pre_mark, 0u);

        errno = 0;
        const int rc = ::bind(fd, reinterpret_cast<const sockaddr*>(&wan_addr),
                              sizeof(wan_addr));
        if (::geteuid() == 0) {
            EXPECT_EQ(rc, 0) << std::strerror(errno);
            uint32_t observed_mark = 0;
            mlen = sizeof(observed_mark);
            ASSERT_EQ(::getsockopt(fd, SOL_SOCKET, SO_MARK, &observed_mark, &mlen), 0);
            EXPECT_EQ(observed_mark, 0x1007u);

            char dev[IFNAMSIZ]{};
            socklen_t dlen = sizeof(dev);
            ASSERT_EQ(::getsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, dev, &dlen), 0);
            EXPECT_STREQ(dev, "lo");
        } else {
            EXPECT_EQ(rc, -1);
            EXPECT_EQ(errno, EPERM);
        }
        ::close(fd);
    }

    // 2. With allow_unpriv_fallback=true and SO_BINDTODEVICE="lo" already set,
    //    unprivileged bind() falls back cleanly without failing on redundant
    //    SO_BINDTODEVICE, while elevated bind() still applies SO_MARK.
    bridge.set_allow_unpriv_fallback(true);
    {
        const int fd = ::socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0);
        ASSERT_GE(fd, 0);
        const int freebind = 1;
        ASSERT_EQ(::setsockopt(fd, IPPROTO_IP, IP_FREEBIND, &freebind, sizeof(freebind)), 0);
        ASSERT_EQ(::setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, "lo", 3), 0);

        errno = 0;
        const int rc = ::bind(fd, reinterpret_cast<const sockaddr*>(&wan_addr),
                              sizeof(wan_addr));
        EXPECT_EQ(rc, 0) << std::strerror(errno);

        char dev[IFNAMSIZ]{};
        socklen_t dlen = sizeof(dev);
        ASSERT_EQ(::getsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, dev, &dlen), 0);
        EXPECT_STREQ(dev, "lo");

        if (::geteuid() == 0) {
            uint32_t observed_mark = 0;
            socklen_t mlen = sizeof(observed_mark);
            ASSERT_EQ(::getsockopt(fd, SOL_SOCKET, SO_MARK, &observed_mark, &mlen), 0);
            EXPECT_EQ(observed_mark, 0x1007u);
        }
        ::close(fd);
    }

    // 3. Socket with SO_MARK != 0 pre-set still bypasses SteerPolicyBridge on bind().
    if (::geteuid() == 0) {
        const int fd = ::socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0);
        ASSERT_GE(fd, 0);
        const int freebind = 1;
        ASSERT_EQ(::setsockopt(fd, IPPROTO_IP, IP_FREEBIND, &freebind, sizeof(freebind)), 0);
        const uint32_t custom_mark = 0x3333u;
        ASSERT_EQ(::setsockopt(fd, SOL_SOCKET, SO_MARK, &custom_mark, sizeof(custom_mark)), 0);

        EXPECT_EQ(::bind(fd, reinterpret_cast<const sockaddr*>(&wan_addr),
                         sizeof(wan_addr)),
                  0)
            << std::strerror(errno);
        uint32_t observed_mark = 0;
        socklen_t mlen = sizeof(observed_mark);
        ASSERT_EQ(::getsockopt(fd, SOL_SOCKET, SO_MARK, &observed_mark, &mlen), 0);
        EXPECT_EQ(observed_mark, custom_mark);
        ::close(fd);
    }

    // 4. connect() continues to treat SO_BINDTODEVICE as pre-bound bypass.
    {
        std::atomic<int> resolver_calls{0};
        bridge.set_allow_unpriv_fallback(false);
        bridge.set_default_deny_errno(EACCES);
        bridge.set_resolver([&](const SteerRequest&) -> std::optional<BridgeDecision> {
            ++resolver_calls;
            return std::nullopt;
        });
        const int conn_fd = ::socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0);
        ASSERT_GE(conn_fd, 0);
        ASSERT_EQ(::setsockopt(conn_fd, SOL_SOCKET, SO_BINDTODEVICE, "lo", 3), 0);
        const auto ext_target = make_v4("198.51.100.10", 19201);
        errno = 0;
        (void)::connect(conn_fd, reinterpret_cast<const sockaddr*>(&ext_target),
                        sizeof(ext_target));
        EXPECT_EQ(resolver_calls.load(), 0);
        EXPECT_NE(errno, EACCES);
        ::close(conn_fd);
    }

    bridge.uninstall_in_process();
}

TEST(SteerBridgeInProcessHookTest,
     PreBoundAnyAndLoopbackSocketsReusePortOnRedirect) {
    ::unsetenv("LD_PRELOAD");
    ::unsetenv("JUMPUP_STEER_POLICY");
    ::unsetenv("JUMPUP_STEER_DISABLE");

    const int listen_fd = ::socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_GE(listen_fd, 0);
    const int one = 1;
    ASSERT_EQ(::setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one)), 0);
    const auto lo_listen = make_v4("127.0.0.1", 0);
    ASSERT_EQ(::bind(listen_fd, reinterpret_cast<const sockaddr*>(&lo_listen),
                     sizeof(lo_listen)),
              0);
    ASSERT_EQ(::listen(listen_fd, 4), 0);
    sockaddr_in bound_listen{};
    socklen_t blen = sizeof(bound_listen);
    ASSERT_EQ(::getsockname(listen_fd, reinterpret_cast<sockaddr*>(&bound_listen), &blen), 0);
    const uint16_t relay_port = ntohs(bound_listen.sin_port);
    ASSERT_NE(relay_port, 0u);

    SteerPolicyBridge bridge;
    ASSERT_TRUE(bridge.install_in_process());

    std::atomic<uint16_t> registered_port{0};
    std::atomic<int> close_events{0};
    bridge.set_allow_unpriv_fallback(true);
    bridge.set_resolver([&](const SteerRequest& req) -> std::optional<BridgeDecision> {
        BridgeDecision allow_dec{};
        if (req.hook == HookKind::Bind) {
            return allow_dec;
        }
        if (req.hook == HookKind::RedirectRegister) {
            registered_port.store(req.local_bound_port, std::memory_order_release);
            return allow_dec;
        }
        if (req.hook == HookKind::Close) {
            close_events.fetch_add(1, std::memory_order_relaxed);
            return allow_dec;
        }
        if (req.hook == HookKind::Connect && req.addr_str == "198.51.100.10" &&
            req.port == 19050u) {
            BridgeDecision dec{};
            dec.allow = true;
            dec.redirect = true;
            dec.redirect_port = relay_port;
            return dec;
        }
        return allow_dec;
    });

    // 1. Pre-bind 0.0.0.0:0 before connect() (libtorrent pattern): must reuse the
    //    kernel-assigned port without failing on a second bind(127.0.0.1:0).
    {
        const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
        ASSERT_GE(fd, 0);
        const auto any_addr = make_v4("0.0.0.0", 0);
        ASSERT_EQ(::bind(fd, reinterpret_cast<const sockaddr*>(&any_addr),
                         sizeof(any_addr)),
                  0)
            << std::strerror(errno);
        sockaddr_in pre_bound{};
        socklen_t pblen = sizeof(pre_bound);
        ASSERT_EQ(::getsockname(fd, reinterpret_cast<sockaddr*>(&pre_bound), &pblen), 0);
        const uint16_t pre_port = ntohs(pre_bound.sin_port);
        ASSERT_NE(pre_port, 0u);

        const auto peer_dst = make_v4("198.51.100.10", 19050);
        ASSERT_EQ(::connect(fd, reinterpret_cast<const sockaddr*>(&peer_dst),
                            sizeof(peer_dst)),
                  0)
            << std::strerror(errno);
        EXPECT_EQ(registered_port.load(std::memory_order_acquire), pre_port);

        sockaddr_in accepted_peer{};
        socklen_t alen = sizeof(accepted_peer);
        const int acc_fd = ::accept(listen_fd,
                                    reinterpret_cast<sockaddr*>(&accepted_peer), &alen);
        ASSERT_GE(acc_fd, 0) << std::strerror(errno);
        EXPECT_EQ(ntohs(accepted_peer.sin_port), pre_port);
        ::close(acc_fd);
        ::close(fd);
        EXPECT_GE(close_events.load(std::memory_order_relaxed), 1);
    }

    // 2. Pre-bind to a non-INADDR_ANY / non-127.0.0.1 address must fail cleanly with EINVAL.
    {
        const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
        ASSERT_GE(fd, 0);
        const auto lo2_addr = make_v4("127.0.0.2", 0);
        ASSERT_EQ(::bind(fd, reinterpret_cast<const sockaddr*>(&lo2_addr),
                         sizeof(lo2_addr)),
                  0)
            << std::strerror(errno);
        const auto peer_dst = make_v4("198.51.100.10", 19050);
        errno = 0;
        EXPECT_EQ(::connect(fd, reinterpret_cast<const sockaddr*>(&peer_dst),
                            sizeof(peer_dst)),
                  -1);
        EXPECT_EQ(errno, EINVAL);
        ::close(fd);
    }

    bridge.uninstall_in_process();
    ::close(listen_fd);
}

TEST(SteerBridgeInProcessHookTest,
     UnprivBindModeAndDeduplicatedFallbackWarningWithoutLdPreload) {
    ::unsetenv("LD_PRELOAD");
    ::unsetenv("JUMPUP_STEER_POLICY");
    ::unsetenv("JUMPUP_STEER_DISABLE");
    const auto ext_target = make_v4("198.51.100.10", 19201);

    if (std::getenv("JUMPUP_STEER_DEDUP_CHILD") != nullptr) {
        SteerPolicyBridge child_bridge;
        ASSERT_TRUE(child_bridge.install_in_process());
        child_bridge.set_mode(SteerMode::Mark);
        child_bridge.set_allow_unpriv_fallback(true);
        child_bridge.set_resolver(
            [](const SteerRequest&) -> std::optional<BridgeDecision> {
                return BridgeDecision{
                    .allow = true,
                    .bypass = false,
                    .mark = 0x1005u,
                    .bind_ip = "127.0.0.1",
                    .ifname = "lo",
                };
            });

        for (int i = 0; i < 3; ++i) {
            const int fd = ::socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0);
            ASSERT_GE(fd, 0);
            const int rc = ::connect(
                fd, reinterpret_cast<const sockaddr*>(&ext_target),
                sizeof(ext_target));
            if (rc == -1) {
                EXPECT_NE(errno, EPERM);
            }
            ::close(fd);
        }
        child_bridge.uninstall_in_process();
        return;
    }

    const char* preload = std::getenv("LD_PRELOAD");
    EXPECT_TRUE(preload == nullptr ||
                std::string_view(preload).find("jumpup_steer") ==
                    std::string_view::npos);

    SteerPolicyBridge bridge;
    ASSERT_TRUE(bridge.install_in_process());
    bridge.set_mode(SteerMode::Bind);
    bridge.set_allow_unpriv_fallback(true);
    bridge.set_resolver([](const SteerRequest&) -> std::optional<BridgeDecision> {
        return BridgeDecision{
            .allow = true,
            .bypass = false,
            .mark = 0x1005u,
            .bind_ip = "127.0.0.1",
            .ifname = "lo",
        };
    });

    for (int stype : {SOCK_STREAM, SOCK_DGRAM}) {
        const int fd = ::socket(AF_INET, stype | SOCK_NONBLOCK, 0);
        ASSERT_GE(fd, 0);
        errno = 0;
        const int rc = ::connect(fd, reinterpret_cast<const sockaddr*>(&ext_target),
                                 sizeof(ext_target));
        if (rc == -1) {
            EXPECT_NE(errno, EPERM);
        }

        char dev[IFNAMSIZ]{};
        socklen_t dlen = sizeof(dev);
        ASSERT_EQ(::getsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, dev, &dlen), 0);
        EXPECT_STREQ(dev, "lo");

        sockaddr_in local_v4{};
        socklen_t llen = sizeof(local_v4);
        ASSERT_EQ(::getsockname(fd, reinterpret_cast<sockaddr*>(&local_v4), &llen),
                  0);
        char ip_buf[INET_ADDRSTRLEN]{};
        ASSERT_NE(::inet_ntop(AF_INET, &local_v4.sin_addr, ip_buf, sizeof(ip_buf)),
                  nullptr);
        EXPECT_STREQ(ip_buf, "127.0.0.1");
        ::close(fd);
    }

    bridge.uninstall_in_process();

    // Verify stderr fallback warning deduplication vs JUMPUP_STEER_LOG in a
    // clean re-execed child process so g_warned_mark_fallback starts at false.
    if (::geteuid() != 0) {
        const std::string log_path =
            "/tmp/jumpup_steer_dedup_" + std::to_string(::getpid()) + ".log";
        ::unlink(log_path.c_str());

        int stderr_pipe[2]{-1, -1};
        ASSERT_EQ(::pipe(stderr_pipe), 0);
        const pid_t pid = ::fork();
        ASSERT_GE(pid, 0);
        if (pid == 0) {
            ::close(stderr_pipe[0]);
            if (::dup2(stderr_pipe[1], STDERR_FILENO) < 0) {
                ::_exit(10);
            }
            ::close(stderr_pipe[1]);
            ::setenv("JUMPUP_STEER_LOG", log_path.c_str(), 1);
            ::setenv("JUMPUP_STEER_DEDUP_CHILD", "1", 1);
            ::execl(
                "/proc/self/exe",
                "/proc/self/exe",
                "--gtest_filter=SteerBridgeInProcessHookTest.UnprivBindModeAndDeduplicatedFallbackWarningWithoutLdPreload",
                nullptr);
            ::_exit(127);
        }

        ::close(stderr_pipe[1]);
        std::string stderr_out;
        char buf[512]{};
        while (true) {
            const ssize_t n = ::read(stderr_pipe[0], buf, sizeof(buf));
            if (n > 0) {
                stderr_out.append(buf, static_cast<std::size_t>(n));
            } else if (n < 0 && errno == EINTR) {
                continue;
            } else {
                break;
            }
        }
        ::close(stderr_pipe[0]);

        int status = 0;
        ASSERT_EQ(::waitpid(pid, &status, 0), pid);
        ASSERT_TRUE(WIFEXITED(status));
        EXPECT_EQ(WEXITSTATUS(status), 0);

        auto count_occurrences = [](std::string_view hay,
                                    std::string_view needle) {
            std::size_t count = 0;
            std::size_t pos = 0;
            while ((pos = hay.find(needle, pos)) != std::string_view::npos) {
                ++count;
                pos += needle.size();
            }
            return count;
        };

        const std::string_view needle = "falling back to SO_BINDTODEVICE(lo)";
        EXPECT_EQ(count_occurrences(stderr_out, needle), 1u) << stderr_out;

        std::ifstream ifs(log_path);
        ASSERT_TRUE(ifs.is_open());
        std::string file_log((std::istreambuf_iterator<char>(ifs)),
                             std::istreambuf_iterator<char>());
        ::unlink(log_path.c_str());
        EXPECT_EQ(count_occurrences(file_log, needle), 3u) << file_log;
    }
}

}  // namespace
