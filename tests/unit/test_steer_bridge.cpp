#include "jumpup/steer/steer_policy_bridge.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <gtest/gtest.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <thread>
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

TEST(SteerPolicyBridgeTest, BypassesLoopbackUnspecifiedAndNonInet) {
    SteerPolicyBridge bridge;
    // Resolver denies everything if called; special addresses must bypass first.
    bridge.set_resolver([](const SteerRequest&) -> std::optional<BridgeDecision> {
        return std::nullopt;
    });

    sockaddr_un sun{};
    sun.sun_family = AF_UNIX;
    const auto d_unix = bridge.evaluate(
        reinterpret_cast<const sockaddr*>(&sun), sizeof(sun), HookKind::Connect);
    EXPECT_TRUE(d_unix.allow);
    EXPECT_TRUE(d_unix.bypass);

    for (const char* ip : {"127.0.0.1", "127.1.2.3", "0.0.0.0"}) {
        const auto s4 = make_v4(ip, 8080);
        const auto d_conn = bridge.evaluate(
            reinterpret_cast<const sockaddr*>(&s4), sizeof(s4), HookKind::Connect);
        EXPECT_TRUE(d_conn.allow);
        EXPECT_TRUE(d_conn.bypass);

        const auto d_bind = bridge.evaluate(
            reinterpret_cast<const sockaddr*>(&s4), sizeof(s4), HookKind::Bind);
        EXPECT_TRUE(d_bind.allow);
        EXPECT_TRUE(d_bind.bypass);
    }

    for (const char* ip6 : {"::1", "::", "::ffff:127.0.0.1", "::ffff:0.0.0.0"}) {
        const auto s6 = make_v6(ip6, 8080);
        const auto d_conn = bridge.evaluate(
            reinterpret_cast<const sockaddr*>(&s6), sizeof(s6), HookKind::Connect);
        EXPECT_TRUE(d_conn.allow);
        EXPECT_TRUE(d_conn.bypass);

        const auto d_bind = bridge.evaluate(
            reinterpret_cast<const sockaddr*>(&s6), sizeof(s6), HookKind::Bind);
        EXPECT_TRUE(d_bind.allow);
        EXPECT_TRUE(d_bind.bypass);
    }
}

TEST(SteerPolicyBridgeTest, DeniesOutboundConnectWhenNoEligibleWan) {
    SteerPolicyBridge bridge;
    bridge.set_resolver([](const SteerRequest&) -> std::optional<BridgeDecision> {
        return std::nullopt;
    });

    const auto peer4 = make_v4("198.51.100.10", 6881);
    const auto dec4 = bridge.evaluate(
        reinterpret_cast<const sockaddr*>(&peer4), sizeof(peer4), HookKind::Connect);
    EXPECT_FALSE(dec4.allow);
    EXPECT_FALSE(dec4.bypass);
    EXPECT_EQ(dec4.deny_errno, ENETUNREACH);

    bridge.set_default_deny_errno(EACCES);
    const auto peer6 = make_v6("fd00:9999::10", 6881);
    const auto dec6 = bridge.evaluate(
        reinterpret_cast<const sockaddr*>(&peer6), sizeof(peer6), HookKind::Connect);
    EXPECT_FALSE(dec6.allow);
    EXPECT_EQ(dec6.deny_errno, EACCES);

    // When deny_when_no_eligible is disabled, passes through as bypass.
    bridge.set_deny_when_no_eligible(false);
    const auto dec_allow = bridge.evaluate(
        reinterpret_cast<const sockaddr*>(&peer4), sizeof(peer4), HookKind::Connect);
    EXPECT_TRUE(dec_allow.allow);
    EXPECT_TRUE(dec_allow.bypass);
}

TEST(SteerPolicyBridgeTest, UsesResolverAndFillsBindIpAndMatchesWanBindTable) {
    SteerPolicyBridge bridge;
    bridge.update_wan_bindings({
        WanBindEntry{"wan0", 0x1003u, "10.201.0.2", "fd00:201::2"},
        WanBindEntry{"wan1", 0x1004u, "10.202.0.2", "fd00:202::2"},
    });

    bridge.set_resolver([](const SteerRequest& req) -> std::optional<BridgeDecision> {
        EXPECT_EQ(req.hook, HookKind::Connect);
        if (req.family == AddressFamily::IPv4) {
            return BridgeDecision{
                .allow = true,
                .bypass = false,
                .mark = 0x1003u,
                .bind_ip = {},
                .ifname = "wan0",
            };
        }
        return BridgeDecision{
            .allow = true,
            .bypass = false,
            .mark = 0x1004u,
            .bind_ip = {},
            .ifname = "wan1",
        };
    });

    // V4 connect
    const auto peer4 = make_v4("198.51.100.10", 19201);
    const auto d4 = bridge.evaluate(reinterpret_cast<const sockaddr*>(&peer4),
                                    sizeof(peer4),
                                    HookKind::Connect,
                                    SteerProtocol::Tcp,
                                    42u);
    EXPECT_TRUE(d4.allow);
    EXPECT_FALSE(d4.bypass);
    EXPECT_EQ(d4.mark, 0x1003u);
    EXPECT_EQ(d4.ifname, "wan0");
    EXPECT_EQ(d4.bind_ip, "10.201.0.2");

    // V4-mapped IPv6 normalizes to IPv4
    const auto mapped = make_v6("::ffff:198.51.100.10", 19201);
    const auto dm = bridge.evaluate(reinterpret_cast<const sockaddr*>(&mapped),
                                    sizeof(mapped),
                                    HookKind::Connect);
    EXPECT_EQ(dm.mark, 0x1003u);
    EXPECT_EQ(dm.bind_ip, "10.201.0.2");

    // Native V6 connect
    const auto peer6 = make_v6("fd00:9999::10", 18092);
    const auto d6 = bridge.evaluate(reinterpret_cast<const sockaddr*>(&peer6),
                                    sizeof(peer6),
                                    HookKind::Connect);
    EXPECT_EQ(d6.mark, 0x1004u);
    EXPECT_EQ(d6.ifname, "wan1");
    EXPECT_EQ(d6.bind_ip, "fd00:202::2");

    // Explicit WAN IP bind() marks socket via WAN binding table (including canonical v6 variants)
    const auto bind_v4 = make_v4("10.201.0.2", 6881);
    const auto db4 = bridge.evaluate(reinterpret_cast<const sockaddr*>(&bind_v4),
                                     sizeof(bind_v4),
                                     HookKind::Bind);
    EXPECT_TRUE(db4.allow);
    EXPECT_FALSE(db4.bypass);
    EXPECT_EQ(db4.mark, 0x1003u);
    EXPECT_EQ(db4.ifname, "wan0");
    EXPECT_TRUE(db4.bind_ip.empty());

    const auto bind_v6 = make_v6("fd00:202:0:0::2", 6881);
    const auto db6 = bridge.evaluate(reinterpret_cast<const sockaddr*>(&bind_v6),
                                     sizeof(bind_v6),
                                     HookKind::Bind);
    EXPECT_TRUE(db6.allow);
    EXPECT_FALSE(db6.bypass);
    EXPECT_EQ(db6.mark, 0x1004u);
    EXPECT_EQ(db6.ifname, "wan1");
}

TEST(SteerPolicyBridgeTest, FallbackPolicyAndUnitTestsHaveNoShimLoaded) {
    SteerPolicyBridge bridge;
    // jumpup_unit_tests intentionally does NOT link libjumpup_steer.so.
    EXPECT_FALSE(bridge.install_in_process());
    EXPECT_FALSE(bridge.is_installed_in_process());

    auto pol = SteerPolicy::parse("198.51.100.10:19201=0x1005:wan0");
    ASSERT_TRUE(pol.has_value());
    bridge.set_fallback_policy(std::move(pol).value());
    bridge.update_wan_bindings({WanBindEntry{"wan0", 0x1005u, "10.201.0.2", ""}});

    const auto target = make_v4("198.51.100.10", 19201);
    const auto dec = bridge.evaluate(
        reinterpret_cast<const sockaddr*>(&target), sizeof(target), HookKind::Connect);
    EXPECT_TRUE(dec.allow);
    EXPECT_FALSE(dec.bypass);
    EXPECT_EQ(dec.mark, 0x1005u);
    EXPECT_EQ(dec.bind_ip, "10.201.0.2");

    const auto other = make_v4("203.0.113.99", 80);
    const auto dec_other = bridge.evaluate(
        reinterpret_cast<const sockaddr*>(&other), sizeof(other), HookKind::Connect);
    EXPECT_FALSE(dec_other.allow);
    EXPECT_EQ(dec_other.deny_errno, ENETUNREACH);
}

TEST(SteerPolicyBridgeTest, ConcurrentEvaluateAndUpdatesAreThreadSafe) {
    SteerPolicyBridge bridge;
    bridge.update_wan_bindings({WanBindEntry{"wan0", 0x1003u, "10.201.0.2", ""}});
    bridge.set_resolver([](const SteerRequest&) {
        return BridgeDecision{true, false, 0x1003u, "", "wan0", ENETUNREACH};
    });

    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&]() {
            const auto ep = make_v4("198.51.100.10", 6881);
            for (int i = 0; i < 250; ++i) {
                const auto d = bridge.evaluate(
                    reinterpret_cast<const sockaddr*>(&ep), sizeof(ep), HookKind::Connect);
                EXPECT_TRUE(d.allow);
            }
        });
    }
    for (int i = 0; i < 50; ++i) {
        bridge.update_wan_bindings({WanBindEntry{"wan0", 0x1003u, "10.201.0.2", ""}});
    }
    for (auto& th : threads) {
        th.join();
    }
}

}  // namespace
