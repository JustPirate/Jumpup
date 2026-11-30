#pragma once

#include "jumpup/common/types.hpp"
#include "jumpup/platform/interfaces.hpp"
#include "jumpup/platform/types.hpp"

#include <memory>
#include <string>

namespace jumpup::platform {

struct PlatformOptions {
    bool enable_route_controller = true;
    bool enable_antileak_controller = true;
    std::string app_executable_path{};
};

struct PlatformBackend {
    std::unique_ptr<INetDiscovery> discovery;
    std::unique_ptr<IProbeTransport> probe_transport;
    std::unique_ptr<IBwCounters> bw_counters;
    std::unique_ptr<IRouteController> route_controller;
    std::unique_ptr<IAntiLeakController> antileak_controller;
    std::unique_ptr<ISocketBinder> socket_binder;
};

// Core PAL factories (in jumpup_platform_core / jumpup_pal_core; zero libnftables).
[[nodiscard]] PlatformCapabilities platform_capabilities();

[[nodiscard]] common::Result<std::unique_ptr<INetDiscovery>>
create_net_discovery();

[[nodiscard]] common::Result<std::unique_ptr<IProbeTransport>>
create_probe_transport();

[[nodiscard]] common::Result<std::unique_ptr<IBwCounters>>
create_bw_counters();

[[nodiscard]] common::Result<std::unique_ptr<ISocketBinder>>
create_socket_binder();

// Full PAL backend factory (in jumpup_platform; links Linux firewall adapter on Linux).
[[nodiscard]] common::Result<PlatformBackend> create_platform_backend(
    const PlatformOptions& options = {});

}  // namespace jumpup::platform
