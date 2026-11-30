#include "jumpup/platform/platform.hpp"

#include <cerrno>

#if defined(__linux__)
#include "../linux/linux_internal.hpp"
#elif defined(_WIN32)
#include "../windows/win_internal.hpp"
#elif defined(__APPLE__)
#include "../macos/mac_internal.hpp"
#endif

namespace jumpup::platform {

PlatformCapabilities platform_capabilities() {
#if defined(__linux__)
    return detail::linux_platform_capabilities();
#elif defined(_WIN32)
    return detail::win_platform_capabilities();
#elif defined(__APPLE__)
    return detail::mac_platform_capabilities();
#else
    return PlatformCapabilities{};
#endif
}

common::Result<std::unique_ptr<INetDiscovery>> create_net_discovery() {
#if defined(__linux__)
    return detail::create_linux_net_discovery();
#elif defined(_WIN32)
    return detail::create_win_net_discovery();
#elif defined(__APPLE__)
    return detail::create_mac_net_discovery();
#else
    return common::Result<std::unique_ptr<INetDiscovery>>::err(
        ENOTSUP, "INetDiscovery is not supported on this platform");
#endif
}

common::Result<std::unique_ptr<IProbeTransport>> create_probe_transport() {
#if defined(__linux__)
    return detail::create_linux_probe_transport();
#elif defined(_WIN32)
    return detail::create_win_probe_transport();
#elif defined(__APPLE__)
    return detail::create_mac_probe_transport();
#else
    return common::Result<std::unique_ptr<IProbeTransport>>::err(
        ENOTSUP, "IProbeTransport is not supported on this platform");
#endif
}

common::Result<std::unique_ptr<IBwCounters>> create_bw_counters() {
#if defined(__linux__)
    return detail::create_linux_bw_counters();
#elif defined(_WIN32)
    return detail::create_win_bw_counters();
#elif defined(__APPLE__)
    return detail::create_mac_bw_counters();
#else
    return common::Result<std::unique_ptr<IBwCounters>>::err(
        ENOTSUP, "IBwCounters is not supported on this platform");
#endif
}

common::Result<std::unique_ptr<ISocketBinder>> create_socket_binder() {
#if defined(__linux__)
    return detail::create_linux_socket_binder();
#elif defined(_WIN32)
    return detail::create_win_socket_binder();
#elif defined(__APPLE__)
    return detail::create_mac_socket_binder();
#else
    return common::Result<std::unique_ptr<ISocketBinder>>::err(
        ENOTSUP, "ISocketBinder is not supported on this platform");
#endif
}

}  // namespace jumpup::platform
