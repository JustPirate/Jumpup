#ifdef _WIN32

#include "win_common.hpp"
#include "win_internal.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace jumpup::platform::detail {

namespace {

bool contains_ci(std::string_view haystack, std::string_view needle) noexcept {
    if (needle.empty() || haystack.size() < needle.size()) {
        return false;
    }
    for (std::size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
        bool match = true;
        for (std::size_t j = 0; j < needle.size(); ++j) {
            const unsigned char a = static_cast<unsigned char>(haystack[i + j]);
            const unsigned char b = static_cast<unsigned char>(needle[j]);
            if (std::tolower(a) != std::tolower(b)) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

std::string to_upper_ascii(std::string_view s) {
    std::string out(s);
    for (char& ch : out) {
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    }
    return out;
}

std::string format_win_mac(const BYTE* addr, ULONG len) {
    if (addr == nullptr || len == 0u) {
        return {};
    }
    std::string out;
    out.reserve(len * 3u);
    char buf[4]{};
    for (ULONG i = 0; i < len; ++i) {
        if (i > 0u) {
            out.push_back(':');
        }
        std::snprintf(buf, sizeof(buf), "%02x",
                      static_cast<unsigned int>(addr[i]));
        out.append(buf);
    }
    return out;
}

std::string sockaddr_to_string(const SOCKET_ADDRESS& sa) {
    if (sa.lpSockaddr == nullptr) {
        return {};
    }
    char buf[INET6_ADDRSTRLEN]{};
    if (sa.lpSockaddr->sa_family == AF_INET &&
        sa.iSockaddrLength >= static_cast<INT>(sizeof(sockaddr_in))) {
        const auto* sa4 = reinterpret_cast<const sockaddr_in*>(sa.lpSockaddr);
        if (::inet_ntop(AF_INET, &sa4->sin_addr, buf, sizeof(buf)) != nullptr) {
            return std::string(buf);
        }
    } else if (sa.lpSockaddr->sa_family == AF_INET6 &&
               sa.iSockaddrLength >= static_cast<INT>(sizeof(sockaddr_in6))) {
        const auto* sa6 = reinterpret_cast<const sockaddr_in6*>(sa.lpSockaddr);
        if (::inet_ntop(AF_INET6, &sa6->sin6_addr, buf, sizeof(buf)) !=
            nullptr) {
            return std::string(buf);
        }
    }
    return {};
}

PlatformInterfaceType classify_win_adapter(const IP_ADAPTER_ADDRESSES* aa,
                                           std::string_view friendly_name,
                                           std::string_view description) {
    switch (aa->IfType) {
        case IF_TYPE_SOFTWARE_LOOPBACK:
            return PlatformInterfaceType::Loopback;
        case IF_TYPE_IEEE80211:
            return PlatformInterfaceType::Wifi;
        case IF_TYPE_WWANPP:
        case IF_TYPE_WWANPP2:
            return PlatformInterfaceType::Wwan;
        case IF_TYPE_TUNNEL:
        case IF_TYPE_PPP:
            return PlatformInterfaceType::Virtual;
        case IF_TYPE_ETHERNET_CSMACD:
        default:
            break;
    }

    if (contains_ci(description, "rndis") ||
        contains_ci(description, "apple mobile") ||
        contains_ci(description, "remote ndis") ||
        contains_ci(friendly_name, "tether")) {
        return PlatformInterfaceType::UsbTether;
    }
    if (contains_ci(description, "hyper-v") ||
        contains_ci(description, "wintun") ||
        contains_ci(description, "wireguard") ||
        contains_ci(description, "tap-windows") ||
        contains_ci(description, "vmware") ||
        contains_ci(description, "virtualbox") ||
        contains_ci(description, "virtual")) {
        return PlatformInterfaceType::Virtual;
    }
    if (aa->IfType == IF_TYPE_ETHERNET_CSMACD) {
        return PlatformInterfaceType::Ethernet;
    }
    return PlatformInterfaceType::Unknown;
}

common::Result<std::vector<PlatformInterfaceInfo>> enumerate_win_adapters() {
    if (const auto wsa = win::ensure_winsock_initialized(); !wsa) {
        return common::Result<std::vector<PlatformInterfaceInfo>>::err(
            wsa.error());
    }

    ULONG buf_len = 15360u;
    std::vector<uint8_t> buffer;
    ULONG ret = ERROR_BUFFER_OVERFLOW;
    const ULONG flags = GAA_FLAG_INCLUDE_PREFIX | GAA_FLAG_INCLUDE_GATEWAYS;

    for (int attempt = 0; attempt < 4; ++attempt) {
        buffer.assign(buf_len, 0u);
        auto* aa = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data());
        ret = ::GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, aa, &buf_len);
        if (ret == ERROR_SUCCESS) {
            break;
        }
        if (ret != ERROR_BUFFER_OVERFLOW) {
            return common::Result<std::vector<PlatformInterfaceInfo>>::err(
                win::win32_error_to_errno(ret),
                "GetAdaptersAddresses failed");
        }
    }
    if (ret != ERROR_SUCCESS) {
        return common::Result<std::vector<PlatformInterfaceInfo>>::err(
            win::win32_error_to_errno(ret),
            "GetAdaptersAddresses buffer overflow");
    }

    std::vector<PlatformInterfaceInfo> result;
    const auto* aa =
        reinterpret_cast<const IP_ADAPTER_ADDRESSES*>(buffer.data());
    for (; aa != nullptr; aa = aa->Next) {
        if (aa->AdapterName == nullptr) {
            continue;
        }
        PlatformInterfaceInfo info{};
        info.native_id = to_upper_ascii(aa->AdapterName);
        info.name = win::wide_to_utf8(aa->FriendlyName);
        if (info.name.empty()) {
            info.name = info.native_id;
        }
        const std::string desc = win::wide_to_utf8(aa->Description);
        info.ifindex =
            (aa->IfIndex != 0u) ? static_cast<uint32_t>(aa->IfIndex)
                                : static_cast<uint32_t>(aa->Ipv6IfIndex);
        info.luid = aa->Luid.Value;
        info.type = classify_win_adapter(aa, info.name, desc);
        info.carrier_up = (aa->OperStatus == IfOperStatusUp);

        MIB_IF_ROW2 row{};
        row.InterfaceLuid = aa->Luid;
        if (::GetIfEntry2(&row) == NO_ERROR) {
            info.admin_up = (row.AdminStatus == NET_IF_ADMIN_STATUS_UP);
        } else {
            info.admin_up = info.carrier_up;
        }

        info.mac_addr =
            format_win_mac(aa->PhysicalAddress, aa->PhysicalAddressLength);
        info.mtu = static_cast<uint32_t>(aa->Mtu);
        info.link_speed_bps =
            (aa->ReceiveLinkSpeed != 0ULL &&
             aa->ReceiveLinkSpeed != static_cast<ULONG64>(-1))
                ? static_cast<uint64_t>(aa->ReceiveLinkSpeed)
                : 0ULL;
        info.is_metered_hint = (info.type == PlatformInterfaceType::Wwan ||
                                info.type == PlatformInterfaceType::UsbTether);

        for (const auto* ua = aa->FirstUnicastAddress; ua != nullptr;
             ua = ua->Next) {
            const std::string ip = sockaddr_to_string(ua->Address);
            if (ip.empty() || ua->Address.lpSockaddr == nullptr) {
                continue;
            }
            if (ua->Address.lpSockaddr->sa_family == AF_INET) {
                info.ipv4_addrs.push_back(
                    IpPrefix{ip, static_cast<uint8_t>(ua->OnLinkPrefixLength)});
            } else if (ua->Address.lpSockaddr->sa_family == AF_INET6) {
                info.ipv6_addrs.push_back(
                    IpPrefix{ip, static_cast<uint8_t>(ua->OnLinkPrefixLength)});
            }
        }

        for (const auto* gw = aa->FirstGatewayAddress; gw != nullptr;
             gw = gw->Next) {
            const std::string ip = sockaddr_to_string(gw->Address);
            if (ip.empty() || gw->Address.lpSockaddr == nullptr) {
                continue;
            }
            if (gw->Address.lpSockaddr->sa_family == AF_INET &&
                !info.gateway_v4.has_value()) {
                info.gateway_v4 = ip;
            } else if (gw->Address.lpSockaddr->sa_family == AF_INET6 &&
                       !info.gateway_v6.has_value()) {
                info.gateway_v6 = ip;
            }
        }

        result.push_back(std::move(info));
    }

    return common::Result<std::vector<PlatformInterfaceInfo>>::ok(
        std::move(result));
}

class WinNetDiscovery final : public INetDiscovery {
public:
    ~WinNetDiscovery() override { stop_watch(); }

    common::Result<std::vector<PlatformInterfaceInfo>> enumerate_interfaces()
        override {
        return enumerate_win_adapters();
    }

    common::Result<void> start_watch(WatchCallback on_change) override {
        if (!on_change) {
            return common::Result<void>::err(
                EINVAL, "watch callback must not be empty");
        }
        std::lock_guard<std::mutex> lock(watch_mutex_);
        if (watching_) {
            return common::Result<void>::err(
                EALREADY, "Windows interface watcher is already running");
        }

        stop_requested_.store(false, std::memory_order_release);
        change_pending_ = false;
        callback_ = std::move(on_change);

        // NOTE: Do NOT call GetAdaptersAddresses synchronously inside
        // NotifyIpInterfaceChange callbacks (prohibited by Microsoft Learn).
        NETIO_STATUS st = ::NotifyIpInterfaceChange(
            AF_UNSPEC, &WinNetDiscovery::on_ip_interface_change, this, FALSE,
            &ip_iface_notify_handle_);
        if (st != NO_ERROR) {
            callback_ = nullptr;
            return common::Result<void>::err(
                win::win32_error_to_errno(st),
                "NotifyIpInterfaceChange failed");
        }

        st = ::NotifyUnicastIpAddressChange(
            AF_UNSPEC, &WinNetDiscovery::on_unicast_addr_change, this, FALSE,
            &unicast_notify_handle_);
        if (st != NO_ERROR) {
            if (ip_iface_notify_handle_ != nullptr) {
                ::CancelMibChangeNotify2(ip_iface_notify_handle_);
                ip_iface_notify_handle_ = nullptr;
            }
            callback_ = nullptr;
            return common::Result<void>::err(
                win::win32_error_to_errno(st),
                "NotifyUnicastIpAddressChange failed");
        }

        watching_ = true;
        watch_thread_ = std::thread([this]() { watcher_loop(); });
        return common::Result<void>::ok();
    }

    void stop_watch() override {
        HANDLE iface_h = nullptr;
        HANDLE addr_h = nullptr;
        std::thread to_join;
        {
            std::lock_guard<std::mutex> lock(watch_mutex_);
            if (!watching_) {
                return;
            }
            iface_h = ip_iface_notify_handle_;
            addr_h = unicast_notify_handle_;
            ip_iface_notify_handle_ = nullptr;
            unicast_notify_handle_ = nullptr;
            watching_ = false;
            stop_requested_.store(true, std::memory_order_release);
            to_join = std::move(watch_thread_);
        }

        if (iface_h != nullptr) {
            ::CancelMibChangeNotify2(iface_h);
        }
        if (addr_h != nullptr) {
            ::CancelMibChangeNotify2(addr_h);
        }

        {
            std::lock_guard<std::mutex> cv_lock(cv_mutex_);
            cv_.notify_all();
        }
        if (to_join.joinable()) {
            to_join.join();
        }
        std::lock_guard<std::mutex> lock(watch_mutex_);
        callback_ = nullptr;
    }

private:
    static VOID NETIOAPI_API_ on_ip_interface_change(
        PVOID caller_context,
        PMIB_IPINTERFACE_ROW /*row*/,
        MIB_NOTIFICATION_TYPE /*notification_type*/) {
        auto* self = static_cast<WinNetDiscovery*>(caller_context);
        if (self != nullptr) {
            self->signal_change(NetworkEventKind::LinkUpdated);
        }
    }

    static VOID NETIOAPI_API_ on_unicast_addr_change(
        PVOID caller_context,
        PMIB_UNICASTIPADDRESS_ROW /*row*/,
        MIB_NOTIFICATION_TYPE /*notification_type*/) {
        auto* self = static_cast<WinNetDiscovery*>(caller_context);
        if (self != nullptr) {
            self->signal_change(NetworkEventKind::AddressChanged);
        }
    }

    void signal_change(NetworkEventKind kind) {
        if (stop_requested_.load(std::memory_order_acquire)) {
            return;
        }
        std::lock_guard<std::mutex> lock(cv_mutex_);
        pending_kind_ = kind;
        change_pending_ = true;
        cv_.notify_one();
    }

    void watcher_loop() {
        while (!stop_requested_.load(std::memory_order_acquire)) {
            NetworkEventKind kind = NetworkEventKind::Resync;
            {
                std::unique_lock<std::mutex> lock(cv_mutex_);
                cv_.wait(lock, [this]() {
                    return stop_requested_.load(std::memory_order_acquire) ||
                           change_pending_;
                });
                if (stop_requested_.load(std::memory_order_acquire)) {
                    break;
                }
                // Debounce rapid bursts for 100ms.
                cv_.wait_for(lock, std::chrono::milliseconds(100), [this]() {
                    return stop_requested_.load(std::memory_order_acquire);
                });
                if (stop_requested_.load(std::memory_order_acquire)) {
                    break;
                }
                kind = pending_kind_;
                change_pending_ = false;
            }

            auto snap = enumerate_win_adapters();
            if (!snap || stop_requested_.load(std::memory_order_acquire)) {
                continue;
            }
            NetworkChangeEvent ev{};
            ev.kind = kind;
            ev.snapshot = std::move(snap.value());
            if (callback_) {
                callback_(ev);
            }
        }
    }

    std::mutex watch_mutex_{};
    std::mutex cv_mutex_{};
    std::condition_variable cv_{};
    bool watching_ = false;
    bool change_pending_ = false;
    NetworkEventKind pending_kind_ = NetworkEventKind::Resync;
    std::atomic<bool> stop_requested_{false};
    HANDLE ip_iface_notify_handle_ = nullptr;
    HANDLE unicast_notify_handle_ = nullptr;
    WatchCallback callback_{};
    std::thread watch_thread_{};
};

}  // namespace

common::Result<std::unique_ptr<INetDiscovery>> create_win_net_discovery() {
    if (const auto wsa = win::ensure_winsock_initialized(); !wsa) {
        return common::Result<std::unique_ptr<INetDiscovery>>::err(
            wsa.error());
    }
    return common::Result<std::unique_ptr<INetDiscovery>>::ok(
        std::make_unique<WinNetDiscovery>());
}

}  // namespace jumpup::platform::detail

#endif  // _WIN32
