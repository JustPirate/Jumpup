#include "linux_internal.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <charconv>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <netinet/in.h>
#include <string>
#include <sys/socket.h>
#include <unistd.h>

namespace jumpup::platform::detail {

namespace {

#ifndef IPPROTO_MPTCP
constexpr int kIpProtoMptcp = 262;
#else
constexpr int kIpProtoMptcp = IPPROTO_MPTCP;
#endif

bool has_cap_net_admin_or_root() noexcept {
    std::ifstream status("/proc/self/status");
    if (status.is_open()) {
        std::string line;
        while (std::getline(status, line)) {
            if (line.rfind("CapEff:", 0) == 0) {
                std::string_view sv(line);
                sv.remove_prefix(7);
                while (!sv.empty() &&
                       (sv.front() == ' ' || sv.front() == '\t')) {
                    sv.remove_prefix(1);
                }
                while (!sv.empty() &&
                       (sv.back() == ' ' || sv.back() == '\t' ||
                        sv.back() == '\r')) {
                    sv.remove_suffix(1);
                }
                uint64_t cap_eff = 0;
                const auto [ptr, ec] = std::from_chars(
                    sv.data(), sv.data() + sv.size(), cap_eff, 16);
                if (ec == std::errc{} && ptr == sv.data() + sv.size()) {
                    // CAP_NET_ADMIN is bit 12 in Linux capability masks.
                    constexpr uint64_t kCapNetAdminBit = (uint64_t{1} << 12);
                    return (cap_eff & kCapNetAdminBit) != 0;
                }
                break;
            }
        }
    }
    return ::geteuid() == 0;
}

bool probe_linux_mptcp_supported() noexcept {
    std::ifstream sysctl("/proc/sys/net/mptcp/enabled");
    if (!sysctl.is_open()) {
        return false;
    }
    std::string val;
    if (!std::getline(sysctl, val)) {
        return false;
    }
    const auto parsed = parse_sysfs_u64(val);
    if (!parsed || parsed.value() == 0u) {
        return false;
    }
    const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, kIpProtoMptcp);
    if (fd < 0) {
        return false;
    }
    ::close(fd);
    return true;
}

class LinuxSocketBinder final : public ISocketBinder {
public:
    common::Result<void> bind_socket_to_interface(
        NativeSocket sock,
        AddressFamily family,
        std::string_view iface_native_id,
        uint32_t fwmark,
        std::string_view source_ip) override {
        if (sock < 0) {
            return common::Result<void>::err(
                EBADF, "invalid native socket descriptor");
        }
        if (iface_native_id.empty() && fwmark == 0u && source_ip.empty()) {
            return common::Result<void>::err(
                EINVAL,
                "at least one of iface_native_id, fwmark, or source_ip is required");
        }
        if (!iface_native_id.empty()) {
            const auto valid =
                validate_native_id(iface_native_id, PlatformOs::Linux);
            if (!valid) {
                return valid;
            }
        }

        const int fd = static_cast<int>(sock);

        if (fwmark != 0u) {
            if (::setsockopt(fd, SOL_SOCKET, SO_MARK, &fwmark,
                             static_cast<socklen_t>(sizeof(fwmark))) != 0) {
                return common::Result<void>::err(
                    common::Error::from_errno(errno, "setsockopt(SO_MARK)"));
            }
        }

        if (!iface_native_id.empty()) {
            const std::string dev(iface_native_id);
            if (::setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, dev.c_str(),
                             static_cast<socklen_t>(dev.size() + 1u)) != 0) {
                return common::Result<void>::err(common::Error::from_errno(
                    errno, "setsockopt(SO_BINDTODEVICE)"));
            }
        }

        if (!source_ip.empty()) {
            const std::string ip_str(source_ip);
            struct sockaddr_in sa4 {};
            struct sockaddr_in6 sa6 {};
            if ((family == AddressFamily::Any ||
                 family == AddressFamily::IPv4) &&
                ::inet_pton(AF_INET, ip_str.c_str(), &sa4.sin_addr) == 1) {
                sa4.sin_family = AF_INET;
                if (::bind(fd, reinterpret_cast<const struct sockaddr*>(&sa4),
                           sizeof(sa4)) != 0) {
                    return common::Result<void>::err(common::Error::from_errno(
                        errno, "bind(source_ip v4)"));
                }
            } else if ((family == AddressFamily::Any ||
                        family == AddressFamily::IPv6) &&
                       ::inet_pton(AF_INET6, ip_str.c_str(), &sa6.sin6_addr) ==
                           1) {
                sa6.sin6_family = AF_INET6;
                if (::bind(fd, reinterpret_cast<const struct sockaddr*>(&sa6),
                           sizeof(sa6)) != 0) {
                    return common::Result<void>::err(common::Error::from_errno(
                        errno, "bind(source_ip v6)"));
                }
            } else {
                return common::Result<void>::err(
                    EINVAL, "invalid source_ip for socket address family");
            }
        }

        return common::Result<void>::ok();
    }

    std::string format_libtorrent_device_id(
        const PlatformInterfaceInfo& iface) const override {
        return !iface.native_id.empty() ? iface.native_id : iface.name;
    }

    PlatformCapabilities capabilities() const override {
        return linux_platform_capabilities();
    }
};

}  // namespace

PlatformCapabilities linux_platform_capabilities() {
    PlatformCapabilities caps{};
    caps.os = PlatformOs::Linux;
    caps.os_name = "linux";
    caps.pbr_supported = true;
    caps.antileak_supported = true;
    caps.fwmark_supported = true;
    caps.per_connect_hook_supported = true;
    caps.socket_bind_supported = true;
    caps.mptcp_supported = probe_linux_mptcp_supported();
    caps.requires_elevation_for_routes = true;
    caps.requires_elevation_for_antileak = true;
    caps.has_elevation = has_cap_net_admin_or_root();
    return caps;
}

common::Result<std::unique_ptr<ISocketBinder>> create_linux_socket_binder() {
    return common::Result<std::unique_ptr<ISocketBinder>>::ok(
        std::make_unique<LinuxSocketBinder>());
}

}  // namespace jumpup::platform::detail
