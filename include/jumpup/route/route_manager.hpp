#pragma once

#include "jumpup/common/types.hpp"
#include "jumpup/route/netlink_codec.hpp"
#include "jumpup/route/nftables_builder.hpp"
#include "jumpup/route/types.hpp"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace jumpup::route {

class INetlinkClient {
public:
    virtual ~INetlinkClient() = default;

    [[nodiscard]] virtual common::Result<std::vector<LinkInfo>>
    list_links() = 0;

    [[nodiscard]] virtual common::Result<std::vector<RouteSpec>>
    list_routes(int family) = 0;

    [[nodiscard]] virtual common::Result<std::vector<RuleSpec>>
    list_rules(int family) = 0;

    [[nodiscard]] virtual common::Result<void> send_route(
        uint16_t type, uint16_t flags, const RouteSpec& spec) = 0;

    [[nodiscard]] virtual common::Result<void> send_rule(
        uint16_t type, uint16_t flags, const RuleSpec& spec) = 0;

    [[nodiscard]] virtual std::vector<InterfaceLocalAddrs>
    list_interface_addrs() {
        return {};
    }
};

class INftablesClient {
public:
    virtual ~INftablesClient() = default;

    [[nodiscard]] virtual common::Result<std::optional<std::string>>
    list_antileak_json() = 0;

    [[nodiscard]] virtual common::Result<void> execute_script(
        std::string_view script) = 0;
};

class ISysctlClient {
public:
    virtual ~ISysctlClient() = default;

    [[nodiscard]] virtual common::Result<int> read_int(
        std::string_view path) = 0;

    [[nodiscard]] virtual common::Result<void> write_int(
        std::string_view path, int value) = 0;
};

class RouteManager {
public:
    RouteManager(std::unique_ptr<INetlinkClient> netlink,
                 std::unique_ptr<INftablesClient> nftables,
                 std::unique_ptr<ISysctlClient> sysctl);

    [[nodiscard]] static common::Result<std::unique_ptr<RouteManager>>
    create_linux();

    [[nodiscard]] common::Result<InterfaceRouteStatus> up(
        const WanRouteConfig& config, std::vector<std::string>* warnings = nullptr);

    [[nodiscard]] common::Result<void> disable(std::string_view ifname);

    [[nodiscard]] common::Result<AntileakPolicy> sync_antileak(
        const SyncAntileakRequest& request);

    [[nodiscard]] common::Result<void> teardown();

    [[nodiscard]] common::Result<RouteSystemStatus> status();

private:
    [[nodiscard]] bool is_protected_fwmark(
        uint32_t mark,
        const std::vector<uint32_t>& extra) const noexcept;

    std::unique_ptr<INetlinkClient> netlink_;
    std::unique_ptr<INftablesClient> nftables_;
    std::unique_ptr<ISysctlClient> sysctl_;
    std::vector<AllowedBinding> extra_bindings_{};
};

[[nodiscard]] std::string format_status_json(const RouteSystemStatus& status);
[[nodiscard]] std::string format_status_text(const RouteSystemStatus& status);
[[nodiscard]] std::string format_up_json(const InterfaceRouteStatus& iface,
                                         const std::vector<std::string>& warnings);
[[nodiscard]] std::string format_antileak_json(const AntileakPolicy& policy);

}  // namespace jumpup::route
