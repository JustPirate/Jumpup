#pragma once

#include "jumpup/common/types.hpp"
#include "jumpup/route/types.hpp"

#include <cstdint>
#include <linux/fib_rules.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <optional>
#include <string>
#include <vector>

namespace jumpup::route {

struct LinkInfo {
    int ifindex = 0;
    std::string ifname{};
    uint32_t flags = 0;

    [[nodiscard]] bool is_up() const noexcept;

    bool operator==(const LinkInfo&) const = default;
};

struct RouteSpec {
    int family = 0;  // AF_INET or AF_INET6
    uint8_t dst_len = 0;
    uint8_t src_len = 0;
    uint8_t tos = 0;
    common::RouteTableId table_id = 0;
    uint8_t protocol = common::kJumpUpRouteProto;
    uint8_t scope = RT_SCOPE_UNIVERSE;
    uint8_t type = RTN_UNICAST;
    uint32_t flags = 0;
    uint32_t oif_index = 0;
    std::optional<IpAddress> dst{};
    std::optional<IpAddress> gateway{};
    std::optional<IpAddress> prefsrc{};
    std::optional<uint32_t> priority{};

    bool operator==(const RouteSpec&) const = default;
};

// Kernel-managed route output/status flags (e.g. RTNH_F_LINKDOWN on NO-CARRIER)
// that Linux RTM_NEWROUTE rejects with EINVAL if echoed back verbatim.
inline constexpr uint32_t kKernelRouteOutputFlags =
    static_cast<uint32_t>(RTNH_F_DEAD | RTNH_F_OFFLOAD | RTNH_F_LINKDOWN |
                          RTNH_F_UNRESOLVED | RTNH_F_TRAP | RTM_F_NOTIFY |
                          RTM_F_CLONED | RTM_F_OFFLOAD | RTM_F_TRAP |
                          RTM_F_OFFLOAD_FAILED);

[[nodiscard]] constexpr uint32_t sanitize_newroute_flags(
    uint32_t flags) noexcept {
    return flags & ~kKernelRouteOutputFlags;
}

struct RuleSpec {
    int family = 0;  // AF_INET or AF_INET6
    uint8_t dst_len = 0;
    uint8_t src_len = 0;
    uint8_t tos = 0;
    common::RouteTableId table_id = 0;
    uint8_t action = FR_ACT_TO_TBL;
    uint8_t protocol = common::kJumpUpRouteProto;
    uint32_t flags = 0;
    std::optional<uint32_t> priority{};
    std::optional<uint32_t> fwmark{};
    std::optional<uint32_t> fwmask{};
    std::optional<IpAddress> src{};

    bool operator==(const RuleSpec&) const = default;
};

[[nodiscard]] common::Result<std::vector<uint8_t>> build_dump_links_msg(
    uint32_t seq);

[[nodiscard]] common::Result<std::vector<uint8_t>> build_dump_routes_msg(
    int family, uint32_t seq);

[[nodiscard]] common::Result<std::vector<uint8_t>> build_dump_rules_msg(
    int family, uint32_t seq);

[[nodiscard]] common::Result<std::vector<uint8_t>> build_route_msg(
    uint16_t type, uint16_t flags, uint32_t seq, const RouteSpec& spec);

[[nodiscard]] common::Result<std::vector<uint8_t>> build_rule_msg(
    uint16_t type, uint16_t flags, uint32_t seq, const RuleSpec& spec);

[[nodiscard]] common::Result<LinkInfo> parse_link_msg(
    const struct nlmsghdr* nlh);

[[nodiscard]] common::Result<RouteSpec> parse_route_msg(
    const struct nlmsghdr* nlh);

[[nodiscard]] common::Result<RuleSpec> parse_rule_msg(
    const struct nlmsghdr* nlh);

}  // namespace jumpup::route
