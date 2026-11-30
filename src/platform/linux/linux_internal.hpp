#pragma once

#include "jumpup/common/types.hpp"
#include "jumpup/platform/interfaces.hpp"
#include "jumpup/platform/types.hpp"

#include <memory>

namespace jumpup::route {
class RouteManager;
}  // namespace jumpup::route

namespace jumpup::platform::detail {

[[nodiscard]] PlatformCapabilities linux_platform_capabilities();

[[nodiscard]] common::Result<std::unique_ptr<INetDiscovery>>
create_linux_net_discovery();

[[nodiscard]] common::Result<std::unique_ptr<IProbeTransport>>
create_linux_probe_transport();

[[nodiscard]] common::Result<std::unique_ptr<IBwCounters>>
create_linux_bw_counters();

[[nodiscard]] common::Result<std::unique_ptr<ISocketBinder>>
create_linux_socket_binder();

[[nodiscard]] common::Result<std::unique_ptr<IRouteController>>
create_linux_route_controller(std::shared_ptr<route::RouteManager> manager);

[[nodiscard]] common::Result<std::unique_ptr<IAntiLeakController>>
create_linux_antileak_controller(std::shared_ptr<route::RouteManager> manager);

}  // namespace jumpup::platform::detail
