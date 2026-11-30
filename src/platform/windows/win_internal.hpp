#pragma once

#include "jumpup/common/types.hpp"
#include "jumpup/platform/interfaces.hpp"
#include "jumpup/platform/types.hpp"

#include <memory>
#include <string>

namespace jumpup::platform::detail {

[[nodiscard]] PlatformCapabilities win_platform_capabilities();

[[nodiscard]] common::Result<std::unique_ptr<INetDiscovery>>
create_win_net_discovery();

[[nodiscard]] common::Result<std::unique_ptr<IProbeTransport>>
create_win_probe_transport();

[[nodiscard]] common::Result<std::unique_ptr<IBwCounters>>
create_win_bw_counters();

[[nodiscard]] common::Result<std::unique_ptr<ISocketBinder>>
create_win_socket_binder();

[[nodiscard]] common::Result<std::unique_ptr<IRouteController>>
create_win_route_controller();

[[nodiscard]] common::Result<std::unique_ptr<IAntiLeakController>>
create_win_antileak_controller(std::string app_executable_path = {});

}  // namespace jumpup::platform::detail
