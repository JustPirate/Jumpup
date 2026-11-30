#pragma once

#include "jumpup/common/types.hpp"
#include "jumpup/platform/types.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace jumpup::platform {

class INetDiscovery {
public:
    using WatchCallback = std::function<void(const NetworkChangeEvent&)>;

    virtual ~INetDiscovery() = default;

    [[nodiscard]] virtual common::Result<std::vector<PlatformInterfaceInfo>>
    enumerate_interfaces() = 0;

    [[nodiscard]] virtual common::Result<void> start_watch(
        WatchCallback on_change) = 0;

    virtual void stop_watch() = 0;
};

class IProbeTransport {
public:
    virtual ~IProbeTransport() = default;

    [[nodiscard]] virtual common::Result<ProbeSample> probe(
        const ProbeTarget& target,
        std::string_view iface_native_id,
        uint32_t fwmark,
        std::chrono::milliseconds timeout,
        std::string_view source_ip = {}) = 0;
};

class IBwCounters {
public:
    virtual ~IBwCounters() = default;

    [[nodiscard]] virtual common::Result<InterfaceCounters> read_counters(
        std::string_view iface_native_id) = 0;

    [[nodiscard]] virtual common::Result<std::vector<InterfaceCounters>>
    read_all_counters() = 0;
};

class IRouteController {
public:
    virtual ~IRouteController() = default;

    [[nodiscard]] virtual common::Result<WanRouteStatus> apply_wan_route(
        const WanRouteSpec& spec,
        std::vector<std::string>* warnings = nullptr) = 0;

    [[nodiscard]] virtual common::Result<void> remove_wan_route(
        std::string_view iface_native_id,
        uint32_t ifindex = 0) = 0;

    [[nodiscard]] virtual common::Result<void> teardown() = 0;

    [[nodiscard]] virtual common::Result<std::vector<WanRouteStatus>>
    status() = 0;
};

class IAntiLeakController {
public:
    virtual ~IAntiLeakController() = default;

    [[nodiscard]] virtual common::Result<AntileakStatus> sync_antileak(
        const AntileakPolicy& policy) = 0;

    [[nodiscard]] virtual common::Result<void> disable_interface(
        std::string_view iface_native_id) = 0;

    [[nodiscard]] virtual common::Result<void> teardown() = 0;

    [[nodiscard]] virtual common::Result<AntileakStatus> status() = 0;
};

class ISocketBinder {
public:
    virtual ~ISocketBinder() = default;

    [[nodiscard]] virtual common::Result<void> bind_socket_to_interface(
        NativeSocket sock,
        AddressFamily family,
        std::string_view iface_native_id,
        uint32_t fwmark,
        std::string_view source_ip = {}) = 0;

    [[nodiscard]] virtual std::string format_libtorrent_device_id(
        const PlatformInterfaceInfo& iface) const = 0;

    [[nodiscard]] virtual PlatformCapabilities capabilities() const = 0;
};

}  // namespace jumpup::platform
