#pragma once

#include "jumpup/common/types.hpp"

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace jumpup::platform {

using NativeSocket = std::intptr_t;
inline constexpr NativeSocket kInvalidNativeSocket = -1;

enum class PlatformOs : uint8_t {
    Linux,
    Windows,
    MacOs,
    Unknown
};

[[nodiscard]] std::string_view to_string(PlatformOs os) noexcept;
[[nodiscard]] PlatformOs current_platform_os() noexcept;

enum class PlatformInterfaceType : uint8_t {
    Ethernet,
    Wifi,
    UsbTether,
    Wwan,
    Virtual,
    Loopback,
    Unknown
};

[[nodiscard]] std::string_view to_string(PlatformInterfaceType type) noexcept;

enum class AddressFamily : uint8_t {
    Any,
    IPv4,
    IPv6
};

[[nodiscard]] std::string_view to_string(AddressFamily family) noexcept;

struct IpPrefix {
    std::string address{};
    uint8_t prefix_len = 0;

    bool operator==(const IpPrefix&) const = default;
};

struct PlatformInterfaceInfo {
    std::string name{};       // Display/OS name (e.g. "wlan0", "en0", "Wi-Fi")
    std::string native_id{};  // Linux/macOS: kernel ifname; Windows: "{GUID}"
    uint32_t ifindex = 0;
    uint64_t luid = 0;        // Windows NET_LUID.Value (0 on Linux/macOS)
    PlatformInterfaceType type = PlatformInterfaceType::Unknown;
    bool admin_up = false;
    bool carrier_up = false;
    std::vector<IpPrefix> ipv4_addrs{};
    std::vector<IpPrefix> ipv6_addrs{};
    std::string mac_addr{};
    std::optional<std::string> gateway_v4{};
    std::optional<std::string> gateway_v6{};
    uint32_t mtu = 0;
    uint64_t link_speed_bps = 0;
    bool is_metered_hint = false;

    bool operator==(const PlatformInterfaceInfo&) const = default;
};

enum class NetworkEventKind : uint8_t {
    LinkAdded,
    LinkUpdated,
    LinkRemoved,
    AddressChanged,
    RouteChanged,
    Resync
};

[[nodiscard]] std::string_view to_string(NetworkEventKind kind) noexcept;

struct NetworkChangeEvent {
    NetworkEventKind kind = NetworkEventKind::Resync;
    std::string native_id{};
    uint32_t ifindex = 0;
    std::optional<PlatformInterfaceInfo> info{};
    std::vector<PlatformInterfaceInfo> snapshot{};

    bool operator==(const NetworkChangeEvent&) const = default;
};

enum class ProbeProtocol : uint8_t {
    TcpConnect,
    HttpHead,
    HttpGet,
    DnsUdp,
    IcmpEcho
};

[[nodiscard]] std::string_view to_string(ProbeProtocol protocol) noexcept;

struct ProbeTarget {
    ProbeProtocol protocol = ProbeProtocol::TcpConnect;
    std::string host{};                 // IP literal preferred (leak-free)
    uint16_t port = 0;                  // 0 -> protocol default (80/53)
    std::string path = "/";             // Used for HttpHead / HttpGet
    std::string dns_qname = "example.com";  // Used for DnsUdp
    AddressFamily family = AddressFamily::Any;

    bool operator==(const ProbeTarget&) const = default;
};

struct ProbeSample {
    bool success = false;
    double rtt_ms = 0.0;
    int err_no = 0;
    std::string error_message{};
    uint16_t http_status = 0;
    std::chrono::steady_clock::time_point timestamp{};

    bool operator==(const ProbeSample&) const = default;
};

struct InterfaceCounters {
    std::string native_id{};
    uint32_t ifindex = 0;
    uint64_t rx_bytes = 0;
    uint64_t tx_bytes = 0;
    uint64_t rx_packets = 0;
    uint64_t tx_packets = 0;
    uint64_t rx_errors = 0;
    uint64_t tx_errors = 0;
    uint64_t rx_dropped = 0;
    uint64_t tx_dropped = 0;
    std::chrono::steady_clock::time_point timestamp{};

    bool operator==(const InterfaceCounters&) const = default;
};

struct WanRouteSpec {
    std::string native_id{};
    std::string display_name{};
    uint32_t ifindex = 0;
    std::optional<IpPrefix> ipv4_cidr{};
    std::optional<std::string> gateway_v4{};
    std::optional<IpPrefix> ipv6_cidr{};
    std::optional<std::string> gateway_v6{};
    std::optional<uint32_t> fwmark{};
    std::optional<common::RouteTableId> table_id{};
    std::optional<uint32_t> priority{};
    std::optional<uint32_t> metric{};
    std::optional<uint32_t> uid{};
    std::vector<uint32_t> preserve_fwmarks{};

    bool operator==(const WanRouteSpec&) const = default;
};

struct WanRouteStatus {
    std::string native_id{};
    uint32_t ifindex = 0;
    bool active = false;
    bool link_up = false;
    uint32_t fwmark = 0;
    common::RouteTableId table_id = 0;
    std::optional<int> rp_filter{};
    std::size_t ipv4_rules = 0;
    std::size_t ipv6_rules = 0;
    std::size_t ipv4_routes = 0;
    std::size_t ipv6_routes = 0;
    std::vector<std::string> warnings{};

    bool operator==(const WanRouteStatus&) const = default;
};

struct AllowedWanBinding {
    std::string native_id{};
    std::string display_name{};
    uint32_t ifindex = 0;
    uint32_t fwmark = 0;

    bool operator==(const AllowedWanBinding&) const = default;
};

struct AntileakPolicy {
    std::vector<AllowedWanBinding> allowed_wans{};
    std::vector<std::string> denied_native_ids{};
    std::string app_executable_path{};  // Windows WFP FWPM_CONDITION_ALE_APP_ID
    std::optional<uint32_t> uid{};      // Linux nftables / macOS pf uid scope
    bool strict_unmarked = false;
    bool block_dns_leaks = true;
    std::vector<AllowedWanBinding> extra_bindings{};

    bool operator==(const AntileakPolicy&) const = default;
};

struct AntileakStatus {
    bool active = false;
    bool enforced = false;
    std::string backend_name{};
    std::string detail{};
    AntileakPolicy policy{};

    bool operator==(const AntileakStatus&) const = default;
};

struct PlatformCapabilities {
    PlatformOs os = PlatformOs::Unknown;
    std::string os_name{};                    // "linux", "windows", "macos"
    bool pbr_supported = false;               // Linux PBR true; Win/macOS false
    bool antileak_supported = false;          // Linux nftables / Win WFP / macOS pf
    bool fwmark_supported = false;            // Linux SO_MARK true; Win/macOS false
    bool per_connect_hook_supported = false;  // Linux LD_PRELOAD true; Win/macOS false
    bool socket_bind_supported = false;       // SO_BINDTODEVICE / IP_UNICAST_IF / IP_BOUND_IF
    bool mptcp_supported = false;             // Runtime sysctl on Linux; false on Win/macOS
    bool requires_elevation_for_routes = true;
    bool requires_elevation_for_antileak = true;
    bool has_elevation = false;

    bool operator==(const PlatformCapabilities&) const = default;
};

// Validates native_id for a target OS (or any supported OS when PlatformOs::Unknown):
// - Windows: strict 38-char "{xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx}" GUID
// - Linux/macOS: strict 1..15-char POSIX ifname ([A-Za-z0-9._-], no '.'/'..')
// Rejects path traversal, control characters, whitespace, and shell metacharacters.
[[nodiscard]] common::Result<void> validate_native_id(
    std::string_view native_id,
    PlatformOs os = PlatformOs::Unknown);

[[nodiscard]] bool is_valid_native_id(
    std::string_view native_id,
    PlatformOs os = PlatformOs::Unknown) noexcept;

// Validates a config [interfaces.<key>] policy key:
// Accepts any valid native_id (1..15-char POSIX ifname or Windows {GUID}) OR
// a sanitized OS adapter display name (e.g. "Ethernet 2",
// "Local Area Connection* 10", "USB 10/100/1000 LAN",
// "vEthernet (Default Switch)").
[[nodiscard]] common::Result<void> validate_interface_policy_key(
    std::string_view key);

[[nodiscard]] bool is_valid_interface_policy_key(
    std::string_view key) noexcept;

// Usable WAN address validation / normalization (portable across Linux/macOS/Windows).
// - IPv4: valid IPv4 literal via inet_pton, rejects 0.0.0.0 and empty/NUL.
// - IPv6: strips optional %zone suffix, valid IPv6 via inet_pton, rejects ::,
//   ::1, ff00::/8 (multicast), and fe80::/10 (link-local).
[[nodiscard]] bool is_usable_wan_ipv4(std::string_view ip_str,
                                      std::string* out_norm = nullptr) noexcept;
[[nodiscard]] bool is_usable_wan_ipv6(std::string_view ip_str,
                                      std::string* out_norm = nullptr) noexcept;
[[nodiscard]] bool has_usable_wan_address(
    const PlatformInterfaceInfo& info) noexcept;

// Pure Linux NIC classification & sysfs parsing helpers (portable, unit-testable).
struct LinuxInterfaceSysfsProps {
    std::string_view ifname{};
    int arp_type = 0;               // /sys/class/net/<if>/type (ARPHRD_*)
    std::string_view devtype{};     // DEVTYPE=... from uevent
    std::string_view driver{};      // driver basename
    std::string_view subsystem{};   // subsystem basename
    bool has_wireless_dir = false;  // wireless/ or phy80211/ present
    bool is_tun_tap = false;        // tun_flags present
    bool is_bridge = false;         // bridge/ present
};

[[nodiscard]] PlatformInterfaceType classify_linux_interface_props(
    const LinuxInterfaceSysfsProps& props) noexcept;

[[nodiscard]] common::Result<uint64_t> parse_sysfs_u64(std::string_view text);

}  // namespace jumpup::platform
