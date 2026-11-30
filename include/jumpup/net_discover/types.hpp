#pragma once

#include "jumpup/common/types.hpp"
#include "jumpup/config/config.hpp"
#include "jumpup/platform/types.hpp"

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace jumpup::net_discover {

enum class NetworkBackendManager : uint8_t {
    Unknown,
    Unmanaged,
    NetworkManager,
    SystemdNetworkd,
    Both,
    OsNative
};

[[nodiscard]] std::string_view to_string(NetworkBackendManager mgr) noexcept;

struct InterfaceManagerInfo {
    NetworkBackendManager host_manager = NetworkBackendManager::Unknown;
    bool managed_by_nm = false;
    bool managed_by_networkd = false;
    std::string state_detail{};

    bool operator==(const InterfaceManagerInfo&) const = default;
};

struct DiscoveredInterface {
    platform::PlatformInterfaceInfo platform_info{};
    config::InterfacePolicyConfig policy{};
    uint32_t effective_fwmark = 0;
    common::RouteTableId effective_table_id = 0;
    bool is_eligible_wan = false;
    InterfaceManagerInfo manager_info{};
    std::chrono::steady_clock::time_point first_seen{};
    std::chrono::steady_clock::time_point last_updated{};

    bool operator==(const DiscoveredInterface&) const = default;
};

enum class DiscoveryEventKind : uint8_t {
    InitialSync,
    InterfaceAdded,
    InterfaceUpdated,
    InterfaceRemoved,
    AddressChanged,
    RouteChanged,
    PolicyUpdated
};

[[nodiscard]] std::string_view to_string(DiscoveryEventKind kind) noexcept;

struct NetDiscoveryEvent {
    DiscoveryEventKind kind = DiscoveryEventKind::InitialSync;
    std::string native_id{};
    std::optional<DiscoveredInterface> interface{};
    std::vector<DiscoveredInterface> snapshot{};
    NetworkBackendManager host_manager = NetworkBackendManager::Unknown;
    uint64_t sequence = 0;
};

[[nodiscard]] bool is_interface_eligible_wan(
    const platform::PlatformInterfaceInfo& info,
    const config::InterfacePolicyConfig& policy) noexcept;

[[nodiscard]] uint32_t resolve_effective_fwmark(
    const platform::PlatformInterfaceInfo& info,
    const config::InterfacePolicyConfig& policy) noexcept;

[[nodiscard]] common::RouteTableId resolve_effective_table_id(
    const platform::PlatformInterfaceInfo& info,
    const config::InterfacePolicyConfig& policy) noexcept;

}  // namespace jumpup::net_discover
