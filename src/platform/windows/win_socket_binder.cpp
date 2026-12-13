#ifdef _WIN32

#include "win_common.hpp"
#include "win_internal.hpp"

#include <cerrno>
#include <string>

namespace jumpup::platform::detail {

namespace {

class WinSocketBinder final : public ISocketBinder {
public:
    common::Result<void> bind_socket_to_interface(
        NativeSocket sock,
        AddressFamily family,
        std::string_view iface_native_id,
        uint32_t /*fwmark*/,
        std::string_view source_ip) override {
        if (sock == kInvalidNativeSocket) {
            return common::Result<void>::err(
                EBADF, "invalid Winsock socket handle");
        }
        if (const auto wsa = win::ensure_winsock_initialized(); !wsa) {
            return wsa;
        }
        if (iface_native_id.empty() && source_ip.empty()) {
            return common::Result<void>::err(
                EINVAL,
                "iface_native_id or source_ip must be specified on Windows");
        }

        const SOCKET s = static_cast<SOCKET>(sock);

        if (!iface_native_id.empty()) {
            const auto luid_res = win::guid_string_to_luid(iface_native_id);
            if (!luid_res) {
                return common::Result<void>::err(luid_res.error());
            }
            const auto idx_res = win::luid_to_ifindex(luid_res.value());
            if (!idx_res) {
                return common::Result<void>::err(idx_res.error());
            }
            const NET_IFINDEX if_index = idx_res.value();

            AddressFamily effective_family = family;
            if (effective_family == AddressFamily::Any) {
                WSAPROTOCOL_INFOW proto_info{};
                int info_len = sizeof(proto_info);
                if (::getsockopt(s, SOL_SOCKET, SO_PROTOCOL_INFOW,
                                 reinterpret_cast<char*>(&proto_info),
                                 &info_len) == 0) {
                    if (proto_info.iAddressFamily == AF_INET) {
                        effective_family = AddressFamily::IPv4;
                    } else if (proto_info.iAddressFamily == AF_INET6) {
                        effective_family = AddressFamily::IPv6;
                    }
                }
            }

            if (effective_family == AddressFamily::IPv4) {
                // Windows IP_UNICAST_IF requires network byte order (htonl).
                const DWORD v4_idx = ::htonl(static_cast<DWORD>(if_index));
                if (::setsockopt(s, IPPROTO_IP, IP_UNICAST_IF,
                                 reinterpret_cast<const char*>(&v4_idx),
                                 sizeof(v4_idx)) != 0) {
                    const int werr = ::WSAGetLastError();
                    return common::Result<void>::err(
                        win::win32_error_to_errno(static_cast<DWORD>(werr)),
                        "setsockopt(IP_UNICAST_IF) failed");
                }
            } else if (effective_family == AddressFamily::IPv6) {
                // Windows IPV6_UNICAST_IF requires host byte order.
                const DWORD v6_idx = static_cast<DWORD>(if_index);
                if (::setsockopt(s, IPPROTO_IPV6, IPV6_UNICAST_IF,
                                 reinterpret_cast<const char*>(&v6_idx),
                                 sizeof(v6_idx)) != 0) {
                    const int werr = ::WSAGetLastError();
                    return common::Result<void>::err(
                        win::win32_error_to_errno(static_cast<DWORD>(werr)),
                        "setsockopt(IPV6_UNICAST_IF) failed");
                }
            } else {
                bool v4_ok = false;
                bool v6_ok = false;
                int last_werr = 0;

                const DWORD v4_idx = ::htonl(static_cast<DWORD>(if_index));
                if (::setsockopt(s, IPPROTO_IP, IP_UNICAST_IF,
                                 reinterpret_cast<const char*>(&v4_idx),
                                 sizeof(v4_idx)) == 0) {
                    v4_ok = true;
                } else {
                    const int werr = ::WSAGetLastError();
                    if (werr != WSAEAFNOSUPPORT && werr != WSAEINVAL &&
                        werr != WSAENOPROTOOPT) {
                        return common::Result<void>::err(
                            win::win32_error_to_errno(static_cast<DWORD>(werr)),
                            "setsockopt(IP_UNICAST_IF) failed");
                    }
                    last_werr = werr;
                }

                const DWORD v6_idx = static_cast<DWORD>(if_index);
                if (::setsockopt(s, IPPROTO_IPV6, IPV6_UNICAST_IF,
                                 reinterpret_cast<const char*>(&v6_idx),
                                 sizeof(v6_idx)) == 0) {
                    v6_ok = true;
                } else {
                    const int werr = ::WSAGetLastError();
                    if (werr != WSAEAFNOSUPPORT && werr != WSAEINVAL &&
                        werr != WSAENOPROTOOPT) {
                        return common::Result<void>::err(
                            win::win32_error_to_errno(static_cast<DWORD>(werr)),
                            "setsockopt(IPV6_UNICAST_IF) failed");
                    }
                    last_werr = werr;
                }

                if (!v4_ok && !v6_ok) {
                    return common::Result<void>::err(
                        win::win32_error_to_errno(static_cast<DWORD>(last_werr)),
                        "setsockopt(IP_UNICAST_IF/IPV6_UNICAST_IF) failed");
                }
            }
        }

        if (!source_ip.empty()) {
            const std::string ip_str(source_ip);
            sockaddr_in sa4{};
            sockaddr_in6 sa6{};
            if ((family == AddressFamily::Any ||
                 family == AddressFamily::IPv4) &&
                ::inet_pton(AF_INET, ip_str.c_str(), &sa4.sin_addr) == 1) {
                sa4.sin_family = AF_INET;
                if (::bind(s, reinterpret_cast<const sockaddr*>(&sa4),
                           sizeof(sa4)) != 0) {
                    return common::Result<void>::err(
                        win::win32_error_to_errno(
                            static_cast<DWORD>(::WSAGetLastError())),
                        "bind(source_ip v4) failed");
                }
            } else if ((family == AddressFamily::Any ||
                        family == AddressFamily::IPv6) &&
                       ::inet_pton(AF_INET6, ip_str.c_str(), &sa6.sin6_addr) ==
                           1) {
                sa6.sin6_family = AF_INET6;
                if (::bind(s, reinterpret_cast<const sockaddr*>(&sa6),
                           sizeof(sa6)) != 0) {
                    return common::Result<void>::err(
                        win::win32_error_to_errno(
                            static_cast<DWORD>(::WSAGetLastError())),
                        "bind(source_ip v6) failed");
                }
            } else {
                return common::Result<void>::err(
                    EINVAL, "invalid source_ip for Winsock address family");
            }
        }

        return common::Result<void>::ok();
    }

    std::string format_libtorrent_device_id(
        const PlatformInterfaceInfo& iface) const override {
        // libtorrent Win32 bind_to_device requires uppercase "{GUID}".
        return iface.native_id;
    }

    PlatformCapabilities capabilities() const override {
        return win_platform_capabilities();
    }
};

}  // namespace

PlatformCapabilities win_platform_capabilities() {
    PlatformCapabilities caps{};
    caps.os = PlatformOs::Windows;
    caps.os_name = "windows";
    caps.pbr_supported = false;
    caps.antileak_supported = true;
    caps.fwmark_supported = false;
    caps.per_connect_hook_supported = false;
    caps.socket_bind_supported = true;
    caps.mptcp_supported = false;
    caps.requires_elevation_for_routes = true;
    caps.requires_elevation_for_antileak = true;
    caps.has_elevation = win::is_process_elevated();
    return caps;
}

common::Result<std::unique_ptr<ISocketBinder>> create_win_socket_binder() {
    if (const auto wsa = win::ensure_winsock_initialized(); !wsa) {
        return common::Result<std::unique_ptr<ISocketBinder>>::err(
            wsa.error());
    }
    return common::Result<std::unique_ptr<ISocketBinder>>::ok(
        std::make_unique<WinSocketBinder>());
}

}  // namespace jumpup::platform::detail

#endif  // _WIN32
