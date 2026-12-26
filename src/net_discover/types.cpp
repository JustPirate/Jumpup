#include "jumpup/net_discover/types.hpp"

#include "jumpup/platform/types.hpp"

namespace jumpup::net_discover {

std::string_view to_string(NetworkBackendManager mgr) noexcept {
    switch (mgr) {
        case NetworkBackendManager::Unknown:
            return "unknown";
        case NetworkBackendManager::Unmanaged:
            return "unmanaged";
        case NetworkBackendManager::NetworkManager:
            return "NetworkManager";
        case NetworkBackendManager::SystemdNetworkd:
            return "systemd-networkd";
        case NetworkBackendManager::Both:
            return "NetworkManager+systemd-networkd";
        case NetworkBackendManager::OsNative:
            return "os-native";
    }
    return "unknown";
}

std::string_view to_string(DiscoveryEventKind kind) noexcept {
    switch (kind) {
        case DiscoveryEventKind::InitialSync:
            return "initial_sync";
        case DiscoveryEventKind::InterfaceAdded:
            return "interface_added";
        case DiscoveryEventKind::InterfaceUpdated:
            return "interface_updated";
        case DiscoveryEventKind::InterfaceRemoved:
            return "interface_removed";
        case DiscoveryEventKind::AddressChanged:
            return "address_changed";
        case DiscoveryEventKind::RouteChanged:
            return "route_changed";
        case DiscoveryEventKind::PolicyUpdated:
            return "policy_updated";
    }
    return "initial_sync";
}

bool is_interface_eligible_wan(
    const platform::PlatformInterfaceInfo& info,
    const config::InterfacePolicyConfig& policy) noexcept {
    if (info.type == platform::PlatformInterfaceType::Loopback) {
        return false;
    }
    if (!policy.enabled) {
        return false;
    }
    if (!info.admin_up || !info.carrier_up) {
        return false;
    }
    if (!platform::has_usable_wan_address(info)) {
        return false;
    }
    if (info.type == platform::PlatformInterfaceType::Virtual &&
        (!info.gateway_v4.has_value() || info.gateway_v4->empty()) &&
        (!info.gateway_v6.has_value() || info.gateway_v6->empty()) &&
        !policy.table_id.has_value() && !policy.fwmark.has_value()) {
        return false;
    }
    return true;
}

uint32_t resolve_effective_fwmark(
    const platform::PlatformInterfaceInfo& info,
    const config::InterfacePolicyConfig& policy) noexcept {
    if (policy.fwmark.has_value() && *policy.fwmark != 0u) {
        return *policy.fwmark;
    }
    if (platform::current_platform_os() == platform::PlatformOs::Linux &&
        info.ifindex > 0u &&
        info.ifindex <= static_cast<uint32_t>(common::kMaxMarkIfindex)) {
        const auto res = common::mark_for_ifindex(static_cast<int>(info.ifindex));
        if (res.has_value()) {
            return res.value();
        }
    }
    return 0u;
}

common::RouteTableId resolve_effective_table_id(
    const platform::PlatformInterfaceInfo& info,
    const config::InterfacePolicyConfig& policy) noexcept {
    if (policy.table_id.has_value() && *policy.table_id != 0u) {
        return *policy.table_id;
    }
    if (platform::current_platform_os() == platform::PlatformOs::Linux &&
        info.ifindex > 0u) {
        const auto res =
            common::table_for_ifindex(static_cast<int>(info.ifindex));
        if (res.has_value()) {
            return res.value();
        }
    }
    return 0u;
}

}  // namespace jumpup::net_discover
