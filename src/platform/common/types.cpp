#include "jumpup/platform/types.hpp"

#include <cctype>
#include <cerrno>
#include <charconv>
#include <cstring>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#endif

namespace jumpup::platform {

namespace {

constexpr bool is_windows_guid_format(std::string_view id) noexcept {
    // Expected: "{xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx}" (38 chars)
    if (id.size() != 38u) {
        return false;
    }
    if (id.front() != '{' || id.back() != '}') {
        return false;
    }
    for (std::size_t i = 1; i < 37u; ++i) {
        if (i == 9u || i == 14u || i == 19u || i == 24u) {
            if (id[i] != '-') {
                return false;
            }
        } else {
            const unsigned char ch = static_cast<unsigned char>(id[i]);
            if (std::isxdigit(ch) == 0) {
                return false;
            }
        }
    }
    return true;
}

constexpr bool starts_with_ci(std::string_view hay,
                              std::string_view prefix) noexcept {
    if (hay.size() < prefix.size()) {
        return false;
    }
    for (std::size_t i = 0; i < prefix.size(); ++i) {
        const char a = hay[i];
        const char b = prefix[i];
        const char al = (a >= 'A' && a <= 'Z') ? static_cast<char>(a + 32) : a;
        const char bl = (b >= 'A' && b <= 'Z') ? static_cast<char>(b + 32) : b;
        if (al != bl) {
            return false;
        }
    }
    return true;
}

constexpr bool eq_ci(std::string_view a, std::string_view b) noexcept {
    return a.size() == b.size() && starts_with_ci(a, b);
}

constexpr bool is_usb_tether_driver(std::string_view drv) noexcept {
    return eq_ci(drv, "rndis_host") || eq_ci(drv, "ipheth") ||
           eq_ci(drv, "cdc_ether") || eq_ci(drv, "cdc_ncm") ||
           eq_ci(drv, "cdc_eem") || eq_ci(drv, "zaurus");
}

constexpr bool is_wwan_driver(std::string_view drv) noexcept {
    return eq_ci(drv, "qmi_wwan") || eq_ci(drv, "cdc_mbim") ||
           eq_ci(drv, "huawei_cdc_ncm") || eq_ci(drv, "sierra_net") ||
           eq_ci(drv, "cdc_ncm_wwan") || eq_ci(drv, "mbim");
}

constexpr bool is_virtual_driver(std::string_view drv) noexcept {
    return eq_ci(drv, "veth") || eq_ci(drv, "bridge") || eq_ci(drv, "tun") ||
           eq_ci(drv, "tap") || eq_ci(drv, "wireguard") ||
           eq_ci(drv, "dummy") || eq_ci(drv, "macvlan") ||
           eq_ci(drv, "ipvlan") || eq_ci(drv, "vxlan") ||
           eq_ci(drv, "bonding");
}

constexpr bool is_virtual_ifname(std::string_view name) noexcept {
    return starts_with_ci(name, "veth") || starts_with_ci(name, "docker") ||
           starts_with_ci(name, "br-") || starts_with_ci(name, "virbr") ||
           starts_with_ci(name, "tun") || starts_with_ci(name, "tap") ||
           starts_with_ci(name, "wg") || starts_with_ci(name, "vmnet") ||
           starts_with_ci(name, "vboxnet") || starts_with_ci(name, "dummy");
}

}  // namespace

std::string_view to_string(PlatformOs os) noexcept {
    switch (os) {
        case PlatformOs::Linux:
            return "linux";
        case PlatformOs::Windows:
            return "windows";
        case PlatformOs::MacOs:
            return "macos";
        case PlatformOs::Unknown:
            return "unknown";
    }
    return "unknown";
}

PlatformOs current_platform_os() noexcept {
#if defined(__linux__)
    return PlatformOs::Linux;
#elif defined(_WIN32)
    return PlatformOs::Windows;
#elif defined(__APPLE__)
    return PlatformOs::MacOs;
#else
    return PlatformOs::Unknown;
#endif
}

std::string_view to_string(PlatformInterfaceType type) noexcept {
    switch (type) {
        case PlatformInterfaceType::Ethernet:
            return "Ethernet";
        case PlatformInterfaceType::Wifi:
            return "Wifi";
        case PlatformInterfaceType::UsbTether:
            return "UsbTether";
        case PlatformInterfaceType::Wwan:
            return "Wwan";
        case PlatformInterfaceType::Virtual:
            return "Virtual";
        case PlatformInterfaceType::Loopback:
            return "Loopback";
        case PlatformInterfaceType::Unknown:
            return "Unknown";
    }
    return "Unknown";
}

std::string_view to_string(AddressFamily family) noexcept {
    switch (family) {
        case AddressFamily::Any:
            return "Any";
        case AddressFamily::IPv4:
            return "IPv4";
        case AddressFamily::IPv6:
            return "IPv6";
    }
    return "Any";
}

std::string_view to_string(NetworkEventKind kind) noexcept {
    switch (kind) {
        case NetworkEventKind::LinkAdded:
            return "LinkAdded";
        case NetworkEventKind::LinkUpdated:
            return "LinkUpdated";
        case NetworkEventKind::LinkRemoved:
            return "LinkRemoved";
        case NetworkEventKind::AddressChanged:
            return "AddressChanged";
        case NetworkEventKind::RouteChanged:
            return "RouteChanged";
        case NetworkEventKind::Resync:
            return "Resync";
    }
    return "Resync";
}

std::string_view to_string(ProbeProtocol protocol) noexcept {
    switch (protocol) {
        case ProbeProtocol::TcpConnect:
            return "TcpConnect";
        case ProbeProtocol::HttpHead:
            return "HttpHead";
        case ProbeProtocol::HttpGet:
            return "HttpGet";
        case ProbeProtocol::DnsUdp:
            return "DnsUdp";
        case ProbeProtocol::IcmpEcho:
            return "IcmpEcho";
    }
    return "TcpConnect";
}

common::Result<void> validate_native_id(std::string_view native_id,
                                        PlatformOs os) {
    if (native_id.empty()) {
        return common::Result<void>::err(
            EINVAL, "interface native_id must not be empty");
    }
    for (const char raw_ch : native_id) {
        const unsigned char ch = static_cast<unsigned char>(raw_ch);
        if (ch < 0x20u || ch == 0x7Fu || ch == '/' || ch == '\\' ||
            ch == ';' || ch == ' ') {
            return common::Result<void>::err(
                EINVAL,
                "interface native_id contains disallowed or control characters");
        }
    }

    switch (os) {
        case PlatformOs::Windows:
            if (!is_windows_guid_format(native_id)) {
                return common::Result<void>::err(
                    EINVAL,
                    "Windows native_id must be a 38-char {GUID}");
            }
            return common::Result<void>::ok();

        case PlatformOs::Linux:
        case PlatformOs::MacOs:
            return common::validate_ifname(native_id);

        case PlatformOs::Unknown:
            if (is_windows_guid_format(native_id) ||
                common::is_valid_ifname(native_id)) {
                return common::Result<void>::ok();
            }
            return common::Result<void>::err(
                EINVAL,
                "native_id must be a valid POSIX ifname (1..15 chars) or Windows {GUID}");
    }
    return common::Result<void>::err(EINVAL, "unsupported PlatformOs");
}

bool is_valid_native_id(std::string_view native_id, PlatformOs os) noexcept {
    return validate_native_id(native_id, os).has_value();
}

common::Result<void> validate_interface_policy_key(std::string_view key) {
    if (key.find("..") != std::string_view::npos) {
        return common::Result<void>::err(
            EINVAL,
            "interface policy key must not contain '..'");
    }
    if (is_valid_native_id(key, PlatformOs::Unknown)) {
        return common::Result<void>::ok();
    }
    if (key.empty() || key.size() > 256u) {
        return common::Result<void>::err(
            EINVAL,
            "interface policy key must be 1..256 bytes");
    }
    if (key.front() == '/') {
        return common::Result<void>::err(
            EINVAL,
            "interface policy key must not start with '/'");
    }

    bool all_ws = true;
    bool has_ascii_letter = false;
    bool has_display_char = false;

    for (const char raw_ch : key) {
        const unsigned char ch = static_cast<unsigned char>(raw_ch);
        if (ch < 0x20u || ch == 0x7Fu || raw_ch == '\\' || raw_ch == ';') {
            return common::Result<void>::err(
                EINVAL,
                "interface policy key contains disallowed or control characters");
        }
        if (std::isspace(ch) == 0) {
            all_ws = false;
        }
        if ((raw_ch >= 'A' && raw_ch <= 'Z') ||
            (raw_ch >= 'a' && raw_ch <= 'z')) {
            has_ascii_letter = true;
        }
        const bool is_posix_ifchar =
            (raw_ch >= 'A' && raw_ch <= 'Z') ||
            (raw_ch >= 'a' && raw_ch <= 'z') ||
            (raw_ch >= '0' && raw_ch <= '9') ||
            raw_ch == '.' || raw_ch == '_' || raw_ch == '-';
        if (!is_posix_ifchar) {
            has_display_char = true;
        }
    }

    if (all_ws) {
        return common::Result<void>::err(
            EINVAL,
            "interface policy key must not be whitespace-only");
    }
    if (!has_ascii_letter || !has_display_char) {
        return common::Result<void>::err(
            EINVAL,
            "interface policy key must be a valid native_id (1..15 POSIX chars or {GUID}) or adapter display name");
    }
    return common::Result<void>::ok();
}

bool is_valid_interface_policy_key(std::string_view key) noexcept {
    return validate_interface_policy_key(key).has_value();
}

bool is_usable_wan_ipv4(std::string_view ip_str,
                        std::string* out_norm) noexcept {
    if (ip_str.empty() || ip_str.find('\0') != std::string_view::npos) {
        return false;
    }
    char raw[INET_ADDRSTRLEN]{};
    if (ip_str.size() >= sizeof(raw)) {
        return false;
    }
    std::memcpy(raw, ip_str.data(), ip_str.size());
    raw[ip_str.size()] = '\0';

    struct in_addr addr {};
    if (::inet_pton(AF_INET, raw, &addr) != 1) {
        return false;
    }
    const uint32_t host_ip = ntohl(addr.s_addr);
    const uint8_t oct0 = static_cast<uint8_t>((host_ip >> 24) & 0xffu);
    const uint8_t oct1 = static_cast<uint8_t>((host_ip >> 16) & 0xffu);
    if (oct0 == 0u) {
        return false;  // 0.0.0.0/8 ("this" network / unspecified)
    }
    // Note: 127.0.0.0/8 loopback interfaces are filtered by NetDiscover via
    // is_loopback (IFF_LOOPBACK) so synthetic loopback engine/steer tests
    // binding 127.0.0.1 remain supported.
    if (oct0 == 169u && oct1 == 254u) {
        return false;  // 169.254.0.0/16 APIPA link-local
    }
    if (oct0 >= 224u) {
        return false;  // 224.0.0.0/4 multicast, 240.0.0.0/4 reserved & broadcast
    }

    if (out_norm != nullptr) {
        char norm[INET_ADDRSTRLEN]{};
        if (::inet_ntop(AF_INET, &addr, norm, sizeof(norm)) == nullptr) {
            return false;
        }
        *out_norm = norm;
    }
    return true;
}

bool is_usable_wan_ipv6(std::string_view ip_str,
                        std::string* out_norm) noexcept {
    if (ip_str.find('\0') != std::string_view::npos) {
        return false;
    }
    const std::size_t pct = ip_str.find('%');
    if (pct != std::string_view::npos) {
        ip_str = ip_str.substr(0, pct);
    }
    if (ip_str.empty()) {
        return false;
    }
    char raw[64]{};
    if (ip_str.size() >= sizeof(raw)) {
        return false;
    }
    std::memcpy(raw, ip_str.data(), ip_str.size());
    raw[ip_str.size()] = '\0';

    struct in6_addr addr {};
    if (::inet_pton(AF_INET6, raw, &addr) != 1) {
        return false;
    }

    const uint8_t* b = addr.s6_addr;
    bool all_zero = true;
    for (int i = 0; i < 16; ++i) {
        if (b[i] != 0u) {
            all_zero = false;
            break;
        }
    }
    if (all_zero) {
        return false;
    }

    bool is_loopback = (b[15] == 1u);
    if (is_loopback) {
        for (int i = 0; i < 15; ++i) {
            if (b[i] != 0u) {
                is_loopback = false;
                break;
            }
        }
    }
    if (is_loopback) {
        return false;
    }

    if (b[0] == 0xffu) {
        return false;
    }
    if (b[0] == 0xfeu && (b[1] & 0xc0u) == 0x80u) {
        return false;
    }

    if (out_norm != nullptr) {
        char norm[INET6_ADDRSTRLEN]{};
        if (::inet_ntop(AF_INET6, &addr, norm, sizeof(norm)) == nullptr) {
            return false;
        }
        *out_norm = norm;
    }
    return true;
}

bool has_usable_wan_address(const PlatformInterfaceInfo& info) noexcept {
    for (const auto& ip : info.ipv4_addrs) {
        if (is_usable_wan_ipv4(ip.address)) {
            return true;
        }
    }
    for (const auto& ip : info.ipv6_addrs) {
        if (is_usable_wan_ipv6(ip.address)) {
            return true;
        }
    }
    return false;
}

PlatformInterfaceType classify_linux_interface_props(
    const LinuxInterfaceSysfsProps& props) noexcept {
    // 1. Loopback (ARPHRD_LOOPBACK = 772)
    if (props.arp_type == 772 || props.ifname == "lo") {
        return PlatformInterfaceType::Loopback;
    }

    // 2. Wi-Fi (must precede USB check so USB Wi-Fi dongles classify as Wifi)
    if (props.has_wireless_dir || eq_ci(props.devtype, "wlan")) {
        return PlatformInterfaceType::Wifi;
    }

    // 3. WWAN / 4G / 5G Cellular (ARPHRD_RAWIP = 519)
    if (eq_ci(props.devtype, "wwan") || is_wwan_driver(props.driver) ||
        props.arp_type == 519 || starts_with_ci(props.ifname, "wwan") ||
        starts_with_ci(props.ifname, "wwp")) {
        return PlatformInterfaceType::Wwan;
    }

    // 4. USB Tethering (RNDIS / CDC NCM / CDC Ether / iPhone ipheth)
    if (is_usb_tether_driver(props.driver) ||
        (eq_ci(props.subsystem, "usb") &&
         (starts_with_ci(props.ifname, "usb") ||
          starts_with_ci(props.ifname, "enx")))) {
        // Note: USB-to-Ethernet adapters (e.g. r8152, ax88179_178a) fall through
        // to Ethernet below unless named usb*.
        if (is_usb_tether_driver(props.driver) ||
            starts_with_ci(props.ifname, "usb")) {
            return PlatformInterfaceType::UsbTether;
        }
    }
    if (starts_with_ci(props.ifname, "usb")) {
        return PlatformInterfaceType::UsbTether;
    }

    // 5. Virtual interfaces (bridges, veth, tun/tap, wireguard, PPP, tunnels)
    // ARPHRD_NONE=65534, ARPHRD_PPP=512, ARPHRD_TUNNEL=768, ARPHRD_TUNNEL6=769,
    // ARPHRD_SIT=776, ARPHRD_IPGRE=778
    if (props.is_bridge || props.is_tun_tap ||
        eq_ci(props.devtype, "bridge") || eq_ci(props.devtype, "bond") ||
        eq_ci(props.devtype, "vlan") || is_virtual_driver(props.driver) ||
        is_virtual_ifname(props.ifname) || props.arp_type == 65534 ||
        props.arp_type == 512 || props.arp_type == 768 ||
        props.arp_type == 769 || props.arp_type == 776 ||
        props.arp_type == 778) {
        return PlatformInterfaceType::Virtual;
    }

    // 6. Wired Ethernet (ARPHRD_ETHER = 1)
    if (props.arp_type == 1) {
        return PlatformInterfaceType::Ethernet;
    }

    return PlatformInterfaceType::Unknown;
}

common::Result<uint64_t> parse_sysfs_u64(std::string_view text) {
    while (!text.empty() &&
           (text.back() == '\n' || text.back() == '\r' ||
            text.back() == ' ' || text.back() == '\t')) {
        text.remove_suffix(1);
    }
    while (!text.empty() &&
           (text.front() == ' ' || text.front() == '\t')) {
        text.remove_prefix(1);
    }
    if (text.empty()) {
        return common::Result<uint64_t>::err(
            EINVAL, "empty sysfs numeric counter value");
    }
    uint64_t value = 0;
    const char* begin = text.data();
    const char* end = text.data() + text.size();
    const auto [ptr, ec] = std::from_chars(begin, end, value, 10);
    if (ec != std::errc{} || ptr != end) {
        return common::Result<uint64_t>::err(
            EINVAL, "invalid unsigned 64-bit sysfs counter value");
    }
    return common::Result<uint64_t>::ok(value);
}

}  // namespace jumpup::platform
