#include "jumpup/steer/policy.hpp"
#include "jumpup_steer_probe_types.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <gtest/gtest.h>
#include <netinet/in.h>
#include <string>
#include <sys/socket.h>
#include <sys/un.h>
#include <vector>

namespace {

using namespace jumpup::steer;
using namespace jumpup::steer::probe;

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

TEST(SteerModeTest, ParsesModesAndConvertsToString) {
    EXPECT_EQ(parse_steer_mode("mark"), SteerMode::Mark);
    EXPECT_EQ(parse_steer_mode("BIND"), SteerMode::Bind);
    EXPECT_EQ(parse_steer_mode(" both "), SteerMode::Both);
    EXPECT_EQ(parse_steer_mode(""), std::nullopt);
    EXPECT_EQ(parse_steer_mode("unknown"), std::nullopt);

    EXPECT_EQ(to_string(SteerMode::Mark), "mark");
    EXPECT_EQ(to_string(SteerMode::Bind), "bind");
    EXPECT_EQ(to_string(SteerMode::Both), "both");
}

TEST(SteerConfigTest, ParsesBooleansAndConfigFields) {
    EXPECT_FALSE(parse_env_bool(nullptr, false));
    EXPECT_TRUE(parse_env_bool(nullptr, true));
    EXPECT_FALSE(parse_env_bool("", false));
    EXPECT_TRUE(parse_env_bool("1", false));
    EXPECT_TRUE(parse_env_bool("TRUE", false));
    EXPECT_TRUE(parse_env_bool("yes", false));
    EXPECT_FALSE(parse_env_bool("0", true));
    EXPECT_FALSE(parse_env_bool("false", true));
    EXPECT_FALSE(parse_env_bool("garbage", false));

    const auto defaults = build_steer_config(nullptr, nullptr, nullptr, nullptr);
    EXPECT_FALSE(defaults.disabled);
    EXPECT_EQ(defaults.mode, SteerMode::Both);
    EXPECT_FALSE(defaults.allow_unpriv_fallback);
    EXPECT_TRUE(defaults.log_path.empty());
    EXPECT_TRUE(defaults.mode_warning.empty());

    const auto custom = build_steer_config("1", "mark", "1", "/tmp/steer.log");
    EXPECT_TRUE(custom.disabled);
    EXPECT_EQ(custom.mode, SteerMode::Mark);
    EXPECT_TRUE(custom.allow_unpriv_fallback);
    EXPECT_EQ(custom.log_path, "/tmp/steer.log");
    EXPECT_TRUE(custom.mode_warning.empty());

    const auto bad_mode = build_steer_config("0", "weird", "0", "");
    EXPECT_FALSE(bad_mode.disabled);
    EXPECT_EQ(bad_mode.mode, SteerMode::Both);
    EXPECT_FALSE(bad_mode.mode_warning.empty());
}

TEST(SteerPolicyParseValidTest, ParsesEmptyAndValidMultiRulePolicies) {
    const auto empty_pol = SteerPolicy::parse("  ; ; ");
    ASSERT_TRUE(empty_pol.has_value());
    EXPECT_TRUE(empty_pol.value().empty());

    const auto pol = SteerPolicy::parse(
        "198.51.100.10:19201=0x1005:wan0;"
        "198.51.100.0/24:*=4098:wan1;"
        "10.201.0.2=0x1003:eth0.100;"
        "[fd00:201::1]:6881=0x1004:tun_mptcp;"
        "fd00:9999::/64=0x1006:br-0fe7;"
        "[fd00:1234::/48]:443=0x1007:123456789012345;"
        "*=0x1005:wan0");
    ASSERT_TRUE(pol.has_value()) << pol.error().message;
    EXPECT_EQ(pol.value().rules().size(), 7u);
    EXPECT_EQ(pol.value().rules()[0].mark, 0x1005u);
    EXPECT_EQ(pol.value().rules()[0].port, 19201u);
    EXPECT_EQ(pol.value().rules()[1].mark, 4098u);
    EXPECT_EQ(pol.value().rules()[1].prefix_len, 24u);
    EXPECT_EQ(pol.value().rules()[6].kind, MatchKind::Wildcard);
}

TEST(SteerPolicyParseMalformedTest, RejectsMalformedSyntaxAndInvalidFields) {
    const char* bad_policies[] = {
        "bad:::syntax===???",
        "198.51.100.10:19201",
        "=0x1005:wan0",
        "198.51.100.10:19201=",
        "198.51.100.10:19201=0x1005",
        "198.51.100.10:19201=0:wan0",
        "198.51.100.10:19201=0x100000000:wan0",
        "198.51.100.10:19201=abc:wan0",
        "198.51.100.10:0=0x1005:wan0",
        "198.51.100.10:65536=0x1005:wan0",
        "198.51.100.999:80=0x1005:wan0",
        "198.51.100.0/33=0x1005:wan0",
        "fd00::/129=0x1005:wan0",
        "[fd00::1:6881=0x1005:wan0",
        "198.51.100.10:19201=0x1005:../all",
        "198.51.100.10:19201=0x1005:1234567890123456",
        "198.51.100.10:19201=0x1005:wan/0",
        "198.51.100.10:19201=0x1005:wan0=extra",
    };

    for (const char* raw : bad_policies) {
        const auto res = SteerPolicy::parse(raw);
        ASSERT_FALSE(res.has_value()) << "Expected parse error for: " << raw;
        EXPECT_EQ(res.error().err_no, EINVAL);
    }
}

TEST(SteerPolicyMatchPrecedenceTest, SelectsMostSpecificRuleAndHandlesMappedV6) {
    const auto pol_res = SteerPolicy::parse(
        "*=0x1001:wan0;"
        "198.51.100.42/24=0x1002:wan1;"
        "198.51.100.0/25:443=0x1003:wan2;"
        "198.51.100.10=0x1004:wan3;"
        "198.51.100.10:19201=0x1005:wan4;"
        "[fd00:9999::/64]:18092=0x1006:wan5");
    ASSERT_TRUE(pol_res.has_value()) << pol_res.error().message;
    const auto& pol = pol_res.value();

    const auto ep_exact = make_v4("198.51.100.10", 19201);
    const auto d_exact = pol.match(reinterpret_cast<const sockaddr*>(&ep_exact), sizeof(ep_exact), HookKind::Connect);
    ASSERT_TRUE(d_exact.has_value());
    EXPECT_EQ(d_exact->mark, 0x1005u);
    EXPECT_EQ(d_exact->iface, "wan4");

    const auto ep_ip_any = make_v4("198.51.100.10", 443);
    const auto d_ip_any = pol.match(reinterpret_cast<const sockaddr*>(&ep_ip_any), sizeof(ep_ip_any), HookKind::Connect);
    ASSERT_TRUE(d_ip_any.has_value());
    EXPECT_EQ(d_ip_any->mark, 0x1004u);
    EXPECT_EQ(d_ip_any->iface, "wan3");

    const auto ep_cidr_port = make_v4("198.51.100.11", 443);
    const auto d_cidr_port = pol.match(reinterpret_cast<const sockaddr*>(&ep_cidr_port), sizeof(ep_cidr_port), HookKind::Connect);
    ASSERT_TRUE(d_cidr_port.has_value());
    EXPECT_EQ(d_cidr_port->mark, 0x1003u);

    const auto ep_cidr_any = make_v4("198.51.100.200", 8080);
    const auto d_cidr_any = pol.match(reinterpret_cast<const sockaddr*>(&ep_cidr_any), sizeof(ep_cidr_any), HookKind::Connect);
    ASSERT_TRUE(d_cidr_any.has_value());
    EXPECT_EQ(d_cidr_any->mark, 0x1002u);

    const auto ep_wild = make_v4("203.0.113.5", 80);
    const auto d_wild = pol.match(reinterpret_cast<const sockaddr*>(&ep_wild), sizeof(ep_wild), HookKind::Connect);
    ASSERT_TRUE(d_wild.has_value());
    EXPECT_EQ(d_wild->mark, 0x1001u);

    const auto ep_mapped = make_v6("::ffff:198.51.100.10", 19201);
    const auto d_mapped = pol.match(reinterpret_cast<const sockaddr*>(&ep_mapped), sizeof(ep_mapped), HookKind::Connect);
    ASSERT_TRUE(d_mapped.has_value());
    EXPECT_EQ(d_mapped->mark, 0x1005u);

    const auto ep_v6 = make_v6("fd00:9999::10", 18092);
    const auto d_v6 = pol.match(reinterpret_cast<const sockaddr*>(&ep_v6), sizeof(ep_v6), HookKind::Connect);
    ASSERT_TRUE(d_v6.has_value());
    EXPECT_EQ(d_v6->mark, 0x1006u);
    EXPECT_EQ(d_v6->iface, "wan5");
}

TEST(SteerPolicyBypassTest, BypassesAfUnixLoopbackAndBindSpecialCases) {
    const auto wild_pol_res = SteerPolicy::parse("10.202.0.2:6882=0x1006:wan1;*=0x1005:wan0");
    ASSERT_TRUE(wild_pol_res.has_value());
    const auto& wild_pol = wild_pol_res.value();

    // Null & truncated safety
    EXPECT_FALSE(wild_pol.match(nullptr, 0, HookKind::Connect).has_value());
    const auto v4_ok = make_v4("198.51.100.10", 80);
    EXPECT_FALSE(wild_pol.match(reinterpret_cast<const sockaddr*>(&v4_ok), 4, HookKind::Connect).has_value());

    // AF_UNIX must never match
    sockaddr_un sun{};
    sun.sun_family = AF_UNIX;
    std::strcpy(sun.sun_path, "/tmp/jumpup.sock");
    EXPECT_FALSE(wild_pol.match(reinterpret_cast<const sockaddr*>(&sun), sizeof(sun), HookKind::Connect).has_value());
    EXPECT_FALSE(wild_pol.match(reinterpret_cast<const sockaddr*>(&sun), sizeof(sun), HookKind::Bind).has_value());

    // Loopback & unspecified bypass under wildcard connect()
    for (const char* lo_ip : {"127.0.0.1", "127.0.1.1", "0.0.0.0"}) {
        const auto s4 = make_v4(lo_ip, 9000);
        EXPECT_FALSE(wild_pol.match(reinterpret_cast<const sockaddr*>(&s4), sizeof(s4), HookKind::Connect).has_value());
    }
    for (const char* lo_v6 : {"::1", "::", "::ffff:127.0.0.1"}) {
        const auto s6 = make_v6(lo_v6, 9000);
        EXPECT_FALSE(wild_pol.match(reinterpret_cast<const sockaddr*>(&s6), sizeof(s6), HookKind::Connect).has_value());
    }

    // Bind() semantics (T3-07):
    // - 0.0.0.0:0 and [::]:0 bypass
    const auto bind_ephem4 = make_v4("0.0.0.0", 0);
    EXPECT_FALSE(wild_pol.match(reinterpret_cast<const sockaddr*>(&bind_ephem4), sizeof(bind_ephem4), HookKind::Bind).has_value());
    const auto bind_ephem6 = make_v6("::", 0);
    EXPECT_FALSE(wild_pol.match(reinterpret_cast<const sockaddr*>(&bind_ephem6), sizeof(bind_ephem6), HookKind::Bind).has_value());

    // - Specific unicast IP without explicit rule does NOT match wildcard
    const auto bind_wan0 = make_v4("10.201.0.2", 6881);
    EXPECT_FALSE(wild_pol.match(reinterpret_cast<const sockaddr*>(&bind_wan0), sizeof(bind_wan0), HookKind::Bind).has_value());

    // - Explicit unicast IP rule DOES match
    const auto bind_wan1 = make_v4("10.202.0.2", 6882);
    const auto d_wan1 = wild_pol.match(reinterpret_cast<const sockaddr*>(&bind_wan1), sizeof(bind_wan1), HookKind::Bind);
    ASSERT_TRUE(d_wan1.has_value());
    EXPECT_EQ(d_wan1->mark, 0x1006u);

    // - Unspecified IP with non-zero port matches wildcard in bind()
    const auto bind_any_port = make_v4("0.0.0.0", 6881);
    const auto d_any = wild_pol.match(reinterpret_cast<const sockaddr*>(&bind_any_port), sizeof(bind_any_port), HookKind::Bind);
    ASSERT_TRUE(d_any.has_value());
    EXPECT_EQ(d_any->mark, 0x1005u);

    // Explicit loopback rule (T2-F09-01) MUST match
    const auto lo_pol = SteerPolicy::parse("127.0.0.1:9=0x1002:lo");
    ASSERT_TRUE(lo_pol.has_value());
    const auto lo_9 = make_v4("127.0.0.1", 9);
    const auto d_lo = lo_pol.value().match(reinterpret_cast<const sockaddr*>(&lo_9), sizeof(lo_9), HookKind::Connect);
    ASSERT_TRUE(d_lo.has_value());
    EXPECT_EQ(d_lo->mark, 0x1002u);
    EXPECT_EQ(d_lo->iface, "lo");
}

TEST(SteerProbeCliTest, ParsesEndpointsAndAllCliFlags) {
    const auto ep4 = parse_ip_endpoint("198.51.100.10:19201");
    ASSERT_TRUE(ep4.has_value());
    EXPECT_EQ(ep4.value().host, "198.51.100.10");
    EXPECT_EQ(ep4.value().port, 19201u);
    EXPECT_FALSE(ep4.value().is_ipv6);

    const auto ep6 = parse_ip_endpoint("[fd00:201::2]:6881");
    ASSERT_TRUE(ep6.has_value());
    EXPECT_EQ(ep6.value().host, "fd00:201::2");
    EXPECT_EQ(ep6.value().port, 6881u);
    EXPECT_TRUE(ep6.value().is_ipv6);

    EXPECT_FALSE(parse_ip_endpoint("fd00:201::2:6881").has_value());
    EXPECT_FALSE(parse_ip_endpoint("198.51.100.10:0").has_value());
    EXPECT_FALSE(parse_ip_endpoint("198.51.100.10:70000").has_value());
    EXPECT_FALSE(parse_ip_endpoint("not_an_ip:80").has_value());
    EXPECT_TRUE(parse_host_port("dht.example.org:6881").has_value());

    const char* argv[] = {
        "jumpup_steer_probe",
        "--mode", "utp-client",
        "--target", "198.51.100.10:19302",
        "--target", "[fd00::1]:19303",
        "--listen", "",
        "--outgoing-interfaces", "",
        "--enable-utp", "0",
        "--outgoing-utp", "0",
        "--dht-node", "198.51.100.10:16889",
        "--tracker-url", "http://198.51.100.10:18080/announce",
        "--timeout-sec", "3",
        "--json"
    };
    const auto opts_res = parse_probe_args(static_cast<int>(sizeof(argv) / sizeof(argv[0])), argv);
    ASSERT_TRUE(opts_res.has_value()) << opts_res.error().message;
    const auto& opts = opts_res.value();
    EXPECT_EQ(opts.mode, ProbeMode::UtpClient);
    EXPECT_EQ(opts.targets.size(), 2u);
    ASSERT_TRUE(opts.listen_interfaces.has_value());
    EXPECT_TRUE(opts.listen_interfaces->empty());
    ASSERT_TRUE(opts.outgoing_interfaces.has_value());
    EXPECT_TRUE(opts.outgoing_interfaces->empty());
    EXPECT_FALSE(opts.effective_enable_tcp());
    EXPECT_FALSE(opts.effective_enable_utp());
    EXPECT_FALSE(opts.effective_outgoing_utp());
    EXPECT_TRUE(opts.effective_enable_dht());
    EXPECT_EQ(opts.timeout_sec, 3);
    EXPECT_TRUE(opts.json);

    // Missing required args
    const char* missing_mode[] = {"jumpup_steer_probe", "--json"};
    EXPECT_FALSE(parse_probe_args(2, missing_mode).has_value());

    const char* missing_target[] = {"jumpup_steer_probe", "--mode", "tcp-client"};
    EXPECT_FALSE(parse_probe_args(3, missing_target).has_value());
}

TEST(SteerProbeCliTest, FormatsJsonEscapingAndTelemetry) {
    EXPECT_EQ(json_escape("a\"b\\c\nd\t"), "a\\\"b\\\\c\\nd\\t");

    ProbeTelemetry t{};
    t.ok = false;
    t.mode = "tcp-client";
    t.libtorrent_version = "2.1.3.0";
    t.error = "connect(\"127.0.0.1:1\") failed";
    t.listen_interfaces = "";
    t.alerts.push_back(AlertRecord{"listen_failed", "bad \"iface\""});

    const std::string json = to_json(t);
    EXPECT_NE(json.find("\"ok\":false"), std::string::npos);
    EXPECT_NE(json.find("\"libtorrent_version\":\"2.1.3.0\""), std::string::npos);
    EXPECT_NE(json.find("\"listen_interfaces\":\"\""), std::string::npos);
    EXPECT_NE(json.find("\"outgoing_interfaces\":null"), std::string::npos);
    EXPECT_NE(json.find("\\\"127.0.0.1:1\\\""), std::string::npos);
}

TEST(SteerProbeCliTest, ValidatesModeDefaultsAndEdgeFlags) {
    // utp-client defaults: TCP off, uTP on, optional --torrent accepted
    const char* utp_argv[] = {
        "jumpup_steer_probe", "--mode", "utp-client",
        "--target", "198.51.100.10:19699", "--torrent", "/tmp/test.torrent", "--json"
    };
    const auto utp_res = parse_probe_args(8, utp_argv);
    ASSERT_TRUE(utp_res.has_value()) << utp_res.error().message;
    EXPECT_FALSE(utp_res.value().effective_enable_tcp());
    EXPECT_TRUE(utp_res.value().effective_enable_utp());
    EXPECT_TRUE(utp_res.value().effective_outgoing_utp());
    EXPECT_EQ(utp_res.value().torrent_path, "/tmp/test.torrent");

    // tracker-dht with --dht-node and explicit --enable-dht 0 keeps DHT disabled
    const char* dht_off_argv[] = {
        "jumpup_steer_probe", "--mode", "tracker-dht",
        "--dht-node", "198.51.100.10:16889", "--enable-dht", "0"
    };
    const auto dht_off_res = parse_probe_args(7, dht_off_argv);
    ASSERT_TRUE(dht_off_res.has_value()) << dht_off_res.error().message;
    EXPECT_FALSE(dht_off_res.value().effective_enable_dht());

    // Invalid boundary values
    const char* bad_timeout[] = {
        "jumpup_steer_probe", "--mode", "tcp-client", "--target", "127.0.0.1:1", "--timeout-sec", "0"
    };
    EXPECT_FALSE(parse_probe_args(7, bad_timeout).has_value());

    const char* bad_payload[] = {
        "jumpup_steer_probe", "--mode", "seeder", "--out-torrent", "x.torrent", "--payload-size", "0"
    };
    EXPECT_FALSE(parse_probe_args(7, bad_payload).has_value());

    const char* missing_leecher_torrent[] = {
        "jumpup_steer_probe", "--mode", "leecher"
    };
    EXPECT_FALSE(parse_probe_args(3, missing_leecher_torrent).has_value());
}

}  // namespace
