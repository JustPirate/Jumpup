#pragma once

#include "jumpup/common/types.hpp"
#include "jumpup/platform/interfaces.hpp"
#include "jumpup/platform/types.hpp"

#include <memory>

namespace jumpup::platform::detail {

[[nodiscard]] PlatformCapabilities mac_platform_capabilities();

[[nodiscard]] common::Result<std::unique_ptr<INetDiscovery>>
create_mac_net_discovery();

[[nodiscard]] common::Result<std::unique_ptr<IProbeTransport>>
create_mac_probe_transport();

[[nodiscard]] common::Result<std::unique_ptr<IBwCounters>>
create_mac_bw_counters();

[[nodiscard]] common::Result<std::unique_ptr<ISocketBinder>>
create_mac_socket_binder();

[[nodiscard]] common::Result<std::unique_ptr<IRouteController>>
create_mac_route_controller();

[[nodiscard]] common::Result<std::unique_ptr<IAntiLeakController>>
create_mac_antileak_controller();

}  // namespace jumpup::platform::detail
