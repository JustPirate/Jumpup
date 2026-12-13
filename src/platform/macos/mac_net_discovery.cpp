#ifdef __APPLE__

#include "mac_internal.hpp"

#include <CoreFoundation/CoreFoundation.h>
#include <SystemConfiguration/SystemConfiguration.h>
#include <arpa/inet.h>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dispatch/dispatch.h>
#include <ifaddrs.h>
#include <map>
#include <mutex>
#include <net/if.h>
#include <net/if_dl.h>
#include <net/if_media.h>
#include <net/if_types.h>
#include <optional>
#include <string>
#include <string_view>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

namespace jumpup::platform::detail {

namespace {

void noop_dispatch(void* /*context*/) noexcept {}

template <typename T>
class CfGuard {
public:
    explicit CfGuard(T ref = nullptr) noexcept : ref_(ref) {}
    ~CfGuard() {
        if (ref_ != nullptr) {
            ::CFRelease(ref_);
        }
    }
    CfGuard(const CfGuard&) = delete;
    CfGuard& operator=(const CfGuard&) = delete;
    [[nodiscard]] T get() const noexcept { return ref_; }

private:
    T ref_;
};

std::string cfstring_to_std(CFStringRef str) {
    if (str == nullptr) {
        return {};
    }
    if (const char* fast = ::CFStringGetCStringPtr(str, kCFStringEncodingUTF8)) {
        return std::string(fast);
    }
    const CFIndex len = ::CFStringGetLength(str);
    const CFIndex max_size =
        ::CFStringGetMaximumSizeForEncoding(len, kCFStringEncodingUTF8) + 1;
    std::string out(static_cast<std::size_t>(max_size), '\0');
    if (::CFStringGetCString(str, out.data(), max_size,
                             kCFStringEncodingUTF8)) {
        out.resize(std::strlen(out.c_str()));
        return out;
    }
    return {};
}

bool contains_ci(std::string_view hay, std::string_view needle) noexcept {
    if (needle.empty() || hay.size() < needle.size()) {
        return false;
    }
    for (std::size_t i = 0; i + needle.size() <= hay.size(); ++i) {
        bool ok = true;
        for (std::size_t j = 0; j < needle.size(); ++j) {
            if (std::tolower(static_cast<unsigned char>(hay[i + j])) !=
                std::tolower(static_cast<unsigned char>(needle[j]))) {
                ok = false;
                break;
            }
        }
        if (ok) {
            return true;
        }
    }
    return false;
}

uint8_t count_netmask_bits_v4(const struct sockaddr* nm) noexcept {
    if (nm == nullptr || nm->sa_family != AF_INET) {
        return 0;
    }
    const auto* sin = reinterpret_cast<const struct sockaddr_in*>(nm);
    uint32_t mask = ntohl(sin->sin_addr.s_addr);
    uint8_t bits = 0;
    while ((mask & 0x80000000u) != 0u) {
        ++bits;
        mask <<= 1u;
    }
    return bits;
}

uint8_t count_netmask_bits_v6(const struct sockaddr* nm) noexcept {
    if (nm == nullptr || nm->sa_family != AF_INET6) {
        return 0;
    }
    const auto* sin6 = reinterpret_cast<const struct sockaddr_in6*>(nm);
    uint8_t bits = 0;
    for (int i = 0; i < 16; ++i) {
        uint8_t b = sin6->sin6_addr.s6_addr[i];
        if (b == 0xFFu) {
            bits += 8;
        } else {
            while ((b & 0x80u) != 0u) {
                ++bits;
                b <<= 1u;
            }
            break;
        }
    }
    return bits;
}

struct ScInterfaceMeta {
    std::string friendly_name{};
    std::string hardware{};
    std::string user_defined_name{};
    std::optional<std::string> router_v4{};
    std::optional<std::string> router_v6{};
};

std::map<std::string, ScInterfaceMeta> query_sc_metadata() {
    std::map<std::string, ScInterfaceMeta> meta;
    CfGuard<SCDynamicStoreRef> store(::SCDynamicStoreCreate(
        nullptr, CFSTR("jumpup.net_discover.query"), nullptr, nullptr));
    if (store.get() == nullptr) {
        return meta;
    }

    // Read Setup:/Network/Service/*/Interface for hardware/friendly hints.
    CfGuard<CFStringRef> setup_pat(
        ::CFStringCreateCopy(nullptr, CFSTR("Setup:/Network/Service/.*/Interface")));
    CfGuard<CFArrayRef> setup_keys(
        ::SCDynamicStoreCopyKeyList(store.get(), setup_pat.get()));
    if (setup_keys.get() != nullptr) {
        const CFIndex count = ::CFArrayGetCount(setup_keys.get());
        for (CFIndex i = 0; i < count; ++i) {
            auto key = static_cast<CFStringRef>(
                ::CFArrayGetValueAtIndex(setup_keys.get(), i));
            CfGuard<CFPropertyListRef> prop(
                ::SCDynamicStoreCopyValue(store.get(), key));
            if (prop.get() == nullptr ||
                ::CFGetTypeID(prop.get()) != ::CFDictionaryGetTypeID()) {
                continue;
            }
            auto dict = static_cast<CFDictionaryRef>(prop.get());
            auto bsd_cf = static_cast<CFStringRef>(
                ::CFDictionaryGetValue(dict, CFSTR("DeviceName")));
            if (bsd_cf == nullptr ||
                ::CFGetTypeID(bsd_cf) != ::CFStringGetTypeID()) {
                continue;
            }
            const std::string bsd_name = cfstring_to_std(bsd_cf);
            if (bsd_name.empty()) {
                continue;
            }
            auto& entry = meta[bsd_name];
            if (auto hw = static_cast<CFStringRef>(
                    ::CFDictionaryGetValue(dict, CFSTR("Hardware")));
                hw != nullptr && ::CFGetTypeID(hw) == ::CFStringGetTypeID()) {
                entry.hardware = cfstring_to_std(hw);
            }
            if (auto udn = static_cast<CFStringRef>(
                    ::CFDictionaryGetValue(dict, CFSTR("UserDefinedName")));
                udn != nullptr && ::CFGetTypeID(udn) == ::CFStringGetTypeID()) {
                entry.user_defined_name = cfstring_to_std(udn);
                entry.friendly_name = entry.user_defined_name;
            }
        }
    }

    // Read Global IPv4/IPv6 primary router as fallback.
    const auto read_router_from_key = [&](CFStringRef key, bool is_v6) {
        CfGuard<CFPropertyListRef> prop(
            ::SCDynamicStoreCopyValue(store.get(), key));
        if (prop.get() == nullptr ||
            ::CFGetTypeID(prop.get()) != ::CFDictionaryGetTypeID()) {
            return;
        }
        auto dict = static_cast<CFDictionaryRef>(prop.get());
        auto primary = static_cast<CFStringRef>(
            ::CFDictionaryGetValue(dict, CFSTR("PrimaryInterface")));
        auto router = static_cast<CFStringRef>(
            ::CFDictionaryGetValue(dict, CFSTR("Router")));
        if (primary != nullptr && router != nullptr &&
            ::CFGetTypeID(primary) == ::CFStringGetTypeID() &&
            ::CFGetTypeID(router) == ::CFStringGetTypeID()) {
            const std::string ifn = cfstring_to_std(primary);
            const std::string gw = cfstring_to_std(router);
            if (!ifn.empty() && !gw.empty()) {
                if (is_v6) {
                    meta[ifn].router_v6 = gw;
                } else {
                    meta[ifn].router_v4 = gw;
                }
            }
        }
    };
    read_router_from_key(CFSTR("State:/Network/Global/IPv4"), false);
    read_router_from_key(CFSTR("State:/Network/Global/IPv6"), true);

    return meta;
}

common::Result<std::vector<PlatformInterfaceInfo>> enumerate_mac_interfaces() {
    struct ifaddrs* raw_ifap = nullptr;
    if (::getifaddrs(&raw_ifap) != 0) {
        return common::Result<std::vector<PlatformInterfaceInfo>>::err(
            common::Error::from_errno(errno, "getifaddrs"));
    }
    struct IfaddrsGuard {
        struct ifaddrs* ptr;
        ~IfaddrsGuard() {
            if (ptr != nullptr) {
                ::freeifaddrs(ptr);
            }
        }
    } ifap_guard{raw_ifap};

    const int ioctl_fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    struct FdGuard {
        int fd;
        ~FdGuard() {
            if (fd >= 0) {
                ::close(fd);
            }
        }
    } ioctl_guard{ioctl_fd};

    const auto sc_meta = query_sc_metadata();
    CfGuard<SCDynamicStoreRef> sc_store(::SCDynamicStoreCreate(
        nullptr, CFSTR("jumpup.net_discover.if"), nullptr, nullptr));

    std::map<std::string, PlatformInterfaceInfo> by_name;
    std::map<std::string, uint8_t> sdl_types;

    for (struct ifaddrs* p = raw_ifap; p != nullptr; p = p->ifa_next) {
        if (p->ifa_name == nullptr) {
            continue;
        }
        const std::string ifname(p->ifa_name);
        auto& info = by_name[ifname];
        if (info.native_id.empty()) {
            info.native_id = ifname;
            info.name = ifname;
            info.ifindex = static_cast<uint32_t>(::if_nametoindex(p->ifa_name));
            info.admin_up = (p->ifa_flags & IFF_UP) != 0u;
            info.carrier_up = (p->ifa_flags & IFF_RUNNING) != 0u;

            if (const auto meta_it = sc_meta.find(ifname);
                meta_it != sc_meta.end()) {
                if (!meta_it->second.friendly_name.empty()) {
                    info.name = meta_it->second.friendly_name;
                }
                if (meta_it->second.router_v4.has_value()) {
                    info.gateway_v4 = meta_it->second.router_v4;
                }
                if (meta_it->second.router_v6.has_value()) {
                    info.gateway_v6 = meta_it->second.router_v6;
                }
            }
        }

        if (p->ifa_addr == nullptr) {
            continue;
        }
        if (p->ifa_addr->sa_family == AF_LINK) {
            const auto* sdl =
                reinterpret_cast<const struct sockaddr_dl*>(p->ifa_addr);
            sdl_types[ifname] = sdl->sdl_type;
            if (sdl->sdl_alen == 6u) {
                const auto* mac =
                    reinterpret_cast<const uint8_t*>(LLADDR(sdl));
                char mac_buf[18]{};
                std::snprintf(mac_buf, sizeof(mac_buf),
                              "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1],
                              mac[2], mac[3], mac[4], mac[5]);
                info.mac_addr = mac_buf;
            }
        } else if (p->ifa_addr->sa_family == AF_INET) {
            const auto* sin =
                reinterpret_cast<const struct sockaddr_in*>(p->ifa_addr);
            char ip_buf[INET_ADDRSTRLEN]{};
            if (::inet_ntop(AF_INET, &sin->sin_addr, ip_buf, sizeof(ip_buf)) !=
                nullptr) {
                info.ipv4_addrs.push_back(IpPrefix{
                    ip_buf, count_netmask_bits_v4(p->ifa_netmask)});
            }
        } else if (p->ifa_addr->sa_family == AF_INET6) {
            const auto* sin6 =
                reinterpret_cast<const struct sockaddr_in6*>(p->ifa_addr);
            char ip_buf[INET6_ADDRSTRLEN]{};
            if (::inet_ntop(AF_INET6, &sin6->sin6_addr, ip_buf,
                            sizeof(ip_buf)) != nullptr) {
                info.ipv6_addrs.push_back(IpPrefix{
                    ip_buf, count_netmask_bits_v6(p->ifa_netmask)});
            }
        }
    }

    std::vector<PlatformInterfaceInfo> result;
    result.reserve(by_name.size());
    for (auto& [ifname, info] : by_name) {
        bool media_wifi = false;
        if (ioctl_fd >= 0) {
            struct ifreq ifr {};
            std::strncpy(ifr.ifr_name, ifname.c_str(), IFNAMSIZ - 1);
            if (::ioctl(ioctl_fd, SIOCGIFMTU, &ifr) == 0) {
                info.mtu = static_cast<uint32_t>(ifr.ifr_mtu);
            }
            struct ifmediareq ifmr {};
            std::strncpy(ifmr.ifm_name, ifname.c_str(), IFNAMSIZ - 1);
            ifmr.ifm_count = 0;
            if (::ioctl(ioctl_fd, SIOCGIFMEDIA, &ifmr) == 0) {
                if ((ifmr.ifm_status & IFM_AVALID) != 0) {
                    info.carrier_up = (ifmr.ifm_status & IFM_ACTIVE) != 0;
                }
                if (IFM_TYPE(ifmr.ifm_active) == IFM_IEEE80211 ||
                    IFM_TYPE(ifmr.ifm_current) == IFM_IEEE80211) {
                    media_wifi = true;
                }
            }
        }

        if (sc_store.get() != nullptr) {
            const auto read_if_gw = [&](const char* proto_suffix,
                                        std::optional<std::string>& dst) {
                if (dst.has_value()) {
                    return;
                }
                const std::string key_str =
                    "State:/Network/Interface/" + ifname + "/" + proto_suffix;
                CfGuard<CFStringRef> key(::CFStringCreateWithCString(
                    nullptr, key_str.c_str(), kCFStringEncodingUTF8));
                if (key.get() == nullptr) {
                    return;
                }
                CfGuard<CFPropertyListRef> prop(
                    ::SCDynamicStoreCopyValue(sc_store.get(), key.get()));
                if (prop.get() != nullptr &&
                    ::CFGetTypeID(prop.get()) == ::CFDictionaryGetTypeID()) {
                    auto dict = static_cast<CFDictionaryRef>(prop.get());
                    if (auto r = static_cast<CFStringRef>(
                            ::CFDictionaryGetValue(dict, CFSTR("Router")));
                        r != nullptr &&
                        ::CFGetTypeID(r) == ::CFStringGetTypeID()) {
                        const std::string gw = cfstring_to_std(r);
                        if (!gw.empty()) {
                            dst = gw;
                        }
                    }
                }
            };
            read_if_gw("IPv4", info.gateway_v4);
            read_if_gw("IPv6", info.gateway_v6);
        }

        const uint8_t sdl_type = sdl_types.count(ifname) ? sdl_types[ifname] : 0;
        const auto meta_it = sc_meta.find(ifname);
        const std::string hw =
            (meta_it != sc_meta.end()) ? meta_it->second.hardware : "";
        const std::string udn =
            (meta_it != sc_meta.end()) ? meta_it->second.user_defined_name : "";

        if (sdl_type == IFT_LOOP || ifname == "lo0") {
            info.type = PlatformInterfaceType::Loopback;
        } else if (media_wifi || hw == "AirPort" ||
                   contains_ci(udn, "wi-fi")) {
            info.type = PlatformInterfaceType::Wifi;
        } else if (sdl_type == IFT_CELLULAR || hw == "Modem" ||
                   hw == "WWAN") {
            info.type = PlatformInterfaceType::Wwan;
        } else if (contains_ci(udn, "iphone") || contains_ci(udn, "usb") ||
                   contains_ci(udn, "rndis") || contains_ci(udn, "tether")) {
            info.type = PlatformInterfaceType::UsbTether;
        } else if (sdl_type == IFT_PPP || sdl_type == IFT_SLIP ||
                   ifname.rfind("utun", 0) == 0 ||
                   ifname.rfind("bridge", 0) == 0 ||
                   ifname.rfind("awdl", 0) == 0 ||
                   ifname.rfind("llw", 0) == 0 ||
                   ifname.rfind("gif", 0) == 0 ||
                   ifname.rfind("stf", 0) == 0) {
            info.type = PlatformInterfaceType::Virtual;
        } else if (sdl_type == IFT_ETHER) {
            info.type = PlatformInterfaceType::Ethernet;
        } else {
            info.type = PlatformInterfaceType::Unknown;
        }

        info.is_metered_hint = (info.type == PlatformInterfaceType::Wwan ||
                                info.type == PlatformInterfaceType::UsbTether);
        result.push_back(std::move(info));
    }

    return common::Result<std::vector<PlatformInterfaceInfo>>::ok(
        std::move(result));
}

class MacNetDiscovery final : public INetDiscovery {
public:
    ~MacNetDiscovery() override { stop_watch(); }

    common::Result<std::vector<PlatformInterfaceInfo>> enumerate_interfaces()
        override {
        return enumerate_mac_interfaces();
    }

    common::Result<void> start_watch(WatchCallback on_change) override {
        if (!on_change) {
            return common::Result<void>::err(
                EINVAL, "watch callback must not be empty");
        }
        std::lock_guard<std::mutex> lock(watch_mutex_);
        if (watching_) {
            return common::Result<void>::err(
                EALREADY, "macOS interface watcher is already running");
        }

        SCDynamicStoreContext ctx{0, this, nullptr, nullptr, nullptr};
        SCDynamicStoreRef store = ::SCDynamicStoreCreate(
            nullptr, CFSTR("jumpup.net_watch"), &MacNetDiscovery::on_sc_change,
            &ctx);
        if (store == nullptr) {
            return common::Result<void>::err(
                EIO, "SCDynamicStoreCreate failed");
        }

        const CFStringRef pattern_strs[2] = {
            CFSTR("State:/Network/Interface/.*"),
            CFSTR("State:/Network/Global/(IPv4|IPv6)")};
        CfGuard<CFArrayRef> patterns(::CFArrayCreate(
            nullptr, reinterpret_cast<const void**>(pattern_strs), 2,
            &kCFTypeArrayCallBacks));
        if (patterns.get() == nullptr ||
            !::SCDynamicStoreSetNotificationKeys(store, nullptr,
                                                 patterns.get())) {
            ::CFRelease(store);
            return common::Result<void>::err(
                EIO, "SCDynamicStoreSetNotificationKeys failed");
        }

        dispatch_queue_t q =
            ::dispatch_queue_create("com.jumpup.netwatch", DISPATCH_QUEUE_SERIAL);
        if (q == nullptr) {
            ::CFRelease(store);
            return common::Result<void>::err(
                ENOMEM, "dispatch_queue_create failed");
        }
        if (!::SCDynamicStoreSetDispatchQueue(store, q)) {
            ::CFRelease(store);
#if defined(__has_feature)
#if !__has_feature(objc_arc)
            ::dispatch_release(q);
#endif
#else
            ::dispatch_release(q);
#endif
            return common::Result<void>::err(
                EIO, "SCDynamicStoreSetDispatchQueue failed");
        }

        callback_ = std::move(on_change);
        store_ = store;
        queue_ = q;
        watching_ = true;
        return common::Result<void>::ok();
    }

    void stop_watch() override {
        SCDynamicStoreRef store = nullptr;
        dispatch_queue_t q = nullptr;
        {
            std::lock_guard<std::mutex> lock(watch_mutex_);
            if (!watching_) {
                return;
            }
            watching_ = false;
            store = store_;
            q = queue_;
            store_ = nullptr;
            queue_ = nullptr;
            callback_ = nullptr;
        }
        if (store != nullptr) {
            ::SCDynamicStoreSetDispatchQueue(store, nullptr);
            ::CFRelease(store);
        }
        if (q != nullptr) {
            // Drain any in-flight block on the serial queue before releasing.
            ::dispatch_sync_f(q, nullptr, &noop_dispatch);
#if defined(__has_feature)
#if !__has_feature(objc_arc)
            ::dispatch_release(q);
#endif
#else
            ::dispatch_release(q);
#endif
        }
    }

private:
    static void on_sc_change(SCDynamicStoreRef /*store*/,
                             CFArrayRef /*changed_keys*/,
                             void* info) {
        auto* self = static_cast<MacNetDiscovery*>(info);
        if (self == nullptr) {
            return;
        }
        WatchCallback cb;
        {
            std::lock_guard<std::mutex> lock(self->watch_mutex_);
            if (!self->watching_ || !self->callback_) {
                return;
            }
            cb = self->callback_;
        }
        auto snap = enumerate_mac_interfaces();
        if (!snap) {
            return;
        }
        NetworkChangeEvent ev{};
        ev.kind = NetworkEventKind::Resync;
        ev.snapshot = std::move(snap.value());
        cb(ev);
    }

    std::mutex watch_mutex_{};
    bool watching_ = false;
    SCDynamicStoreRef store_ = nullptr;
    dispatch_queue_t queue_ = nullptr;
    WatchCallback callback_{};
};

}  // namespace

common::Result<std::unique_ptr<INetDiscovery>> create_mac_net_discovery() {
    return common::Result<std::unique_ptr<INetDiscovery>>::ok(
        std::make_unique<MacNetDiscovery>());
}

}  // namespace jumpup::platform::detail

#endif  // __APPLE__
