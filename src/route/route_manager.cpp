#include "jumpup/route/route_manager.hpp"

#include <algorithm>
#include <cerrno>
#include <linux/if.h>
#include <map>
#include <set>
#include <sstream>
#include <sys/socket.h>

namespace jumpup::route {

namespace {

std::string json_escape(std::string_view input) {
    std::string out;
    out.reserve(input.size() + 4);
    for (const char ch : input) {
        switch (ch) {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\b':
                out += "\\b";
                break;
            case '\f':
                out += "\\f";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            default:
                out.push_back(ch);
                break;
        }
    }
    return out;
}

bool same_rule_match(const RuleSpec& a, const RuleSpec& b) {
    return a.family == b.family && a.dst_len == b.dst_len &&
           a.src_len == b.src_len && a.tos == b.tos &&
           a.table_id == b.table_id && a.action == b.action &&
           a.protocol == b.protocol && a.fwmark == b.fwmark &&
           a.fwmask == b.fwmask && a.src == b.src;
}

bool same_route_spec(const RouteSpec& a, const RouteSpec& b) {
    return a.family == b.family && a.dst_len == b.dst_len &&
           a.src_len == b.src_len && a.tos == b.tos &&
           a.table_id == b.table_id && a.protocol == b.protocol &&
           a.scope == b.scope && a.type == b.type &&
           sanitize_newroute_flags(a.flags) ==
               sanitize_newroute_flags(b.flags) &&
           a.oif_index == b.oif_index && a.dst == b.dst &&
           a.gateway == b.gateway && a.prefsrc == b.prefsrc &&
           a.priority == b.priority;
}

std::optional<uint32_t> pick_free_priority(uint32_t preferred,
                                           uint32_t min_prio,
                                           uint32_t max_prio,
                                           const std::set<uint32_t>& used) {
    if (preferred >= min_prio && preferred <= max_prio &&
        used.find(preferred) == used.end()) {
        return preferred;
    }
    for (uint32_t p = min_prio; p <= max_prio; ++p) {
        if (used.find(p) == used.end()) {
            return p;
        }
    }
    return std::nullopt;
}

common::Result<AntileakPolicy> load_existing_antileak_policy(
    INftablesClient& nftables) {
    const auto json_res = nftables.list_antileak_json();
    if (!json_res) {
        return common::Result<AntileakPolicy>::err(json_res.error());
    }
    if (!json_res.value().has_value()) {
        return common::Result<AntileakPolicy>::ok(AntileakPolicy{});
    }
    const auto parsed = parse_antileak_json(*json_res.value());
    if (!parsed) {
        // Corrupt/unparseable jumpup_antileak table: recover cleanly.
        return common::Result<AntileakPolicy>::ok(AntileakPolicy{});
    }
    if (!parsed.value().table_present || !parsed.value().has_output_hook) {
        return common::Result<AntileakPolicy>::ok(AntileakPolicy{});
    }
    AntileakPolicy sanitized = parsed.value().policy;
    std::erase_if(sanitized.allowed_bindings, [](const AllowedBinding& b) {
        return b.fwmark == 0u || !common::is_valid_ifname(b.ifname);
    });
    std::erase_if(sanitized.denied_ifaces, [](const std::string& iface) {
        return !common::is_valid_ifname(iface);
    });
    std::erase_if(sanitized.cross_saddr_guards,
                  [](const CrossIfaceSourceGuard& g) {
                      return !common::is_valid_ifname(g.oifname) ||
                             g.oifname == "lo" ||
                             (g.ipv4_saddrs.empty() && g.ipv6_saddrs.empty());
                  });
    return common::Result<AntileakPolicy>::ok(std::move(sanitized));
}

common::Result<void> validate_up_config(const WanRouteConfig& config) {
    const auto if_valid = common::validate_ifname(config.ifname);
    if (!if_valid) {
        return if_valid;
    }
    if (!config.ipv4_cidr.has_value() && !config.ipv6_cidr.has_value()) {
        return common::Result<void>::err(
            EINVAL, "at least one of --cidr or --ipv6-cidr is required");
    }
    if (config.ipv4_cidr.has_value()) {
        if (config.ipv4_cidr->addr.family != AF_INET ||
            config.ipv4_cidr->prefix_len == 0 ||
            config.ipv4_cidr->prefix_len > 32) {
            return common::Result<void>::err(EINVAL,
                                             "invalid IPv4 CIDR configuration");
        }
    }
    if (config.ipv4_gateway.has_value()) {
        if (!config.ipv4_cidr.has_value()) {
            return common::Result<void>::err(
                EINVAL, "--gateway requires --cidr");
        }
        if (config.ipv4_gateway->family != AF_INET) {
            return common::Result<void>::err(EINVAL,
                                             "invalid IPv4 gateway family");
        }
    }
    if (config.ipv6_cidr.has_value()) {
        if (config.ipv6_cidr->addr.family != AF_INET6 ||
            config.ipv6_cidr->prefix_len == 0 ||
            config.ipv6_cidr->prefix_len > 128) {
            return common::Result<void>::err(EINVAL,
                                             "invalid IPv6 CIDR configuration");
        }
    }
    if (config.ipv6_gateway.has_value()) {
        if (!config.ipv6_cidr.has_value()) {
            return common::Result<void>::err(
                EINVAL, "--ipv6-gateway requires --ipv6-cidr");
        }
        if (config.ipv6_gateway->family != AF_INET6) {
            return common::Result<void>::err(EINVAL,
                                             "invalid IPv6 gateway family");
        }
    }
    if (config.table_id.has_value() &&
        common::is_reserved_table_id(*config.table_id)) {
        return common::Result<void>::err(
            EINVAL, "routing table ID must not be reserved (0, 252-255)");
    }
    if (config.fwmark.has_value() && *config.fwmark == 0u) {
        return common::Result<void>::err(EINVAL, "fwmark must be non-zero");
    }
    if (config.priority.has_value() &&
        (*config.priority == 0u ||
         *config.priority >= common::kMainRulePriority)) {
        return common::Result<void>::err(
            ERANGE, "rule priority must be in [1, 32765]");
    }
    return common::Result<void>::ok();
}

}  // namespace

RouteManager::RouteManager(std::unique_ptr<INetlinkClient> netlink,
                           std::unique_ptr<INftablesClient> nftables,
                           std::unique_ptr<ISysctlClient> sysctl)
    : netlink_(std::move(netlink)),
      nftables_(std::move(nftables)),
      sysctl_(std::move(sysctl)) {}

bool RouteManager::is_protected_fwmark(
    uint32_t mark,
    const std::vector<uint32_t>& extra) const noexcept {
    if (mark == 0u) {
        return false;
    }
    if (std::find(extra.begin(), extra.end(), mark) != extra.end()) {
        return true;
    }
    for (const auto& b : extra_bindings_) {
        if (b.fwmark == mark) {
            return true;
        }
    }
    return false;
}

common::Result<InterfaceRouteStatus> RouteManager::up(
    const WanRouteConfig& config, std::vector<std::string>* warnings) {
    const auto valid = validate_up_config(config);
    if (!valid) {
        return common::Result<InterfaceRouteStatus>::err(valid.error());
    }

    const auto links_res = netlink_->list_links();
    if (!links_res) {
        return common::Result<InterfaceRouteStatus>::err(links_res.error());
    }

    std::optional<LinkInfo> target_link;
    std::set<int> live_ifindices;
    std::set<std::string, std::less<>> live_ifnames;
    for (const auto& link : links_res.value()) {
        if (link.ifindex > 0) {
            live_ifindices.insert(link.ifindex);
        }
        if (!link.ifname.empty()) {
            live_ifnames.insert(link.ifname);
        }
        if (link.ifname == config.ifname) {
            target_link = link;
        }
    }
    if (!target_link.has_value()) {
        return common::Result<InterfaceRouteStatus>::err(
            ENODEV, "interface does not exist: " + config.ifname);
    }
    if (!target_link->is_up()) {
        return common::Result<InterfaceRouteStatus>::err(
            ENETDOWN, "interface is not UP (IFF_UP): " + config.ifname);
    }

    common::RouteTableId resolved_table = 0;
    if (config.table_id.has_value()) {
        resolved_table = *config.table_id;
    } else {
        const auto tid = common::table_for_ifindex(target_link->ifindex);
        if (!tid) {
            return common::Result<InterfaceRouteStatus>::err(tid.error());
        }
        resolved_table = tid.value();
    }

    uint32_t resolved_mark = 0;
    if (config.fwmark.has_value()) {
        resolved_mark = *config.fwmark;
    } else {
        const auto mk = common::mark_for_ifindex(target_link->ifindex);
        if (!mk) {
            return common::Result<InterfaceRouteStatus>::err(mk.error());
        }
        resolved_mark = mk.value();
    }

    // Check net.ipv4.conf.all.rp_filter before mutating interface sysctl.
    const auto all_rpf = sysctl_->read_int(common::rp_filter_all_sysctl_path());
    if (all_rpf && all_rpf.value() == 1 && warnings != nullptr) {
        warnings->push_back(
            "Warning: net.ipv4.conf.all.rp_filter is 1 (strict); kernel uses "
            "max(all, iface) which overrides per-interface rp_filter=2");
    }

    const auto rpf_path = common::rp_filter_sysctl_path(config.ifname);
    if (!rpf_path) {
        return common::Result<InterfaceRouteStatus>::err(rpf_path.error());
    }
    const auto prev_rpf_res = sysctl_->read_int(rpf_path.value());
    std::optional<int> prior_rpf;
    if (prev_rpf_res && prev_rpf_res.value() != 2) {
        prior_rpf = prev_rpf_res.value();
    }
    const auto write_rpf = sysctl_->write_int(rpf_path.value(), 2);
    if (!write_rpf) {
        return common::Result<InterfaceRouteStatus>::err(write_rpf.error());
    }
    const bool rpf_modified = prior_rpf.has_value();

    // Rollback ledger for atomic error recovery if any step below fails.
    std::vector<RouteSpec> added_routes;
    std::vector<RouteSpec> replaced_routes;
    std::vector<RouteSpec> deleted_live_routes;
    std::vector<RuleSpec> added_rules;
    std::vector<RuleSpec> deleted_live_rules;

    const auto rollback_up = [&]() {
        for (auto it = added_rules.rbegin(); it != added_rules.rend(); ++it) {
            (void)netlink_->send_rule(RTM_DELRULE, NLM_F_REQUEST | NLM_F_ACK,
                                      *it);
        }
        for (auto it = added_routes.rbegin(); it != added_routes.rend(); ++it) {
            (void)netlink_->send_route(RTM_DELROUTE, NLM_F_REQUEST | NLM_F_ACK,
                                       *it);
        }
        const uint16_t rt_flags =
            NLM_F_REQUEST | NLM_F_ACK | NLM_F_CREATE | NLM_F_REPLACE;
        const auto restore_route = [&](const RouteSpec& rt) {
            RouteSpec sanitized = rt;
            sanitized.flags = sanitize_newroute_flags(rt.flags);
            (void)netlink_->send_route(RTM_NEWROUTE, rt_flags, sanitized);
        };
        // Restore link-scope (non-gateway) routes before gateway routes so a
        // deleted subnet route is present before its dependent gateway route.
        for (const auto& rt : deleted_live_routes) {
            if (!rt.gateway.has_value()) {
                restore_route(rt);
            }
        }
        for (const auto& rt : replaced_routes) {
            if (!rt.gateway.has_value()) {
                restore_route(rt);
            }
        }
        for (const auto& rt : deleted_live_routes) {
            if (rt.gateway.has_value()) {
                restore_route(rt);
            }
        }
        for (const auto& rt : replaced_routes) {
            if (rt.gateway.has_value()) {
                restore_route(rt);
            }
        }
        const uint16_t rule_flags =
            NLM_F_REQUEST | NLM_F_ACK | NLM_F_CREATE | NLM_F_EXCL;
        for (const auto& rule : deleted_live_rules) {
            (void)netlink_->send_rule(RTM_NEWRULE, rule_flags, rule);
        }
        if (rpf_modified && prior_rpf.has_value()) {
            (void)sysctl_->write_int(rpf_path.value(), *prior_rpf);
        }
    };

    const auto rules_v4_res = netlink_->list_rules(AF_INET);
    if (!rules_v4_res) {
        rollback_up();
        return common::Result<InterfaceRouteStatus>::err(rules_v4_res.error());
    }
    const auto rules_v6_res = netlink_->list_rules(AF_INET6);
    if (!rules_v6_res) {
        rollback_up();
        return common::Result<InterfaceRouteStatus>::err(rules_v6_res.error());
    }
    const auto routes_v4_res = netlink_->list_routes(AF_INET);
    if (!routes_v4_res) {
        rollback_up();
        return common::Result<InterfaceRouteStatus>::err(routes_v4_res.error());
    }
    const auto routes_v6_res = netlink_->list_routes(AF_INET6);
    if (!routes_v6_res) {
        rollback_up();
        return common::Result<InterfaceRouteStatus>::err(routes_v6_res.error());
    }

    auto policy_res = load_existing_antileak_policy(*nftables_);
    if (!policy_res) {
        rollback_up();
        return common::Result<InterfaceRouteStatus>::err(policy_res.error());
    }
    AntileakPolicy policy = std::move(policy_res.value());

    std::set<uint32_t> stale_marks_for_iface;
    std::set<uint32_t> live_other_allowed_marks;
    for (const auto& b : policy.allowed_bindings) {
        if (b.ifname == config.ifname) {
            if (b.fwmark != resolved_mark &&
                !is_protected_fwmark(b.fwmark, config.preserve_fwmarks)) {
                stale_marks_for_iface.insert(b.fwmark);
            }
        } else if (live_ifnames.find(b.ifname) != live_ifnames.end()) {
            live_other_allowed_marks.insert(b.fwmark);
        }
    }

    // Build target route specs upfront so stale routes on the same iface & table
    // (e.g. after a CIDR change) can be detected and reconciled.
    std::vector<RouteSpec> target_v4_routes;
    if (config.ipv4_cidr.has_value()) {
        RouteSpec link_rt{};
        link_rt.family = AF_INET;
        link_rt.dst_len = config.ipv4_cidr->prefix_len;
        link_rt.dst = config.ipv4_cidr->network_address();
        link_rt.oif_index = static_cast<uint32_t>(target_link->ifindex);
        link_rt.table_id = resolved_table;
        link_rt.protocol = common::kJumpUpRouteProto;
        link_rt.scope = RT_SCOPE_LINK;
        link_rt.type = RTN_UNICAST;
        target_v4_routes.push_back(std::move(link_rt));

        if (config.ipv4_gateway.has_value()) {
            RouteSpec gw_rt{};
            gw_rt.family = AF_INET;
            gw_rt.dst_len = 0;
            gw_rt.gateway = *config.ipv4_gateway;
            gw_rt.oif_index = static_cast<uint32_t>(target_link->ifindex);
            gw_rt.table_id = resolved_table;
            gw_rt.protocol = common::kJumpUpRouteProto;
            gw_rt.scope = RT_SCOPE_UNIVERSE;
            gw_rt.type = RTN_UNICAST;
            target_v4_routes.push_back(std::move(gw_rt));
        }
    }

    std::vector<RouteSpec> target_v6_routes;
    if (config.ipv6_cidr.has_value()) {
        RouteSpec link_rt6{};
        link_rt6.family = AF_INET6;
        link_rt6.dst_len = config.ipv6_cidr->prefix_len;
        link_rt6.dst = config.ipv6_cidr->network_address();
        link_rt6.oif_index = static_cast<uint32_t>(target_link->ifindex);
        link_rt6.table_id = resolved_table;
        link_rt6.protocol = common::kJumpUpRouteProto;
        link_rt6.scope = RT_SCOPE_UNIVERSE;
        link_rt6.type = RTN_UNICAST;
        target_v6_routes.push_back(std::move(link_rt6));

        if (config.ipv6_gateway.has_value()) {
            RouteSpec gw_rt6{};
            gw_rt6.family = AF_INET6;
            gw_rt6.dst_len = 0;
            gw_rt6.gateway = *config.ipv6_gateway;
            gw_rt6.oif_index = static_cast<uint32_t>(target_link->ifindex);
            gw_rt6.table_id = resolved_table;
            gw_rt6.protocol = common::kJumpUpRouteProto;
            gw_rt6.scope = RT_SCOPE_UNIVERSE;
            gw_rt6.type = RTN_UNICAST;
            target_v6_routes.push_back(std::move(gw_rt6));
        }
    }

    const auto matches_target_route =
        [](const RouteSpec& rt, const std::vector<RouteSpec>& targets) {
            for (const auto& t : targets) {
                if (rt.family == t.family && rt.table_id == t.table_id &&
                    rt.oif_index == t.oif_index && rt.dst_len == t.dst_len &&
                    rt.dst == t.dst) {
                    return true;
                }
            }
            return false;
        };

    // Reconcile stale protocol-208 routes for this interface or deleted ifaces.
    std::set<common::RouteTableId> stale_tables;
    std::set<common::RouteTableId> target_reconciled_tables;
    std::set<common::RouteTableId> orphan_tables;
    std::set<common::RouteTableId> live_oif_tables;
    std::vector<RouteSpec> active_v4_routes;
    std::vector<RouteSpec> active_v6_routes;

    const auto reconcile_routes =
        [&](const std::vector<RouteSpec>& routes,
            const std::vector<RouteSpec>& target_routes,
            std::vector<RouteSpec>& active_out) -> common::Result<void> {
        for (const auto& rt : routes) {
            if (rt.protocol != common::kJumpUpRouteProto) {
                continue;
            }
            const bool is_target_oif_wrong_table =
                (rt.oif_index == static_cast<uint32_t>(target_link->ifindex) &&
                 rt.table_id != resolved_table);
            const bool is_orphan_oif =
                (rt.oif_index != 0u &&
                 live_ifindices.find(static_cast<int>(rt.oif_index)) ==
                     live_ifindices.end());
            const bool is_target_stale_in_table =
                (rt.oif_index == static_cast<uint32_t>(target_link->ifindex) &&
                 rt.table_id == resolved_table &&
                 !matches_target_route(rt, target_routes));

            if (is_target_oif_wrong_table || is_orphan_oif ||
                is_target_stale_in_table) {
                if (is_target_oif_wrong_table || is_orphan_oif) {
                    stale_tables.insert(rt.table_id);
                }
                if (is_target_oif_wrong_table || is_target_stale_in_table) {
                    target_reconciled_tables.insert(rt.table_id);
                }
                if (is_orphan_oif) {
                    orphan_tables.insert(rt.table_id);
                }
                const auto del_res = netlink_->send_route(
                    RTM_DELROUTE, NLM_F_REQUEST | NLM_F_ACK, rt);
                if (!del_res && del_res.error().err_no != ENOENT &&
                    del_res.error().err_no != ESRCH) {
                    return del_res;
                }
                if (del_res.has_value() && !is_orphan_oif) {
                    deleted_live_routes.push_back(rt);
                }
            } else {
                active_out.push_back(rt);
                if (rt.oif_index != 0u &&
                    live_ifindices.find(static_cast<int>(rt.oif_index)) !=
                        live_ifindices.end()) {
                    live_oif_tables.insert(rt.table_id);
                }
            }
        }
        return common::Result<void>::ok();
    };

    if (const auto r = reconcile_routes(routes_v4_res.value(), target_v4_routes,
                                        active_v4_routes);
        !r) {
        rollback_up();
        return common::Result<InterfaceRouteStatus>::err(r.error());
    }
    if (const auto r = reconcile_routes(routes_v6_res.value(), target_v6_routes,
                                        active_v6_routes);
        !r) {
        rollback_up();
        return common::Result<InterfaceRouteStatus>::err(r.error());
    }

    // Reconcile stale protocol-208 rules for this interface or deleted ifaces.
    const std::optional<IpAddress> target_v4_src =
        config.ipv4_cidr.has_value()
            ? std::optional<IpAddress>(config.ipv4_cidr->addr)
            : std::nullopt;
    const std::optional<IpAddress> target_v6_src =
        config.ipv6_cidr.has_value()
            ? std::optional<IpAddress>(config.ipv6_cidr->addr)
            : std::nullopt;

    const auto is_orphaned_jumpup_mark =
        [&](uint32_t fwmark, common::RouteTableId table_id) -> bool {
        if (!common::is_jumpup_mark(fwmark)) {
            return false;
        }
        if (fwmark == resolved_mark) {
            return false;
        }
        if (is_protected_fwmark(fwmark, config.preserve_fwmarks)) {
            return false;
        }
        const int decoded_idx = static_cast<int>(fwmark - common::kMarkBase);
        if (live_ifindices.find(decoded_idx) != live_ifindices.end()) {
            return false;
        }
        if (target_reconciled_tables.find(table_id) !=
            target_reconciled_tables.end()) {
            return false;
        }
        if (live_other_allowed_marks.find(fwmark) !=
            live_other_allowed_marks.end()) {
            return false;
        }
        return true;
    };

    const auto mark_stale_rule_tables =
        [&](const std::vector<RuleSpec>& rules) {
            for (const auto& r : rules) {
                if (r.protocol != common::kJumpUpRouteProto) {
                    continue;
                }
                if (r.fwmark.has_value() &&
                    is_protected_fwmark(*r.fwmark, config.preserve_fwmarks)) {
                    continue;
                }
                bool stale = false;
                bool orphan_rule = false;
                if (r.fwmark.has_value()) {
                    if (*r.fwmark == resolved_mark &&
                        r.table_id != resolved_table) {
                        stale = true;
                    }
                    if (stale_marks_for_iface.find(*r.fwmark) !=
                        stale_marks_for_iface.end()) {
                        stale = true;
                    }
                    if (is_orphaned_jumpup_mark(*r.fwmark, r.table_id)) {
                        stale = true;
                        orphan_rule = true;
                    }
                }
                if (r.src.has_value()) {
                    if ((target_v4_src.has_value() &&
                         *r.src == *target_v4_src) ||
                        (target_v6_src.has_value() &&
                         *r.src == *target_v6_src)) {
                        if (r.table_id != resolved_table) {
                            stale = true;
                        }
                    }
                }
                if (r.table_id == resolved_table) {
                    if (r.family == AF_INET && !target_v4_src.has_value()) {
                        stale = true;
                    }
                    if (r.family == AF_INET6 && !target_v6_src.has_value()) {
                        stale = true;
                    }
                    if (r.fwmark.has_value() && *r.fwmark != resolved_mark) {
                        stale = true;
                    }
                    if (r.src.has_value()) {
                        if (r.family == AF_INET && target_v4_src.has_value() &&
                            *r.src != *target_v4_src) {
                            stale = true;
                        }
                        if (r.family == AF_INET6 && target_v6_src.has_value() &&
                            *r.src != *target_v6_src) {
                            stale = true;
                        }
                    }
                }
                if (stale && (r.table_id != resolved_table || orphan_rule)) {
                    stale_tables.insert(r.table_id);
                    if (orphan_rule) {
                        orphan_tables.insert(r.table_id);
                    }
                }
            }
        };

    const auto collect_stale_and_remaining =
        [&](const std::vector<RuleSpec>& rules,
            std::vector<RuleSpec>& remaining_out) -> common::Result<void> {
        for (const auto& r : rules) {
            if (r.protocol != common::kJumpUpRouteProto) {
                remaining_out.push_back(r);
                continue;
            }
            if (r.fwmark.has_value() &&
                is_protected_fwmark(*r.fwmark, config.preserve_fwmarks)) {
                remaining_out.push_back(r);
                continue;
            }
            const bool in_stale_table =
                (stale_tables.find(r.table_id) != stale_tables.end());
            bool is_stale = in_stale_table;
            bool orphan_rule = false;
            if (!is_stale && r.fwmark.has_value() &&
                stale_marks_for_iface.find(*r.fwmark) !=
                    stale_marks_for_iface.end()) {
                is_stale = true;
            }
            if (r.fwmark.has_value() &&
                is_orphaned_jumpup_mark(*r.fwmark, r.table_id)) {
                is_stale = true;
                orphan_rule = true;
            }
            if (!is_stale && r.table_id == resolved_table) {
                if (r.family == AF_INET && !target_v4_src.has_value()) {
                    is_stale = true;
                }
                if (r.family == AF_INET6 && !target_v6_src.has_value()) {
                    is_stale = true;
                }
                if (r.fwmark.has_value() && *r.fwmark != resolved_mark) {
                    is_stale = true;
                }
                if (r.src.has_value()) {
                    if (r.family == AF_INET && target_v4_src.has_value() &&
                        *r.src != *target_v4_src) {
                        is_stale = true;
                    }
                    if (r.family == AF_INET6 && target_v6_src.has_value() &&
                        *r.src != *target_v6_src) {
                        is_stale = true;
                    }
                }
            }
            // If explicit --priority was requested and differs on matching rule,
            // delete and re-add at requested priority.
            if (!is_stale && config.priority.has_value() &&
                r.table_id == resolved_table && r.fwmark.has_value() &&
                *r.fwmark == resolved_mark &&
                r.priority != config.priority) {
                is_stale = true;
            }

            if (is_stale) {
                const auto del_res = netlink_->send_rule(
                    RTM_DELRULE, NLM_F_REQUEST | NLM_F_ACK, r);
                if (!del_res && del_res.error().err_no != ENOENT &&
                    del_res.error().err_no != ESRCH) {
                    return del_res;
                }
                const bool in_orphan_table =
                    (orphan_tables.find(r.table_id) != orphan_tables.end() &&
                     target_reconciled_tables.find(r.table_id) ==
                         target_reconciled_tables.end() &&
                     live_oif_tables.find(r.table_id) ==
                         live_oif_tables.end());
                if (del_res.has_value() && !orphan_rule && !in_orphan_table) {
                    deleted_live_rules.push_back(r);
                }
            } else {
                remaining_out.push_back(r);
            }
        }
        return common::Result<void>::ok();
    };

    mark_stale_rule_tables(rules_v4_res.value());
    mark_stale_rule_tables(rules_v6_res.value());

    std::vector<RuleSpec> remaining_v4;
    std::vector<RuleSpec> remaining_v6;
    if (const auto r =
            collect_stale_and_remaining(rules_v4_res.value(), remaining_v4);
        !r) {
        rollback_up();
        return common::Result<InterfaceRouteStatus>::err(r.error());
    }
    if (const auto r =
            collect_stale_and_remaining(rules_v6_res.value(), remaining_v6);
        !r) {
        rollback_up();
        return common::Result<InterfaceRouteStatus>::err(r.error());
    }

    // Program routes into resolved_table with kJumpUpRouteProto.
    std::size_t v4_route_count = 0;
    std::size_t v6_route_count = 0;
    const uint16_t route_add_flags =
        NLM_F_REQUEST | NLM_F_ACK | NLM_F_CREATE | NLM_F_REPLACE;

    const auto apply_routes =
        [&](const std::vector<RouteSpec>& target_routes,
            const std::vector<RouteSpec>& active_routes,
            std::size_t& count_out) -> common::Result<void> {
        for (const auto& rt : target_routes) {
            std::optional<RouteSpec> existing;
            for (const auto& cur : active_routes) {
                if (cur.family == rt.family && cur.table_id == rt.table_id &&
                    cur.dst_len == rt.dst_len && cur.dst == rt.dst) {
                    existing = cur;
                    break;
                }
            }
            const auto res =
                netlink_->send_route(RTM_NEWROUTE, route_add_flags, rt);
            if (!res) {
                return res;
            }
            if (existing.has_value()) {
                if (!same_route_spec(*existing, rt)) {
                    replaced_routes.push_back(*existing);
                }
            } else {
                added_routes.push_back(rt);
            }
            ++count_out;
        }
        return common::Result<void>::ok();
    };

    if (const auto r =
            apply_routes(target_v4_routes, active_v4_routes, v4_route_count);
        !r) {
        rollback_up();
        return common::Result<InterfaceRouteStatus>::err(r.error());
    }
    if (const auto r =
            apply_routes(target_v6_routes, active_v6_routes, v6_route_count);
        !r) {
        rollback_up();
        return common::Result<InterfaceRouteStatus>::err(r.error());
    }

    // Program rules for each configured family (fwmark + from <ip>/32 or /128).
    const auto ensure_family_rules =
        [&](int family,
            const CidrAddress& cidr,
            const std::vector<RuleSpec>& existing_rules)
        -> common::Result<std::size_t> {
        std::set<uint32_t> used_prios;
        for (const auto& r : existing_rules) {
            if (r.priority.has_value()) {
                used_prios.insert(*r.priority);
            }
        }

        RuleSpec fw_rule{};
        fw_rule.family = family;
        fw_rule.table_id = resolved_table;
        fw_rule.action = FR_ACT_TO_TBL;
        fw_rule.protocol = common::kJumpUpRouteProto;
        fw_rule.fwmark = resolved_mark;
        fw_rule.fwmask = common::kMarkMask;

        RuleSpec src_rule{};
        src_rule.family = family;
        src_rule.src_len = (family == AF_INET) ? 32 : 128;
        src_rule.table_id = resolved_table;
        src_rule.action = FR_ACT_TO_TBL;
        src_rule.protocol = common::kJumpUpRouteProto;
        src_rule.src = cidr.addr;

        bool has_fw = false;
        bool has_src = false;
        for (const auto& r : existing_rules) {
            if (same_rule_match(r, fw_rule) && r.priority.has_value() &&
                *r.priority < common::kMainRulePriority) {
                has_fw = true;
            }
            if (same_rule_match(r, src_rule) && r.priority.has_value() &&
                *r.priority < common::kMainRulePriority) {
                has_src = true;
            }
        }

        const uint16_t rule_add_flags =
            NLM_F_REQUEST | NLM_F_ACK | NLM_F_CREATE | NLM_F_EXCL;

        if (!has_fw) {
            uint32_t prio = 0;
            if (config.priority.has_value()) {
                prio = *config.priority;
            } else {
                const uint32_t slot =
                    static_cast<uint32_t>(target_link->ifindex) % 5000u;
                const uint32_t pref = common::kFwmarkRulePrioBase + slot;
                const auto free_p = pick_free_priority(
                    pref, common::kFwmarkRulePrioBase,
                    common::kSrcRulePrioBase - 1u, used_prios);
                if (!free_p.has_value()) {
                    return common::Result<std::size_t>::err(
                        ENOSPC, "no free fwmark rule priority available");
                }
                prio = *free_p;
            }
            fw_rule.priority = prio;
            used_prios.insert(prio);

            const auto res =
                netlink_->send_rule(RTM_NEWRULE, rule_add_flags, fw_rule);
            if (!res && res.error().err_no != EEXIST) {
                return common::Result<std::size_t>::err(res.error());
            }
            if (res.has_value()) {
                added_rules.push_back(fw_rule);
            }
        }

        if (!has_src) {
            uint32_t prio = 0;
            if (config.priority.has_value()) {
                const uint32_t p = *config.priority;
                if (p + 1u < common::kMainRulePriority &&
                    used_prios.find(p + 1u) == used_prios.end()) {
                    prio = p + 1u;
                } else if (p > 1u &&
                           used_prios.find(p - 1u) == used_prios.end()) {
                    prio = p - 1u;
                } else {
                    const auto free_p = pick_free_priority(
                        common::kSrcRulePrioBase, 1u,
                        common::kMainRulePriority - 1u, used_prios);
                    if (!free_p.has_value()) {
                        return common::Result<std::size_t>::err(
                            ENOSPC, "no free source rule priority available");
                    }
                    prio = *free_p;
                }
            } else {
                const uint32_t band_size =
                    common::kMainRulePriority - common::kSrcRulePrioBase;
                const uint32_t slot =
                    static_cast<uint32_t>(target_link->ifindex) % band_size;
                const uint32_t pref = common::kSrcRulePrioBase + slot;
                const auto free_p = pick_free_priority(
                    pref, common::kSrcRulePrioBase,
                    common::kMainRulePriority - 1u, used_prios);
                if (!free_p.has_value()) {
                    return common::Result<std::size_t>::err(
                        ENOSPC, "no free source rule priority available");
                }
                prio = *free_p;
            }
            src_rule.priority = prio;
            used_prios.insert(prio);

            const auto res =
                netlink_->send_rule(RTM_NEWRULE, rule_add_flags, src_rule);
            if (!res && res.error().err_no != EEXIST) {
                return common::Result<std::size_t>::err(res.error());
            }
            if (res.has_value()) {
                added_rules.push_back(src_rule);
            }
        }

        return common::Result<std::size_t>::ok(2u);
    };

    std::size_t v4_rule_count = 0;
    std::size_t v6_rule_count = 0;
    if (config.ipv4_cidr.has_value()) {
        const auto rc =
            ensure_family_rules(AF_INET, *config.ipv4_cidr, remaining_v4);
        if (!rc) {
            rollback_up();
            return common::Result<InterfaceRouteStatus>::err(rc.error());
        }
        v4_rule_count = rc.value();
    }
    if (config.ipv6_cidr.has_value()) {
        const auto rc =
            ensure_family_rules(AF_INET6, *config.ipv6_cidr, remaining_v6);
        if (!rc) {
            rollback_up();
            return common::Result<InterfaceRouteStatus>::err(rc.error());
        }
        v6_rule_count = rc.value();
    }

    // Update nftables anti-leak table atomically with (resolved_mark, ifname)
    // while preserving protected extra_bindings / preserve_fwmarks on config.ifname.
    std::erase_if(policy.allowed_bindings, [&](const AllowedBinding& b) {
        return b.ifname == config.ifname &&
               !is_protected_fwmark(b.fwmark, config.preserve_fwmarks);
    });
    std::erase_if(policy.denied_ifaces, [&](const std::string& d) {
        return d == config.ifname;
    });
    auto append_unique_binding = [&](uint32_t fwmark, std::string_view iface) {
        if (fwmark == 0u) {
            return;
        }
        for (const auto& b : policy.allowed_bindings) {
            if (b.fwmark == fwmark && b.ifname == iface) {
                return;
            }
        }
        policy.allowed_bindings.push_back(
            AllowedBinding{fwmark, std::string(iface)});
    };
    append_unique_binding(resolved_mark, config.ifname);
    for (const auto& eb : extra_bindings_) {
        if (eb.ifname == config.ifname) {
            append_unique_binding(eb.fwmark, config.ifname);
        }
    }
    for (const uint32_t pm : config.preserve_fwmarks) {
        append_unique_binding(pm, config.ifname);
    }
    if (config.uid.has_value()) {
        policy.uid = config.uid;
    }

    const auto script_res = build_antileak_apply_script(policy);
    if (!script_res) {
        rollback_up();
        return common::Result<InterfaceRouteStatus>::err(script_res.error());
    }
    const auto apply_res = nftables_->execute_script(script_res.value());
    if (!apply_res) {
        rollback_up();
        return common::Result<InterfaceRouteStatus>::err(apply_res.error());
    }

    InterfaceRouteStatus out{};
    out.ifname = config.ifname;
    out.ifindex = target_link->ifindex;
    out.link_up = target_link->is_up();
    out.table_id = resolved_table;
    out.fwmark = resolved_mark;
    out.rp_filter = 2;
    out.ipv4_rules = v4_rule_count;
    out.ipv6_rules = v6_rule_count;
    out.ipv4_routes = v4_route_count;
    out.ipv6_routes = v6_route_count;
    return common::Result<InterfaceRouteStatus>::ok(std::move(out));
}

common::Result<void> RouteManager::disable(std::string_view ifname) {
    const auto if_valid = common::validate_ifname(ifname);
    if (!if_valid) {
        return if_valid;
    }

    const auto links_res = netlink_->list_links();
    if (!links_res) {
        return common::Result<void>::err(links_res.error());
    }
    const auto rules_v4_res = netlink_->list_rules(AF_INET);
    if (!rules_v4_res) {
        return common::Result<void>::err(rules_v4_res.error());
    }
    const auto rules_v6_res = netlink_->list_rules(AF_INET6);
    if (!rules_v6_res) {
        return common::Result<void>::err(rules_v6_res.error());
    }
    const auto routes_v4_res = netlink_->list_routes(AF_INET);
    if (!routes_v4_res) {
        return common::Result<void>::err(routes_v4_res.error());
    }
    const auto routes_v6_res = netlink_->list_routes(AF_INET6);
    if (!routes_v6_res) {
        return common::Result<void>::err(routes_v6_res.error());
    }

    auto policy_res = load_existing_antileak_policy(*nftables_);
    if (!policy_res) {
        return common::Result<void>::err(policy_res.error());
    }
    AntileakPolicy policy = std::move(policy_res.value());

    int target_ifindex = 0;
    std::set<int> live_ifindices;
    for (const auto& link : links_res.value()) {
        if (link.ifindex > 0) {
            live_ifindices.insert(link.ifindex);
        }
        if (link.ifname == ifname) {
            target_ifindex = link.ifindex;
        }
    }

    std::set<uint32_t> target_marks;
    for (const auto& b : policy.allowed_bindings) {
        if (b.ifname == ifname && !is_protected_fwmark(b.fwmark, {})) {
            target_marks.insert(b.fwmark);
        }
    }
    if (target_ifindex > 0) {
        if (const auto mk = common::mark_for_ifindex(target_ifindex); mk) {
            target_marks.insert(mk.value());
        }
    }

    std::set<common::RouteTableId> target_tables;
    std::set<common::RouteTableId> other_active_tables;

    const auto scan_and_del_routes =
        [&](const std::vector<RouteSpec>& routes) -> common::Result<void> {
        for (const auto& rt : routes) {
            if (rt.protocol != common::kJumpUpRouteProto) {
                continue;
            }
            if (target_ifindex > 0 &&
                rt.oif_index == static_cast<uint32_t>(target_ifindex)) {
                target_tables.insert(rt.table_id);
                const auto del_res = netlink_->send_route(
                    RTM_DELROUTE, NLM_F_REQUEST | NLM_F_ACK, rt);
                if (!del_res && del_res.error().err_no != ENOENT &&
                    del_res.error().err_no != ESRCH) {
                    return del_res;
                }
            } else if (rt.oif_index != 0u &&
                       live_ifindices.find(static_cast<int>(rt.oif_index)) !=
                           live_ifindices.end()) {
                other_active_tables.insert(rt.table_id);
            }
        }
        return common::Result<void>::ok();
    };

    if (const auto r = scan_and_del_routes(routes_v4_res.value()); !r) {
        return r;
    }
    if (const auto r = scan_and_del_routes(routes_v6_res.value()); !r) {
        return r;
    }

    // If the interface was already deleted (target_ifindex == 0), recover its
    // table IDs from fwmark rules matching target_marks so associated `from`
    // rules (and any stale dead-oif routes) are cleaned up too.
    const auto collect_tables_from_rules =
        [&](const std::vector<RuleSpec>& rules) {
            for (const auto& rule : rules) {
                if (rule.protocol != common::kJumpUpRouteProto) {
                    continue;
                }
                if (rule.fwmark.has_value() &&
                    is_protected_fwmark(*rule.fwmark, {})) {
                    continue;
                }
                if (rule.fwmark.has_value() &&
                    target_marks.find(*rule.fwmark) != target_marks.end() &&
                    other_active_tables.find(rule.table_id) ==
                        other_active_tables.end()) {
                    target_tables.insert(rule.table_id);
                }
            }
        };
    collect_tables_from_rules(rules_v4_res.value());
    collect_tables_from_rules(rules_v6_res.value());

    if (target_ifindex == 0 && !target_tables.empty()) {
        const auto del_dead_table_routes =
            [&](const std::vector<RouteSpec>& routes) -> common::Result<void> {
            for (const auto& rt : routes) {
                if (rt.protocol != common::kJumpUpRouteProto) {
                    continue;
                }
                if (target_tables.find(rt.table_id) != target_tables.end() &&
                    other_active_tables.find(rt.table_id) ==
                        other_active_tables.end() &&
                    (rt.oif_index == 0u ||
                     live_ifindices.find(static_cast<int>(rt.oif_index)) ==
                         live_ifindices.end())) {
                    const auto del_res = netlink_->send_route(
                        RTM_DELROUTE, NLM_F_REQUEST | NLM_F_ACK, rt);
                    if (!del_res && del_res.error().err_no != ENOENT &&
                        del_res.error().err_no != ESRCH) {
                        return del_res;
                    }
                }
            }
            return common::Result<void>::ok();
        };
        if (const auto r = del_dead_table_routes(routes_v4_res.value()); !r) {
            return r;
        }
        if (const auto r = del_dead_table_routes(routes_v6_res.value()); !r) {
            return r;
        }
    }

    const auto del_matching_rules =
        [&](const std::vector<RuleSpec>& rules) -> common::Result<void> {
        for (const auto& rule : rules) {
            if (rule.protocol != common::kJumpUpRouteProto) {
                continue;
            }
            if (rule.fwmark.has_value() &&
                is_protected_fwmark(*rule.fwmark, {})) {
                continue;
            }
            const bool match_mark =
                rule.fwmark.has_value() &&
                target_marks.find(*rule.fwmark) != target_marks.end();
            const bool match_table =
                target_tables.find(rule.table_id) != target_tables.end() &&
                other_active_tables.find(rule.table_id) ==
                    other_active_tables.end();
            if (match_mark || match_table) {
                const auto del_res = netlink_->send_rule(
                    RTM_DELRULE, NLM_F_REQUEST | NLM_F_ACK, rule);
                if (!del_res && del_res.error().err_no != ENOENT &&
                    del_res.error().err_no != ESRCH) {
                    return del_res;
                }
            }
        }
        return common::Result<void>::ok();
    };

    if (const auto r = del_matching_rules(rules_v4_res.value()); !r) {
        return r;
    }
    if (const auto r = del_matching_rules(rules_v6_res.value()); !r) {
        return r;
    }

    // Remove iface from allowed_marks, drop any cross_saddr_guard on iface,
    // and add explicit oifname drop.
    std::erase_if(policy.allowed_bindings, [&](const AllowedBinding& b) {
        return b.ifname == ifname;
    });
    std::erase_if(policy.cross_saddr_guards,
                  [&](const CrossIfaceSourceGuard& g) {
                      return g.oifname == ifname;
                  });
    if (std::find(policy.denied_ifaces.begin(), policy.denied_ifaces.end(),
                  ifname) == policy.denied_ifaces.end()) {
        policy.denied_ifaces.emplace_back(ifname);
    }

    const auto script_res = build_antileak_apply_script(policy);
    if (!script_res) {
        return common::Result<void>::err(script_res.error());
    }
    const auto exec_res = nftables_->execute_script(script_res.value());
    if (!exec_res) {
        return exec_res;
    }
    std::erase_if(extra_bindings_, [&](const AllowedBinding& b) {
        return b.ifname == ifname;
    });
    return common::Result<void>::ok();
}

common::Result<AntileakPolicy> RouteManager::sync_antileak(
    const SyncAntileakRequest& request) {
    for (const auto& iface : request.allow_ifaces) {
        if (const auto v = common::validate_ifname(iface); !v) {
            return common::Result<AntileakPolicy>::err(v.error());
        }
    }
    for (const auto& iface : request.deny_ifaces) {
        if (const auto v = common::validate_ifname(iface); !v) {
            return common::Result<AntileakPolicy>::err(v.error());
        }
    }

    std::set<std::string> deny_set(request.deny_ifaces.begin(),
                                   request.deny_ifaces.end());
    for (const auto& allow : request.allow_ifaces) {
        if (deny_set.find(allow) != deny_set.end()) {
            return common::Result<AntileakPolicy>::err(
                EINVAL, "interface cannot be both allowed and denied: " + allow);
        }
    }
    std::vector<AllowedBinding> next_extra;
    std::set<std::pair<uint32_t, std::string>> seen_extra;
    for (const auto& eb : request.extra_bindings) {
        if (eb.fwmark == 0u) {
            return common::Result<AntileakPolicy>::err(
                EINVAL, "extra_binding fwmark must be non-zero");
        }
        if (const auto v = common::validate_ifname(eb.ifname); !v) {
            return common::Result<AntileakPolicy>::err(v.error());
        }
        if (deny_set.find(eb.ifname) != deny_set.end()) {
            return common::Result<AntileakPolicy>::err(
                EINVAL,
                "interface cannot be both allowed and denied: " + eb.ifname);
        }
        if (seen_extra.emplace(eb.fwmark, eb.ifname).second) {
            next_extra.push_back(eb);
        }
    }

    const auto links_res = netlink_->list_links();
    if (!links_res) {
        return common::Result<AntileakPolicy>::err(links_res.error());
    }
    const auto rules_v4_res = netlink_->list_rules(AF_INET);
    if (!rules_v4_res) {
        return common::Result<AntileakPolicy>::err(rules_v4_res.error());
    }
    const auto rules_v6_res = netlink_->list_rules(AF_INET6);
    if (!rules_v6_res) {
        return common::Result<AntileakPolicy>::err(rules_v6_res.error());
    }
    const auto routes_v4_res = netlink_->list_routes(AF_INET);
    if (!routes_v4_res) {
        return common::Result<AntileakPolicy>::err(routes_v4_res.error());
    }
    const auto routes_v6_res = netlink_->list_routes(AF_INET6);
    if (!routes_v6_res) {
        return common::Result<AntileakPolicy>::err(routes_v6_res.error());
    }
    const auto prev_policy_res = load_existing_antileak_policy(*nftables_);
    if (!prev_policy_res) {
        return common::Result<AntileakPolicy>::err(prev_policy_res.error());
    }

    std::map<std::string, int, std::less<>> ifname_to_idx;
    for (const auto& link : links_res.value()) {
        if (link.ifindex > 0 && !link.ifname.empty()) {
            ifname_to_idx[link.ifname] = link.ifindex;
        }
    }

    std::set<uint32_t> extra_marks;
    for (const auto& eb : next_extra) {
        extra_marks.insert(eb.fwmark);
    }
    for (const auto& eb : extra_bindings_) {
        extra_marks.insert(eb.fwmark);
    }

    // Build table_id -> fwmark from active protocol-208 rules.
    std::map<common::RouteTableId, uint32_t> table_to_mark;
    const auto collect_marks = [&](const std::vector<RuleSpec>& rules) {
        for (const auto& rule : rules) {
            if (rule.protocol == common::kJumpUpRouteProto &&
                rule.fwmark.has_value() &&
                extra_marks.find(*rule.fwmark) == extra_marks.end()) {
                table_to_mark[rule.table_id] = *rule.fwmark;
            }
        }
    };
    collect_marks(rules_v4_res.value());
    collect_marks(rules_v6_res.value());

    // Build ifindex -> fwmark from active protocol-208 routes + rules.
    std::map<int, uint32_t> idx_to_mark;
    const auto map_routes = [&](const std::vector<RouteSpec>& routes) {
        for (const auto& rt : routes) {
            if (rt.protocol == common::kJumpUpRouteProto &&
                rt.oif_index > 0) {
                const auto it = table_to_mark.find(rt.table_id);
                if (it != table_to_mark.end()) {
                    idx_to_mark[static_cast<int>(rt.oif_index)] = it->second;
                }
            }
        }
    };
    map_routes(routes_v4_res.value());
    map_routes(routes_v6_res.value());

    std::map<std::string, uint32_t, std::less<>> prev_nft_marks;
    for (const auto& b : prev_policy_res.value().allowed_bindings) {
        if (extra_marks.find(b.fwmark) == extra_marks.end()) {
            prev_nft_marks[b.ifname] = b.fwmark;
        }
    }

    AntileakPolicy policy{};
    policy.uid = request.uid;
    policy.strict_unmarked = request.strict_unmarked;
    policy.block_dns_leaks = request.block_dns_leaks;
    policy.denied_ifaces = request.deny_ifaces;

    std::set<std::string> seen_allow;
    for (const auto& iface : request.allow_ifaces) {
        if (!seen_allow.insert(iface).second) {
            continue;
        }
        std::optional<uint32_t> mark;
        const auto idx_it = ifname_to_idx.find(iface);
        if (idx_it != ifname_to_idx.end()) {
            const auto mk_it = idx_to_mark.find(idx_it->second);
            if (mk_it != idx_to_mark.end()) {
                mark = mk_it->second;
            } else {
                const auto def_mk = common::mark_for_ifindex(idx_it->second);
                if (!def_mk) {
                    return common::Result<AntileakPolicy>::err(def_mk.error());
                }
                mark = def_mk.value();
            }
        } else {
            const auto nft_it = prev_nft_marks.find(iface);
            if (nft_it != prev_nft_marks.end()) {
                mark = nft_it->second;
            }
        }

        if (!mark.has_value()) {
            return common::Result<AntileakPolicy>::err(
                ENODEV, "cannot resolve fwmark for unknown allowed interface: " +
                            iface);
        }
        policy.allowed_bindings.push_back(AllowedBinding{*mark, iface});
    }

    std::set<std::pair<uint32_t, std::string>> seen_pairs;
    for (const auto& b : policy.allowed_bindings) {
        seen_pairs.emplace(b.fwmark, b.ifname);
    }
    for (const auto& eb : next_extra) {
        if (seen_pairs.emplace(eb.fwmark, eb.ifname).second) {
            policy.allowed_bindings.push_back(eb);
        }
    }

    if (!policy.strict_unmarked) {
        const auto iface_addrs = netlink_->list_interface_addrs();
        if (!iface_addrs.empty()) {
            std::map<std::string, std::set<std::string>> v4_by_iface;
            std::map<std::string, std::set<std::string>> v6_by_iface;
            for (const auto& entry : iface_addrs) {
                if (entry.ifname.empty() || entry.ifname == "lo") {
                    continue;
                }
                v4_by_iface[entry.ifname].insert(entry.ipv4_addrs.begin(),
                                                 entry.ipv4_addrs.end());
                v6_by_iface[entry.ifname].insert(entry.ipv6_addrs.begin(),
                                                 entry.ipv6_addrs.end());
            }

            std::set<std::string> policy_ifaces;
            for (const auto& d : policy.denied_ifaces) {
                policy_ifaces.insert(d);
            }
            for (const auto& b : policy.allowed_bindings) {
                policy_ifaces.insert(b.ifname);
            }

            for (const auto& target_oif : policy_ifaces) {
                if (target_oif.empty() || target_oif == "lo") {
                    continue;
                }
                std::set<std::string> foreign_v4;
                std::set<std::string> foreign_v6;
                const auto own_v4_it = v4_by_iface.find(target_oif);
                const auto own_v6_it = v6_by_iface.find(target_oif);
                for (const auto& src_iface : policy_ifaces) {
                    if (src_iface == target_oif) {
                        continue;
                    }
                    if (const auto it = v4_by_iface.find(src_iface);
                        it != v4_by_iface.end()) {
                        for (const auto& ip : it->second) {
                            if (own_v4_it == v4_by_iface.end() ||
                                own_v4_it->second.find(ip) ==
                                    own_v4_it->second.end()) {
                                foreign_v4.insert(ip);
                            }
                        }
                    }
                    if (const auto it = v6_by_iface.find(src_iface);
                        it != v6_by_iface.end()) {
                        for (const auto& ip : it->second) {
                            if (own_v6_it == v6_by_iface.end() ||
                                own_v6_it->second.find(ip) ==
                                    own_v6_it->second.end()) {
                                foreign_v6.insert(ip);
                            }
                        }
                    }
                }
                if (!foreign_v4.empty() || !foreign_v6.empty()) {
                    CrossIfaceSourceGuard guard{};
                    guard.oifname = target_oif;
                    guard.ipv4_saddrs.assign(foreign_v4.begin(),
                                             foreign_v4.end());
                    guard.ipv6_saddrs.assign(foreign_v6.begin(),
                                             foreign_v6.end());
                    policy.cross_saddr_guards.push_back(std::move(guard));
                }
            }
        }
    }

    const auto script_res = build_antileak_apply_script(policy);
    if (!script_res) {
        return common::Result<AntileakPolicy>::err(script_res.error());
    }
    const auto exec_res = nftables_->execute_script(script_res.value());
    if (!exec_res) {
        return common::Result<AntileakPolicy>::err(exec_res.error());
    }
    extra_bindings_ = std::move(next_extra);
    return common::Result<AntileakPolicy>::ok(std::move(policy));
}

common::Result<void> RouteManager::teardown() {
    extra_bindings_.clear();
    std::optional<common::Error> first_err;
    auto record_error = [&](const common::Error& err) {
        if (!first_err.has_value()) {
            first_err = err;
        }
    };

    const auto rules_v4_res = netlink_->list_rules(AF_INET);
    if (!rules_v4_res) {
        record_error(rules_v4_res.error());
    }
    const auto rules_v6_res = netlink_->list_rules(AF_INET6);
    if (!rules_v6_res && rules_v6_res.error().err_no != EAFNOSUPPORT) {
        record_error(rules_v6_res.error());
    }
    const auto routes_v4_res = netlink_->list_routes(AF_INET);
    if (!routes_v4_res) {
        record_error(routes_v4_res.error());
    }
    const auto routes_v6_res = netlink_->list_routes(AF_INET6);
    if (!routes_v6_res && routes_v6_res.error().err_no != EAFNOSUPPORT) {
        record_error(routes_v6_res.error());
    }

    const auto del_proto_rules = [&](const std::vector<RuleSpec>& rules) {
        for (const auto& rule : rules) {
            if (rule.protocol != common::kJumpUpRouteProto) {
                continue;
            }
            const auto del_res = netlink_->send_rule(
                RTM_DELRULE, NLM_F_REQUEST | NLM_F_ACK, rule);
            if (!del_res && del_res.error().err_no != ENOENT &&
                del_res.error().err_no != ESRCH) {
                record_error(del_res.error());
            }
        }
    };

    const auto del_proto_routes = [&](const std::vector<RouteSpec>& routes) {
        for (const auto& rt : routes) {
            if (rt.protocol != common::kJumpUpRouteProto) {
                continue;
            }
            const auto del_res = netlink_->send_route(
                RTM_DELROUTE, NLM_F_REQUEST | NLM_F_ACK, rt);
            if (!del_res && del_res.error().err_no != ENOENT &&
                del_res.error().err_no != ESRCH) {
                record_error(del_res.error());
            }
        }
    };

    if (rules_v4_res) {
        del_proto_rules(rules_v4_res.value());
    }
    if (rules_v6_res) {
        del_proto_rules(rules_v6_res.value());
    }
    if (routes_v4_res) {
        del_proto_routes(routes_v4_res.value());
    }
    if (routes_v6_res) {
        del_proto_routes(routes_v6_res.value());
    }

    const auto nft_res =
        nftables_->execute_script(build_antileak_teardown_script());
    if (!nft_res) {
        record_error(nft_res.error());
    }

    if (first_err.has_value()) {
        return common::Result<void>::err(*first_err);
    }
    return common::Result<void>::ok();
}

common::Result<RouteSystemStatus> RouteManager::status() {
    const auto links_res = netlink_->list_links();
    if (!links_res) {
        return common::Result<RouteSystemStatus>::err(links_res.error());
    }
    const auto rules_v4_res = netlink_->list_rules(AF_INET);
    if (!rules_v4_res) {
        return common::Result<RouteSystemStatus>::err(rules_v4_res.error());
    }
    const auto rules_v6_res = netlink_->list_rules(AF_INET6);
    if (!rules_v6_res && rules_v6_res.error().err_no != EAFNOSUPPORT) {
        return common::Result<RouteSystemStatus>::err(rules_v6_res.error());
    }
    const auto routes_v4_res = netlink_->list_routes(AF_INET);
    if (!routes_v4_res) {
        return common::Result<RouteSystemStatus>::err(routes_v4_res.error());
    }
    const auto routes_v6_res = netlink_->list_routes(AF_INET6);
    if (!routes_v6_res && routes_v6_res.error().err_no != EAFNOSUPPORT) {
        return common::Result<RouteSystemStatus>::err(routes_v6_res.error());
    }
    const std::vector<RuleSpec> empty_rules_v6{};
    const std::vector<RouteSpec> empty_routes_v6{};
    const auto& rules_v6 = rules_v6_res ? rules_v6_res.value() : empty_rules_v6;
    const auto& routes_v6 =
        routes_v6_res ? routes_v6_res.value() : empty_routes_v6;

    RouteSystemStatus st{};
    st.route_protocol = common::kJumpUpRouteProto;

    const auto all_rpf = sysctl_->read_int(common::rp_filter_all_sysctl_path());
    if (all_rpf) {
        st.all_rp_filter = all_rpf.value();
        if (all_rpf.value() == 1) {
            st.rp_filter_conflict = true;
            st.warnings.push_back(
                "net.ipv4.conf.all.rp_filter is 1 (strict); overrides "
                "per-interface rp_filter=2");
        }
    }

    const auto nft_json = nftables_->list_antileak_json();
    if (!nft_json) {
        return common::Result<RouteSystemStatus>::err(nft_json.error());
    }
    if (nft_json.value().has_value()) {
        const auto parsed = parse_antileak_json(*nft_json.value());
        if (parsed && parsed.value().table_present) {
            st.antileak_active = parsed.value().has_output_hook;
            st.antileak_policy = parsed.value().policy;
            if (!parsed.value().has_output_hook) {
                st.warnings.push_back(
                    "table inet jumpup_antileak exists without output hook");
            }
        }
    }

    std::map<int, LinkInfo> idx_to_link;
    std::map<std::string, int, std::less<>> name_to_idx;
    for (const auto& link : links_res.value()) {
        idx_to_link[link.ifindex] = link;
        if (!link.ifname.empty()) {
            name_to_idx[link.ifname] = link.ifindex;
        }
    }

    std::map<int, InterfaceRouteStatus> iface_map;
    auto ensure_entry = [&](int ifindex,
                            const std::string& name) -> InterfaceRouteStatus& {
        auto& entry = iface_map[ifindex];
        if (entry.ifindex == 0) {
            entry.ifindex = ifindex;
            entry.ifname = name;
            const auto link_it = idx_to_link.find(ifindex);
            if (link_it != idx_to_link.end()) {
                entry.link_up = link_it->second.is_up();
                if (entry.ifname.empty()) {
                    entry.ifname = link_it->second.ifname;
                }
            }
            if (!entry.ifname.empty()) {
                if (const auto rpf_p =
                        common::rp_filter_sysctl_path(entry.ifname);
                    rpf_p) {
                    if (const auto rpf = sysctl_->read_int(rpf_p.value()); rpf) {
                        entry.rp_filter = rpf.value();
                    }
                }
            }
        }
        return entry;
    };

    std::map<common::RouteTableId, int> table_to_ifindex;
    for (const auto& rt : routes_v4_res.value()) {
        if (rt.protocol != common::kJumpUpRouteProto || rt.oif_index == 0) {
            continue;
        }
        const int idx = static_cast<int>(rt.oif_index);
        const auto link_it = idx_to_link.find(idx);
        const std::string name =
            (link_it != idx_to_link.end()) ? link_it->second.ifname : "";
        auto& entry = ensure_entry(idx, name);
        entry.table_id = rt.table_id;
        ++entry.ipv4_routes;
        table_to_ifindex[rt.table_id] = idx;
    }
    for (const auto& rt : routes_v6) {
        if (rt.protocol != common::kJumpUpRouteProto || rt.oif_index == 0) {
            continue;
        }
        const int idx = static_cast<int>(rt.oif_index);
        const auto link_it = idx_to_link.find(idx);
        const std::string name =
            (link_it != idx_to_link.end()) ? link_it->second.ifname : "";
        auto& entry = ensure_entry(idx, name);
        entry.table_id = rt.table_id;
        ++entry.ipv6_routes;
        table_to_ifindex[rt.table_id] = idx;
    }

    std::set<uint32_t> extra_marks;
    for (const auto& eb : extra_bindings_) {
        extra_marks.insert(eb.fwmark);
    }

    for (const auto& rule : rules_v4_res.value()) {
        if (rule.protocol != common::kJumpUpRouteProto) {
            continue;
        }
        const auto it = table_to_ifindex.find(rule.table_id);
        if (it != table_to_ifindex.end()) {
            auto& entry = iface_map[it->second];
            ++entry.ipv4_rules;
            if (rule.fwmark.has_value() &&
                extra_marks.find(*rule.fwmark) == extra_marks.end() &&
                entry.fwmark == 0u) {
                entry.fwmark = *rule.fwmark;
            }
        }
    }
    for (const auto& rule : rules_v6) {
        if (rule.protocol != common::kJumpUpRouteProto) {
            continue;
        }
        const auto it = table_to_ifindex.find(rule.table_id);
        if (it != table_to_ifindex.end()) {
            auto& entry = iface_map[it->second];
            ++entry.ipv6_rules;
            if (rule.fwmark.has_value() &&
                extra_marks.find(*rule.fwmark) == extra_marks.end() &&
                entry.fwmark == 0u) {
                entry.fwmark = *rule.fwmark;
            }
        }
    }

    for (const auto& b : st.antileak_policy.allowed_bindings) {
        const auto name_it = name_to_idx.find(b.ifname);
        if (name_it != name_to_idx.end()) {
            auto& entry = ensure_entry(name_it->second, b.ifname);
            if (entry.fwmark == 0u &&
                extra_marks.find(b.fwmark) == extra_marks.end()) {
                entry.fwmark = b.fwmark;
            }
        }
    }

    for (auto& [idx, entry] : iface_map) {
        (void)idx;
        st.interfaces.push_back(std::move(entry));
    }

    return common::Result<RouteSystemStatus>::ok(std::move(st));
}

std::string format_status_json(const RouteSystemStatus& status) {
    std::ostringstream oss;
    oss << "{";
    oss << "\"protocol\":" << static_cast<unsigned int>(status.route_protocol)
        << ",";
    oss << "\"all_rp_filter\":";
    if (status.all_rp_filter.has_value()) {
        oss << *status.all_rp_filter;
    } else {
        oss << "null";
    }
    oss << ",";
    oss << "\"rp_filter_conflict\":"
        << (status.rp_filter_conflict ? "true" : "false") << ",";
    oss << "\"warnings\":[";
    for (std::size_t i = 0; i < status.warnings.size(); ++i) {
        if (i > 0) {
            oss << ",";
        }
        oss << "\"" << json_escape(status.warnings[i]) << "\"";
    }
    oss << "],";
    oss << "\"interfaces\":[";
    for (std::size_t i = 0; i < status.interfaces.size(); ++i) {
        if (i > 0) {
            oss << ",";
        }
        const auto& iface = status.interfaces[i];
        oss << "{";
        oss << "\"ifname\":\"" << json_escape(iface.ifname) << "\",";
        oss << "\"ifindex\":" << iface.ifindex << ",";
        oss << "\"up\":" << (iface.link_up ? "true" : "false") << ",";
        oss << "\"table_id\":" << iface.table_id << ",";
        oss << "\"fwmark\":\"" << format_hex_u32(iface.fwmark) << "\",";
        oss << "\"rp_filter\":";
        if (iface.rp_filter.has_value()) {
            oss << *iface.rp_filter;
        } else {
            oss << "null";
        }
        oss << ",";
        oss << "\"ipv4_rules\":" << iface.ipv4_rules << ",";
        oss << "\"ipv6_rules\":" << iface.ipv6_rules << ",";
        oss << "\"ipv4_routes\":" << iface.ipv4_routes << ",";
        oss << "\"ipv6_routes\":" << iface.ipv6_routes;
        oss << "}";
    }
    oss << "],";
    oss << "\"antileak\":{";
    oss << "\"active\":" << (status.antileak_active ? "true" : "false") << ",";
    oss << "\"strict_unmarked\":"
        << (status.antileak_policy.strict_unmarked ? "true" : "false") << ",";
    oss << "\"block_dns_leaks\":"
        << (status.antileak_policy.block_dns_leaks ? "true" : "false") << ",";
    oss << "\"uid\":";
    if (status.antileak_policy.uid.has_value()) {
        oss << *status.antileak_policy.uid;
    } else {
        oss << "null";
    }
    oss << ",";
    oss << "\"allowed\":[";
    for (std::size_t i = 0; i < status.antileak_policy.allowed_bindings.size();
         ++i) {
        if (i > 0) {
            oss << ",";
        }
        const auto& b = status.antileak_policy.allowed_bindings[i];
        oss << "{\"fwmark\":\"" << format_hex_u32(b.fwmark)
            << "\",\"ifname\":\"" << json_escape(b.ifname) << "\"}";
    }
    oss << "],";
    oss << "\"denied\":[";
    for (std::size_t i = 0; i < status.antileak_policy.denied_ifaces.size();
         ++i) {
        if (i > 0) {
            oss << ",";
        }
        oss << "\"" << json_escape(status.antileak_policy.denied_ifaces[i])
            << "\"";
    }
    oss << "]";
    oss << "}";
    oss << "}";
    return oss.str();
}

std::string format_status_text(const RouteSystemStatus& status) {
    std::ostringstream oss;
    oss << "JumpUp Route Status (protocol="
        << static_cast<unsigned int>(status.route_protocol) << ")\n";
    if (status.all_rp_filter.has_value()) {
        oss << "net.ipv4.conf.all.rp_filter = " << *status.all_rp_filter
            << "\n";
    }
    for (const auto& w : status.warnings) {
        oss << "WARNING: " << w << "\n";
    }
    for (const auto& iface : status.interfaces) {
        oss << "  " << iface.ifname << " (ifindex=" << iface.ifindex
            << ", up=" << (iface.link_up ? "yes" : "no")
            << ", table=" << iface.table_id
            << ", fwmark=" << format_hex_u32(iface.fwmark) << ", rp_filter="
            << (iface.rp_filter.has_value() ? std::to_string(*iface.rp_filter)
                                            : "unknown")
            << ", rules_v4=" << iface.ipv4_rules
            << ", rules_v6=" << iface.ipv6_rules << ")\n";
    }
    oss << "Antileak table inet " << kAntileakTableName << ": "
        << (status.antileak_active ? "active" : "inactive") << "\n";
    return oss.str();
}

std::string format_up_json(const InterfaceRouteStatus& iface,
                           const std::vector<std::string>& warnings) {
    std::ostringstream oss;
    oss << "{";
    oss << "\"status\":\"ok\",";
    oss << "\"ifname\":\"" << json_escape(iface.ifname) << "\",";
    oss << "\"ifindex\":" << iface.ifindex << ",";
    oss << "\"table_id\":" << iface.table_id << ",";
    oss << "\"fwmark\":\"" << format_hex_u32(iface.fwmark) << "\",";
    oss << "\"rp_filter\":" << iface.rp_filter.value_or(0) << ",";
    oss << "\"warnings\":[";
    for (std::size_t i = 0; i < warnings.size(); ++i) {
        if (i > 0) {
            oss << ",";
        }
        oss << "\"" << json_escape(warnings[i]) << "\"";
    }
    oss << "]}";
    return oss.str();
}

std::string format_antileak_json(const AntileakPolicy& policy) {
    std::ostringstream oss;
    oss << "{\"status\":\"ok\",\"strict_unmarked\":"
        << (policy.strict_unmarked ? "true" : "false")
        << ",\"block_dns_leaks\":"
        << (policy.block_dns_leaks ? "true" : "false") << ",\"uid\":";
    if (policy.uid.has_value()) {
        oss << *policy.uid;
    } else {
        oss << "null";
    }
    oss << ",\"allowed\":[";
    for (std::size_t i = 0; i < policy.allowed_bindings.size(); ++i) {
        if (i > 0) {
            oss << ",";
        }
        oss << "{\"fwmark\":\""
            << format_hex_u32(policy.allowed_bindings[i].fwmark)
            << "\",\"ifname\":\""
            << json_escape(policy.allowed_bindings[i].ifname) << "\"}";
    }
    oss << "],\"denied\":[";
    for (std::size_t i = 0; i < policy.denied_ifaces.size(); ++i) {
        if (i > 0) {
            oss << ",";
        }
        oss << "\"" << json_escape(policy.denied_ifaces[i]) << "\"";
    }
    oss << "]}";
    return oss.str();
}

}  // namespace jumpup::route
