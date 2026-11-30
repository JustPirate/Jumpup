#ifdef _WIN32

#include "win_common.hpp"
#include "win_internal.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace jumpup::platform::detail {

namespace {

// Windows Route Controller: programs per-interface IPv4/IPv6 default routes
// and interface metrics via IP Helper v2 (CreateIpForwardEntry2 / SetIpInterfaceEntry).
// Requires Administrator + elevated UAC token (returns EACCES otherwise).
class WinRouteController final : public IRouteController {
public:
    common::Result<WanRouteStatus> apply_wan_route(
        const WanRouteSpec& spec,
        std::vector<std::string>* warnings) override {
        const auto luid_res = win::guid_string_to_luid(spec.native_id);
        if (!luid_res) {
            return common::Result<WanRouteStatus>::err(luid_res.error());
        }
        const NET_LUID luid = luid_res.value();
        const auto idx_res = win::luid_to_ifindex(luid);
        if (!idx_res) {
            return common::Result<WanRouteStatus>::err(idx_res.error());
        }
        const NET_IFINDEX ifindex = idx_res.value();

        if (!spec.gateway_v4.has_value() && !spec.gateway_v6.has_value()) {
            return common::Result<WanRouteStatus>::err(
                EINVAL,
                "WinRouteController requires gateway_v4 or gateway_v6");
        }

        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<MIB_IPFORWARD_ROW2> added_rows;
        std::size_t v4_routes = 0;
        std::size_t v6_routes = 0;

        const auto add_default_route =
            [&](ADDRESS_FAMILY af,
                const std::string& gw_str) -> common::Result<void> {
            MIB_IPFORWARD_ROW2 row{};
            ::InitializeIpForwardEntry(&row);
            row.InterfaceLuid = luid;
            row.InterfaceIndex = ifindex;
            row.DestinationPrefix.Prefix.si_family = af;
            row.DestinationPrefix.PrefixLength = 0;
            row.NextHop.si_family = af;
            if (af == AF_INET) {
                if (::inet_pton(AF_INET, gw_str.c_str(),
                                &row.NextHop.Ipv4.sin_addr) != 1) {
                    return common::Result<void>::err(
                        EINVAL, "invalid gateway_v4 address: " + gw_str);
                }
            } else {
                if (::inet_pton(AF_INET6, gw_str.c_str(),
                                &row.NextHop.Ipv6.sin6_addr) != 1) {
                    return common::Result<void>::err(
                        EINVAL, "invalid gateway_v6 address: " + gw_str);
                }
            }
            row.Metric = spec.metric.value_or(10u);
            row.Protocol = MIB_IPPROTO_NETMGMT;

            NETIO_STATUS st = ::CreateIpForwardEntry2(&row);
            if (st == ERROR_OBJECT_ALREADY_EXISTS) {
                st = ::SetIpForwardEntry2(&row);
            }
            if (st != NO_ERROR) {
                return common::Result<void>::err(
                    win::win32_error_to_errno(st),
                    (st == ERROR_ACCESS_DENIED)
                        ? "Windows route modification requires Administrator/UAC elevation"
                        : "CreateIpForwardEntry2 failed");
            }
            added_rows.push_back(row);
            return common::Result<void>::ok();
        };

        if (spec.gateway_v4.has_value()) {
            const auto r = add_default_route(AF_INET, *spec.gateway_v4);
            if (!r) {
                for (const auto& row : added_rows) {
                    MIB_IPFORWARD_ROW2 copy = row;
                    (void)::DeleteIpForwardEntry2(&copy);
                }
                return common::Result<WanRouteStatus>::err(r.error());
            }
            v4_routes = 1u;
        }
        if (spec.gateway_v6.has_value()) {
            const auto r = add_default_route(AF_INET6, *spec.gateway_v6);
            if (!r) {
                for (const auto& row : added_rows) {
                    MIB_IPFORWARD_ROW2 copy = row;
                    (void)::DeleteIpForwardEntry2(&copy);
                }
                return common::Result<WanRouteStatus>::err(r.error());
            }
            v6_routes = 1u;
        }

        if (spec.metric.has_value()) {
            const auto set_if_metric = [&](ADDRESS_FAMILY af) {
                MIB_IPINTERFACE_ROW if_row{};
                ::InitializeIpInterfaceEntry(&if_row);
                if_row.Family = af;
                if_row.InterfaceLuid = luid;
                if (::GetIpInterfaceEntry(&if_row) == NO_ERROR) {
                    if_row.UseAutomaticMetric = FALSE;
                    if_row.Metric = *spec.metric;
                    if_row.SitePrefixLength = 0;
                    const NETIO_STATUS st = ::SetIpInterfaceEntry(&if_row);
                    if (st != NO_ERROR && warnings != nullptr) {
                        warnings->push_back(
                            "SetIpInterfaceEntry metric update failed");
                    }
                }
            };
            if (spec.gateway_v4.has_value()) {
                set_if_metric(AF_INET);
            }
            if (spec.gateway_v6.has_value()) {
                set_if_metric(AF_INET6);
            }
        }

        for (const auto& row : added_rows) {
            managed_rows_.push_back(row);
        }

        MIB_IF_ROW2 if2{};
        if2.InterfaceLuid = luid;
        const bool link_up =
            (::GetIfEntry2(&if2) == NO_ERROR) &&
            (if2.OperStatus == IfOperStatusUp);

        WanRouteStatus status_out{};
        status_out.native_id = spec.native_id;
        status_out.ifindex = static_cast<uint32_t>(ifindex);
        status_out.active = true;
        status_out.link_up = link_up;
        status_out.ipv4_routes = v4_routes;
        status_out.ipv6_routes = v6_routes;
        return common::Result<WanRouteStatus>::ok(std::move(status_out));
    }

    common::Result<void> remove_wan_route(std::string_view iface_native_id,
                                          uint32_t ifindex) override {
        NET_LUID target_luid{};
        bool have_luid = false;
        if (!iface_native_id.empty()) {
            const auto luid_res = win::guid_string_to_luid(iface_native_id);
            if (!luid_res) {
                return common::Result<void>::err(luid_res.error());
            }
            target_luid = luid_res.value();
            have_luid = true;
        } else if (ifindex == 0u) {
            return common::Result<void>::err(
                EINVAL, "iface_native_id or ifindex is required");
        }

        std::lock_guard<std::mutex> lock(mutex_);
        for (auto it = managed_rows_.begin(); it != managed_rows_.end();) {
            const bool match =
                have_luid ? (it->InterfaceLuid.Value == target_luid.Value)
                          : (it->InterfaceIndex == ifindex);
            if (match) {
                MIB_IPFORWARD_ROW2 copy = *it;
                const NETIO_STATUS st = ::DeleteIpForwardEntry2(&copy);
                if (st != NO_ERROR && st != ERROR_NOT_FOUND) {
                    return common::Result<void>::err(
                        win::win32_error_to_errno(st),
                        (st == ERROR_ACCESS_DENIED)
                            ? "Windows route removal requires Administrator/UAC elevation"
                            : "DeleteIpForwardEntry2 failed");
                }
                it = managed_rows_.erase(it);
            } else {
                ++it;
            }
        }
        return common::Result<void>::ok();
    }

    common::Result<void> teardown() override {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto it = managed_rows_.begin(); it != managed_rows_.end();) {
            MIB_IPFORWARD_ROW2 copy = *it;
            const NETIO_STATUS st = ::DeleteIpForwardEntry2(&copy);
            if (st != NO_ERROR && st != ERROR_NOT_FOUND) {
                return common::Result<void>::err(
                    win::win32_error_to_errno(st),
                    (st == ERROR_ACCESS_DENIED)
                        ? "Windows route teardown requires Administrator/UAC elevation"
                        : "DeleteIpForwardEntry2 failed");
            }
            it = managed_rows_.erase(it);
        }
        return common::Result<void>::ok();
    }

    common::Result<std::vector<WanRouteStatus>> status() override {
        PMIB_IPFORWARD_TABLE2 table = nullptr;
        const NETIO_STATUS st = ::GetIpForwardTable2(AF_UNSPEC, &table);
        if (st != NO_ERROR || table == nullptr) {
            return common::Result<std::vector<WanRouteStatus>>::err(
                win::win32_error_to_errno(st), "GetIpForwardTable2 failed");
        }
        struct TableGuard {
            PMIB_IPFORWARD_TABLE2 ptr;
            ~TableGuard() {
                if (ptr != nullptr) {
                    ::FreeMibTable(ptr);
                }
            }
        } guard{table};

        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<WanRouteStatus> out;
        for (const auto& row : managed_rows_) {
            const auto guid_res =
                win::luid_to_upper_guid_string(row.InterfaceLuid);
            if (!guid_res) {
                continue;
            }
            auto it = std::find_if(out.begin(), out.end(),
                                   [&](const WanRouteStatus& w) {
                                       return w.native_id == guid_res.value();
                                   });
            if (it == out.end()) {
                WanRouteStatus ws{};
                ws.native_id = guid_res.value();
                ws.ifindex = static_cast<uint32_t>(row.InterfaceIndex);
                ws.active = true;
                ws.link_up = true;
                out.push_back(std::move(ws));
                it = out.end() - 1;
            }
            if (row.DestinationPrefix.Prefix.si_family == AF_INET) {
                ++it->ipv4_routes;
            } else if (row.DestinationPrefix.Prefix.si_family == AF_INET6) {
                ++it->ipv6_routes;
            }
        }
        return common::Result<std::vector<WanRouteStatus>>::ok(std::move(out));
    }

private:
    std::mutex mutex_{};
    std::vector<MIB_IPFORWARD_ROW2> managed_rows_{};
};

}  // namespace

common::Result<std::unique_ptr<IRouteController>> create_win_route_controller() {
    return common::Result<std::unique_ptr<IRouteController>>::ok(
        std::make_unique<WinRouteController>());
}

}  // namespace jumpup::platform::detail

#endif  // _WIN32
