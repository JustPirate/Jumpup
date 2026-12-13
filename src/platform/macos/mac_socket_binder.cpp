#ifdef __APPLE__

#include "mac_internal.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <net/if.h>
#include <netinet/in.h>
#include <string>
#include <sys/socket.h>
#include <unistd.h>

namespace jumpup::platform::detail {

namespace {

class MacSocketBinder final : public ISocketBinder {
public:
    common::Result<void> bind_socket_to_interface(
        NativeSocket sock,
        AddressFamily family,
        std::string_view iface_native_id,
        uint32_t /*fwmark*/,
        std::string_view source_ip) override {
        if (sock < 0) {
            return common::Result<void>::err(
                EBADF, "invalid BSD socket descriptor");
        }
        if (iface_native_id.empty() && source_ip.empty()) {
            return common::Result<void>::err(
                EINVAL,
                "iface_native_id or source_ip must be specified on macOS");
        }
        const int fd = static_cast<int>(sock);

        if (!iface_native_id.empty()) {
            const auto valid =
                validate_native_id(iface_native_id, PlatformOs::MacOs);
            if (!valid) {
                return valid;
            }
            const std::string ifname(iface_native_id);
            const unsigned int idx = ::if_nametoindex(ifname.c_str());
            if (idx == 0u) {
                return common::Result<void>::err(
                    ENODEV, "if_nametoindex failed for: " + ifname);
            }
            const int opt_idx = static_cast<int>(idx);

            AddressFamily effective_family = family;
            if (effective_family == AddressFamily::Any) {
                struct sockaddr_storage ss {};
                socklen_t ss_len = sizeof(ss);
                if (::getsockname(fd, reinterpret_cast<struct sockaddr*>(&ss),
                                  &ss_len) == 0) {
                    if (ss.ss_family == AF_INET) {
                        effective_family = AddressFamily::IPv4;
                    } else if (ss.ss_family == AF_INET6) {
                        effective_family = AddressFamily::IPv6;
                    }
                }
            }

            if (effective_family == AddressFamily::IPv4) {
                if (::setsockopt(fd, IPPROTO_IP, IP_BOUND_IF, &opt_idx,
                                 sizeof(opt_idx)) != 0) {
                    return common::Result<void>::err(common::Error::from_errno(
                        errno, "setsockopt(IP_BOUND_IF)"));
                }
            } else if (effective_family == AddressFamily::IPv6) {
                if (::setsockopt(fd, IPPROTO_IPV6, IPV6_BOUND_IF, &opt_idx,
                                 sizeof(opt_idx)) != 0) {
                    return common::Result<void>::err(common::Error::from_errno(
                        errno, "setsockopt(IPV6_BOUND_IF)"));
                }
            } else {
                bool v4_ok = false;
                bool v6_ok = false;
                int last_err = 0;

                if (::setsockopt(fd, IPPROTO_IP, IP_BOUND_IF, &opt_idx,
                                 sizeof(opt_idx)) == 0) {
                    v4_ok = true;
                } else {
                    const int err = errno;
                    if (err != EAFNOSUPPORT && err != EINVAL &&
                        err != ENOPROTOOPT) {
                        return common::Result<void>::err(
                            common::Error::from_errno(
                                err, "setsockopt(IP_BOUND_IF)"));
                    }
                    last_err = err;
                }

                if (::setsockopt(fd, IPPROTO_IPV6, IPV6_BOUND_IF, &opt_idx,
                                 sizeof(opt_idx)) == 0) {
                    v6_ok = true;
                } else {
                    const int err = errno;
                    if (err != EAFNOSUPPORT && err != EINVAL &&
                        err != ENOPROTOOPT) {
                        return common::Result<void>::err(
                            common::Error::from_errno(
                                err, "setsockopt(IPV6_BOUND_IF)"));
                    }
                    last_err = err;
                }

                if (!v4_ok && !v6_ok) {
                    return common::Result<void>::err(
                        common::Error::from_errno(
                            last_err != 0 ? last_err : EINVAL,
                            "setsockopt(IP_BOUND_IF/IPV6_BOUND_IF)"));
                }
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
                    EINVAL, "invalid source_ip for macOS socket family");
            }
        }

        return common::Result<void>::ok();
    }

    std::string format_libtorrent_device_id(
        const PlatformInterfaceInfo& iface) const override {
        return !iface.native_id.empty() ? iface.native_id : iface.name;
    }

    PlatformCapabilities capabilities() const override {
        return mac_platform_capabilities();
    }
};

}  // namespace

PlatformCapabilities mac_platform_capabilities() {
    PlatformCapabilities caps{};
    caps.os = PlatformOs::MacOs;
    caps.os_name = "macos";
    caps.pbr_supported = false;
    caps.antileak_supported = true;
    caps.fwmark_supported = false;
    caps.per_connect_hook_supported = false;
    caps.socket_bind_supported = true;
    caps.mptcp_supported = false;
    caps.requires_elevation_for_routes = true;
    caps.requires_elevation_for_antileak = true;
    caps.has_elevation = (::geteuid() == 0);
    return caps;
}

common::Result<std::unique_ptr<ISocketBinder>> create_mac_socket_binder() {
    return common::Result<std::unique_ptr<ISocketBinder>>::ok(
        std::make_unique<MacSocketBinder>());
}

}  // namespace jumpup::platform::detail

#endif  // __APPLE__
