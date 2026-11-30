#include "jumpup/route/netlink_codec.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <libmnl/libmnl.h>
#include <linux/if.h>
#include <linux/if_link.h>

namespace jumpup::route {

namespace {

constexpr std::size_t kNetlinkBufSize = 4096;

int parse_link_attr_cb(const struct nlattr* attr, void* data) {
    const struct nlattr** tb = static_cast<const struct nlattr**>(data);
    const int type = mnl_attr_get_type(attr);
    if (mnl_attr_type_valid(attr, IFLA_MAX) < 0) {
        return MNL_CB_OK;
    }
    if (type == IFLA_IFNAME) {
        if (mnl_attr_validate(attr, MNL_TYPE_NUL_STRING) < 0) {
            return MNL_CB_ERROR;
        }
        tb[type] = attr;
    }
    return MNL_CB_OK;
}

int parse_route_attr_cb(const struct nlattr* attr, void* data) {
    const struct nlattr** tb = static_cast<const struct nlattr**>(data);
    const int type = mnl_attr_get_type(attr);
    if (mnl_attr_type_valid(attr, RTA_MAX) < 0) {
        return MNL_CB_OK;
    }
    switch (type) {
        case RTA_DST:
        case RTA_GATEWAY:
        case RTA_PREFSRC:
            if (mnl_attr_validate(attr, MNL_TYPE_BINARY) < 0) {
                return MNL_CB_ERROR;
            }
            tb[type] = attr;
            break;
        case RTA_OIF:
        case RTA_TABLE:
        case RTA_PRIORITY:
            if (mnl_attr_validate(attr, MNL_TYPE_U32) < 0) {
                return MNL_CB_ERROR;
            }
            tb[type] = attr;
            break;
        default:
            break;
    }
    return MNL_CB_OK;
}

int parse_rule_attr_cb(const struct nlattr* attr, void* data) {
    const struct nlattr** tb = static_cast<const struct nlattr**>(data);
    const int type = mnl_attr_get_type(attr);
    if (mnl_attr_type_valid(attr, FRA_MAX) < 0) {
        return MNL_CB_OK;
    }
    switch (type) {
        case FRA_SRC:
            if (mnl_attr_validate(attr, MNL_TYPE_BINARY) < 0) {
                return MNL_CB_ERROR;
            }
            tb[type] = attr;
            break;
        case FRA_PRIORITY:
        case FRA_FWMARK:
        case FRA_FWMASK:
        case FRA_TABLE:
            if (mnl_attr_validate(attr, MNL_TYPE_U32) < 0) {
                return MNL_CB_ERROR;
            }
            tb[type] = attr;
            break;
        case FRA_PROTOCOL:
            if (mnl_attr_validate(attr, MNL_TYPE_U8) < 0) {
                return MNL_CB_ERROR;
            }
            tb[type] = attr;
            break;
        default:
            break;
    }
    return MNL_CB_OK;
}

common::Result<IpAddress> extract_ip_attr(const struct nlattr* attr,
                                          int family,
                                          const char* attr_name) {
    const std::size_t expected = (family == AF_INET) ? 4u : 16u;
    const uint16_t len = mnl_attr_get_payload_len(attr);
    if (len != expected) {
        return common::Result<IpAddress>::err(
            EINVAL, std::string("unexpected length for ") + attr_name);
    }
    IpAddress ip{};
    ip.family = family;
    std::memcpy(ip.bytes.data(), mnl_attr_get_payload(attr), expected);
    return common::Result<IpAddress>::ok(ip);
}

}  // namespace

bool LinkInfo::is_up() const noexcept {
    return (flags & IFF_UP) != 0u;
}

common::Result<std::vector<uint8_t>> build_dump_links_msg(uint32_t seq) {
    std::vector<uint8_t> buf(kNetlinkBufSize, 0);
    struct nlmsghdr* nlh = mnl_nlmsg_put_header(buf.data());
    nlh->nlmsg_type = RTM_GETLINK;
    nlh->nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP;
    nlh->nlmsg_seq = seq;

    auto* ifm = static_cast<struct ifinfomsg*>(
        mnl_nlmsg_put_extra_header(nlh, sizeof(struct ifinfomsg)));
    ifm->ifi_family = AF_UNSPEC;

    buf.resize(nlh->nlmsg_len);
    return common::Result<std::vector<uint8_t>>::ok(std::move(buf));
}

common::Result<std::vector<uint8_t>> build_dump_routes_msg(int family,
                                                           uint32_t seq) {
    if (family != AF_INET && family != AF_INET6 && family != AF_UNSPEC) {
        return common::Result<std::vector<uint8_t>>::err(
            EINVAL, "invalid address family for RTM_GETROUTE");
    }
    std::vector<uint8_t> buf(kNetlinkBufSize, 0);
    struct nlmsghdr* nlh = mnl_nlmsg_put_header(buf.data());
    nlh->nlmsg_type = RTM_GETROUTE;
    nlh->nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP;
    nlh->nlmsg_seq = seq;

    auto* rtm = static_cast<struct rtmsg*>(
        mnl_nlmsg_put_extra_header(nlh, sizeof(struct rtmsg)));
    rtm->rtm_family = static_cast<unsigned char>(family);

    buf.resize(nlh->nlmsg_len);
    return common::Result<std::vector<uint8_t>>::ok(std::move(buf));
}

common::Result<std::vector<uint8_t>> build_dump_rules_msg(int family,
                                                          uint32_t seq) {
    if (family != AF_INET && family != AF_INET6) {
        return common::Result<std::vector<uint8_t>>::err(
            EINVAL, "invalid address family for RTM_GETRULE");
    }
    std::vector<uint8_t> buf(kNetlinkBufSize, 0);
    struct nlmsghdr* nlh = mnl_nlmsg_put_header(buf.data());
    nlh->nlmsg_type = RTM_GETRULE;
    nlh->nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP;
    nlh->nlmsg_seq = seq;

    auto* frh = static_cast<struct fib_rule_hdr*>(
        mnl_nlmsg_put_extra_header(nlh, sizeof(struct fib_rule_hdr)));
    frh->family = static_cast<unsigned char>(family);

    buf.resize(nlh->nlmsg_len);
    return common::Result<std::vector<uint8_t>>::ok(std::move(buf));
}

common::Result<std::vector<uint8_t>> build_route_msg(uint16_t type,
                                                     uint16_t flags,
                                                     uint32_t seq,
                                                     const RouteSpec& spec) {
    if (spec.family != AF_INET && spec.family != AF_INET6) {
        return common::Result<std::vector<uint8_t>>::err(
            EINVAL, "RouteSpec family must be AF_INET or AF_INET6");
    }
    if (common::is_reserved_table_id(spec.table_id)) {
        return common::Result<std::vector<uint8_t>>::err(
            EINVAL, "RouteSpec table_id must not be reserved");
    }
    const std::size_t addr_len = (spec.family == AF_INET) ? 4u : 16u;
    if (spec.dst.has_value() && spec.dst->family != spec.family) {
        return common::Result<std::vector<uint8_t>>::err(
            EINVAL, "RouteSpec dst family mismatch");
    }
    if (spec.gateway.has_value() && spec.gateway->family != spec.family) {
        return common::Result<std::vector<uint8_t>>::err(
            EINVAL, "RouteSpec gateway family mismatch");
    }
    if (spec.prefsrc.has_value() && spec.prefsrc->family != spec.family) {
        return common::Result<std::vector<uint8_t>>::err(
            EINVAL, "RouteSpec prefsrc family mismatch");
    }

    std::vector<uint8_t> buf(kNetlinkBufSize, 0);
    struct nlmsghdr* nlh = mnl_nlmsg_put_header(buf.data());
    nlh->nlmsg_type = type;
    nlh->nlmsg_flags = flags;
    nlh->nlmsg_seq = seq;

    auto* rtm = static_cast<struct rtmsg*>(
        mnl_nlmsg_put_extra_header(nlh, sizeof(struct rtmsg)));
    rtm->rtm_family = static_cast<unsigned char>(spec.family);
    rtm->rtm_dst_len = spec.dst_len;
    rtm->rtm_src_len = spec.src_len;
    rtm->rtm_tos = spec.tos;
    // Always set rtm_table to RT_TABLE_UNSPEC and write 32-bit RTA_TABLE so
    // tables > 255 (e.g. 1001, 70000) work uniformly without 8-bit truncation.
    rtm->rtm_table = RT_TABLE_UNSPEC;
    rtm->rtm_protocol = spec.protocol;
    rtm->rtm_scope = spec.scope;
    rtm->rtm_type = spec.type;
    rtm->rtm_flags = (type == RTM_NEWROUTE)
                         ? sanitize_newroute_flags(spec.flags)
                         : spec.flags;

    if (!mnl_attr_put_u32_check(nlh, buf.size(), RTA_TABLE, spec.table_id)) {
        return common::Result<std::vector<uint8_t>>::err(ENOMEM,
                                                          "Netlink buffer full");
    }
    if (spec.oif_index > 0) {
        if (!mnl_attr_put_u32_check(nlh, buf.size(), RTA_OIF,
                                    spec.oif_index)) {
            return common::Result<std::vector<uint8_t>>::err(
                ENOMEM, "Netlink buffer full");
        }
    }
    if (spec.dst.has_value()) {
        if (!mnl_attr_put_check(nlh, buf.size(), RTA_DST, addr_len,
                                spec.dst->bytes.data())) {
            return common::Result<std::vector<uint8_t>>::err(
                ENOMEM, "Netlink buffer full");
        }
    }
    if (spec.gateway.has_value()) {
        if (!mnl_attr_put_check(nlh, buf.size(), RTA_GATEWAY, addr_len,
                                spec.gateway->bytes.data())) {
            return common::Result<std::vector<uint8_t>>::err(
                ENOMEM, "Netlink buffer full");
        }
    }
    if (spec.prefsrc.has_value()) {
        if (!mnl_attr_put_check(nlh, buf.size(), RTA_PREFSRC, addr_len,
                                spec.prefsrc->bytes.data())) {
            return common::Result<std::vector<uint8_t>>::err(
                ENOMEM, "Netlink buffer full");
        }
    }
    if (spec.priority.has_value()) {
        if (!mnl_attr_put_u32_check(nlh, buf.size(), RTA_PRIORITY,
                                    *spec.priority)) {
            return common::Result<std::vector<uint8_t>>::err(
                ENOMEM, "Netlink buffer full");
        }
    }

    buf.resize(nlh->nlmsg_len);
    return common::Result<std::vector<uint8_t>>::ok(std::move(buf));
}

common::Result<std::vector<uint8_t>> build_rule_msg(uint16_t type,
                                                    uint16_t flags,
                                                    uint32_t seq,
                                                    const RuleSpec& spec) {
    if (spec.family != AF_INET && spec.family != AF_INET6) {
        return common::Result<std::vector<uint8_t>>::err(
            EINVAL, "RuleSpec family must be AF_INET or AF_INET6");
    }
    if (common::is_reserved_table_id(spec.table_id)) {
        return common::Result<std::vector<uint8_t>>::err(
            EINVAL, "RuleSpec table_id must not be reserved");
    }
    if (spec.src.has_value() && spec.src->family != spec.family) {
        return common::Result<std::vector<uint8_t>>::err(
            EINVAL, "RuleSpec src family mismatch");
    }
    if (spec.priority.has_value() &&
        (*spec.priority == 0u || *spec.priority >= common::kMainRulePriority)) {
        return common::Result<std::vector<uint8_t>>::err(
            ERANGE, "RuleSpec priority must be in [1, 32765]");
    }

    std::vector<uint8_t> buf(kNetlinkBufSize, 0);
    struct nlmsghdr* nlh = mnl_nlmsg_put_header(buf.data());
    nlh->nlmsg_type = type;
    nlh->nlmsg_flags = flags;
    nlh->nlmsg_seq = seq;

    auto* frh = static_cast<struct fib_rule_hdr*>(
        mnl_nlmsg_put_extra_header(nlh, sizeof(struct fib_rule_hdr)));
    frh->family = static_cast<unsigned char>(spec.family);
    frh->dst_len = spec.dst_len;
    frh->src_len = spec.src_len;
    frh->tos = spec.tos;
    frh->table = (spec.table_id < 256u) ? static_cast<uint8_t>(spec.table_id)
                                        : static_cast<uint8_t>(RT_TABLE_UNSPEC);
    frh->action = spec.action;
    frh->flags = spec.flags;

    if (!mnl_attr_put_u32_check(nlh, buf.size(), FRA_TABLE, spec.table_id)) {
        return common::Result<std::vector<uint8_t>>::err(ENOMEM,
                                                          "Netlink buffer full");
    }
    if (spec.priority.has_value()) {
        if (!mnl_attr_put_u32_check(nlh, buf.size(), FRA_PRIORITY,
                                    *spec.priority)) {
            return common::Result<std::vector<uint8_t>>::err(
                ENOMEM, "Netlink buffer full");
        }
    }
    if (!mnl_attr_put_u8_check(nlh, buf.size(), FRA_PROTOCOL, spec.protocol)) {
        return common::Result<std::vector<uint8_t>>::err(ENOMEM,
                                                          "Netlink buffer full");
    }
    if (spec.fwmark.has_value()) {
        if (!mnl_attr_put_u32_check(nlh, buf.size(), FRA_FWMARK,
                                    *spec.fwmark)) {
            return common::Result<std::vector<uint8_t>>::err(
                ENOMEM, "Netlink buffer full");
        }
        const uint32_t mask = spec.fwmask.value_or(common::kMarkMask);
        if (!mnl_attr_put_u32_check(nlh, buf.size(), FRA_FWMASK, mask)) {
            return common::Result<std::vector<uint8_t>>::err(
                ENOMEM, "Netlink buffer full");
        }
    }
    if (spec.src.has_value()) {
        const std::size_t addr_len = (spec.family == AF_INET) ? 4u : 16u;
        if (!mnl_attr_put_check(nlh, buf.size(), FRA_SRC, addr_len,
                                spec.src->bytes.data())) {
            return common::Result<std::vector<uint8_t>>::err(
                ENOMEM, "Netlink buffer full");
        }
    }

    buf.resize(nlh->nlmsg_len);
    return common::Result<std::vector<uint8_t>>::ok(std::move(buf));
}

common::Result<LinkInfo> parse_link_msg(const struct nlmsghdr* nlh) {
    if (nlh == nullptr ||
        nlh->nlmsg_len < MNL_NLMSG_HDRLEN + sizeof(struct ifinfomsg)) {
        return common::Result<LinkInfo>::err(EINVAL,
                                             "truncated RTM_NEWLINK message");
    }
    const auto* ifm =
        static_cast<const struct ifinfomsg*>(mnl_nlmsg_get_payload(nlh));
    const struct nlattr* tb[IFLA_MAX + 1]{};
    if (mnl_attr_parse(nlh, sizeof(*ifm), parse_link_attr_cb, tb) < 0) {
        return common::Result<LinkInfo>::err(EINVAL,
                                             "failed to parse link attributes");
    }
    LinkInfo info{};
    info.ifindex = ifm->ifi_index;
    info.flags = ifm->ifi_flags;
    if (tb[IFLA_IFNAME] != nullptr) {
        info.ifname = mnl_attr_get_str(tb[IFLA_IFNAME]);
    }
    return common::Result<LinkInfo>::ok(std::move(info));
}

common::Result<RouteSpec> parse_route_msg(const struct nlmsghdr* nlh) {
    if (nlh == nullptr ||
        nlh->nlmsg_len < MNL_NLMSG_HDRLEN + sizeof(struct rtmsg)) {
        return common::Result<RouteSpec>::err(EINVAL,
                                              "truncated RTM_NEWROUTE message");
    }
    const auto* rtm =
        static_cast<const struct rtmsg*>(mnl_nlmsg_get_payload(nlh));
    if (rtm->rtm_family != AF_INET && rtm->rtm_family != AF_INET6) {
        return common::Result<RouteSpec>::err(
            EINVAL, "unsupported route address family");
    }

    const struct nlattr* tb[RTA_MAX + 1]{};
    if (mnl_attr_parse(nlh, sizeof(*rtm), parse_route_attr_cb, tb) < 0) {
        return common::Result<RouteSpec>::err(
            EINVAL, "failed to parse route attributes");
    }

    RouteSpec spec{};
    spec.family = rtm->rtm_family;
    spec.dst_len = rtm->rtm_dst_len;
    spec.src_len = rtm->rtm_src_len;
    spec.tos = rtm->rtm_tos;
    spec.table_id =
        (tb[RTA_TABLE] != nullptr) ? mnl_attr_get_u32(tb[RTA_TABLE])
                                   : static_cast<uint32_t>(rtm->rtm_table);
    spec.protocol = rtm->rtm_protocol;
    spec.scope = rtm->rtm_scope;
    spec.type = rtm->rtm_type;
    spec.flags = rtm->rtm_flags;

    if (tb[RTA_OIF] != nullptr) {
        spec.oif_index = mnl_attr_get_u32(tb[RTA_OIF]);
    }
    if (tb[RTA_DST] != nullptr) {
        const auto ip = extract_ip_attr(tb[RTA_DST], spec.family, "RTA_DST");
        if (!ip) {
            return common::Result<RouteSpec>::err(ip.error());
        }
        spec.dst = ip.value();
    }
    if (tb[RTA_GATEWAY] != nullptr) {
        const auto ip =
            extract_ip_attr(tb[RTA_GATEWAY], spec.family, "RTA_GATEWAY");
        if (!ip) {
            return common::Result<RouteSpec>::err(ip.error());
        }
        spec.gateway = ip.value();
    }
    if (tb[RTA_PREFSRC] != nullptr) {
        const auto ip =
            extract_ip_attr(tb[RTA_PREFSRC], spec.family, "RTA_PREFSRC");
        if (!ip) {
            return common::Result<RouteSpec>::err(ip.error());
        }
        spec.prefsrc = ip.value();
    }
    if (tb[RTA_PRIORITY] != nullptr) {
        spec.priority = mnl_attr_get_u32(tb[RTA_PRIORITY]);
    }
    return common::Result<RouteSpec>::ok(std::move(spec));
}

common::Result<RuleSpec> parse_rule_msg(const struct nlmsghdr* nlh) {
    if (nlh == nullptr ||
        nlh->nlmsg_len < MNL_NLMSG_HDRLEN + sizeof(struct fib_rule_hdr)) {
        return common::Result<RuleSpec>::err(EINVAL,
                                             "truncated RTM_NEWRULE message");
    }
    const auto* frh =
        static_cast<const struct fib_rule_hdr*>(mnl_nlmsg_get_payload(nlh));
    if (frh->family != AF_INET && frh->family != AF_INET6) {
        return common::Result<RuleSpec>::err(
            EINVAL, "unsupported rule address family");
    }

    const struct nlattr* tb[FRA_MAX + 1]{};
    if (mnl_attr_parse(nlh, sizeof(*frh), parse_rule_attr_cb, tb) < 0) {
        return common::Result<RuleSpec>::err(
            EINVAL, "failed to parse rule attributes");
    }

    RuleSpec spec{};
    spec.family = frh->family;
    spec.dst_len = frh->dst_len;
    spec.src_len = frh->src_len;
    spec.tos = frh->tos;
    spec.table_id =
        (tb[FRA_TABLE] != nullptr) ? mnl_attr_get_u32(tb[FRA_TABLE])
                                   : static_cast<uint32_t>(frh->table);
    spec.action = frh->action;
    spec.protocol =
        (tb[FRA_PROTOCOL] != nullptr) ? mnl_attr_get_u8(tb[FRA_PROTOCOL]) : 0u;
    spec.flags = frh->flags;

    if (tb[FRA_PRIORITY] != nullptr) {
        spec.priority = mnl_attr_get_u32(tb[FRA_PRIORITY]);
    }
    if (tb[FRA_FWMARK] != nullptr) {
        spec.fwmark = mnl_attr_get_u32(tb[FRA_FWMARK]);
    }
    if (tb[FRA_FWMASK] != nullptr) {
        spec.fwmask = mnl_attr_get_u32(tb[FRA_FWMASK]);
    }
    if (tb[FRA_SRC] != nullptr) {
        const auto ip = extract_ip_attr(tb[FRA_SRC], spec.family, "FRA_SRC");
        if (!ip) {
            return common::Result<RuleSpec>::err(ip.error());
        }
        spec.src = ip.value();
    }
    return common::Result<RuleSpec>::ok(std::move(spec));
}

}  // namespace jumpup::route
