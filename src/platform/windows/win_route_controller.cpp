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
    ~WinRouteController() override { (void)teardown(); }

    common::Result<WanRouteStatus> apply_wan_route(
        const WanRouteSpec& spec,
        std::vector<std::string>* warnings) override {
        if (!win::is_process_elevated()) {
            return common::Result<WanRouteStatus>::err(
                EACCES,
                "Windows route modification requires Administrator/UAC elevation");
        }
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
        std::vector<MIB_IPFORWARD_ROW2> created_rows;
        std::vector<MIB_IPFORWARD_ROW2> updated_rows;
        std::size_t v4_routes = 0;
        std::size_t v6_routes = 0;

        auto same_row_key = [](const MIB_IPFORWARD_ROW2& a,
                               const MIB_IPFORWARD_ROW2& b) noexcept {
            if (a.InterfaceLuid.Value != b.InterfaceLuid.Value ||
                a.DestinationPrefix.Prefix.si_family !=
                    b.DestinationPrefix.Prefix.si_family ||
                a.DestinationPrefix.PrefixLength !=
                    b.DestinationPrefix.PrefixLength ||
                a.NextHop.si_family != b.NextHop.si_family) {
                return false;
            }
            if (a.NextHop.si_family == AF_INET) {
                return std::memcmp(&a.NextHop.Ipv4.sin_addr,
                                   &b.NextHop.Ipv4.sin_addr,
                                   sizeof(IN_ADDR)) == 0;
            }
            if (a.NextHop.si_family == AF_INET6) {
                return std::memcmp(&a.NextHop.Ipv6.sin6_addr,
                                   &b.NextHop.Ipv6.sin6_addr,
                                   sizeof(IN6_ADDR)) == 0;
            }
            return false;
        };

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
            row.Protocol = static_cast<NL_ROUTE_PROTOCOL>(MIB_IPPROTO_NETMGMT);

            NETIO_STATUS st = ::CreateIpForwardEntry2(&row);
            bool created_by_us = (st == NO_ERROR);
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
            if (created_by_us) {
                created_rows.push_back(row);
            } else {
                updated_rows.push_back(row);
            }
            return common::Result<void>::ok();
        };

        if (spec.gateway_v4.has_value()) {
            const auto r = add_default_route(AF_INET, *spec.gateway_v4);
            if (!r) {
                for (const auto& row : created_rows) {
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
                for (const auto& row : created_rows) {
                    MIB_IPFORWARD_ROW2 copy = row;
                    (void)::DeleteIpForwardEntry2(&copy);
                }
                return common::Result<WanRouteStatus>::err(r.error());
            }
            v6_routes = 1u;
        }

        // Scrub any stale previously managed rows for this interface that are
        // no longer in the active set (e.g., gateway changed).
        for (auto it = managed_rows_.begin(); it != managed_rows_.end();) {
            if (it->InterfaceLuid.Value == luid.Value) {
                const bool still_kept =
                    std::any_of(created_rows.begin(), created_rows.end(),
                                [&](const MIB_IPFORWARD_ROW2& r) {
                                    return same_row_key(*it, r);
                                }) ||
                    std::any_of(updated_rows.begin(), updated_rows.end(),
                                [&](const MIB_IPFORWARD_ROW2& r) {
                                    return same_row_key(*it, r);
                                });
                if (!still_kept) {
                    MIB_IPFORWARD_ROW2 copy = *it;
                    (void)::DeleteIpForwardEntry2(&copy);
                    it = managed_rows_.erase(it);
                    continue;
                }
            }
            ++it;
        }

        for (const auto& row : created_rows) {
            const bool already_tracked =
                std::any_of(managed_rows_.begin(), managed_rows_.end(),
                            [&](const MIB_IPFORWARD_ROW2& r) {
                                return same_row_key(r, row);
                            });
            if (!already_tracked) {
                managed_rows_.push_back(row);
            }
        }

        if (spec.metric.has_value()) {
            const auto set_if_metric = [&](ADDRESS_FAMILY af) {
                MIB_IPINTERFACE_ROW if_row{};
                ::InitializeIpInterfaceEntry(&if_row);
                if_row.Family = af;
                if_row.InterfaceLuid = luid;
                if (::GetIpInterfaceEntry(&if_row) == NO_ERROR) {
                    const bool already_saved = std::any_of(
                        saved_if_metrics_.begin(), saved_if_metrics_.end(),
                        [&](const SavedIfMetric& m) {
                            return m.luid.Value == luid.Value && m.family == af;
                        });
                    if (!already_saved) {
                        saved_if_metrics_.push_back(SavedIfMetric{
                            luid,
                            ifindex,
                            af,
                            if_row.UseAutomaticMetric,
                            if_row.Metric,
                        });
                    }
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
        } else {
            NET_LUID luid{};
            if (::ConvertInterfaceIndexToLuid(
                    static_cast<NET_IFINDEX>(ifindex), &luid) == NO_ERROR) {
                target_luid = luid;
                have_luid = true;
            }
        }

        std::lock_guard<std::mutex> lock(mutex_);
        const bool any_matching = std::any_of(
            managed_rows_.begin(), managed_rows_.end(),
            [&](const MIB_IPFORWARD_ROW2& r) {
                return have_luid ? (r.InterfaceLuid.Value == target_luid.Value)
                                 : (r.InterfaceIndex == ifindex);
            }) ||
            std::any_of(saved_if_metrics_.begin(), saved_if_metrics_.end(),
                        [&](const SavedIfMetric& m) {
                            return have_luid
                                       ? (m.luid.Value == target_luid.Value)
                                       : (m.ifindex == ifindex);
                        });

        if (!any_matching) {
            return common::Result<void>::ok();
        }
        if (!win::is_process_elevated()) {
            return common::Result<void>::err(
                EACCES,
                "Windows route removal requires Administrator/UAC elevation");
        }

        common::Result<void> first_err = common::Result<void>::ok();
        for (auto it = managed_rows_.begin(); it != managed_rows_.end();) {
            const bool match =
                have_luid ? (it->InterfaceLuid.Value == target_luid.Value)
                          : (it->InterfaceIndex == ifindex);
            if (match) {
                MIB_IPFORWARD_ROW2 copy = *it;
                const NETIO_STATUS st = ::DeleteIpForwardEntry2(&copy);
                if (st != NO_ERROR && st != ERROR_NOT_FOUND) {
                    if (first_err) {
                        first_err = common::Result<void>::err(
                            win::win32_error_to_errno(st),
                            (st == ERROR_ACCESS_DENIED)
                                ? "Windows route removal requires Administrator/UAC elevation"
                                : "DeleteIpForwardEntry2 failed");
                    }
                    ++it;
                    continue;
                }
                it = managed_rows_.erase(it);
            } else {
                ++it;
            }
        }

        for (auto mit = saved_if_metrics_.begin();
             mit != saved_if_metrics_.end();) {
            const bool match = have_luid
                                   ? (mit->luid.Value == target_luid.Value)
                                   : (mit->ifindex == ifindex);
            if (match) {
                restore_if_metric(*mit);
                mit = saved_if_metrics_.erase(mit);
            } else {
                ++mit;
            }
        }

        return first_err;
    }

    common::Result<void> teardown() override {
        std::lock_guard<std::mutex> lock(mutex_);
        if (managed_rows_.empty() && saved_if_metrics_.empty()) {
            return common::Result<void>::ok();
        }
        if (!win::is_process_elevated()) {
            return common::Result<void>::err(
                EACCES,
                "Windows route teardown requires Administrator/UAC elevation");
        }

        common::Result<void> first_err = common::Result<void>::ok();
        for (auto it = managed_rows_.begin(); it != managed_rows_.end();) {
            MIB_IPFORWARD_ROW2 copy = *it;
            const NETIO_STATUS st = ::DeleteIpForwardEntry2(&copy);
            if (st != NO_ERROR && st != ERROR_NOT_FOUND) {
                if (first_err) {
                    first_err = common::Result<void>::err(
                        win::win32_error_to_errno(st),
                        (st == ERROR_ACCESS_DENIED)
                            ? "Windows route teardown requires Administrator/UAC elevation"
                            : "DeleteIpForwardEntry2 failed");
                }
                ++it;
                continue;
            }
            it = managed_rows_.erase(it);
        }

        for (auto mit = saved_if_metrics_.begin();
             mit != saved_if_metrics_.end();) {
            restore_if_metric(*mit);
            mit = saved_if_metrics_.erase(mit);
        }

        return first_err;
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

        auto row_present_in_table = [&](const MIB_IPFORWARD_ROW2& row) {
            for (ULONG i = 0; i < table->NumEntries; ++i) {
                const MIB_IPFORWARD_ROW2& t = table->Table[i];
                if (t.InterfaceLuid.Value == row.InterfaceLuid.Value &&
                    t.DestinationPrefix.Prefix.si_family ==
                        row.DestinationPrefix.Prefix.si_family &&
                    t.DestinationPrefix.PrefixLength ==
                        row.DestinationPrefix.PrefixLength &&
                    t.NextHop.si_family == row.NextHop.si_family) {
                    if (t.NextHop.si_family == AF_INET &&
                        std::memcmp(&t.NextHop.Ipv4.sin_addr,
                                    &row.NextHop.Ipv4.sin_addr,
                                    sizeof(IN_ADDR)) == 0) {
                        return true;
                    }
                    if (t.NextHop.si_family == AF_INET6 &&
                        std::memcmp(&t.NextHop.Ipv6.sin6_addr,
                                    &row.NextHop.Ipv6.sin6_addr,
                                    sizeof(IN6_ADDR)) == 0) {
                        return true;
                    }
                }
            }
            return false;
        };

        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<WanRouteStatus> out;
        for (const auto& row : managed_rows_) {
            if (!row_present_in_table(row)) {
                continue;
            }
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
    struct SavedIfMetric {
        NET_LUID luid{};
        NET_IFINDEX ifindex = 0;
        ADDRESS_FAMILY family = AF_UNSPEC;
        BOOLEAN use_automatic_metric = TRUE;
        ULONG metric = 0;
    };

    static void restore_if_metric(const SavedIfMetric& saved) noexcept {
        MIB_IPINTERFACE_ROW if_row{};
        ::InitializeIpInterfaceEntry(&if_row);
        if_row.Family = saved.family;
        if_row.InterfaceLuid = saved.luid;
        if (::GetIpInterfaceEntry(&if_row) == NO_ERROR) {
            if_row.UseAutomaticMetric = saved.use_automatic_metric;
            if_row.Metric = saved.metric;
            if_row.SitePrefixLength = 0;
            (void)::SetIpInterfaceEntry(&if_row);
        }
    }

    std::mutex mutex_{};
    std::vector<MIB_IPFORWARD_ROW2> managed_rows_{};
    std::vector<SavedIfMetric> saved_if_metrics_{};
};

}  // namespace

common::Result<std::unique_ptr<IRouteController>> create_win_route_controller() {
    return common::Result<std::unique_ptr<IRouteController>>::ok(
        std::make_unique<WinRouteController>());
}

}  // namespace jumpup::platform::detail

#endif  // _WIN32
