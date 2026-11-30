#include "jumpup/route/route_manager.hpp"

#include <memory>

namespace jumpup::route {

std::unique_ptr<INetlinkClient> create_mnl_netlink_client();
std::unique_ptr<INftablesClient> create_libnftables_client();
std::unique_ptr<ISysctlClient> create_proc_sysctl_client();

common::Result<std::unique_ptr<RouteManager>> RouteManager::create_linux() {
    return common::Result<std::unique_ptr<RouteManager>>::ok(
        std::make_unique<RouteManager>(create_mnl_netlink_client(),
                                       create_libnftables_client(),
                                       create_proc_sysctl_client()));
}

}  // namespace jumpup::route
