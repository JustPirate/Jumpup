#include "jumpup/common/types.hpp"

#include <cassert>
#include <cerrno>
#include <cstdlib>
#include <limits>
#if defined(__linux__)
#include <linux/rtnetlink.h>
#include <net/if.h>
#endif

namespace jumpup::common {

#if defined(__linux__)
static_assert(kMaxIfNameLen == IFNAMSIZ - 1,
              "kMaxIfNameLen must match kernel IFNAMSIZ - 1");
static_assert(kJumpUpRouteProto >= RTPROT_STATIC && kJumpUpRouteProto < 255,
              "kJumpUpRouteProto must be in [RTPROT_STATIC, 254]");
static_assert(kJumpUpRouteProto != RTPROT_OSPF,
              "kJumpUpRouteProto must not collide with RTPROT_OSPF");
static_assert(is_reserved_table_id(RT_TABLE_UNSPEC));
static_assert(is_reserved_table_id(RT_TABLE_COMPAT));
static_assert(is_reserved_table_id(RT_TABLE_DEFAULT));
static_assert(is_reserved_table_id(RT_TABLE_MAIN));
static_assert(is_reserved_table_id(RT_TABLE_LOCAL));
#endif

namespace {

constexpr bool is_safe_ifname_char(unsigned char ch) noexcept {
    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
           (ch >= '0' && ch <= '9') || ch == '.' || ch == '_' || ch == '-';
}

constexpr bool is_allowed_net_stat_name(std::string_view stat_name) noexcept {
    return stat_name == "rx_bytes" || stat_name == "tx_bytes" ||
           stat_name == "rx_packets" || stat_name == "tx_packets";
}

}  // namespace

Error Error::from_errno(int err_no, std::string_view context) {
    const std::string err_msg = std::generic_category().message(err_no);
    if (context.empty()) {
        return Error{err_no, err_msg};
    }
    std::string combined;
    combined.reserve(context.size() + 2 + err_msg.size());
    combined.append(context);
    combined.append(": ");
    combined.append(err_msg);
    return Error{err_no, std::move(combined)};
}

Error Error::from_errc(std::errc ec, std::string_view context) {
    return from_errno(static_cast<int>(ec), context);
}

namespace detail {

[[noreturn]] void abort_result_contract_violation() noexcept {
    assert(false && "Result contract violation: accessed disengaged value() or engaged error()");
    std::abort();
}

}  // namespace detail

std::string_view to_string(WanState state) noexcept {
    switch (state) {
        case WanState::UP_HEALTHY:
            return "UP_HEALTHY";
        case WanState::DEGRADED:
            return "DEGRADED";
        case WanState::DOWN:
            return "DOWN";
        case WanState::WARMUP:
            return "WARMUP";
        case WanState::DISABLED_BY_USER:
            return "DISABLED_BY_USER";
    }
    return "UNKNOWN";
}

Result<uint32_t> mark_for_ifindex(int ifindex) {
    if (ifindex <= 0) {
        return Result<uint32_t>::err(
            EINVAL, "ifindex must be positive for fwmark allocation");
    }
    if (ifindex > kMaxMarkIfindex) {
        return Result<uint32_t>::err(
            ERANGE, "ifindex exceeds maximum representable JumpUp fwmark");
    }
    return Result<uint32_t>::ok(kMarkBase + static_cast<uint32_t>(ifindex));
}

Result<RouteTableId> table_for_ifindex(int ifindex) {
    if (ifindex <= 0) {
        return Result<RouteTableId>::err(
            EINVAL, "ifindex must be positive for routing table allocation");
    }
    const uint64_t raw =
        static_cast<uint64_t>(kRouteTableBase) + static_cast<uint64_t>(ifindex);
    if (raw > std::numeric_limits<RouteTableId>::max()) {
        return Result<RouteTableId>::err(
            ERANGE, "routing table ID overflows uint32_t");
    }
    const auto table_id = static_cast<RouteTableId>(raw);
    if (is_reserved_table_id(table_id)) {
        return Result<RouteTableId>::err(
            ERANGE, "computed routing table ID collides with Linux reserved table");
    }
    return Result<RouteTableId>::ok(table_id);
}

Result<uint32_t> fwmark_rule_priority(uint32_t slot) {
    constexpr uint32_t kMaxFwmarkSlots = kSrcRulePrioBase - kFwmarkRulePrioBase;
    if (slot >= kMaxFwmarkSlots) {
        return Result<uint32_t>::err(
            ERANGE, "fwmark rule slot exceeds [10000, 14999] priority band");
    }
    return Result<uint32_t>::ok(kFwmarkRulePrioBase + slot);
}

Result<uint32_t> src_rule_priority(uint32_t slot) {
    constexpr uint32_t kMaxSrcSlots = kMainRulePriority - kSrcRulePrioBase;
    if (slot >= kMaxSrcSlots) {
        return Result<uint32_t>::err(
            ERANGE, "source rule slot exceeds [15000, 32765] priority band");
    }
    return Result<uint32_t>::ok(kSrcRulePrioBase + slot);
}

Result<void> validate_ifname(std::string_view ifname) {
    if (ifname.empty()) {
        return Result<void>::err(EINVAL, "interface name must not be empty");
    }
    if (ifname.size() > kMaxIfNameLen) {
        return Result<void>::err(
            EINVAL, "interface name exceeds Linux IFNAMSIZ limit (15 bytes)");
    }
    if (ifname == "." || ifname == "..") {
        return Result<void>::err(
            EINVAL, "interface name must not be '.' or '..'");
    }
    for (const char raw_ch : ifname) {
        if (!is_safe_ifname_char(static_cast<unsigned char>(raw_ch))) {
            return Result<void>::err(
                EINVAL,
                "interface name contains disallowed characters outside [A-Za-z0-9._-]");
        }
    }
    return Result<void>::ok();
}

bool is_valid_ifname(std::string_view ifname) noexcept {
    if (ifname.empty() || ifname.size() > kMaxIfNameLen ||
        ifname == "." || ifname == "..") {
        return false;
    }
    for (const char raw_ch : ifname) {
        if (!is_safe_ifname_char(static_cast<unsigned char>(raw_ch))) {
            return false;
        }
    }
    return true;
}

Result<std::string> rp_filter_sysctl_path(std::string_view ifname) {
    const auto valid = validate_ifname(ifname);
    if (!valid) {
        return Result<std::string>::err(valid.error());
    }
    std::string path = "/proc/sys/net/ipv4/conf/";
    path.append(ifname);
    path.append("/rp_filter");
    return Result<std::string>::ok(std::move(path));
}

std::string rp_filter_all_sysctl_path() {
    return "/proc/sys/net/ipv4/conf/all/rp_filter";
}

std::string rp_filter_default_sysctl_path() {
    return "/proc/sys/net/ipv4/conf/default/rp_filter";
}

Result<std::string> sysfs_net_stat_path(std::string_view ifname,
                                          std::string_view stat_name) {
    const auto valid = validate_ifname(ifname);
    if (!valid) {
        return Result<std::string>::err(valid.error());
    }
    if (!is_allowed_net_stat_name(stat_name)) {
        return Result<std::string>::err(
            EINVAL,
            "sysfs net stat_name must be one of rx_bytes, tx_bytes, rx_packets, tx_packets");
    }
    std::string path = "/sys/class/net/";
    path.append(ifname);
    path.append("/statistics/");
    path.append(stat_name);
    return Result<std::string>::ok(std::move(path));
}

}  // namespace jumpup::common
