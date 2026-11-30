#include "jumpup/common/types.hpp"

#include <gtest/gtest.h>

#include <cerrno>
#include <climits>
#include <cstdint>
#include <limits>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>

namespace {

using namespace jumpup::common;

static_assert(std::is_same_v<EngineError, Error>,
              "EngineError must be an alias for Error");
static_assert(!std::is_copy_constructible_v<Result<std::unique_ptr<int>>>,
              "Result<move-only> must preserve move-only semantics");
static_assert(std::is_move_constructible_v<Result<std::unique_ptr<int>>>,
              "Result<move-only> must be move-constructible");

// Case 1: Error & EngineError
TEST(CommonErrorTest, FromErrnoAndErrorCodeAndEquality) {
    const Error err = Error::from_errno(EINVAL, "ctx");
    EXPECT_EQ(err.err_no, EINVAL);
    EXPECT_NE(err.message.find("ctx"), std::string::npos);
    EXPECT_EQ(err.as_error_code(),
              std::make_error_code(std::errc::invalid_argument));

    const Error err_no_ctx = Error::from_errno(EPERM);
    EXPECT_EQ(err_no_ctx.err_no, EPERM);
    EXPECT_FALSE(err_no_ctx.message.empty());

    const Error from_ec =
        Error::from_errc(std::errc::result_out_of_range, "range");
    EXPECT_EQ(from_ec.err_no, ERANGE);
    EXPECT_NE(from_ec.message.find("range"), std::string::npos);

    const Error domain_err{0, "domain failure"};
    EXPECT_EQ(domain_err.err_no, 0);
    EXPECT_EQ(domain_err, (EngineError{0, "domain failure"}));
    EXPECT_NE(domain_err, err);
}

// Case 2: Result<T> success
TEST(CommonResultTest, ValueSuccessAndValueOr) {
    auto r = Result<int>::ok(42);
    EXPECT_TRUE(r.has_value());
    EXPECT_TRUE(static_cast<bool>(r));
    EXPECT_EQ(r.value(), 42);
    EXPECT_EQ(r.value_or(0), 42);

    const auto cr = Result<std::string>::ok("jumpup");
    EXPECT_TRUE(cr.has_value());
    EXPECT_EQ(cr.value(), "jumpup");
    EXPECT_EQ(cr.value_or("fallback"), "jumpup");
}

// Case 3: Result<T> move-only
TEST(CommonResultTest, MoveOnlyPayloadMovesCleanly) {
    auto r = Result<std::unique_ptr<int>>::ok(std::make_unique<int>(7));
    EXPECT_TRUE(r.has_value());

    auto moved = std::move(r);
    ASSERT_TRUE(moved.has_value());
    auto ptr = std::move(moved).value();
    ASSERT_NE(ptr, nullptr);
    EXPECT_EQ(*ptr, 7);

    auto err_r = Result<std::unique_ptr<int>>::err(EINVAL, "bad");
    auto fallback_ptr = std::move(err_r).value_or(std::make_unique<int>(99));
    ASSERT_NE(fallback_ptr, nullptr);
    EXPECT_EQ(*fallback_ptr, 99);
}

// Case 4: Result<T> error
TEST(CommonResultTest, ValueErrorPropagationAndValueOr) {
    const auto r = Result<int>::err(std::errc::result_out_of_range, "oof");
    EXPECT_FALSE(r.has_value());
    EXPECT_FALSE(static_cast<bool>(r));
    EXPECT_EQ(r.error().err_no, ERANGE);
    EXPECT_EQ(r.error().message, "oof");
    EXPECT_EQ(r.value_or(99), 99);
}

// Case 5: Result<void>
TEST(CommonResultTest, VoidOkAndError) {
    const auto ok_res = Result<void>::ok();
    EXPECT_TRUE(ok_res.has_value());
    EXPECT_TRUE(static_cast<bool>(ok_res));
    ok_res.value();

    const auto err_res = Result<void>::err(EPERM, "noperm");
    EXPECT_FALSE(err_res.has_value());
    EXPECT_FALSE(static_cast<bool>(err_res));
    EXPECT_EQ(err_res.error().err_no, EPERM);
    EXPECT_EQ(err_res.error().message, "noperm");
}

// Case 6: WanState conversions & predicates
TEST(CommonWanStateTest, ToStringAndActiveSchedulablePredicates) {
    EXPECT_EQ(to_string(WanState::UP_HEALTHY), "UP_HEALTHY");
    EXPECT_EQ(to_string(WanState::DEGRADED), "DEGRADED");
    EXPECT_EQ(to_string(WanState::DOWN), "DOWN");
    EXPECT_EQ(to_string(WanState::WARMUP), "WARMUP");
    EXPECT_EQ(to_string(WanState::DISABLED_BY_USER), "DISABLED_BY_USER");

    const auto invalid_state = static_cast<WanState>(250);
    EXPECT_EQ(to_string(invalid_state), "UNKNOWN");

    EXPECT_TRUE(is_active_wan_state(WanState::UP_HEALTHY));
    EXPECT_TRUE(is_active_wan_state(WanState::WARMUP));
    EXPECT_TRUE(is_active_wan_state(WanState::DEGRADED));
    EXPECT_FALSE(is_active_wan_state(WanState::DOWN));
    EXPECT_FALSE(is_active_wan_state(WanState::DISABLED_BY_USER));
    EXPECT_FALSE(is_active_wan_state(invalid_state));

    EXPECT_TRUE(is_schedulable_wan_state(WanState::UP_HEALTHY));
    EXPECT_TRUE(is_schedulable_wan_state(WanState::WARMUP));
    EXPECT_FALSE(is_schedulable_wan_state(WanState::DEGRADED));
    EXPECT_FALSE(is_schedulable_wan_state(WanState::DOWN));
    EXPECT_FALSE(is_schedulable_wan_state(WanState::DISABLED_BY_USER));
    EXPECT_FALSE(is_schedulable_wan_state(invalid_state));
}

// Case 7: WanInterface & MarkAllocation defaults
TEST(CommonDomainModelTest, WanInterfaceAndMarkAllocationDefaults) {
    const WanInterface wan{};
    EXPECT_TRUE(wan.ifname.empty());
    EXPECT_EQ(wan.ifindex, 0);
    EXPECT_EQ(wan.fwmark, 0u);
    EXPECT_EQ(wan.table_id, 0u);
    EXPECT_TRUE(wan.ipv4_addr.empty());
    EXPECT_EQ(wan.ipv4_prefix, 0u);
    EXPECT_TRUE(wan.ipv4_gateway.empty());
    EXPECT_TRUE(wan.ipv6_addr.empty());
    EXPECT_EQ(wan.ipv6_prefix, 0u);
    EXPECT_TRUE(wan.ipv6_gateway.empty());
    EXPECT_EQ(wan.state, WanState::DOWN);
    EXPECT_FALSE(wan.is_metered);
    EXPECT_FALSE(wan.outbound_only);
    EXPECT_DOUBLE_EQ(wan.weight, 1.0);
    EXPECT_EQ(wan.mtu, 0u);

    const MarkAllocation alloc{};
    EXPECT_EQ(alloc.ifindex, 0);
    EXPECT_EQ(alloc.fwmark, 0u);
    EXPECT_EQ(alloc.table_id, 0u);
    EXPECT_EQ(alloc, (MarkAllocation{0, 0u, 0u}));
}

// Case 8: mark_for_ifindex valid inputs & injectivity
TEST(CommonMarkAllocatorTest, ValidIfindexProducesDistinctJumpUpMarks) {
    const auto m1 = mark_for_ifindex(1);
    const auto m2 = mark_for_ifindex(2);
    const auto m_max = mark_for_ifindex(kMaxMarkIfindex);

    ASSERT_TRUE(m1.has_value());
    ASSERT_TRUE(m2.has_value());
    ASSERT_TRUE(m_max.has_value());

    EXPECT_EQ(m1.value(), 0x1001u);
    EXPECT_EQ(m2.value(), 0x1002u);
    EXPECT_EQ(m_max.value(), 0xFFFFu);

    EXPECT_TRUE(is_jumpup_mark(m1.value()));
    EXPECT_TRUE(is_jumpup_mark(m2.value()));
    EXPECT_TRUE(is_jumpup_mark(m_max.value()));
    EXPECT_NE(m1.value(), m2.value());
    EXPECT_NE(m2.value(), m_max.value());
}

// Case 9: mark_for_ifindex invalid <= 0
TEST(CommonMarkAllocatorTest, NonPositiveIfindexReturnsEinval) {
    for (const int bad : {0, -1, INT_MIN}) {
        const auto res = mark_for_ifindex(bad);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error().err_no, EINVAL);
    }
}

// Case 10: mark_for_ifindex overflow / out of range
TEST(CommonMarkAllocatorTest, ExceedingMaxMarkIfindexReturnsErange) {
    for (const int too_big : {61440, 65536, INT_MAX}) {
        const auto res = mark_for_ifindex(too_big);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error().err_no, ERANGE);
    }
}

// Case 11: is_jumpup_mark boundaries
TEST(CommonMarkAllocatorTest, IsJumpUpMarkBoundaries) {
    EXPECT_FALSE(is_jumpup_mark(0u));
    EXPECT_FALSE(is_jumpup_mark(0x0FFFu));
    EXPECT_FALSE(is_jumpup_mark(0x1000u));
    EXPECT_TRUE(is_jumpup_mark(0x1001u));
    EXPECT_TRUE(is_jumpup_mark(0xFFFFu));
    EXPECT_FALSE(is_jumpup_mark(0x10000u));
    EXPECT_FALSE(is_jumpup_mark(UINT32_MAX));
}

// Case 12: is_reserved_table_id
TEST(CommonTableAllocatorTest, ReservedTableIds) {
    for (const uint32_t reserved : {0u, 252u, 253u, 254u, 255u}) {
        EXPECT_TRUE(is_reserved_table_id(reserved));
    }
    for (const uint32_t unreserved :
         {1u, 199u, 200u, 251u, 256u, 1000u, 1001u, UINT32_MAX}) {
        EXPECT_FALSE(is_reserved_table_id(unreserved));
    }
}

// Case 13: table_for_ifindex valid inputs
TEST(CommonTableAllocatorTest, ValidIfindexProducesUnreservedMonotonicTableIds) {
    std::set<RouteTableId> seen;
    RouteTableId prev = 0;

    for (const int idx : {1, 51, 52, 55, 1000, INT_MAX}) {
        const auto res = table_for_ifindex(idx);
        ASSERT_TRUE(res.has_value());
        const RouteTableId tid = res.value();
        EXPECT_GE(tid, 200u);
        EXPECT_EQ(tid, kRouteTableBase + static_cast<uint32_t>(idx));
        EXPECT_FALSE(is_reserved_table_id(tid));
        EXPECT_GT(tid, prev);
        EXPECT_TRUE(seen.insert(tid).second);
        prev = tid;
    }
}

// Case 14: table_for_ifindex invalid inputs
TEST(CommonTableAllocatorTest, NonPositiveIfindexForTableReturnsEinval) {
    for (const int bad : {0, -1, INT_MIN}) {
        const auto res = table_for_ifindex(bad);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error().err_no, EINVAL);
    }
}

// Case 15: kJumpUpRouteProto & kMarkMask invariants
TEST(CommonConstantsTest, ProtocolAndMaskInvariants) {
    EXPECT_EQ(kJumpUpRouteProto, 208u);
    EXPECT_GE(kJumpUpRouteProto, 4u);
    EXPECT_LT(kJumpUpRouteProto, 255u);
    EXPECT_NE(kJumpUpRouteProto, 188u);  // Must not collide with RTPROT_OSPF
    EXPECT_EQ(kMarkMask, 0xFFFFFFFFu);
}

// Case 16: Rule priority allocators
TEST(CommonRulePriorityTest, DisjointBandsBelowMainRulePriority) {
    const auto fw0 = fwmark_rule_priority(0u);
    const auto fw1 = fwmark_rule_priority(1u);
    const auto fw_max = fwmark_rule_priority(4999u);
    ASSERT_TRUE(fw0.has_value());
    ASSERT_TRUE(fw1.has_value());
    ASSERT_TRUE(fw_max.has_value());
    EXPECT_EQ(fw0.value(), 10000u);
    EXPECT_EQ(fw1.value(), 10001u);
    EXPECT_EQ(fw_max.value(), 14999u);

    const auto src0 = src_rule_priority(0u);
    const auto src1 = src_rule_priority(1u);
    const auto src_max = src_rule_priority(17765u);
    ASSERT_TRUE(src0.has_value());
    ASSERT_TRUE(src1.has_value());
    ASSERT_TRUE(src_max.has_value());
    EXPECT_EQ(src0.value(), 15000u);
    EXPECT_EQ(src1.value(), 15001u);
    EXPECT_EQ(src_max.value(), 32765u);

    EXPECT_LT(fw_max.value(), src0.value());
    EXPECT_LT(src_max.value(), kMainRulePriority);

    for (const uint32_t bad_fw : {5000u, UINT32_MAX}) {
        const auto res = fwmark_rule_priority(bad_fw);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error().err_no, ERANGE);
    }
    for (const uint32_t bad_src : {17766u, UINT32_MAX}) {
        const auto res = src_rule_priority(bad_src);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error().err_no, ERANGE);
    }
}

// Case 17: validate_ifname / is_valid_ifname valid inputs
TEST(CommonIfnameValidationTest, AcceptsSafeKernelInterfaceNames) {
    for (const std::string_view good :
         {"a", "eth0", "enp0s20f0u2", "br-0fe737d7d7f0", "eth0.100",
          "tun_mptcp", "123456789012345"}) {
        EXPECT_TRUE(is_valid_ifname(good)) << "Expected valid: " << good;
        const auto res = validate_ifname(good);
        EXPECT_TRUE(res.has_value()) << "Expected valid: " << good;
    }
}

// Case 18: validate_ifname / is_valid_ifname length & traversal
TEST(CommonIfnameValidationTest, RejectsEmptyOversizedAndTraversalNames) {
    for (const std::string_view bad :
         {"", "1234567890123456", ".", "..", "../all", "eth0/1", "/eth0"}) {
        EXPECT_FALSE(is_valid_ifname(bad)) << "Expected invalid: " << bad;
        const auto res = validate_ifname(bad);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error().err_no, EINVAL);
    }
}

// Case 19: validate_ifname / is_valid_ifname whitespace, NUL, control, non-ASCII
TEST(CommonIfnameValidationTest, RejectsWhitespaceNulControlAndNonAscii) {
    const std::string_view nul_embedded("eth0\0foo", 8);
    const std::string_view bad_cases[] = {
        "eth 0", "eth0\t", "eth0\n", nul_embedded, "\x01", "\x7f", "eth\xc3\xa9"};
    for (const std::string_view bad : bad_cases) {
        EXPECT_FALSE(is_valid_ifname(bad));
        const auto res = validate_ifname(bad);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error().err_no, EINVAL);
    }
}

// Case 20: validate_ifname / is_valid_ifname nftables & delimiter-unsafe chars
TEST(CommonIfnameValidationTest, RejectsNftablesAndDelimiterMetacharacters) {
    for (const std::string_view bad :
         {"a;b", "a\"b", "a'b", "a{b}", "$a", "a\\b", "eth*", "eth?",
          "eth[0]", "eth:0", "#eth"}) {
        EXPECT_FALSE(is_valid_ifname(bad)) << "Expected invalid: " << bad;
        const auto res = validate_ifname(bad);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error().err_no, EINVAL);
    }
}

// Case 21: Sysctl and sysfs path helpers
TEST(CommonKernelPathHelpersTest, BuildsValidatedPathsAndRejectsTraversal) {
    const auto rp = rp_filter_sysctl_path("wlan0");
    ASSERT_TRUE(rp.has_value());
    EXPECT_EQ(rp.value(), "/proc/sys/net/ipv4/conf/wlan0/rp_filter");

    EXPECT_EQ(rp_filter_all_sysctl_path(),
              "/proc/sys/net/ipv4/conf/all/rp_filter");
    EXPECT_EQ(rp_filter_default_sysctl_path(),
              "/proc/sys/net/ipv4/conf/default/rp_filter");

    for (const std::string_view bad : {"../all", "eth0;drop", ""}) {
        const auto bad_rp = rp_filter_sysctl_path(bad);
        ASSERT_FALSE(bad_rp.has_value());
        EXPECT_EQ(bad_rp.error().err_no, EINVAL);
    }

    for (const std::string_view stat :
         {"rx_bytes", "tx_bytes", "rx_packets", "tx_packets"}) {
        const auto path = sysfs_net_stat_path("eth0", stat);
        ASSERT_TRUE(path.has_value());
        EXPECT_EQ(path.value(),
                  std::string("/sys/class/net/eth0/statistics/") +
                      std::string(stat));
    }

    EXPECT_EQ(sysfs_net_stat_path("../eth0", "rx_bytes").error().err_no,
              EINVAL);
    EXPECT_EQ(sysfs_net_stat_path("eth0", "invalid").error().err_no, EINVAL);
    EXPECT_EQ(sysfs_net_stat_path("eth0", "../rx_bytes").error().err_no,
              EINVAL);
}

}  // namespace
