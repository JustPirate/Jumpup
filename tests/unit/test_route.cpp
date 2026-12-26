#include "jumpup/route/cli.hpp"
#include "jumpup/route/netlink_codec.hpp"
#include "jumpup/route/nftables_builder.hpp"
#include "jumpup/route/route_manager.hpp"
#include "jumpup/route/types.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <gtest/gtest.h>
#include <linux/if.h>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace {

using namespace jumpup::common;
using namespace jumpup::route;

// -----------------------------------------------------------------------------
// 1. CLI Argument Parsing Tests
// -----------------------------------------------------------------------------

TEST(RouteCliParserTest, ParsesUpWithIpv4AndOptionalFlags) {
    const char* argv[] = {
        "jumpup_route_cli", "up",          "--iface",   "wan0",
        "--cidr",           "10.201.0.2/24", "--gateway", "10.201.0.1",
        "--table",          "70000",       "--mark",    "0x1005",
        "--priority",       "10500",       "--uid",     "1000",
        "--json"};
    const auto res = parse_route_cli_args(17, argv);
    ASSERT_TRUE(res.has_value()) << res.error().message;
    ASSERT_TRUE(std::holds_alternative<UpCommand>(res.value()));
    const auto& cmd = std::get<UpCommand>(res.value());
    EXPECT_TRUE(cmd.json);
    EXPECT_EQ(cmd.config.ifname, "wan0");
    ASSERT_TRUE(cmd.config.ipv4_cidr.has_value());
    EXPECT_EQ(cmd.config.ipv4_cidr->to_string(), "10.201.0.2/24");
    ASSERT_TRUE(cmd.config.ipv4_gateway.has_value());
    EXPECT_EQ(cmd.config.ipv4_gateway->to_string(), "10.201.0.1");
    EXPECT_EQ(cmd.config.table_id, 70000u);
    EXPECT_EQ(cmd.config.fwmark, 0x1005u);
    EXPECT_EQ(cmd.config.priority, 10500u);
    EXPECT_EQ(cmd.config.uid, 1000u);
}

TEST(RouteCliParserTest, ParsesUpDualStackAndIpv6Only) {
    const char* argv[] = {
        "jumpup_route_cli", "up",
        "--iface",          "wan0.100",
        "--cidr",           "10.210.0.2/24",
        "--ipv6-cidr",      "fd00:201::2/64",
        "--ipv6-gateway",   "fd00:201::1"};
    const auto res = parse_route_cli_args(10, argv);
    ASSERT_TRUE(res.has_value()) << res.error().message;
    const auto& cmd = std::get<UpCommand>(res.value());
    EXPECT_EQ(cmd.config.ifname, "wan0.100");
    ASSERT_TRUE(cmd.config.ipv4_cidr.has_value());
    EXPECT_FALSE(cmd.config.ipv4_gateway.has_value());
    ASSERT_TRUE(cmd.config.ipv6_cidr.has_value());
    EXPECT_EQ(cmd.config.ipv6_cidr->to_string(), "fd00:201::2/64");
    ASSERT_TRUE(cmd.config.ipv6_gateway.has_value());
    EXPECT_EQ(cmd.config.ipv6_gateway->to_string(), "fd00:201::1");
}

TEST(RouteCliParserTest, ParsesDisableSyncTeardownAndStatus) {
    {
        const char* argv[] = {"jumpup_route_cli", "disable", "--iface", "wan1"};
        const auto res = parse_route_cli_args(4, argv);
        ASSERT_TRUE(res.has_value());
        ASSERT_TRUE(std::holds_alternative<DisableCommand>(res.value()));
        EXPECT_EQ(std::get<DisableCommand>(res.value()).ifname, "wan1");
    }
    {
        const char* argv[] = {"jumpup_route_cli",
                              "sync-antileak",
                              "--uid",
                              "0",
                              "--allow",
                              "wan0,wan1",
                              "--deny",
                              "wan2,usb_future0",
                              "--strict-unmarked",
                              "--json"};
        const auto res = parse_route_cli_args(10, argv);
        ASSERT_TRUE(res.has_value()) << res.error().message;
        ASSERT_TRUE(std::holds_alternative<SyncAntileakCommand>(res.value()));
        const auto& cmd = std::get<SyncAntileakCommand>(res.value());
        EXPECT_TRUE(cmd.json);
        EXPECT_EQ(cmd.request.uid, 0u);
        EXPECT_TRUE(cmd.request.strict_unmarked);
        EXPECT_EQ(cmd.request.allow_ifaces,
                  (std::vector<std::string>{"wan0", "wan1"}));
        EXPECT_EQ(cmd.request.deny_ifaces,
                  (std::vector<std::string>{"wan2", "usb_future0"}));
    }
    {
        const char* argv[] = {"jumpup_route_cli", "teardown"};
        const auto res = parse_route_cli_args(2, argv);
        ASSERT_TRUE(res.has_value());
        EXPECT_TRUE(std::holds_alternative<TeardownCommand>(res.value()));
    }
    {
        const char* argv[] = {"jumpup_route_cli", "status", "--json"};
        const auto res = parse_route_cli_args(3, argv);
        ASSERT_TRUE(res.has_value());
        ASSERT_TRUE(std::holds_alternative<StatusCommand>(res.value()));
        EXPECT_TRUE(std::get<StatusCommand>(res.value()).json);
    }
}

TEST(RouteCliParserTest, RejectsInvalidCommandsAndMissingRequiredFlags) {
    {
        const char* argv[] = {"jumpup_route_cli"};
        EXPECT_FALSE(parse_route_cli_args(1, argv).has_value());
    }
    {
        const char* argv[] = {"jumpup_route_cli", "bogus"};
        EXPECT_FALSE(parse_route_cli_args(2, argv).has_value());
    }
    {
        const char* argv[] = {"jumpup_route_cli", "up", "--iface", "wan0"};
        EXPECT_FALSE(parse_route_cli_args(4, argv).has_value());
    }
    {
        const char* argv[] = {"jumpup_route_cli", "up", "--cidr",
                              "10.201.0.2/24"};
        EXPECT_FALSE(parse_route_cli_args(4, argv).has_value());
    }
    {
        const char* argv[] = {"jumpup_route_cli", "up", "--iface", "wan0",
                              "--cidr", "10.201.0.2/24", "--unknown"};
        EXPECT_FALSE(parse_route_cli_args(7, argv).has_value());
    }
    {
        const char* argv[] = {"jumpup_route_cli", "up", "--iface", "wan0",
                              "--cidr", "10.201.0.2/24", "--gateway"};
        EXPECT_FALSE(parse_route_cli_args(7, argv).has_value());
    }
    {
        const char* argv[] = {"jumpup_route_cli", "disable"};
        EXPECT_FALSE(parse_route_cli_args(2, argv).has_value());
    }
}

// -----------------------------------------------------------------------------
// 2. Validation & Address Parsing Tests
// -----------------------------------------------------------------------------

TEST(RouteValidationTest, ParsesAndMasksIpv4AndIpv6Cidrs) {
    const auto c4 = parse_cidr("10.201.0.2/24", AF_INET);
    ASSERT_TRUE(c4.has_value());
    EXPECT_EQ(c4.value().addr.to_string(), "10.201.0.2");
    EXPECT_EQ(c4.value().network_cidr().to_string(), "10.201.0.0/24");

    const auto c4_odd = parse_cidr("192.168.5.130/25", AF_INET);
    ASSERT_TRUE(c4_odd.has_value());
    EXPECT_EQ(c4_odd.value().network_cidr().to_string(), "192.168.5.128/25");

    const auto c6 = parse_cidr("fd00:201::2/64", AF_INET6);
    ASSERT_TRUE(c6.has_value());
    EXPECT_EQ(c6.value().addr.to_string(), "fd00:201::2");
    EXPECT_EQ(c6.value().network_cidr().to_string(), "fd00:201::/64");

    EXPECT_FALSE(parse_cidr("999.999.1.1/24", AF_INET).has_value());
    EXPECT_FALSE(parse_cidr("10.201.0.2/33", AF_INET).has_value());
    EXPECT_FALSE(parse_cidr("fd00:201::2/129", AF_INET6).has_value());
    EXPECT_FALSE(parse_cidr("10.201.0.2", AF_INET).has_value());
    EXPECT_FALSE(parse_ip("999.999.1.1", AF_INET).has_value());
    EXPECT_FALSE(parse_ip("10.201.0.1", AF_INET6).has_value());
}

TEST(RouteValidationTest, ValidatesTableIdsMarksPrioritiesAndIfnames) {
    EXPECT_TRUE(parse_table_id("200").has_value());
    EXPECT_TRUE(parse_table_id("305").has_value());
    EXPECT_EQ(parse_table_id("70000").value(), 70000u);

    for (const std::string_view bad_tbl :
         {"0", "252", "253", "254", "255", "abc", "-1", "4294967296"}) {
        EXPECT_FALSE(parse_table_id(bad_tbl).has_value())
            << "Expected invalid table: " << bad_tbl;
    }

    EXPECT_EQ(parse_fwmark("0x1001").value(), 0x1001u);
    EXPECT_EQ(parse_fwmark("4097").value(), 4097u);
    for (const std::string_view bad_mk :
         {"0", "0x0", "0x100000000", "xyz", "-5", "0x"}) {
        EXPECT_FALSE(parse_fwmark(bad_mk).has_value())
            << "Expected invalid mark: " << bad_mk;
    }

    EXPECT_EQ(parse_rule_priority("1").value(), 1u);
    EXPECT_EQ(parse_rule_priority("10000").value(), 10000u);
    EXPECT_EQ(parse_rule_priority("32765").value(), 32765u);
    for (const std::string_view bad_pr :
         {"0", "32766", "32767", "40000", "abc"}) {
        EXPECT_FALSE(parse_rule_priority(bad_pr).has_value())
            << "Expected invalid prio: " << bad_pr;
    }

    EXPECT_FALSE(validate_ifname("wan0;drop").has_value());
    EXPECT_TRUE(validate_ifname("wan0.100").has_value());
    EXPECT_TRUE(validate_ifname("veth_jumpup_123").has_value());
}

// -----------------------------------------------------------------------------
// 3. Netlink Codec Round-Trip Tests
// -----------------------------------------------------------------------------

TEST(NetlinkCodecTest, LinkMsgParsesIfindexFlagsAndIfname) {
    std::vector<uint8_t> buf(512, 0);
    auto* nlh = reinterpret_cast<struct nlmsghdr*>(buf.data());
    nlh->nlmsg_len = NLMSG_LENGTH(sizeof(struct ifinfomsg));
    nlh->nlmsg_type = RTM_NEWLINK;
    auto* ifm = reinterpret_cast<struct ifinfomsg*>(NLMSG_DATA(nlh));
    ifm->ifi_index = 7;
    ifm->ifi_flags = IFF_UP | IFF_RUNNING;

    const char* name = "wan0.100";
    const std::size_t name_len = 9;  // includes NUL
    auto* rta = reinterpret_cast<struct rtattr*>(
        buf.data() + NLMSG_ALIGN(nlh->nlmsg_len));
    rta->rta_type = IFLA_IFNAME;
    rta->rta_len = static_cast<unsigned short>(RTA_LENGTH(name_len));
    std::memcpy(RTA_DATA(rta), name, name_len);
    nlh->nlmsg_len =
        static_cast<uint32_t>(NLMSG_ALIGN(nlh->nlmsg_len) +
                              RTA_ALIGN(rta->rta_len));

    const auto parsed = parse_link_msg(nlh);
    ASSERT_TRUE(parsed.has_value()) << parsed.error().message;
    EXPECT_EQ(parsed.value().ifindex, 7);
    EXPECT_EQ(parsed.value().ifname, "wan0.100");
    EXPECT_TRUE(parsed.value().is_up());
}

TEST(NetlinkCodecTest, RouteMsgRoundTripSupports32BitTableAndProto208) {
    RouteSpec spec{};
    spec.family = AF_INET;
    spec.dst_len = 24;
    spec.table_id = 70000u;
    spec.protocol = kJumpUpRouteProto;
    spec.scope = RT_SCOPE_LINK;
    spec.type = RTN_UNICAST;
    spec.oif_index = 4u;
    spec.dst = parse_ip("10.201.0.0", AF_INET).value();

    const auto msg =
        build_route_msg(RTM_NEWROUTE, NLM_F_REQUEST | NLM_F_CREATE, 42u, spec);
    ASSERT_TRUE(msg.has_value()) << msg.error().message;

    const auto* nlh = reinterpret_cast<const struct nlmsghdr*>(msg.value().data());
    const auto parsed = parse_route_msg(nlh);
    ASSERT_TRUE(parsed.has_value()) << parsed.error().message;
    EXPECT_EQ(parsed.value().family, AF_INET);
    EXPECT_EQ(parsed.value().dst_len, 24u);
    EXPECT_EQ(parsed.value().table_id, 70000u);
    EXPECT_EQ(parsed.value().protocol, 208u);
    EXPECT_EQ(parsed.value().scope, RT_SCOPE_LINK);
    EXPECT_EQ(parsed.value().oif_index, 4u);
    ASSERT_TRUE(parsed.value().dst.has_value());
    EXPECT_EQ(parsed.value().dst->to_string(), "10.201.0.0");
}

TEST(NetlinkCodecTest, RuleMsgRoundTripSupportsIpv4AndIpv6FwmarkAndSrc) {
    RuleSpec fw{};
    fw.family = AF_INET;
    fw.table_id = 70000u;
    fw.protocol = kJumpUpRouteProto;
    fw.priority = 10002u;
    fw.fwmark = 0x1002u;
    fw.fwmask = kMarkMask;

    const auto fw_msg = build_rule_msg(RTM_NEWRULE, NLM_F_REQUEST, 1u, fw);
    ASSERT_TRUE(fw_msg.has_value());
    const auto fw_parsed = parse_rule_msg(
        reinterpret_cast<const struct nlmsghdr*>(fw_msg.value().data()));
    ASSERT_TRUE(fw_parsed.has_value());
    EXPECT_EQ(fw_parsed.value().table_id, 70000u);
    EXPECT_EQ(fw_parsed.value().protocol, 208u);
    EXPECT_EQ(fw_parsed.value().priority, 10002u);
    EXPECT_EQ(fw_parsed.value().fwmark, 0x1002u);
    EXPECT_EQ(fw_parsed.value().fwmask, kMarkMask);

    RuleSpec src6{};
    src6.family = AF_INET6;
    src6.src_len = 128;
    src6.table_id = 1002u;
    src6.protocol = kJumpUpRouteProto;
    src6.priority = 15002u;
    src6.src = parse_ip("fd00:201::2", AF_INET6).value();

    const auto src6_msg = build_rule_msg(RTM_NEWRULE, NLM_F_REQUEST, 2u, src6);
    ASSERT_TRUE(src6_msg.has_value());
    const auto src6_parsed = parse_rule_msg(
        reinterpret_cast<const struct nlmsghdr*>(src6_msg.value().data()));
    ASSERT_TRUE(src6_parsed.has_value());
    EXPECT_EQ(src6_parsed.value().family, AF_INET6);
    EXPECT_EQ(src6_parsed.value().src_len, 128u);
    EXPECT_EQ(src6_parsed.value().table_id, 1002u);
    EXPECT_EQ(src6_parsed.value().protocol, 208u);
    EXPECT_EQ(src6_parsed.value().priority, 15002u);
    ASSERT_TRUE(src6_parsed.value().src.has_value());
    EXPECT_EQ(src6_parsed.value().src->to_string(), "fd00:201::2");
}

// -----------------------------------------------------------------------------
// 4. nftables Script Builder & JSON Parser Tests
// -----------------------------------------------------------------------------

TEST(NftablesBuilderTest, BuildsAtomicScriptAndTeardownAndRejectsBadIfname) {
    AntileakPolicy policy{};
    policy.allowed_bindings = {{0x1002u, "wan0"}, {0x1003u, "wan1"}};
    policy.denied_ifaces = {"wan2", "usb_future0"};
    policy.uid = 0u;
    policy.strict_unmarked = true;

    const auto script = build_antileak_apply_script(policy);
    ASSERT_TRUE(script.has_value()) << script.error().message;
    EXPECT_NE(script.value().find("add table inet jumpup_antileak"),
              std::string::npos);
    EXPECT_NE(script.value().find("delete table inet jumpup_antileak"),
              std::string::npos);
    EXPECT_NE(script.value().find("0x1002 . \"wan0\""), std::string::npos);
    EXPECT_NE(script.value().find("oifname \"usb_future0\""),
              std::string::npos);
    EXPECT_EQ(script.value().find("oifname \"usb_future0\" meta mark"),
              std::string::npos);
    EXPECT_NE(script.value().find("meta skuid 0 oifname != \"lo\" counter drop"),
              std::string::npos);

    AntileakPolicy no_uid_strict{};
    no_uid_strict.strict_unmarked = true;
    const auto s2 = build_antileak_apply_script(no_uid_strict);
    ASSERT_TRUE(s2.has_value());
    EXPECT_NE(s2.value().find("        oifname != \"lo\" counter drop\n"),
              std::string::npos);

    AntileakPolicy bad{};
    bad.denied_ifaces = {"wan0;drop"};
    EXPECT_FALSE(build_antileak_apply_script(bad).has_value());

    const std::string td = build_antileak_teardown_script();
    EXPECT_EQ(td,
              "add table inet jumpup_antileak\n"
              "delete table inet jumpup_antileak\n");
}

TEST(NftablesBuilderTest, ParsesLiveNftables117JsonSchema) {
    const std::string_view sample_json = R"json(
{"nftables": [
  {"metainfo": {"version": "1.1.7", "json_schema_version": 1}},
  {"table": {"family": "inet", "name": "jumpup_antileak", "handle": 2}},
  {"chain": {"family": "inet", "table": "jumpup_antileak", "name": "output", "handle": 1, "type": "filter", "hook": "output", "prio": 0, "policy": "accept"}},
  {"set": {"family": "inet", "name": "allowed_marks", "table": "jumpup_antileak", "type": ["mark", "ifname"], "handle": 2, "elem": [{"concat": [4098, "wan0"]}, {"concat": [4099, "wan1"]}]}},
  {"rule": {"family": "inet", "table": "jumpup_antileak", "chain": "output", "handle": 3, "expr": [{"match": {"op": "==", "left": {"meta": {"key": "oifname"}}, "right": "lo"}}, {"accept": null}]}},
  {"rule": {"family": "inet", "table": "jumpup_antileak", "chain": "output", "handle": 4, "expr": [{"match": {"op": "==", "left": {"meta": {"key": "oifname"}}, "right": "wan2"}}, {"counter": {"packets": 0, "bytes": 0}}, {"drop": null}]}},
  {"rule": {"family": "inet", "table": "jumpup_antileak", "chain": "output", "handle": 7, "expr": [{"match": {"op": "==", "left": {"meta": {"key": "skuid"}}, "right": 0}}, {"match": {"op": "!=", "left": {"meta": {"key": "oifname"}}, "right": "lo"}}, {"counter": {"packets": 0, "bytes": 0}}, {"drop": null}]}}
]}
)json";

    const auto parsed = parse_antileak_json(sample_json);
    ASSERT_TRUE(parsed.has_value()) << parsed.error().message;
    EXPECT_TRUE(parsed.value().table_present);
    EXPECT_TRUE(parsed.value().has_output_hook);
    EXPECT_EQ(parsed.value().policy.allowed_bindings,
              (std::vector<AllowedBinding>{{4098u, "wan0"}, {4099u, "wan1"}}));
    EXPECT_EQ(parsed.value().policy.denied_ifaces,
              (std::vector<std::string>{"wan2"}));
    EXPECT_TRUE(parsed.value().policy.strict_unmarked);
    EXPECT_EQ(parsed.value().policy.uid, 0u);
}

TEST(NftablesBuilderTest, DeniedIfacesAreMarkScopedUnlessStrictUnmarked) {
    constexpr std::string_view kMarkScopedSuffix =
        "meta mark & 0xffff0000 == 0x0 meta mark >= 0x1000 meta mark <= 0xffff counter drop";

    // 1. Default consumer mode (strict_unmarked == false): mark-scoped drop only.
    AntileakPolicy consumer{};
    consumer.allowed_bindings = {{0x1002u, "wan0"}};
    consumer.denied_ifaces = {"wan2", "usb_future0"};
    consumer.uid = 1000u;
    consumer.strict_unmarked = false;

    const auto c_script = build_antileak_apply_script(consumer);
    ASSERT_TRUE(c_script.has_value()) << c_script.error().message;
    EXPECT_EQ(c_script.value().find("oifname \"wan2\" counter drop"),
              std::string::npos);
    EXPECT_EQ(c_script.value().find("oifname \"usb_future0\" counter drop"),
              std::string::npos);
    EXPECT_EQ(c_script.value().find("oifname != \"lo\" counter drop"),
              std::string::npos);
    EXPECT_NE(c_script.value().find(std::string("oifname \"wan2\" ") +
                                    std::string(kMarkScopedSuffix)),
              std::string::npos);
    EXPECT_NE(c_script.value().find(std::string("oifname \"usb_future0\" ") +
                                    std::string(kMarkScopedSuffix)),
              std::string::npos);

    // parse_antileak_json round-trips mark-scoped denied rule into denied_ifaces with strict_unmarked == false.
    const std::string_view consumer_json = R"json(
{"nftables": [
  {"metainfo": {"version": "1.1.7", "json_schema_version": 1}},
  {"table": {"family": "inet", "name": "jumpup_antileak", "handle": 2}},
  {"chain": {"family": "inet", "table": "jumpup_antileak", "name": "output", "handle": 1, "type": "filter", "hook": "output", "prio": 0, "policy": "accept"}},
  {"set": {"family": "inet", "name": "allowed_marks", "table": "jumpup_antileak", "type": ["mark", "ifname"], "handle": 2, "elem": [{"concat": [4098, "wan0"]}]}},
  {"rule": {"family": "inet", "table": "jumpup_antileak", "chain": "output", "handle": 3, "expr": [{"match": {"op": "==", "left": {"meta": {"key": "oifname"}}, "right": "lo"}}, {"accept": null}]}},
  {"rule": {"family": "inet", "table": "jumpup_antileak", "chain": "output", "handle": 4, "expr": [{"match": {"op": "==", "left": {"meta": {"key": "oifname"}}, "right": "wan2"}}, {"match": {"op": "==", "left": {"&": [{"meta": {"key": "mark"}}, 4294901760]}, "right": 0}}, {"match": {"op": "range", "left": {"meta": {"key": "mark"}}, "right": [4096, 65535]}}, {"counter": {"packets": 0, "bytes": 0}}, {"drop": null}]}}
]}
)json";
    const auto parsed_consumer = parse_antileak_json(consumer_json);
    ASSERT_TRUE(parsed_consumer.has_value()) << parsed_consumer.error().message;
    EXPECT_FALSE(parsed_consumer.value().policy.strict_unmarked);
    EXPECT_EQ(parsed_consumer.value().policy.denied_ifaces,
              (std::vector<std::string>{"wan2"}));

    // 2. strict_unmarked == true (no uid): unscoped oifname "<denied>" counter drop.
    AntileakPolicy strict_nouid{};
    strict_nouid.denied_ifaces = {"wan2"};
    strict_nouid.strict_unmarked = true;
    const auto s_nouid = build_antileak_apply_script(strict_nouid);
    ASSERT_TRUE(s_nouid.has_value()) << s_nouid.error().message;
    EXPECT_NE(s_nouid.value().find("oifname \"wan2\" counter drop"),
              std::string::npos);

    // 3. strict_unmarked == true (with uid): skuid-scoped drop for denied interface.
    AntileakPolicy strict_uid{};
    strict_uid.denied_ifaces = {"wan2"};
    strict_uid.uid = 1000u;
    strict_uid.strict_unmarked = true;
    const auto s_uid = build_antileak_apply_script(strict_uid);
    ASSERT_TRUE(s_uid.has_value()) << s_uid.error().message;
    bool found_uid_denied_line = false;
    std::istringstream iss(s_uid.value());
    std::string line;
    while (std::getline(iss, line)) {
        if (line.find("oifname \"wan2\"") != std::string::npos) {
            found_uid_denied_line = true;
            EXPECT_NE(line.find("meta skuid 1000"), std::string::npos) << line;
            EXPECT_NE(line.find("counter drop"), std::string::npos) << line;
            EXPECT_EQ(line.find("meta mark"), std::string::npos) << line;
        }
    }
    EXPECT_TRUE(found_uid_denied_line);

    // 4. In consumer mode (strict_unmarked = false), block_dns_leaks = true
    // MUST mark-scope DNS drops to JumpUp fwmarks so unmarked host/browser DNS
    // is never dropped.
    AntileakPolicy dns_pol{};
    dns_pol.denied_ifaces = {"wan2"};
    dns_pol.uid = 1000u;
    dns_pol.strict_unmarked = false;
    dns_pol.block_dns_leaks = true;
    const auto dns_script = build_antileak_apply_script(dns_pol);
    ASSERT_TRUE(dns_script.has_value()) << dns_script.error().message;
    EXPECT_EQ(dns_script.value().find("oifname \"wan2\" udp dport"),
              std::string::npos);
    EXPECT_EQ(dns_script.value().find("oifname \"wan2\" tcp dport"),
              std::string::npos);
    EXPECT_EQ(dns_script.value().find("meta skuid 1000 oifname != \"lo\" udp dport"),
              std::string::npos);
    EXPECT_EQ(dns_script.value().find("meta skuid 1000 oifname != \"lo\" tcp dport"),
              std::string::npos);
    EXPECT_NE(dns_script.value().find(
                  "oifname \"wan2\" meta mark & 0xffff0000 == 0x0 meta mark >= 0x1000 meta mark <= 0xffff udp dport { 53, 853 } counter drop"),
              std::string::npos);
    EXPECT_NE(dns_script.value().find(
                  "oifname \"wan2\" meta mark & 0xffff0000 == 0x0 meta mark >= 0x1000 meta mark <= 0xffff tcp dport { 53, 853 } counter drop"),
              std::string::npos);
    EXPECT_NE(dns_script.value().find(
                  "oifname != \"lo\" meta mark & 0xffff0000 == 0x0 meta mark >= 0x1000 meta mark <= 0xffff udp dport { 53, 853 } counter drop"),
              std::string::npos);
    EXPECT_NE(dns_script.value().find(
                  "oifname != \"lo\" meta mark & 0xffff0000 == 0x0 meta mark >= 0x1000 meta mark <= 0xffff tcp dport { 53, 853 } counter drop"),
              std::string::npos);

    const std::string_view consumer_dns_json = R"json(
{"nftables": [
  {"metainfo": {"version": "1.1.7", "json_schema_version": 1}},
  {"table": {"family": "inet", "name": "jumpup_antileak", "handle": 2}},
  {"chain": {"family": "inet", "table": "jumpup_antileak", "name": "output", "handle": 1, "type": "filter", "hook": "output", "prio": 0, "policy": "accept"}},
  {"rule": {"family": "inet", "table": "jumpup_antileak", "chain": "output", "handle": 3, "expr": [{"match": {"op": "==", "left": {"meta": {"key": "oifname"}}, "right": "wan2"}}, {"match": {"op": "==", "left": {"&": [{"meta": {"key": "mark"}}, 4294901760]}, "right": 0}}, {"match": {"op": "==", "left": {"meta": {"key": "mark"}}, "right": {"range": [4096, 65535]}}}, {"match": {"op": "==", "left": {"payload": {"protocol": "udp", "field": "dport"}}, "right": {"set": [53, 853]}}}, {"counter": {"packets": 0, "bytes": 0}}, {"drop": null}]}},
  {"rule": {"family": "inet", "table": "jumpup_antileak", "chain": "output", "handle": 4, "expr": [{"match": {"op": "!=", "left": {"meta": {"key": "oifname"}}, "right": "lo"}}, {"match": {"op": "==", "left": {"&": [{"meta": {"key": "mark"}}, 4294901760]}, "right": 0}}, {"match": {"op": "==", "left": {"meta": {"key": "mark"}}, "right": {"range": [4096, 65535]}}}, {"match": {"op": "==", "left": {"payload": {"protocol": "udp", "field": "dport"}}, "right": {"set": [53, 853]}}}, {"counter": {"packets": 0, "bytes": 0}}, {"drop": null}]}}
]}
)json";
    const auto parsed_consumer_dns = parse_antileak_json(consumer_dns_json);
    ASSERT_TRUE(parsed_consumer_dns.has_value())
        << parsed_consumer_dns.error().message;
    EXPECT_FALSE(parsed_consumer_dns.value().policy.strict_unmarked);
    EXPECT_TRUE(parsed_consumer_dns.value().policy.block_dns_leaks);
    EXPECT_EQ(parsed_consumer_dns.value().policy.denied_ifaces,
              (std::vector<std::string>{"wan2"}));

    // 5. strict_unmarked = true + block_dns_leaks = true keeps unmarked
    // skuid-scoped DNS drops for isolated netns / dedicated user mode.
    AntileakPolicy strict_dns_pol = dns_pol;
    strict_dns_pol.strict_unmarked = true;
    const auto strict_dns_script = build_antileak_apply_script(strict_dns_pol);
    ASSERT_TRUE(strict_dns_script.has_value())
        << strict_dns_script.error().message;
    EXPECT_NE(strict_dns_script.value().find(
                  "meta skuid 1000 oifname \"wan2\" udp dport { 53, 853 } counter drop"),
              std::string::npos);
    EXPECT_NE(strict_dns_script.value().find(
                  "meta skuid 1000 oifname != \"lo\" udp dport { 53, 853 } counter drop"),
              std::string::npos);

    const std::string_view dns_json = R"json(
{"nftables": [
  {"metainfo": {"version": "1.1.7", "json_schema_version": 1}},
  {"table": {"family": "inet", "name": "jumpup_antileak", "handle": 2}},
  {"chain": {"family": "inet", "table": "jumpup_antileak", "name": "output", "handle": 1, "type": "filter", "hook": "output", "prio": 0, "policy": "accept"}},
  {"rule": {"family": "inet", "table": "jumpup_antileak", "chain": "output", "handle": 3, "expr": [{"match": {"op": "==", "left": {"meta": {"key": "skuid"}}, "right": 1000}}, {"match": {"op": "!=", "left": {"meta": {"key": "oifname"}}, "right": "lo"}}, {"match": {"op": "==", "left": {"payload": {"protocol": "udp", "field": "dport"}}, "right": {"set": [53, 853]}}}, {"counter": {"packets": 0, "bytes": 0}}, {"drop": null}]}}
]}
)json";
    const auto parsed_dns = parse_antileak_json(dns_json);
    ASSERT_TRUE(parsed_dns.has_value()) << parsed_dns.error().message;
    EXPECT_TRUE(parsed_dns.value().policy.block_dns_leaks);
    EXPECT_EQ(parsed_dns.value().policy.uid, 1000u);
}

// -----------------------------------------------------------------------------
// 5. Mocked RouteManager State Machine Tests
// -----------------------------------------------------------------------------

class FakeNetlinkClient final : public INetlinkClient {
public:
    std::vector<LinkInfo> links{};
    std::vector<RouteSpec> routes_v4{};
    std::vector<RouteSpec> routes_v6{};
    std::vector<RuleSpec> rules_v4{};
    std::vector<RuleSpec> rules_v6{};
    std::vector<InterfaceLocalAddrs> if_addrs{};
    int route_send_calls = 0;
    int rule_send_calls = 0;
    std::optional<Error> inject_rule_error{};
    std::function<std::optional<Error>(uint16_t, const RouteSpec&)>
        route_error_hook{};
    std::function<std::optional<Error>(uint16_t, const RuleSpec&)>
        rule_error_hook{};

    Result<std::vector<LinkInfo>> list_links() override {
        return Result<std::vector<LinkInfo>>::ok(links);
    }

    Result<std::vector<RouteSpec>> list_routes(int family) override {
        return Result<std::vector<RouteSpec>>::ok(
            family == AF_INET6 ? routes_v6 : routes_v4);
    }

    Result<std::vector<RuleSpec>> list_rules(int family) override {
        return Result<std::vector<RuleSpec>>::ok(
            family == AF_INET6 ? rules_v6 : rules_v4);
    }

    std::vector<InterfaceLocalAddrs> list_interface_addrs() override {
        return if_addrs;
    }

    Result<void> send_route(uint16_t type,
                            uint16_t flags,
                            const RouteSpec& spec) override {
        (void)flags;
        ++route_send_calls;
        if (route_error_hook) {
            if (const auto err = route_error_hook(type, spec); err.has_value()) {
                return Result<void>::err(*err);
            }
        }
        auto& vec = (spec.family == AF_INET6) ? routes_v6 : routes_v4;
        if (type == RTM_DELROUTE) {
            std::erase_if(vec, [&](const RouteSpec& r) {
                return r.table_id == spec.table_id && r.dst_len == spec.dst_len &&
                       r.dst == spec.dst && r.oif_index == spec.oif_index &&
                       r.protocol == spec.protocol;
            });
            return Result<void>::ok();
        }
        std::erase_if(vec, [&](const RouteSpec& r) {
            return r.table_id == spec.table_id && r.dst_len == spec.dst_len &&
                   r.dst == spec.dst;
        });
        vec.push_back(spec);
        return Result<void>::ok();
    }

    Result<void> send_rule(uint16_t type,
                           uint16_t flags,
                           const RuleSpec& spec) override {
        (void)flags;
        ++rule_send_calls;
        if (inject_rule_error.has_value()) {
            return Result<void>::err(*inject_rule_error);
        }
        if (rule_error_hook) {
            if (const auto err = rule_error_hook(type, spec); err.has_value()) {
                return Result<void>::err(*err);
            }
        }
        auto& vec = (spec.family == AF_INET6) ? rules_v6 : rules_v4;
        if (type == RTM_DELRULE) {
            std::erase_if(vec, [&](const RuleSpec& r) {
                return r.table_id == spec.table_id && r.priority == spec.priority &&
                       r.fwmark == spec.fwmark && r.src == spec.src &&
                       r.protocol == spec.protocol;
            });
            return Result<void>::ok();
        }
        vec.push_back(spec);
        return Result<void>::ok();
    }
};

class FakeNftablesClient final : public INftablesClient {
public:
    std::optional<std::string> current_json{};
    std::vector<std::string> scripts{};
    std::optional<Error> inject_exec_error{};

    Result<std::optional<std::string>> list_antileak_json() override {
        return Result<std::optional<std::string>>::ok(current_json);
    }

    Result<void> execute_script(std::string_view script) override {
        if (inject_exec_error.has_value()) {
            return Result<void>::err(*inject_exec_error);
        }
        scripts.emplace_back(script);
        if (script.find("table inet jumpup_antileak {") != std::string::npos) {
            // Reflect policy state into nftables JSON for subsequent reads.
            std::ostringstream oss;
            oss << R"({"nftables":[{"table":{"family":"inet","name":"jumpup_antileak"}},{"chain":{"family":"inet","table":"jumpup_antileak","name":"output","hook":"output"}})";

            if (const auto elem_pos = script.find("elements = {");
                elem_pos != std::string::npos) {
                const auto open_brace = script.find('{', elem_pos);
                const auto close_brace = script.find('}', open_brace);
                if (open_brace != std::string::npos &&
                    close_brace != std::string::npos) {
                    const std::string_view elems =
                        script.substr(open_brace + 1, close_brace - open_brace - 1);
                    std::vector<std::pair<uint32_t, std::string>> pairs;
                    std::size_t pos = 0;
                    while (pos < elems.size()) {
                        const auto comma = elems.find(',', pos);
                        const std::string_view item =
                            (comma == std::string_view::npos)
                                ? elems.substr(pos)
                                : elems.substr(pos, comma - pos);
                        pos = (comma == std::string_view::npos) ? elems.size()
                                                                : comma + 1;
                        const auto dot = item.find('.');
                        if (dot == std::string_view::npos) {
                            continue;
                        }
                        const std::string mark_str(item.substr(0, dot));
                        const unsigned long mark_val =
                            std::strtoul(mark_str.c_str(), nullptr, 0);
                        const auto q1 = item.find('"', dot);
                        const auto q2 =
                            (q1 == std::string_view::npos)
                                ? std::string_view::npos
                                : item.find('"', q1 + 1);
                        if (mark_val > 0 && q1 != std::string_view::npos &&
                            q2 != std::string_view::npos && q2 > q1 + 1) {
                            pairs.emplace_back(
                                static_cast<uint32_t>(mark_val),
                                std::string(item.substr(q1 + 1, q2 - q1 - 1)));
                        }
                    }
                    if (!pairs.empty()) {
                        oss << R"(,{"set":{"name":"allowed_marks","elem":[)";
                        for (std::size_t i = 0; i < pairs.size(); ++i) {
                            if (i > 0) {
                                oss << ",";
                            }
                            oss << R"({"concat":[)" << pairs[i].first << R"(,")"
                                << pairs[i].second << R"("]})";
                        }
                        oss << "]}}";
                    }
                }
            }

            std::istringstream lines{std::string(script)};
            std::string line;
            while (std::getline(lines, line)) {
                if (const auto sk = line.find("meta skuid ");
                    sk != std::string::npos &&
                    line.find("oifname != \"lo\" counter drop") !=
                        std::string::npos) {
                    const unsigned long uid_val = std::strtoul(
                        line.c_str() + sk + 11, nullptr, 10);
                    oss << R"(,{"rule":{"expr":[{"match":{"op":"==","left":{"meta":{"key":"skuid"}},"right":)"
                        << uid_val
                        << R"(}},{"match":{"op":"!=","left":{"meta":{"key":"oifname"}},"right":"lo"}},{"drop":null}]}})";
                    continue;
                }
                if (line.find("oifname != \"lo\" counter drop") !=
                    std::string::npos) {
                    oss << R"(,{"rule":{"expr":[{"match":{"op":"!=","left":{"meta":{"key":"oifname"}},"right":"lo"}},{"drop":null}]}})";
                    continue;
                }
                if (const auto oif_pos = line.find("oifname \"");
                    oif_pos != std::string::npos &&
                    line.find("counter drop") != std::string::npos) {
                    const auto q1 = oif_pos + 9;
                    const auto q2 = line.find('"', q1);
                    if (q2 != std::string::npos && q2 > q1) {
                        const std::string ifn = line.substr(q1, q2 - q1);
                        if (ifn == "lo") {
                            continue;
                        }
                        auto emit_saddr_rule = [&](std::string_view proto,
                                                   std::string_view marker) {
                            const auto mpos = line.find(marker);
                            if (mpos == std::string::npos) {
                                return false;
                            }
                            const auto b1 = mpos + marker.size();
                            const auto b2 = line.find('}', b1);
                            if (b2 == std::string::npos) {
                                return false;
                            }
                            std::vector<std::string> ips;
                            std::string_view raw =
                                std::string_view(line).substr(b1, b2 - b1);
                            std::size_t p = 0;
                            while (p < raw.size()) {
                                const auto comma = raw.find(',', p);
                                std::string_view tok =
                                    (comma == std::string_view::npos)
                                        ? raw.substr(p)
                                        : raw.substr(p, comma - p);
                                p = (comma == std::string_view::npos)
                                        ? raw.size()
                                        : comma + 1;
                                while (!tok.empty() && tok.front() == ' ') {
                                    tok.remove_prefix(1);
                                }
                                while (!tok.empty() && tok.back() == ' ') {
                                    tok.remove_suffix(1);
                                }
                                if (!tok.empty()) {
                                    ips.emplace_back(tok);
                                }
                            }
                            if (ips.empty()) {
                                return false;
                            }
                            oss << R"(,{"rule":{"expr":[{"match":{"op":"==","left":{"meta":{"key":"oifname"}},"right":")"
                                << ifn
                                << R"("}},{"match":{"op":"==","left":{"payload":{"protocol":")"
                                << proto << R"(","field":"saddr"}},"right":)";
                            if (ips.size() == 1u) {
                                oss << "\"" << ips[0] << "\"";
                            } else {
                                oss << R"({"set":[)";
                                for (std::size_t k = 0; k < ips.size(); ++k) {
                                    if (k > 0) {
                                        oss << ",";
                                    }
                                    oss << "\"" << ips[k] << "\"";
                                }
                                oss << "]}";
                            }
                            oss << R"(}},{"counter":{"packets":0,"bytes":0}},{"drop":null}]}})";
                            return true;
                        };

                        if (emit_saddr_rule("ip", "ip saddr { ")) {
                            continue;
                        }
                        if (emit_saddr_rule("ip6", "ip6 saddr { ")) {
                            continue;
                        }
                        if (line.find("meta mark & 0xffff0000") !=
                            std::string::npos) {
                            oss << R"(,{"rule":{"expr":[{"match":{"op":"==","left":{"meta":{"key":"oifname"}},"right":")"
                                << ifn
                                << R"("}},{"match":{"op":"==","left":{"&":[{"meta":{"key":"mark"}},4294901760]},"right":0}},{"match":{"op":"==","left":{"meta":{"key":"mark"}},"right":{"range":[4096,65535]}}},{"drop":null}]}})";
                            continue;
                        }
                        if (line.find("\" counter drop") != std::string::npos) {
                            oss << R"(,{"rule":{"expr":[{"match":{"op":"==","left":{"meta":{"key":"oifname"}},"right":")"
                                << ifn << R"("}},{"drop":null}]}})";
                        }
                    }
                }
            }

            oss << "]}";
            current_json = oss.str();
        } else {
            current_json.reset();
        }
        return Result<void>::ok();
    }
};

class FakeSysctlClient final : public ISysctlClient {
public:
    std::map<std::string, int, std::less<>> values{
        {"/proc/sys/net/ipv4/conf/all/rp_filter", 0}};
    std::optional<Error> inject_write_error{};

    Result<int> read_int(std::string_view path) override {
        const auto it = values.find(path);
        if (it == values.end()) {
            return Result<int>::err(ENOENT, "missing sysctl");
        }
        return Result<int>::ok(it->second);
    }

    Result<void> write_int(std::string_view path, int value) override {
        if (inject_write_error.has_value()) {
            return Result<void>::err(*inject_write_error);
        }
        values[std::string(path)] = value;
        return Result<void>::ok();
    }
};

struct Harness {
    FakeNetlinkClient* nl = nullptr;
    FakeNftablesClient* nft = nullptr;
    FakeSysctlClient* sysctl = nullptr;
    std::unique_ptr<RouteManager> mgr;

    static Harness create() {
        auto nl_u = std::make_unique<FakeNetlinkClient>();
        auto nft_u = std::make_unique<FakeNftablesClient>();
        auto sys_u = std::make_unique<FakeSysctlClient>();
        Harness h;
        h.nl = nl_u.get();
        h.nft = nft_u.get();
        h.sysctl = sys_u.get();
        h.mgr = std::make_unique<RouteManager>(std::move(nl_u), std::move(nft_u),
                                               std::move(sys_u));
        return h;
    }
};

TEST(RouteManagerTest, UpFailsCleanlyOnMissingOrDownInterfaceWithZeroWrites) {
    auto h = Harness::create();
    h.nl->links = {{2, "wan0", 0}};  // IFF_UP not set

    WanRouteConfig cfg{};
    cfg.ifname = "nonexistent0";
    cfg.ipv4_cidr = parse_cidr("10.201.0.2/24", AF_INET).value();
    const auto r1 = h.mgr->up(cfg);
    ASSERT_FALSE(r1.has_value());
    EXPECT_EQ(r1.error().err_no, ENODEV);

    cfg.ifname = "wan0";
    const auto r2 = h.mgr->up(cfg);
    ASSERT_FALSE(r2.has_value());
    EXPECT_EQ(r2.error().err_no, ENETDOWN);

    EXPECT_EQ(h.nl->route_send_calls, 0);
    EXPECT_EQ(h.nl->rule_send_calls, 0);
    EXPECT_TRUE(h.nft->scripts.empty());
}

TEST(RouteManagerTest, UpIsIdempotentAndReconcilesTableAndIfindexChanges) {
    auto h = Harness::create();
    h.nl->links = {{2, "wan0", IFF_UP}};

    WanRouteConfig cfg{};
    cfg.ifname = "wan0";
    cfg.ipv4_cidr = parse_cidr("10.201.0.2/24", AF_INET).value();
    cfg.ipv4_gateway = parse_ip("10.201.0.1", AF_INET).value();
    cfg.table_id = 1008u;

    ASSERT_TRUE(h.mgr->up(cfg).has_value());
    EXPECT_EQ(h.nl->rules_v4.size(), 2u);
    EXPECT_EQ(h.nl->routes_v4.size(), 2u);
    EXPECT_EQ(h.sysctl->values["/proc/sys/net/ipv4/conf/wan0/rp_filter"], 2);

    // Idempotent re-apply
    ASSERT_TRUE(h.mgr->up(cfg).has_value());
    EXPECT_EQ(h.nl->rules_v4.size(), 2u);
    EXPECT_EQ(h.nl->routes_v4.size(), 2u);

    // Table change reconciles stale table 1008 rules & routes
    cfg.table_id.reset();  // default 1002
    ASSERT_TRUE(h.mgr->up(cfg).has_value());
    EXPECT_EQ(h.nl->rules_v4.size(), 2u);
    for (const auto& r : h.nl->rules_v4) {
        EXPECT_EQ(r.table_id, 1002u);
    }
    for (const auto& rt : h.nl->routes_v4) {
        EXPECT_EQ(rt.table_id, 1002u);
    }

    // Interface deleted and recreated with new ifindex 5
    h.nl->links = {{5, "wan0", IFF_UP}};
    ASSERT_TRUE(h.mgr->up(cfg).has_value());
    EXPECT_EQ(h.nl->rules_v4.size(), 2u);
    EXPECT_EQ(h.nl->routes_v4.size(), 2u);
    for (const auto& r : h.nl->rules_v4) {
        EXPECT_EQ(r.table_id, 1005u);
        if (r.fwmark.has_value()) {
            EXPECT_EQ(*r.fwmark, 0x1005u);
        }
    }
}

TEST(RouteManagerTest, SurfacesAllRpFilterConflictWarningInStatusJson) {
    auto h = Harness::create();
    h.nl->links = {{2, "wan0", IFF_UP}};
    h.sysctl->values["/proc/sys/net/ipv4/conf/all/rp_filter"] = 1;

    WanRouteConfig cfg{};
    cfg.ifname = "wan0";
    cfg.ipv4_cidr = parse_cidr("10.201.0.2/24", AF_INET).value();

    std::vector<std::string> warnings;
    ASSERT_TRUE(h.mgr->up(cfg, &warnings).has_value());
    ASSERT_FALSE(warnings.empty());

    const auto st = h.mgr->status();
    ASSERT_TRUE(st.has_value());
    EXPECT_EQ(st.value().all_rp_filter, 1);
    EXPECT_TRUE(st.value().rp_filter_conflict);
    const std::string json = format_status_json(st.value());
    EXPECT_NE(json.find("\"all_rp_filter\":1"), std::string::npos);
    EXPECT_NE(json.find("\"rp_filter_conflict\":true"), std::string::npos);
    EXPECT_NE(json.find("\"rp_filter\":2"), std::string::npos);
}

TEST(RouteManagerTest, DisableAndTeardownPreserveOtherWansAndStaticRules) {
    auto h = Harness::create();
    h.nl->links = {{2, "wan0", IFF_UP}, {3, "wan1", IFF_UP}};

    // Pre-existing static OS rule & route in table 100
    RuleSpec static_rule{};
    static_rule.family = AF_INET;
    static_rule.src_len = 32;
    static_rule.src = parse_ip("10.201.0.2", AF_INET).value();
    static_rule.table_id = 100u;
    static_rule.protocol = RTPROT_STATIC;
    static_rule.priority = 12000u;
    h.nl->rules_v4.push_back(static_rule);

    RouteSpec static_route{};
    static_route.family = AF_INET;
    static_route.dst_len = 24;
    static_route.dst = parse_ip("10.201.0.0", AF_INET).value();
    static_route.oif_index = 2u;
    static_route.table_id = 100u;
    static_route.protocol = RTPROT_STATIC;
    h.nl->routes_v4.push_back(static_route);

    WanRouteConfig c0{};
    c0.ifname = "wan0";
    c0.ipv4_cidr = parse_cidr("10.201.0.2/24", AF_INET).value();
    c0.ipv4_gateway = parse_ip("10.201.0.1", AF_INET).value();
    ASSERT_TRUE(h.mgr->up(c0).has_value());

    WanRouteConfig c1{};
    c1.ifname = "wan1";
    c1.ipv4_cidr = parse_cidr("10.202.0.2/24", AF_INET).value();
    c1.ipv4_gateway = parse_ip("10.202.0.1", AF_INET).value();
    ASSERT_TRUE(h.mgr->up(c1).has_value());

    // Disable wan0: wan1 and static table 100 remain intact (mark-scoped drop when strict_unmarked == false)
    ASSERT_TRUE(h.mgr->disable("wan0").has_value());
    EXPECT_EQ(h.nl->rules_v4.size(), 3u);  // static + wan1 fwmark + wan1 src
    EXPECT_FALSE(h.nft->scripts.empty());
    EXPECT_EQ(h.nft->scripts.back().find("oifname \"wan0\" counter drop"),
              std::string::npos);
    EXPECT_NE(
        h.nft->scripts.back().find(
            "oifname \"wan0\" meta mark & 0xffff0000 == 0x0 meta mark >= 0x1000 meta mark <= 0xffff counter drop"),
        std::string::npos);

    // Teardown removes all proto 208 rules/routes, leaving static table 100
    ASSERT_TRUE(h.mgr->teardown().has_value());
    ASSERT_EQ(h.nl->rules_v4.size(), 1u);
    EXPECT_EQ(h.nl->rules_v4[0].table_id, 100u);
    ASSERT_EQ(h.nl->routes_v4.size(), 1u);
    EXPECT_EQ(h.nl->routes_v4[0].table_id, 100u);
    EXPECT_FALSE(h.nft->current_json.has_value());
}

TEST(RouteManagerTest, PropagatesEpermWithoutSwallowing) {
    auto h = Harness::create();
    h.nl->links = {{1, "lo", IFF_UP}};
    h.sysctl->inject_write_error = Error::from_errno(EACCES, "sysctl");

    WanRouteConfig cfg{};
    cfg.ifname = "lo";
    cfg.ipv4_cidr = parse_cidr("127.0.0.1/8", AF_INET).value();
    const auto up_res = h.mgr->up(cfg);
    ASSERT_FALSE(up_res.has_value());
    EXPECT_EQ(up_res.error().err_no, EACCES);

    h.nft->inject_exec_error = Error::from_errno(EPERM, "nft");
    const auto td_res = h.mgr->teardown();
    ASSERT_FALSE(td_res.has_value());
    EXPECT_EQ(td_res.error().err_no, EPERM);
}

TEST(RouteManagerTest, AssignsUniquePrioritiesAcrossWansAndSyncsAntileak) {
    auto h = Harness::create();
    h.nl->links = {{2, "wan0", IFF_UP}, {3, "wan1", IFF_UP}, {4, "wan2", IFF_UP}};

    WanRouteConfig c0{};
    c0.ifname = "wan0";
    c0.ipv4_cidr = parse_cidr("10.201.0.2/24", AF_INET).value();
    c0.ipv4_gateway = parse_ip("10.201.0.1", AF_INET).value();
    c0.table_id = 310u;
    ASSERT_TRUE(h.mgr->up(c0).has_value());

    WanRouteConfig c1{};
    c1.ifname = "wan1";
    c1.ipv4_cidr = parse_cidr("10.202.0.2/24", AF_INET).value();
    c1.ipv4_gateway = parse_ip("10.202.0.1", AF_INET).value();
    c1.table_id = 311u;
    ASSERT_TRUE(h.mgr->up(c1).has_value());

    ASSERT_EQ(h.nl->rules_v4.size(), 4u);
    std::set<uint32_t> prios;
    for (const auto& r : h.nl->rules_v4) {
        ASSERT_TRUE(r.priority.has_value());
        EXPECT_LT(*r.priority, kMainRulePriority);
        EXPECT_TRUE(prios.insert(*r.priority).second);
    }

    SyncAntileakRequest req{};
    req.allow_ifaces = {"wan0", "wan1"};
    req.deny_ifaces = {"wan2", "usb_future0"};
    req.uid = 0u;
    req.strict_unmarked = true;
    const auto sync_res = h.mgr->sync_antileak(req);
    ASSERT_TRUE(sync_res.has_value()) << sync_res.error().message;
    EXPECT_EQ(sync_res.value().allowed_bindings.size(), 2u);
    EXPECT_EQ(sync_res.value().denied_ifaces.size(), 2u);
    EXPECT_TRUE(sync_res.value().strict_unmarked);

    SyncAntileakRequest bad_overlap{};
    bad_overlap.allow_ifaces = {"wan0"};
    bad_overlap.deny_ifaces = {"wan0"};
    EXPECT_FALSE(h.mgr->sync_antileak(bad_overlap).has_value());

    SyncAntileakRequest bad_unknown{};
    bad_unknown.allow_ifaces = {"missing0"};
    const auto unk_res = h.mgr->sync_antileak(bad_unknown);
    ASSERT_FALSE(unk_res.has_value());
    EXPECT_EQ(unk_res.error().err_no, ENODEV);
}

TEST(NftablesBuilderTest, HandlesUint64MaxAndLargeNumbersWithoutUbsanOverflow) {
    const std::string_view edge_json = R"json(
{"nftables": [
  {"table": {"family": "inet", "name": "jumpup_antileak"}},
  {"chain": {"family": "inet", "table": "jumpup_antileak", "name": "output", "hook": "output"}},
  {"set": {"name": "allowed_marks", "elem": [
    {"concat": [18446744073709551615, "wan0"]},
    {"concat": [18446744073709551616, "wan1"]},
    {"concat": [9007199254740993, "wan2"]},
    {"concat": [4294967295, "wan3"]},
    {"concat": [18446744073709551615.0, "wan4"]},
    {"concat": [1.5, "wan5"]},
    {"concat": [-5, "wan6"]}
  ]}},
  {"rule": {"expr": [
    {"match": {"op": "==", "left": {"meta": {"key": "skuid"}}, "right": 18446744073709551615}},
    {"match": {"op": "!=", "left": {"meta": {"key": "oifname"}}, "right": "lo"}},
    {"drop": null}
  ]}}
]}
)json";

    const auto parsed = parse_antileak_json(edge_json);
    ASSERT_TRUE(parsed.has_value()) << parsed.error().message;
    EXPECT_TRUE(parsed.value().table_present);
    EXPECT_TRUE(parsed.value().has_output_hook);
    ASSERT_EQ(parsed.value().policy.allowed_bindings.size(), 1u);
    EXPECT_EQ(parsed.value().policy.allowed_bindings[0].fwmark, 4294967295u);
    EXPECT_EQ(parsed.value().policy.allowed_bindings[0].ifname, "wan3");
    EXPECT_TRUE(parsed.value().policy.strict_unmarked);
    EXPECT_FALSE(parsed.value().policy.uid.has_value());
}

TEST(NftablesBuilderTest, RejectsExcessivelyNestedJsonWithEinval) {
    {
        const std::string deep_arr =
            std::string(120000, '[') + std::string(120000, ']');
        const auto res = parse_antileak_json(deep_arr);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error().err_no, EINVAL);
    }
    {
        std::string deep_obj;
        for (int i = 0; i < 80; ++i) {
            deep_obj += "{\"k\":";
        }
        deep_obj += "null";
        for (int i = 0; i < 80; ++i) {
            deep_obj += "}";
        }
        const auto res = parse_antileak_json(deep_obj);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error().err_no, EINVAL);
    }
}

TEST(RouteManagerTest, CustomMarkInJumpupRangePreservedAcrossMultiWanUp) {
    auto h = Harness::create();
    h.nl->links = {{3, "wan0", IFF_UP}, {5, "wan1", IFF_UP}};

    WanRouteConfig c0{};
    c0.ifname = "wan0";
    c0.ipv4_cidr = parse_cidr("10.201.0.2/24", AF_INET).value();
    c0.ipv4_gateway = parse_ip("10.201.0.1", AF_INET).value();
    c0.fwmark = 0x1500u;  // In (0x1000, 0xFFFF], decoded ifindex=0x500 not live
    ASSERT_TRUE(h.mgr->up(c0).has_value());

    WanRouteConfig c1{};
    c1.ifname = "wan1";
    c1.ipv4_cidr = parse_cidr("10.202.0.2/24", AF_INET).value();
    c1.ipv4_gateway = parse_ip("10.202.0.1", AF_INET).value();
    ASSERT_TRUE(h.mgr->up(c1).has_value());

    // Both wan0 (table 1003, mark 0x1500) and wan1 (table 1005, mark 0x1005)
    // must keep both their fwmark and source IP rules.
    EXPECT_EQ(h.nl->rules_v4.size(), 4u);
    EXPECT_EQ(h.nl->routes_v4.size(), 4u);
    bool found_wan0_fw = false;
    bool found_wan0_src = false;
    bool found_wan1_fw = false;
    bool found_wan1_src = false;
    for (const auto& r : h.nl->rules_v4) {
        if (r.table_id == 1003u && r.fwmark == 0x1500u) {
            found_wan0_fw = true;
        }
        if (r.table_id == 1003u && r.src.has_value() &&
            r.src->to_string() == "10.201.0.2") {
            found_wan0_src = true;
        }
        if (r.table_id == 1005u && r.fwmark == 0x1005u) {
            found_wan1_fw = true;
        }
        if (r.table_id == 1005u && r.src.has_value() &&
            r.src->to_string() == "10.202.0.2") {
            found_wan1_src = true;
        }
    }
    EXPECT_TRUE(found_wan0_fw);
    EXPECT_TRUE(found_wan0_src);
    EXPECT_TRUE(found_wan1_fw);
    EXPECT_TRUE(found_wan1_src);

    // Hotplug orphan cleanup still triggers when wan0 is actually deleted
    // (kernel drops oif=3 routes and wan0 is no longer live).
    h.nl->links = {{5, "wan1", IFF_UP}};
    std::erase_if(h.nl->routes_v4,
                  [](const RouteSpec& rt) { return rt.oif_index == 3u; });
    ASSERT_TRUE(h.mgr->up(c1).has_value());
    EXPECT_EQ(h.nl->rules_v4.size(), 2u);
    for (const auto& r : h.nl->rules_v4) {
        EXPECT_EQ(r.table_id, 1005u);
    }
}

TEST(RouteManagerTest, RecoversCleanlyFromInvalidIfnameInExistingAntileakJson) {
    auto h = Harness::create();
    h.nl->links = {{2, "wan0", IFF_UP}, {3, "wan1", IFF_UP}};
    h.nft->current_json = R"json(
{"nftables": [
  {"table": {"family": "inet", "name": "jumpup_antileak"}},
  {"chain": {"family": "inet", "table": "jumpup_antileak", "name": "output", "hook": "output"}},
  {"set": {"name": "allowed_marks", "elem": [
    {"concat": [4098, "bad;ifname"]},
    {"concat": [4099, "0123456789abcdef"]},
    {"concat": [4100, "wan1"]}
  ]}},
  {"rule": {"expr": [
    {"match": {"op": "==", "left": {"meta": {"key": "oifname"}}, "right": "bad\"if"}},
    {"drop": null}
  ]}}
]}
)json";

    const auto parsed = parse_antileak_json(*h.nft->current_json);
    ASSERT_TRUE(parsed.has_value());
    ASSERT_EQ(parsed.value().policy.allowed_bindings.size(), 1u);
    EXPECT_EQ(parsed.value().policy.allowed_bindings[0].ifname, "wan1");
    EXPECT_TRUE(parsed.value().policy.denied_ifaces.empty());

    WanRouteConfig cfg{};
    cfg.ifname = "wan0";
    cfg.ipv4_cidr = parse_cidr("10.201.0.2/24", AF_INET).value();
    const auto up_res = h.mgr->up(cfg);
    ASSERT_TRUE(up_res.has_value()) << up_res.error().message;
    ASSERT_FALSE(h.nft->scripts.empty());
    EXPECT_NE(h.nft->scripts.back().find("\"wan1\""), std::string::npos);
    EXPECT_NE(h.nft->scripts.back().find("\"wan0\""), std::string::npos);
    EXPECT_EQ(h.nft->scripts.back().find("bad;ifname"), std::string::npos);

    // Also verify disable() recovers cleanly from tampered JSON.
    h.nft->current_json = R"json(
{"nftables": [
  {"table": {"family": "inet", "name": "jumpup_antileak"}},
  {"chain": {"family": "inet", "table": "jumpup_antileak", "name": "output", "hook": "output"}},
  {"set": {"name": "allowed_marks", "elem": [{"concat": [4098, "bad;ifname"]}]}}
]}
)json";
    const auto dis_res = h.mgr->disable("wan0");
    ASSERT_TRUE(dis_res.has_value()) << dis_res.error().message;
}

TEST(RouteManagerTest, RollsBackPartialMutationsOnMidUpFailure) {
    {
        auto h = Harness::create();
        h.nl->links = {{2, "wan0", IFF_UP}};
        h.sysctl->values["/proc/sys/net/ipv4/conf/wan0/rp_filter"] = 0;
        h.nl->route_error_hook = [](uint16_t type,
                                    const RouteSpec& spec) -> std::optional<Error> {
            if (type == RTM_NEWROUTE && spec.gateway.has_value()) {
                return Error::from_errno(ENETUNREACH, "RTM_NEWROUTE");
            }
            return std::nullopt;
        };

        WanRouteConfig cfg{};
        cfg.ifname = "wan0";
        cfg.ipv4_cidr = parse_cidr("10.201.0.2/24", AF_INET).value();
        cfg.ipv4_gateway = parse_ip("192.0.2.1", AF_INET).value();

        const auto res = h.mgr->up(cfg);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error().err_no, ENETUNREACH);
        EXPECT_TRUE(h.nl->routes_v4.empty());
        EXPECT_TRUE(h.nl->rules_v4.empty());
        EXPECT_TRUE(h.nft->scripts.empty());
        EXPECT_EQ(h.sysctl->values["/proc/sys/net/ipv4/conf/wan0/rp_filter"], 0);
    }

    {
        auto h = Harness::create();
        h.nl->links = {{2, "wan0", IFF_UP}};
        h.sysctl->values["/proc/sys/net/ipv4/conf/wan0/rp_filter"] = 1;
        h.nft->inject_exec_error = Error::from_errno(EPERM, "nft");

        WanRouteConfig cfg{};
        cfg.ifname = "wan0";
        cfg.ipv4_cidr = parse_cidr("10.201.0.2/24", AF_INET).value();
        cfg.ipv4_gateway = parse_ip("10.201.0.1", AF_INET).value();

        const auto res = h.mgr->up(cfg);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error().err_no, EPERM);
        EXPECT_TRUE(h.nl->routes_v4.empty());
        EXPECT_TRUE(h.nl->rules_v4.empty());
        EXPECT_EQ(h.sysctl->values["/proc/sys/net/ipv4/conf/wan0/rp_filter"], 1);
    }
}

TEST(RouteManagerTest, ReconcilesStaleSubnetLinkRouteOnCidrChangeInSameTable) {
    auto h = Harness::create();
    h.nl->links = {{2, "wan0", IFF_UP}};

    WanRouteConfig c1{};
    c1.ifname = "wan0";
    c1.ipv4_cidr = parse_cidr("10.201.0.2/24", AF_INET).value();
    c1.ipv4_gateway = parse_ip("10.201.0.1", AF_INET).value();
    ASSERT_TRUE(h.mgr->up(c1).has_value());
    ASSERT_EQ(h.nl->routes_v4.size(), 2u);

    WanRouteConfig c2{};
    c2.ifname = "wan0";
    c2.ipv4_cidr = parse_cidr("10.205.0.2/24", AF_INET).value();
    c2.ipv4_gateway = parse_ip("10.205.0.1", AF_INET).value();
    ASSERT_TRUE(h.mgr->up(c2).has_value());

    ASSERT_EQ(h.nl->routes_v4.size(), 2u);
    bool has_new_subnet = false;
    bool has_new_gw = false;
    for (const auto& rt : h.nl->routes_v4) {
        EXPECT_EQ(rt.table_id, 1002u);
        if (rt.dst.has_value()) {
            EXPECT_EQ(rt.dst->to_string(), "10.205.0.0");
            has_new_subnet = true;
        }
        if (rt.gateway.has_value()) {
            EXPECT_EQ(rt.gateway->to_string(), "10.205.0.1");
            has_new_gw = true;
        }
    }
    EXPECT_TRUE(has_new_subnet);
    EXPECT_TRUE(has_new_gw);

    ASSERT_EQ(h.nl->rules_v4.size(), 2u);
    for (const auto& r : h.nl->rules_v4) {
        if (r.src.has_value()) {
            EXPECT_EQ(r.src->to_string(), "10.205.0.2");
        }
    }
}

TEST(RouteManagerTest, DisableCleansOrphanSourceRuleAfterInterfaceDeletion) {
    auto h = Harness::create();
    h.nl->links = {{2, "wan0", IFF_UP}, {3, "wan1", IFF_UP}};

    WanRouteConfig c0{};
    c0.ifname = "wan0";
    c0.ipv4_cidr = parse_cidr("10.201.0.2/24", AF_INET).value();
    c0.ipv4_gateway = parse_ip("10.201.0.1", AF_INET).value();
    ASSERT_TRUE(h.mgr->up(c0).has_value());

    WanRouteConfig c1{};
    c1.ifname = "wan1";
    c1.ipv4_cidr = parse_cidr("10.202.0.2/24", AF_INET).value();
    c1.ipv4_gateway = parse_ip("10.202.0.1", AF_INET).value();
    ASSERT_TRUE(h.mgr->up(c1).has_value());

    // Simulate live nftables JSON having both wan0 and wan1 bindings,
    // followed by `ip link del wan0` (link + oif=2 routes removed by kernel).
    h.nft->current_json = R"json(
{"nftables": [
  {"table": {"family": "inet", "name": "jumpup_antileak"}},
  {"chain": {"family": "inet", "table": "jumpup_antileak", "name": "output", "hook": "output"}},
  {"set": {"name": "allowed_marks", "elem": [
    {"concat": [4098, "wan0"]},
    {"concat": [4099, "wan1"]}
  ]}}
]}
)json";
    h.nl->links = {{3, "wan1", IFF_UP}};
    std::erase_if(h.nl->routes_v4,
                  [](const RouteSpec& rt) { return rt.oif_index == 2u; });

    ASSERT_TRUE(h.mgr->disable("wan0").has_value());
    ASSERT_EQ(h.nl->rules_v4.size(), 2u);
    for (const auto& r : h.nl->rules_v4) {
        EXPECT_EQ(r.table_id, 1003u);
    }
    EXPECT_EQ(h.nft->scripts.back().find("oifname \"wan0\" counter drop"),
              std::string::npos);
    EXPECT_NE(
        h.nft->scripts.back().find(
            "oifname \"wan0\" meta mark & 0xffff0000 == 0x0 meta mark >= 0x1000 meta mark <= 0xffff counter drop"),
        std::string::npos);
    EXPECT_NE(h.nft->scripts.back().find("0x1003 . \"wan1\""),
              std::string::npos);
}

TEST(NetlinkCodecTest, BuildRouteMsgStripsKernelOutputFlagsOnNewRoute) {
    RouteSpec spec{};
    spec.family = AF_INET;
    spec.dst_len = 24;
    spec.table_id = 1003u;
    spec.protocol = kJumpUpRouteProto;
    spec.scope = RT_SCOPE_LINK;
    spec.type = RTN_UNICAST;
    spec.oif_index = 3u;
    spec.dst = parse_ip("10.201.0.0", AF_INET).value();
    spec.flags = static_cast<uint32_t>(RTNH_F_LINKDOWN | RTNH_F_DEAD |
                                       RTNH_F_OFFLOAD | RTNH_F_ONLINK);

    const auto new_msg =
        build_route_msg(RTM_NEWROUTE, NLM_F_REQUEST | NLM_F_CREATE, 1u, spec);
    ASSERT_TRUE(new_msg.has_value()) << new_msg.error().message;
    const auto new_parsed = parse_route_msg(
        reinterpret_cast<const struct nlmsghdr*>(new_msg.value().data()));
    ASSERT_TRUE(new_parsed.has_value());
    EXPECT_EQ(new_parsed.value().flags, static_cast<uint32_t>(RTNH_F_ONLINK));

    const auto del_msg =
        build_route_msg(RTM_DELROUTE, NLM_F_REQUEST, 2u, spec);
    ASSERT_TRUE(del_msg.has_value());
    const auto del_parsed = parse_route_msg(
        reinterpret_cast<const struct nlmsghdr*>(del_msg.value().data()));
    ASSERT_TRUE(del_parsed.has_value());
    EXPECT_EQ(del_parsed.value().flags, spec.flags);
}

TEST(RouteManagerTest,
     RollsBackTableMigrationRestoringRoutesAndRulesWithoutResurrectingOrphans) {
    // Part A: Failed --table change on live wan0 restores both routes and rules.
    {
        auto h = Harness::create();
        h.nl->links = {{3, "wan0", IFF_UP}};
        h.sysctl->values["/proc/sys/net/ipv4/conf/wan0/rp_filter"] = 0;

        WanRouteConfig init{};
        init.ifname = "wan0";
        init.ipv4_cidr = parse_cidr("10.201.0.2/24", AF_INET).value();
        init.ipv4_gateway = parse_ip("10.201.0.1", AF_INET).value();
        ASSERT_TRUE(h.mgr->up(init).has_value());
        ASSERT_EQ(h.nl->routes_v4.size(), 2u);
        ASSERT_EQ(h.nl->rules_v4.size(), 2u);

        h.nl->route_error_hook =
            [](uint16_t type, const RouteSpec& spec) -> std::optional<Error> {
            if (type == RTM_NEWROUTE && spec.table_id == 310u &&
                spec.gateway.has_value()) {
                return Error::from_errno(ENETUNREACH, "RTM_NEWROUTE");
            }
            return std::nullopt;
        };

        WanRouteConfig migrate{};
        migrate.ifname = "wan0";
        migrate.ipv4_cidr = parse_cidr("10.201.0.2/24", AF_INET).value();
        migrate.ipv4_gateway = parse_ip("192.0.2.1", AF_INET).value();
        migrate.table_id = 310u;

        const auto fail_res = h.mgr->up(migrate);
        ASSERT_FALSE(fail_res.has_value());
        EXPECT_EQ(fail_res.error().err_no, ENETUNREACH);
        ASSERT_EQ(h.nl->routes_v4.size(), 2u);
        for (const auto& rt : h.nl->routes_v4) {
            EXPECT_EQ(rt.table_id, 1003u);
        }
        ASSERT_EQ(h.nl->rules_v4.size(), 2u);
        bool has_fw = false;
        bool has_src = false;
        for (const auto& r : h.nl->rules_v4) {
            EXPECT_EQ(r.table_id, 1003u);
            if (r.fwmark == 0x1003u) {
                has_fw = true;
            }
            if (r.src.has_value() && r.src->to_string() == "10.201.0.2") {
                has_src = true;
            }
        }
        EXPECT_TRUE(has_fw);
        EXPECT_TRUE(has_src);
    }

    // Part B: Custom mark + table migration failing at nftables restores old
    // custom mark and table rules cleanly.
    {
        auto h = Harness::create();
        h.nl->links = {{3, "wan0", IFF_UP}};

        WanRouteConfig init{};
        init.ifname = "wan0";
        init.ipv4_cidr = parse_cidr("10.201.0.2/24", AF_INET).value();
        init.ipv4_gateway = parse_ip("10.201.0.1", AF_INET).value();
        init.fwmark = 0x1500u;
        ASSERT_TRUE(h.mgr->up(init).has_value());

        h.nft->inject_exec_error = Error::from_errno(EPERM, "nft");
        WanRouteConfig migrate = init;
        migrate.fwmark = 0x1600u;
        migrate.table_id = 310u;
        const auto fail_res = h.mgr->up(migrate);
        ASSERT_FALSE(fail_res.has_value());
        EXPECT_EQ(fail_res.error().err_no, EPERM);
        ASSERT_EQ(h.nl->rules_v4.size(), 2u);
        bool has_custom_fw = false;
        for (const auto& r : h.nl->rules_v4) {
            EXPECT_EQ(r.table_id, 1003u);
            if (r.fwmark == 0x1500u) {
                has_custom_fw = true;
            }
        }
        EXPECT_TRUE(has_custom_fw);
    }

    // Part C: Deleted interface's orphaned rules are NOT resurrected on rollback.
    {
        auto h = Harness::create();
        h.nl->links = {{3, "wan0", IFF_UP}};

        WanRouteConfig old_cfg{};
        old_cfg.ifname = "wan0";
        old_cfg.ipv4_cidr = parse_cidr("10.201.0.2/24", AF_INET).value();
        old_cfg.ipv4_gateway = parse_ip("10.201.0.1", AF_INET).value();
        ASSERT_TRUE(h.mgr->up(old_cfg).has_value());

        // Simulate `ip link del wan0` + recreate `wan0` at ifindex 7.
        h.nl->links = {{7, "wan0", IFF_UP}};
        std::erase_if(h.nl->routes_v4,
                      [](const RouteSpec& rt) { return rt.oif_index == 3u; });

        h.nl->route_error_hook =
            [](uint16_t type, const RouteSpec& spec) -> std::optional<Error> {
            if (type == RTM_NEWROUTE && spec.gateway.has_value()) {
                return Error::from_errno(ENETUNREACH, "RTM_NEWROUTE");
            }
            return std::nullopt;
        };

        WanRouteConfig new_cfg = old_cfg;
        new_cfg.ipv4_gateway = parse_ip("192.0.2.1", AF_INET).value();
        const auto fail_res = h.mgr->up(new_cfg);
        ASSERT_FALSE(fail_res.has_value());
        EXPECT_EQ(fail_res.error().err_no, ENETUNREACH);
        EXPECT_TRUE(h.nl->routes_v4.empty());
        EXPECT_TRUE(h.nl->rules_v4.empty());
    }
}

TEST(RouteManagerTest,
     RollsBackNoCarrierRoutesLinkBeforeGatewayAndAvoidsSpuriousReplace) {
    // Part A: Failed --table change under NO-CARRIER (RTNH_F_LINKDOWN=0x10)
    // with gateway route dumped before link route.
    {
        auto h = Harness::create();
        h.nl->links = {{3, "wan0", IFF_UP}};

        RouteSpec gw_dumped{};
        gw_dumped.family = AF_INET;
        gw_dumped.dst_len = 0;
        gw_dumped.gateway = parse_ip("10.201.0.1", AF_INET).value();
        gw_dumped.oif_index = 3u;
        gw_dumped.table_id = 1003u;
        gw_dumped.protocol = kJumpUpRouteProto;
        gw_dumped.scope = RT_SCOPE_UNIVERSE;
        gw_dumped.type = RTN_UNICAST;
        gw_dumped.flags = RTNH_F_LINKDOWN;

        RouteSpec link_dumped{};
        link_dumped.family = AF_INET;
        link_dumped.dst_len = 24;
        link_dumped.dst = parse_ip("10.201.0.0", AF_INET).value();
        link_dumped.oif_index = 3u;
        link_dumped.table_id = 1003u;
        link_dumped.protocol = kJumpUpRouteProto;
        link_dumped.scope = RT_SCOPE_LINK;
        link_dumped.type = RTN_UNICAST;
        link_dumped.flags = RTNH_F_LINKDOWN;

        h.nl->routes_v4 = {gw_dumped, link_dumped};

        std::vector<bool> restored_is_gw_order;
        h.nl->route_error_hook =
            [&](uint16_t type, const RouteSpec& spec) -> std::optional<Error> {
            if (type == RTM_NEWROUTE &&
                (spec.flags & (RTNH_F_LINKDOWN | RTNH_F_DEAD)) != 0u) {
                return Error::from_errno(EINVAL, "RTNH_F_LINKDOWN rejected");
            }
            if (type == RTM_NEWROUTE && spec.table_id == 310u &&
                spec.gateway.has_value()) {
                return Error::from_errno(ENETUNREACH, "RTM_NEWROUTE");
            }
            if (type == RTM_NEWROUTE && spec.table_id == 1003u) {
                restored_is_gw_order.push_back(spec.gateway.has_value());
            }
            return std::nullopt;
        };

        WanRouteConfig cfg{};
        cfg.ifname = "wan0";
        cfg.ipv4_cidr = parse_cidr("10.201.0.2/24", AF_INET).value();
        cfg.ipv4_gateway = parse_ip("192.0.2.1", AF_INET).value();
        cfg.table_id = 310u;

        const auto res = h.mgr->up(cfg);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error().err_no, ENETUNREACH);
        ASSERT_EQ(restored_is_gw_order, (std::vector<bool>{false, true}));
        ASSERT_EQ(h.nl->routes_v4.size(), 2u);
        for (const auto& rt : h.nl->routes_v4) {
            EXPECT_EQ(rt.table_id, 1003u);
            EXPECT_EQ(rt.flags, 0u);
        }
    }

    // Part B: Gateway replacement rollback under NO-CARRIER does not spuriously
    // replace the unchanged link route and strips RTNH_F_LINKDOWN on rollback.
    {
        auto h = Harness::create();
        h.nl->links = {{3, "wan0", IFF_UP}};

        RouteSpec link_dumped{};
        link_dumped.family = AF_INET;
        link_dumped.dst_len = 24;
        link_dumped.dst = parse_ip("10.201.0.0", AF_INET).value();
        link_dumped.oif_index = 3u;
        link_dumped.table_id = 1003u;
        link_dumped.protocol = kJumpUpRouteProto;
        link_dumped.scope = RT_SCOPE_LINK;
        link_dumped.type = RTN_UNICAST;
        link_dumped.flags = RTNH_F_LINKDOWN;

        RouteSpec gw_dumped{};
        gw_dumped.family = AF_INET;
        gw_dumped.dst_len = 0;
        gw_dumped.gateway = parse_ip("10.201.0.1", AF_INET).value();
        gw_dumped.oif_index = 3u;
        gw_dumped.table_id = 1003u;
        gw_dumped.protocol = kJumpUpRouteProto;
        gw_dumped.scope = RT_SCOPE_UNIVERSE;
        gw_dumped.type = RTN_UNICAST;
        gw_dumped.flags = RTNH_F_LINKDOWN;

        h.nl->routes_v4 = {link_dumped, gw_dumped};
        h.nft->inject_exec_error = Error::from_errno(EPERM, "nft");

        int newroute_calls = 0;
        h.nl->route_error_hook =
            [&](uint16_t type, const RouteSpec& spec) -> std::optional<Error> {
            if (type == RTM_NEWROUTE) {
                ++newroute_calls;
                if ((spec.flags & RTNH_F_LINKDOWN) != 0u) {
                    return Error::from_errno(EINVAL, "RTNH_F_LINKDOWN");
                }
            }
            return std::nullopt;
        };

        WanRouteConfig cfg{};
        cfg.ifname = "wan0";
        cfg.ipv4_cidr = parse_cidr("10.201.0.2/24", AF_INET).value();
        cfg.ipv4_gateway = parse_ip("10.201.0.254", AF_INET).value();

        const auto res = h.mgr->up(cfg);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error().err_no, EPERM);
        // 2 calls for apply_routes (link + gw) + 1 call for rollback (only
        // changed gw, not unchanged NO-CARRIER link route).
        EXPECT_EQ(newroute_calls, 3);
        ASSERT_EQ(h.nl->routes_v4.size(), 2u);
        bool restored_orig_gw = false;
        for (const auto& rt : h.nl->routes_v4) {
            if (rt.gateway.has_value()) {
                EXPECT_EQ(rt.gateway->to_string(), "10.201.0.1");
                EXPECT_EQ(rt.flags, 0u);
                restored_orig_gw = true;
            }
        }
        EXPECT_TRUE(restored_orig_gw);
    }
}

TEST(RouteManagerTest,
     DualStackToSingleFamilyRemovesDroppedFwmarkRuleAndRollsBackOnFailure) {
    auto h = Harness::create();
    h.nl->links = {{3, "wan0", IFF_UP}};

    WanRouteConfig dual{};
    dual.ifname = "wan0";
    dual.ipv4_cidr = parse_cidr("10.201.0.2/24", AF_INET).value();
    dual.ipv4_gateway = parse_ip("10.201.0.1", AF_INET).value();
    dual.ipv6_cidr = parse_cidr("fd00:201::2/64", AF_INET6).value();
    dual.ipv6_gateway = parse_ip("fd00:201::1", AF_INET6).value();
    ASSERT_TRUE(h.mgr->up(dual).has_value());
    ASSERT_EQ(h.nl->routes_v4.size(), 2u);
    ASSERT_EQ(h.nl->routes_v6.size(), 2u);
    ASSERT_EQ(h.nl->rules_v4.size(), 2u);
    ASSERT_EQ(h.nl->rules_v6.size(), 2u);

    // Mid-up failure while dropping IPv6 must roll back both IPv6 routes and
    // both IPv6 rules (fwmark + src).
    h.nft->inject_exec_error = Error::from_errno(EPERM, "nft");
    WanRouteConfig v4_only{};
    v4_only.ifname = "wan0";
    v4_only.ipv4_cidr = parse_cidr("10.205.0.2/24", AF_INET).value();
    v4_only.ipv4_gateway = parse_ip("10.205.0.1", AF_INET).value();
    const auto fail_res = h.mgr->up(v4_only);
    ASSERT_FALSE(fail_res.has_value());
    EXPECT_EQ(fail_res.error().err_no, EPERM);
    EXPECT_EQ(h.nl->routes_v6.size(), 2u);
    EXPECT_EQ(h.nl->rules_v6.size(), 2u);
    ASSERT_EQ(h.nl->routes_v4.size(), 2u);
    EXPECT_EQ(h.nl->rules_v4.size(), 2u);

    // Successful dual-stack -> IPv4-only removes all IPv6 routes & rules
    // (including fwmark).
    h.nft->inject_exec_error.reset();
    const auto v4_res = h.mgr->up(v4_only);
    ASSERT_TRUE(v4_res.has_value()) << v4_res.error().message;
    EXPECT_EQ(v4_res.value().ipv4_rules, 2u);
    EXPECT_EQ(v4_res.value().ipv6_rules, 0u);
    EXPECT_EQ(v4_res.value().ipv4_routes, 2u);
    EXPECT_EQ(v4_res.value().ipv6_routes, 0u);
    EXPECT_TRUE(h.nl->routes_v6.empty());
    EXPECT_TRUE(h.nl->rules_v6.empty());
    EXPECT_EQ(h.nl->routes_v4.size(), 2u);
    EXPECT_EQ(h.nl->rules_v4.size(), 2u);

    // Restore dual-stack, then transition to IPv6-only: all IPv4 routes & rules
    // (including fwmark) must be removed.
    ASSERT_TRUE(h.mgr->up(dual).has_value());
    ASSERT_EQ(h.nl->rules_v4.size(), 2u);
    ASSERT_EQ(h.nl->rules_v6.size(), 2u);

    WanRouteConfig v6_only{};
    v6_only.ifname = "wan0";
    v6_only.ipv6_cidr = parse_cidr("fd00:205::2/64", AF_INET6).value();
    v6_only.ipv6_gateway = parse_ip("fd00:205::1", AF_INET6).value();
    const auto v6_res = h.mgr->up(v6_only);
    ASSERT_TRUE(v6_res.has_value()) << v6_res.error().message;
    EXPECT_EQ(v6_res.value().ipv4_rules, 0u);
    EXPECT_EQ(v6_res.value().ipv6_rules, 2u);
    EXPECT_EQ(v6_res.value().ipv4_routes, 0u);
    EXPECT_EQ(v6_res.value().ipv6_routes, 2u);
    EXPECT_TRUE(h.nl->routes_v4.empty());
    EXPECT_TRUE(h.nl->rules_v4.empty());
    EXPECT_EQ(h.nl->routes_v6.size(), 2u);
    EXPECT_EQ(h.nl->rules_v6.size(), 2u);
}

TEST(RouteManagerTest,
     CleansCrashLeftOrphanFwmarkRuleEvenWhenTableHasLiveOifRoute) {
    // Reproduces T2-F12-03 crash-left state:
    // - wan2 is live in the netns
    // - table 1999 has a proto 208 default route via dev wan2
    // - proto 208 rule `fwmark 0x10ff table 1999 priority 10999` exists
    // - partial jumpup_antileak table drops wan2 without `allowed_marks`
    auto h = Harness::create();
    h.nl->links = {{2, "wan0", IFF_UP}, {3, "wan1", IFF_UP}, {4, "wan2", IFF_UP}};

    RouteSpec crash_rt{};
    crash_rt.family = AF_INET;
    crash_rt.dst_len = 0;
    crash_rt.gateway = parse_ip("10.203.0.1", AF_INET).value();
    crash_rt.oif_index = 4u;  // wan2 (live)
    crash_rt.table_id = 1999u;
    crash_rt.protocol = kJumpUpRouteProto;
    crash_rt.scope = RT_SCOPE_UNIVERSE;
    crash_rt.type = RTN_UNICAST;
    h.nl->routes_v4.push_back(crash_rt);

    RuleSpec crash_rule{};
    crash_rule.family = AF_INET;
    crash_rule.table_id = 1999u;
    crash_rule.action = FR_ACT_TO_TBL;
    crash_rule.protocol = kJumpUpRouteProto;
    crash_rule.priority = 10999u;
    crash_rule.fwmark = 0x10ffu;
    crash_rule.fwmask = kMarkMask;
    h.nl->rules_v4.push_back(crash_rule);

    h.nft->current_json = R"json(
{"nftables": [
  {"table": {"family": "inet", "name": "jumpup_antileak"}},
  {"chain": {"family": "inet", "table": "jumpup_antileak", "name": "output", "hook": "output"}},
  {"rule": {"expr": [{"match": {"op": "==", "left": {"meta": {"key": "oifname"}}, "right": "wan2"}}, {"counter": {"packets": 0, "bytes": 0}}, {"drop": null}]}}
]}
)json";

    WanRouteConfig c0{};
    c0.ifname = "wan0";
    c0.ipv4_cidr = parse_cidr("10.201.0.2/24", AF_INET).value();
    c0.ipv4_gateway = parse_ip("10.201.0.1", AF_INET).value();

    // First verify rollback on mid-up failure does NOT resurrect 0x10ff.
    h.nft->inject_exec_error = Error::from_errno(EPERM, "nft");
    const auto fail_res = h.mgr->up(c0);
    ASSERT_FALSE(fail_res.has_value());
    EXPECT_EQ(fail_res.error().err_no, EPERM);
    for (const auto& r : h.nl->rules_v4) {
        EXPECT_NE(r.fwmark, 0x10ffu);
    }

    // Re-seed 0x10ff and run a normal up(wan0): 0x10ff must be deleted cleanly.
    h.nft->inject_exec_error.reset();
    h.nl->rules_v4.push_back(crash_rule);
    const auto up_res = h.mgr->up(c0);
    ASSERT_TRUE(up_res.has_value()) << up_res.error().message;
    ASSERT_EQ(h.nl->rules_v4.size(), 2u);
    for (const auto& r : h.nl->rules_v4) {
        EXPECT_NE(r.fwmark, 0x10ffu);
        EXPECT_EQ(r.table_id, 1002u);
    }
}

TEST(RouteManagerTest,
     SyncAntileakPreservesPrimaryWanMarkAlongsideSharedExtraBindingMark) {
    auto h = Harness::create();
    h.nl->links = {{3, "wan0", IFF_UP}, {4, "wan1", IFF_UP}};

    WanRouteConfig c0{};
    c0.ifname = "wan0";
    c0.ipv4_cidr = parse_cidr("10.201.0.2/24", AF_INET).value();
    c0.ipv4_gateway = parse_ip("10.201.0.1", AF_INET).value();
    ASSERT_TRUE(h.mgr->up(c0).has_value());

    WanRouteConfig c1{};
    c1.ifname = "wan1";
    c1.ipv4_cidr = parse_cidr("10.202.0.2/24", AF_INET).value();
    c1.ipv4_gateway = parse_ip("10.202.0.1", AF_INET).value();
    ASSERT_TRUE(h.mgr->up(c1).has_value());

    // Simulate MPTCP fwmark 0x2000 rule pointing to primary WAN wan0's table 1003
    // (added after wan0's 0x1003 rule, so it would overwrite table_to_mark[1003]
    // if extra_marks were not skipped in sync_antileak()).
    RuleSpec mptcp_rule{};
    mptcp_rule.family = AF_INET;
    mptcp_rule.table_id = 1003u;
    mptcp_rule.action = FR_ACT_TO_TBL;
    mptcp_rule.protocol = kJumpUpRouteProto;
    mptcp_rule.priority = 20000u;
    mptcp_rule.fwmark = 0x2000u;
    mptcp_rule.fwmask = kMarkMask;
    h.nl->rules_v4.push_back(mptcp_rule);

    SyncAntileakRequest req{};
    req.allow_ifaces = {"wan0", "wan1"};
    req.uid = 0u;
    req.strict_unmarked = true;
    req.extra_bindings = {{0x2000u, "wan0"}, {0x2000u, "wan1"}};

    const auto sync1 = h.mgr->sync_antileak(req);
    ASSERT_TRUE(sync1.has_value()) << sync1.error().message;

    auto has_binding = [](const AntileakPolicy& p, uint32_t mark,
                          std::string_view iface) {
        return std::any_of(p.allowed_bindings.begin(), p.allowed_bindings.end(),
                           [&](const AllowedBinding& b) {
                               return b.fwmark == mark && b.ifname == iface;
                           });
    };
    EXPECT_TRUE(has_binding(sync1.value(), 0x1003u, "wan0"));
    EXPECT_TRUE(has_binding(sync1.value(), 0x1004u, "wan1"));
    EXPECT_TRUE(has_binding(sync1.value(), 0x2000u, "wan0"));
    EXPECT_TRUE(has_binding(sync1.value(), 0x2000u, "wan1"));
    EXPECT_EQ(sync1.value().allowed_bindings.size(), 4u);

    // Also verify prev_nft_marks fallback when an interface temporarily disappears
    // from links (e.g. hotplug) and allowed_bindings previously held 0x2000 after 0x1003.
    h.nl->links = {{4, "wan1", IFF_UP}};
    const auto sync2 = h.mgr->sync_antileak(req);
    ASSERT_TRUE(sync2.has_value()) << sync2.error().message;
    EXPECT_TRUE(has_binding(sync2.value(), 0x1003u, "wan0"));
    EXPECT_TRUE(has_binding(sync2.value(), 0x1004u, "wan1"));
    EXPECT_TRUE(has_binding(sync2.value(), 0x2000u, "wan0"));
    EXPECT_TRUE(has_binding(sync2.value(), 0x2000u, "wan1"));

    // Restore wan0 in links and verify RouteManager::status() preserves wan0's
    // primary fwmark 0x1003 rather than letting the priority-20000 MPTCP fwmark
    // 0x2000 overwrite it.
    h.nl->links = {{3, "wan0", IFF_UP}, {4, "wan1", IFF_UP}};
    const auto status_res = h.mgr->status();
    ASSERT_TRUE(status_res.has_value()) << status_res.error().message;
    auto find_iface = [&](std::string_view name)
        -> std::optional<InterfaceRouteStatus> {
        for (const auto& entry : status_res.value().interfaces) {
            if (entry.ifname == name) {
                return entry;
            }
        }
        return std::nullopt;
    };
    const auto st0 = find_iface("wan0");
    ASSERT_TRUE(st0.has_value());
    EXPECT_EQ(st0->fwmark, 0x1003u);
    const auto st1 = find_iface("wan1");
    ASSERT_TRUE(st1.has_value());
    EXPECT_EQ(st1->fwmark, 0x1004u);
}

TEST(RouteManagerTest, SyncAntileakBlocksCrossWanForeignSourceIpsInConsumerMode) {
    auto h = Harness::create();
    h.nl->links = {{3, "wan0", IFF_UP}, {4, "wan1", IFF_UP}, {5, "wan2", IFF_UP}};
    h.nl->if_addrs = {
        {"wan0", {"10.201.0.2"}, {"fd00:201::2"}},
        {"wan1", {"10.202.0.2"}, {"fd00:202::2"}},
        {"wan2", {"10.203.0.2"}, {"fd00:203::2"}},
    };

    SyncAntileakRequest req{};
    req.allow_ifaces = {};
    req.deny_ifaces = {"wan0", "wan1", "wan2"};
    req.strict_unmarked = false;
    req.block_dns_leaks = true;

    const auto sync_res = h.mgr->sync_antileak(req);
    ASSERT_TRUE(sync_res.has_value()) << sync_res.error().message;
    ASSERT_FALSE(h.nft->scripts.empty());
    const std::string& last_script = h.nft->scripts.back();
    EXPECT_NE(last_script.find(
                  "oifname \"wan2\" ip saddr { 10.201.0.2, 10.202.0.2 } counter drop"),
              std::string::npos)
        << last_script;
    EXPECT_NE(last_script.find(
                  "oifname \"wan2\" ip6 saddr { fd00:201::2, fd00:202::2 } counter drop"),
              std::string::npos)
        << last_script;
    // Own source IP of wan2 must never appear in wan2's cross-saddr drop rule
    EXPECT_EQ(last_script.find("oifname \"wan2\" ip saddr { 10.203.0.2"),
              std::string::npos)
        << last_script;
}

TEST(NftablesBuilderTest, CrossSaddrGuardsRoundTripWithoutPollutingDeniedIfaces) {
    AntileakPolicy policy{};
    policy.allowed_bindings = {{0x1002u, "wan0"}, {0x1003u, "wan1"}};
    policy.denied_ifaces = {"wan2"};
    policy.strict_unmarked = false;
    policy.cross_saddr_guards = {
        {"wan0", {"10.202.0.2"}, {"fd00:202::2"}},
        {"wan1", {"10.201.0.2", "10.203.0.2"}, {"fd00:201::2", "fd00:203::2"}},
    };

    const auto script = build_antileak_apply_script(policy);
    ASSERT_TRUE(script.has_value()) << script.error().message;
    EXPECT_NE(script.value().find(
                  "oifname \"wan0\" ip saddr { 10.202.0.2 } counter drop"),
              std::string::npos);
    EXPECT_NE(script.value().find(
                  "oifname \"wan1\" ip saddr { 10.201.0.2, 10.203.0.2 } counter drop"),
              std::string::npos);

    // Feed nftables 1.1.7 JSON representation (single IP collapses to string,
    // multi-IP stays {"set":[...]}) back through FakeNftablesClient +
    // parse_antileak_json, verifying denied_ifaces is NOT polluted.
    FakeNftablesClient fake_nft;
    ASSERT_TRUE(fake_nft.execute_script(script.value()).has_value());
    ASSERT_TRUE(fake_nft.current_json.has_value());

    const auto parsed = parse_antileak_json(*fake_nft.current_json);
    ASSERT_TRUE(parsed.has_value()) << parsed.error().message;
    EXPECT_TRUE(parsed.value().table_present);
    EXPECT_TRUE(parsed.value().has_output_hook);
    EXPECT_FALSE(parsed.value().policy.strict_unmarked);
    EXPECT_EQ(parsed.value().policy.allowed_bindings, policy.allowed_bindings);
    EXPECT_EQ(parsed.value().policy.denied_ifaces,
              (std::vector<std::string>{"wan2"}));
    EXPECT_EQ(parsed.value().policy.cross_saddr_guards,
              policy.cross_saddr_guards);
}

TEST(RouteManagerTest, DisablePreservesHealthyInterfaceWhenCrossSaddrGuardsActive) {
    auto h = Harness::create();
    h.nl->links = {{2, "wan0", IFF_UP}, {3, "wan1", IFF_UP}};
    h.nl->if_addrs = {
        {"wan0", {"10.201.0.2"}, {"fd00:201::2"}},
        {"wan1", {"10.202.0.2"}, {"fd00:202::2"}},
    };

    WanRouteConfig c0{};
    c0.ifname = "wan0";
    c0.ipv4_cidr = parse_cidr("10.201.0.2/24", AF_INET).value();
    c0.ipv4_gateway = parse_ip("10.201.0.1", AF_INET).value();
    ASSERT_TRUE(h.mgr->up(c0).has_value());

    WanRouteConfig c1{};
    c1.ifname = "wan1";
    c1.ipv4_cidr = parse_cidr("10.202.0.2/24", AF_INET).value();
    c1.ipv4_gateway = parse_ip("10.202.0.1", AF_INET).value();
    ASSERT_TRUE(h.mgr->up(c1).has_value());

    SyncAntileakRequest req{};
    req.allow_ifaces = {"wan0", "wan1"};
    req.strict_unmarked = false;
    const auto sync_res = h.mgr->sync_antileak(req);
    ASSERT_TRUE(sync_res.has_value()) << sync_res.error().message;
    ASSERT_EQ(sync_res.value().cross_saddr_guards.size(), 2u);

    // Disable wan0: wan1 must remain allowed and MUST NOT be classified as denied.
    ASSERT_TRUE(h.mgr->disable("wan0").has_value());

    const auto st = h.mgr->status();
    ASSERT_TRUE(st.has_value()) << st.error().message;
    EXPECT_TRUE(st.value().antileak_active);
    EXPECT_EQ(st.value().antileak_policy.allowed_bindings,
              (std::vector<AllowedBinding>{{0x1003u, "wan1"}}));
    EXPECT_EQ(st.value().antileak_policy.denied_ifaces,
              (std::vector<std::string>{"wan0"}));
    ASSERT_EQ(st.value().antileak_policy.cross_saddr_guards.size(), 1u);
    EXPECT_EQ(st.value().antileak_policy.cross_saddr_guards[0].oifname, "wan1");
    EXPECT_EQ(st.value().antileak_policy.cross_saddr_guards[0].ipv4_saddrs,
              (std::vector<std::string>{"10.201.0.2"}));
    EXPECT_EQ(st.value().antileak_policy.cross_saddr_guards[0].ipv6_saddrs,
              (std::vector<std::string>{"fd00:201::2"}));

    const std::string& disable_script = h.nft->scripts.back();
    EXPECT_EQ(disable_script.find("oifname \"wan1\" meta mark & 0xffff0000"),
              std::string::npos)
        << disable_script;
    EXPECT_NE(disable_script.find("oifname \"wan0\" meta mark & 0xffff0000"),
              std::string::npos)
        << disable_script;
    EXPECT_EQ(disable_script.find("oifname \"wan0\" ip saddr"),
              std::string::npos)
        << disable_script;
}

}  // namespace
