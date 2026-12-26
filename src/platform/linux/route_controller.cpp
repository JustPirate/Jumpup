#include "linux_internal.hpp"

#include "jumpup/route/route_manager.hpp"

#include <cerrno>
#include <net/if.h>
#include <string>
#include <sys/socket.h>
#include <utility>
#include <vector>

namespace jumpup::platform::detail {

namespace {

WanRouteStatus map_route_status(const route::InterfaceRouteStatus& src) {
    WanRouteStatus out{};
    out.native_id = src.ifname;
    out.ifindex = src.ifindex > 0 ? static_cast<uint32_t>(src.ifindex) : 0u;
    out.active = true;
    out.link_up = src.link_up;
    out.fwmark = src.fwmark;
    out.table_id = src.table_id;
    out.rp_filter = src.rp_filter;
    out.ipv4_rules = src.ipv4_rules;
    out.ipv6_rules = src.ipv6_rules;
    out.ipv4_routes = src.ipv4_routes;
    out.ipv6_routes = src.ipv6_routes;
    return out;
}

AntileakPolicy map_antileak_policy(const route::AntileakPolicy& src) {
    AntileakPolicy out{};
    out.uid = src.uid;
    out.strict_unmarked = src.strict_unmarked;
    out.block_dns_leaks = src.block_dns_leaks;
    out.allowed_wans.reserve(src.allowed_bindings.size());
    for (const auto& b : src.allowed_bindings) {
        AllowedWanBinding wb{};
        wb.native_id = b.ifname;
        wb.display_name = b.ifname;
        wb.fwmark = b.fwmark;
        out.allowed_wans.push_back(std::move(wb));
    }
    out.denied_native_ids = src.denied_ifaces;
    return out;
}

class LinuxRouteController final : public IRouteController {
public:
    explicit LinuxRouteController(std::shared_ptr<route::RouteManager> manager)
        : manager_(std::move(manager)) {}

    common::Result<WanRouteStatus> apply_wan_route(
        const WanRouteSpec& spec,
        std::vector<std::string>* warnings) override {
        if (!manager_) {
            return common::Result<WanRouteStatus>::err(
                EINVAL, "RouteManager instance is null");
        }
        const auto valid =
            validate_native_id(spec.native_id, PlatformOs::Linux);
        if (!valid) {
            return common::Result<WanRouteStatus>::err(valid.error());
        }

        route::WanRouteConfig cfg{};
        cfg.ifname = spec.native_id;
        cfg.table_id = spec.table_id;
        cfg.fwmark = spec.fwmark;
        cfg.priority = spec.priority;
        cfg.uid = spec.uid;
        cfg.preserve_fwmarks = spec.preserve_fwmarks;

        if (spec.ipv4_cidr.has_value()) {
            const std::string cidr_text =
                spec.ipv4_cidr->address + "/" +
                std::to_string(spec.ipv4_cidr->prefix_len);
            const auto parsed = route::parse_cidr(cidr_text, AF_INET);
            if (!parsed) {
                return common::Result<WanRouteStatus>::err(parsed.error());
            }
            cfg.ipv4_cidr = parsed.value();
        }
        if (spec.gateway_v4.has_value()) {
            const auto parsed = route::parse_ip(*spec.gateway_v4, AF_INET);
            if (!parsed) {
                return common::Result<WanRouteStatus>::err(parsed.error());
            }
            cfg.ipv4_gateway = parsed.value();
        }
        if (spec.ipv6_cidr.has_value()) {
            const std::string cidr_text =
                spec.ipv6_cidr->address + "/" +
                std::to_string(spec.ipv6_cidr->prefix_len);
            const auto parsed = route::parse_cidr(cidr_text, AF_INET6);
            if (!parsed) {
                return common::Result<WanRouteStatus>::err(parsed.error());
            }
            cfg.ipv6_cidr = parsed.value();
        }
        if (spec.gateway_v6.has_value()) {
            const auto parsed = route::parse_ip(*spec.gateway_v6, AF_INET6);
            if (!parsed) {
                return common::Result<WanRouteStatus>::err(parsed.error());
            }
            cfg.ipv6_gateway = parsed.value();
        }

        const auto res = manager_->up(cfg, warnings);
        if (!res) {
            return common::Result<WanRouteStatus>::err(res.error());
        }
        return common::Result<WanRouteStatus>::ok(map_route_status(res.value()));
    }

    common::Result<void> remove_wan_route(std::string_view iface_native_id,
                                          uint32_t ifindex) override {
        if (!manager_) {
            return common::Result<void>::err(EINVAL,
                                             "RouteManager instance is null");
        }
        std::string ifname;
        if (!iface_native_id.empty()) {
            const auto valid =
                validate_native_id(iface_native_id, PlatformOs::Linux);
            if (!valid) {
                return valid;
            }
            ifname = std::string(iface_native_id);
        } else if (ifindex > 0u) {
            char buf[IF_NAMESIZE]{};
            if (::if_indextoname(ifindex, buf) == nullptr) {
                return common::Result<void>::err(
                    ENODEV, "if_indextoname failed for ifindex");
            }
            ifname = buf;
        } else {
            return common::Result<void>::err(
                EINVAL, "either iface_native_id or ifindex must be specified");
        }
        return manager_->disable(ifname);
    }

    common::Result<void> teardown() override {
        if (!manager_) {
            return common::Result<void>::err(EINVAL,
                                             "RouteManager instance is null");
        }
        return manager_->teardown();
    }

    common::Result<std::vector<WanRouteStatus>> status() override {
        if (!manager_) {
            return common::Result<std::vector<WanRouteStatus>>::err(
                EINVAL, "RouteManager instance is null");
        }
        const auto res = manager_->status();
        if (!res) {
            return common::Result<std::vector<WanRouteStatus>>::err(
                res.error());
        }
        std::vector<WanRouteStatus> out;
        out.reserve(res.value().interfaces.size());
        for (const auto& iface : res.value().interfaces) {
            WanRouteStatus st = map_route_status(iface);
            st.warnings = res.value().warnings;
            out.push_back(std::move(st));
        }
        return common::Result<std::vector<WanRouteStatus>>::ok(std::move(out));
    }

private:
    std::shared_ptr<route::RouteManager> manager_;
};

class LinuxAntiLeakController final : public IAntiLeakController {
public:
    explicit LinuxAntiLeakController(
        std::shared_ptr<route::RouteManager> manager)
        : manager_(std::move(manager)) {}

    common::Result<AntileakStatus> sync_antileak(
        const AntileakPolicy& policy) override {
        if (!manager_) {
            return common::Result<AntileakStatus>::err(
                EINVAL, "RouteManager instance is null");
        }

        route::SyncAntileakRequest req{};
        req.uid = policy.uid;
        req.strict_unmarked = policy.strict_unmarked;
        req.block_dns_leaks = policy.block_dns_leaks;
        req.allow_ifaces.reserve(policy.allowed_wans.size());
        for (const auto& w : policy.allowed_wans) {
            const auto valid =
                validate_native_id(w.native_id, PlatformOs::Linux);
            if (!valid) {
                return common::Result<AntileakStatus>::err(valid.error());
            }
            req.allow_ifaces.push_back(w.native_id);
        }
        req.deny_ifaces.reserve(policy.denied_native_ids.size());
        for (const auto& d : policy.denied_native_ids) {
            const auto valid = validate_native_id(d, PlatformOs::Linux);
            if (!valid) {
                return common::Result<AntileakStatus>::err(valid.error());
            }
            req.deny_ifaces.push_back(d);
        }
        req.extra_bindings.reserve(policy.extra_bindings.size());
        for (const auto& eb : policy.extra_bindings) {
            const auto valid =
                validate_native_id(eb.native_id, PlatformOs::Linux);
            if (!valid) {
                return common::Result<AntileakStatus>::err(valid.error());
            }
            if (eb.fwmark == 0u) {
                return common::Result<AntileakStatus>::err(
                    EINVAL, "extra_binding fwmark must be non-zero");
            }
            req.extra_bindings.push_back(
                route::AllowedBinding{eb.fwmark, eb.native_id});
        }

        const auto res = manager_->sync_antileak(req);
        if (!res) {
            return common::Result<AntileakStatus>::err(res.error());
        }
        AntileakStatus out{};
        out.active = true;
        out.enforced = true;
        out.backend_name = "nftables";
        out.detail = "table inet jumpup_antileak";
        out.policy = map_antileak_policy(res.value());
        return common::Result<AntileakStatus>::ok(std::move(out));
    }

    common::Result<void> disable_interface(
        std::string_view iface_native_id) override {
        if (!manager_) {
            return common::Result<void>::err(EINVAL,
                                             "RouteManager instance is null");
        }
        const auto valid =
            validate_native_id(iface_native_id, PlatformOs::Linux);
        if (!valid) {
            return valid;
        }
        return manager_->disable(iface_native_id);
    }

    common::Result<void> teardown() override {
        if (!manager_) {
            return common::Result<void>::err(EINVAL,
                                             "RouteManager instance is null");
        }
        return manager_->teardown();
    }

    common::Result<AntileakStatus> status() override {
        if (!manager_) {
            return common::Result<AntileakStatus>::err(
                EINVAL, "RouteManager instance is null");
        }
        const auto res = manager_->status();
        if (!res) {
            return common::Result<AntileakStatus>::err(res.error());
        }
        AntileakStatus out{};
        out.active = res.value().antileak_active;
        out.enforced = res.value().antileak_active;
        out.backend_name = "nftables";
        out.detail = res.value().antileak_active
                         ? "table inet jumpup_antileak active"
                         : "table inet jumpup_antileak inactive";
        out.policy = map_antileak_policy(res.value().antileak_policy);
        return common::Result<AntileakStatus>::ok(std::move(out));
    }

private:
    std::shared_ptr<route::RouteManager> manager_;
};

}  // namespace

common::Result<std::unique_ptr<IRouteController>> create_linux_route_controller(
    std::shared_ptr<route::RouteManager> manager) {
    if (!manager) {
        return common::Result<std::unique_ptr<IRouteController>>::err(
            EINVAL, "RouteManager must not be null");
    }
    return common::Result<std::unique_ptr<IRouteController>>::ok(
        std::make_unique<LinuxRouteController>(std::move(manager)));
}

common::Result<std::unique_ptr<IAntiLeakController>>
create_linux_antileak_controller(std::shared_ptr<route::RouteManager> manager) {
    if (!manager) {
        return common::Result<std::unique_ptr<IAntiLeakController>>::err(
            EINVAL, "RouteManager must not be null");
    }
    return common::Result<std::unique_ptr<IAntiLeakController>>::ok(
        std::make_unique<LinuxAntiLeakController>(std::move(manager)));
}

}  // namespace jumpup::platform::detail
