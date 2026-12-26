#pragma once

#include "jumpup/common/types.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace jumpup::route {

struct IpAddress {
    int family = 0;  // AF_INET or AF_INET6
    std::array<uint8_t, 16> bytes{};

    [[nodiscard]] std::size_t byte_length() const noexcept;
    [[nodiscard]] std::string to_string() const;

    bool operator==(const IpAddress&) const = default;
};

struct CidrAddress {
    IpAddress addr{};
    uint8_t prefix_len = 0;

    [[nodiscard]] IpAddress network_address() const noexcept;
    [[nodiscard]] CidrAddress network_cidr() const noexcept;
    [[nodiscard]] std::string to_string() const;

    bool operator==(const CidrAddress&) const = default;
};

[[nodiscard]] common::Result<IpAddress> parse_ip(std::string_view text,
                                                 int expected_family = 0);

[[nodiscard]] common::Result<CidrAddress> parse_cidr(std::string_view text,
                                                     int expected_family = 0);

[[nodiscard]] common::Result<uint32_t> parse_fwmark(std::string_view text);

[[nodiscard]] common::Result<common::RouteTableId> parse_table_id(
    std::string_view text);

[[nodiscard]] common::Result<uint32_t> parse_rule_priority(
    std::string_view text);

[[nodiscard]] common::Result<uint32_t> parse_uid(std::string_view text);

[[nodiscard]] std::string format_hex_u32(uint32_t value);

struct WanRouteConfig {
    std::string ifname{};
    std::optional<CidrAddress> ipv4_cidr{};
    std::optional<IpAddress> ipv4_gateway{};
    std::optional<CidrAddress> ipv6_cidr{};
    std::optional<IpAddress> ipv6_gateway{};
    std::optional<common::RouteTableId> table_id{};
    std::optional<uint32_t> fwmark{};
    std::optional<uint32_t> priority{};
    std::optional<uint32_t> uid{};
    std::vector<uint32_t> preserve_fwmarks{};

    bool operator==(const WanRouteConfig&) const = default;
};

struct AllowedBinding {
    uint32_t fwmark = 0;
    std::string ifname{};

    bool operator==(const AllowedBinding&) const = default;
};

struct InterfaceLocalAddrs {
    std::string ifname{};
    std::vector<std::string> ipv4_addrs{};
    std::vector<std::string> ipv6_addrs{};

    bool operator==(const InterfaceLocalAddrs&) const = default;
};

struct CrossIfaceSourceGuard {
    std::string oifname{};
    std::vector<std::string> ipv4_saddrs{};
    std::vector<std::string> ipv6_saddrs{};

    bool operator==(const CrossIfaceSourceGuard&) const = default;
};

struct AntileakPolicy {
    std::vector<AllowedBinding> allowed_bindings{};
    std::vector<std::string> denied_ifaces{};
    std::optional<uint32_t> uid{};
    bool strict_unmarked = false;
    bool block_dns_leaks = false;
    std::vector<CrossIfaceSourceGuard> cross_saddr_guards{};

    bool operator==(const AntileakPolicy&) const = default;
};

struct SyncAntileakRequest {
    std::vector<std::string> allow_ifaces{};
    std::vector<std::string> deny_ifaces{};
    std::optional<uint32_t> uid{};
    bool strict_unmarked = false;
    bool block_dns_leaks = false;
    std::vector<AllowedBinding> extra_bindings{};

    bool operator==(const SyncAntileakRequest&) const = default;
};

struct InterfaceRouteStatus {
    std::string ifname{};
    int ifindex = 0;
    bool link_up = false;
    common::RouteTableId table_id = 0;
    uint32_t fwmark = 0;
    std::optional<int> rp_filter{};
    std::size_t ipv4_rules = 0;
    std::size_t ipv6_rules = 0;
    std::size_t ipv4_routes = 0;
    std::size_t ipv6_routes = 0;

    bool operator==(const InterfaceRouteStatus&) const = default;
};

struct RouteSystemStatus {
    uint8_t route_protocol = common::kJumpUpRouteProto;
    std::optional<int> all_rp_filter{};
    bool rp_filter_conflict = false;
    std::vector<std::string> warnings{};
    std::vector<InterfaceRouteStatus> interfaces{};
    bool antileak_active = false;
    AntileakPolicy antileak_policy{};

    bool operator==(const RouteSystemStatus&) const = default;
};

}  // namespace jumpup::route
