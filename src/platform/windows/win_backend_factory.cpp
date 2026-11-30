#ifdef _WIN32

#include "jumpup/platform/platform.hpp"
#include "win_internal.hpp"

namespace jumpup::platform {

common::Result<PlatformBackend> create_platform_backend(
    const PlatformOptions& options) {
    auto discovery = create_net_discovery();
    if (!discovery) {
        return common::Result<PlatformBackend>::err(discovery.error());
    }
    auto probe = create_probe_transport();
    if (!probe) {
        return common::Result<PlatformBackend>::err(probe.error());
    }
    auto counters = create_bw_counters();
    if (!counters) {
        return common::Result<PlatformBackend>::err(counters.error());
    }
    auto binder = create_socket_binder();
    if (!binder) {
        return common::Result<PlatformBackend>::err(binder.error());
    }

    PlatformBackend backend{};
    backend.discovery = std::move(discovery.value());
    backend.probe_transport = std::move(probe.value());
    backend.bw_counters = std::move(counters.value());
    backend.socket_binder = std::move(binder.value());

    if (options.enable_route_controller) {
        auto rc = detail::create_win_route_controller();
        if (!rc) {
            return common::Result<PlatformBackend>::err(rc.error());
        }
        backend.route_controller = std::move(rc.value());
    }
    if (options.enable_antileak_controller) {
        auto ac =
            detail::create_win_antileak_controller(options.app_executable_path);
        if (!ac) {
            return common::Result<PlatformBackend>::err(ac.error());
        }
        backend.antileak_controller = std::move(ac.value());
    }

    return common::Result<PlatformBackend>::ok(std::move(backend));
}

}  // namespace jumpup::platform

#endif  // _WIN32
