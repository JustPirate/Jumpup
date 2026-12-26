#include "linux_internal.hpp"

#include <arpa/inet.h>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <libmnl/libmnl.h>
#include <net/if.h>  // Must precede <linux/if.h> for glibc/UAPI compat

// libmnl < 1.0.5 (e.g., Debian bookworm) omits MNL_SOCKET_DUMP_SIZE (32 KiB).
#ifndef MNL_SOCKET_DUMP_SIZE
#define MNL_SOCKET_DUMP_SIZE 32768
#endif
#include <linux/if.h>
#include <linux/if_addr.h>
#include <linux/if_arp.h>
#include <linux/if_link.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <map>
#include <mutex>
#include <optional>
#include <poll.h>
#include <string>
#include <string_view>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

namespace jumpup::platform::detail {

namespace {

class MnlSocketGuard {
public:
    explicit MnlSocketGuard(struct mnl_socket* s) noexcept : sock_(s) {}
    ~MnlSocketGuard() {
        if (sock_ != nullptr) {
            mnl_socket_close(sock_);
        }
    }
    MnlSocketGuard(const MnlSocketGuard&) = delete;
    MnlSocketGuard& operator=(const MnlSocketGuard&) = delete;
    [[nodiscard]] struct mnl_socket* get() const noexcept { return sock_; }
    [[nodiscard]] struct mnl_socket* release() noexcept {
        struct mnl_socket* tmp = sock_;
        sock_ = nullptr;
        return tmp;
    }

private:
    struct mnl_socket* sock_;
};

class FdGuard {
public:
    explicit FdGuard(int fd = -1) noexcept : fd_(fd) {}
    ~FdGuard() { reset(); }
    FdGuard(const FdGuard&) = delete;
    FdGuard& operator=(const FdGuard&) = delete;

    void reset(int new_fd = -1) noexcept {
        if (fd_ >= 0) {
            ::close(fd_);
        }
        fd_ = new_fd;
    }

    [[nodiscard]] int get() const noexcept { return fd_; }

private:
    int fd_;
};

bool path_exists(const std::string& p) noexcept {
    struct stat st {};
    return ::stat(p.c_str(), &st) == 0;
}

std::optional<std::string> read_first_line(const std::string& path) {
    std::ifstream ifs(path);
    if (!ifs.is_open()) {
        return std::nullopt;
    }
    std::string line;
    if (!std::getline(ifs, line)) {
        return std::nullopt;
    }
    while (!line.empty() &&
           (line.back() == '\n' || line.back() == '\r' ||
            line.back() == ' ')) {
        line.pop_back();
    }
    return line;
}

std::string read_symlink_basename(const std::string& link_path) {
    char buf[512]{};
    const ssize_t n = ::readlink(link_path.c_str(), buf, sizeof(buf) - 1);
    if (n <= 0) {
        return {};
    }
    buf[n] = '\0';
    const std::string_view sv(buf, static_cast<std::size_t>(n));
    const std::size_t slash = sv.rfind('/');
    if (slash == std::string_view::npos) {
        return std::string(sv);
    }
    return std::string(sv.substr(slash + 1));
}

struct UeventKV {
    std::string devtype{};
    std::string driver{};
};

UeventKV read_uevent_props(const std::string& uevent_path) {
    UeventKV kv{};
    std::ifstream ifs(uevent_path);
    if (!ifs.is_open()) {
        return kv;
    }
    std::string line;
    while (std::getline(ifs, line)) {
        if (line.rfind("DEVTYPE=", 0) == 0) {
            kv.devtype = line.substr(8);
        } else if (line.rfind("DRIVER=", 0) == 0) {
            kv.driver = line.substr(7);
        }
    }
    return kv;
}

struct RawLinkEntry {
    uint32_t ifindex = 0;
    std::string ifname{};
    uint32_t flags = 0;
    uint32_t mtu = 0;
    std::string mac_addr{};
    uint8_t operstate = 0;
    uint16_t arp_type = 0;
};

struct RawAddrEntry {
    uint32_t ifindex = 0;
    int family = AF_UNSPEC;
    uint8_t prefix_len = 0;
    uint32_t flags = 0;
    std::string ip{};
    bool is_link_local = false;
};

struct RawDefaultRoute {
    uint32_t ifindex = 0;
    int family = AF_UNSPEC;
    uint32_t table_id = 0;
    std::string gateway{};
};

std::string format_mac(const uint8_t* bytes, std::size_t len) {
    if (bytes == nullptr || len != 6u) {
        return {};
    }
    char out[18]{};
    std::snprintf(out, sizeof(out), "%02x:%02x:%02x:%02x:%02x:%02x",
                  bytes[0], bytes[1], bytes[2], bytes[3], bytes[4], bytes[5]);
    return std::string(out);
}

int parse_link_attr_cb(const struct nlattr* attr, void* data) {
    const struct nlattr** tb = static_cast<const struct nlattr**>(data);
    const int type = mnl_attr_get_type(attr);
    if (mnl_attr_type_valid(attr, IFLA_MAX) < 0) {
        return MNL_CB_OK;
    }
    if (type == IFLA_IFNAME || type == IFLA_MTU || type == IFLA_ADDRESS ||
        type == IFLA_OPERSTATE) {
        tb[type] = attr;
    }
    return MNL_CB_OK;
}

int link_dump_cb(const struct nlmsghdr* nlh, void* data) {
    auto* out = static_cast<std::vector<RawLinkEntry>*>(data);
    if (nlh->nlmsg_type != RTM_NEWLINK ||
        nlh->nlmsg_len < NLMSG_LENGTH(sizeof(struct ifinfomsg))) {
        return MNL_CB_OK;
    }
    struct ifinfomsg ifm {};
    std::memcpy(&ifm, mnl_nlmsg_get_payload(nlh), sizeof(ifm));
    if (ifm.ifi_index <= 0) {
        return MNL_CB_OK;
    }

    const struct nlattr* tb[IFLA_MAX + 1]{};
    if (mnl_attr_parse(nlh, sizeof(ifm), parse_link_attr_cb, tb) < 0) {
        return MNL_CB_OK;
    }
    if (tb[IFLA_IFNAME] == nullptr) {
        return MNL_CB_OK;
    }
    const char* name_ptr = mnl_attr_get_str(tb[IFLA_IFNAME]);
    if (name_ptr == nullptr || name_ptr[0] == '\0') {
        return MNL_CB_OK;
    }

    RawLinkEntry e{};
    e.ifindex = static_cast<uint32_t>(ifm.ifi_index);
    e.ifname = name_ptr;
    e.flags = ifm.ifi_flags;
    e.arp_type = ifm.ifi_type;

    if (tb[IFLA_MTU] != nullptr &&
        mnl_attr_get_payload_len(tb[IFLA_MTU]) >= sizeof(uint32_t)) {
        std::memcpy(&e.mtu, mnl_attr_get_payload(tb[IFLA_MTU]), sizeof(e.mtu));
    }
    if (tb[IFLA_OPERSTATE] != nullptr &&
        mnl_attr_get_payload_len(tb[IFLA_OPERSTATE]) >= sizeof(uint8_t)) {
        std::memcpy(&e.operstate, mnl_attr_get_payload(tb[IFLA_OPERSTATE]),
                    sizeof(e.operstate));
    }
    if (tb[IFLA_ADDRESS] != nullptr) {
        const std::size_t alen = mnl_attr_get_payload_len(tb[IFLA_ADDRESS]);
        if (alen == 6u) {
            e.mac_addr = format_mac(
                static_cast<const uint8_t*>(mnl_attr_get_payload(tb[IFLA_ADDRESS])),
                alen);
        }
    }
    out->push_back(std::move(e));
    return MNL_CB_OK;
}

int parse_addr_attr_cb(const struct nlattr* attr, void* data) {
    const struct nlattr** tb = static_cast<const struct nlattr**>(data);
    const int type = mnl_attr_get_type(attr);
    if (mnl_attr_type_valid(attr, IFA_MAX) < 0) {
        return MNL_CB_OK;
    }
    if (type == IFA_ADDRESS || type == IFA_LOCAL || type == IFA_FLAGS) {
        tb[type] = attr;
    }
    return MNL_CB_OK;
}

int addr_dump_cb(const struct nlmsghdr* nlh, void* data) {
    auto* out = static_cast<std::vector<RawAddrEntry>*>(data);
    if (nlh->nlmsg_type != RTM_NEWADDR ||
        nlh->nlmsg_len < NLMSG_LENGTH(sizeof(struct ifaddrmsg))) {
        return MNL_CB_OK;
    }
    struct ifaddrmsg ifa {};
    std::memcpy(&ifa, mnl_nlmsg_get_payload(nlh), sizeof(ifa));
    if (ifa.ifa_family != AF_INET && ifa.ifa_family != AF_INET6) {
        return MNL_CB_OK;
    }

    const struct nlattr* tb[IFA_MAX + 1]{};
    if (mnl_attr_parse(nlh, sizeof(ifa), parse_addr_attr_cb, tb) < 0) {
        return MNL_CB_OK;
    }

    uint32_t flags = ifa.ifa_flags;
    if (tb[IFA_FLAGS] != nullptr &&
        mnl_attr_get_payload_len(tb[IFA_FLAGS]) >= sizeof(uint32_t)) {
        std::memcpy(&flags, mnl_attr_get_payload(tb[IFA_FLAGS]), sizeof(flags));
    }
    if ((flags & IFA_F_DADFAILED) != 0u) {
        return MNL_CB_OK;
    }

    const struct nlattr* addr_attr =
        (ifa.ifa_family == AF_INET && tb[IFA_LOCAL] != nullptr)
            ? tb[IFA_LOCAL]
            : tb[IFA_ADDRESS];
    if (addr_attr == nullptr) {
        return MNL_CB_OK;
    }

    const std::size_t expected_len = (ifa.ifa_family == AF_INET) ? 4u : 16u;
    if (mnl_attr_get_payload_len(addr_attr) != expected_len) {
        return MNL_CB_OK;
    }

    uint8_t raw[16]{};
    std::memcpy(raw, mnl_attr_get_payload(addr_attr), expected_len);
    char str_buf[INET6_ADDRSTRLEN]{};
    if (::inet_ntop(ifa.ifa_family, raw, str_buf, sizeof(str_buf)) == nullptr) {
        return MNL_CB_OK;
    }

    RawAddrEntry e{};
    e.ifindex = ifa.ifa_index;
    e.family = ifa.ifa_family;
    e.prefix_len = ifa.ifa_prefixlen;
    e.flags = flags;
    e.ip = str_buf;
    if (ifa.ifa_family == AF_INET6 && raw[0] == 0xFEu &&
        (raw[1] & 0xC0u) == 0x80u) {
        e.is_link_local = true;
    }
    out->push_back(std::move(e));
    return MNL_CB_OK;
}

int parse_route_attr_cb(const struct nlattr* attr, void* data) {
    const struct nlattr** tb = static_cast<const struct nlattr**>(data);
    const int type = mnl_attr_get_type(attr);
    if (mnl_attr_type_valid(attr, RTA_MAX) < 0) {
        return MNL_CB_OK;
    }
    if (type == RTA_OIF || type == RTA_GATEWAY || type == RTA_TABLE) {
        tb[type] = attr;
    }
    return MNL_CB_OK;
}

int route_dump_cb(const struct nlmsghdr* nlh, void* data) {
    auto* out = static_cast<std::vector<RawDefaultRoute>*>(data);
    if (nlh->nlmsg_type != RTM_NEWROUTE ||
        nlh->nlmsg_len < NLMSG_LENGTH(sizeof(struct rtmsg))) {
        return MNL_CB_OK;
    }
    struct rtmsg rtm {};
    std::memcpy(&rtm, mnl_nlmsg_get_payload(nlh), sizeof(rtm));
    if (rtm.rtm_dst_len != 0u ||
        (rtm.rtm_family != AF_INET && rtm.rtm_family != AF_INET6)) {
        return MNL_CB_OK;
    }

    const struct nlattr* tb[RTA_MAX + 1]{};
    if (mnl_attr_parse(nlh, sizeof(rtm), parse_route_attr_cb, tb) < 0) {
        return MNL_CB_OK;
    }
    if (tb[RTA_OIF] == nullptr || tb[RTA_GATEWAY] == nullptr ||
        mnl_attr_get_payload_len(tb[RTA_OIF]) < sizeof(uint32_t)) {
        return MNL_CB_OK;
    }

    uint32_t oif = 0;
    std::memcpy(&oif, mnl_attr_get_payload(tb[RTA_OIF]), sizeof(oif));

    uint32_t table_id = rtm.rtm_table;
    if (tb[RTA_TABLE] != nullptr &&
        mnl_attr_get_payload_len(tb[RTA_TABLE]) >= sizeof(uint32_t)) {
        std::memcpy(&table_id, mnl_attr_get_payload(tb[RTA_TABLE]),
                    sizeof(table_id));
    }

    const std::size_t expected_len = (rtm.rtm_family == AF_INET) ? 4u : 16u;
    if (mnl_attr_get_payload_len(tb[RTA_GATEWAY]) != expected_len) {
        return MNL_CB_OK;
    }

    uint8_t raw[16]{};
    std::memcpy(raw, mnl_attr_get_payload(tb[RTA_GATEWAY]), expected_len);
    char str_buf[INET6_ADDRSTRLEN]{};
    if (::inet_ntop(rtm.rtm_family, raw, str_buf, sizeof(str_buf)) ==
        nullptr) {
        return MNL_CB_OK;
    }

    RawDefaultRoute r{};
    r.ifindex = oif;
    r.family = rtm.rtm_family;
    r.table_id = table_id;
    r.gateway = str_buf;
    out->push_back(std::move(r));
    return MNL_CB_OK;
}

template <typename ExtraMsg, typename Vec>
common::Result<void> run_rtnetlink_dump(struct mnl_socket* sock,
                                        uint32_t seq,
                                        uint16_t nlmsg_type,
                                        uint8_t family,
                                        mnl_cb_t cb,
                                        Vec& out_vec) {
    std::vector<uint8_t> req_buf(MNL_SOCKET_BUFFER_SIZE, 0);
    struct nlmsghdr* nlh = mnl_nlmsg_put_header(req_buf.data());
    nlh->nlmsg_type = nlmsg_type;
    nlh->nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP;
    nlh->nlmsg_seq = seq;

    auto* extra = static_cast<ExtraMsg*>(
        mnl_nlmsg_put_extra_header(nlh, sizeof(ExtraMsg)));
    std::memset(extra, 0, sizeof(ExtraMsg));
    if constexpr (std::is_same_v<ExtraMsg, struct ifinfomsg>) {
        extra->ifi_family = family;
    } else if constexpr (std::is_same_v<ExtraMsg, struct ifaddrmsg>) {
        extra->ifa_family = family;
    } else if constexpr (std::is_same_v<ExtraMsg, struct rtmsg>) {
        extra->rtm_family = family;
    }

    if (mnl_socket_sendto(sock, nlh, nlh->nlmsg_len) < 0) {
        return common::Result<void>::err(
            common::Error::from_errno(errno, "mnl_socket_sendto"));
    }

    const unsigned int portid = mnl_socket_get_portid(sock);
    std::vector<uint8_t> rx_buf(MNL_SOCKET_DUMP_SIZE, 0);
    while (true) {
        const ssize_t ret =
            mnl_socket_recvfrom(sock, rx_buf.data(), rx_buf.size());
        if (ret < 0) {
            if (errno == EINTR) {
                continue;
            }
            return common::Result<void>::err(
                common::Error::from_errno(errno, "mnl_socket_recvfrom"));
        }
        if (ret == 0) {
            break;
        }
        const int cb_ret = mnl_cb_run(
            rx_buf.data(), static_cast<size_t>(ret), seq, portid, cb, &out_vec);
        if (cb_ret < 0) {
            return common::Result<void>::err(
                common::Error::from_errno(errno, "mnl_cb_run"));
        }
        if (cb_ret == MNL_CB_STOP) {
            break;
        }
    }
    return common::Result<void>::ok();
}

void enrich_from_sysfs(PlatformInterfaceInfo& info,
                       const RawLinkEntry& link) {
    const std::string base = "/sys/class/net/" + link.ifname;
    bool sysfs_matches = false;
    if (const auto sys_idx_str = read_first_line(base + "/ifindex")) {
        if (const auto sys_idx = parse_sysfs_u64(*sys_idx_str);
            sys_idx && sys_idx.value() == link.ifindex) {
            sysfs_matches = true;
        }
    }

    int arp_type = static_cast<int>(link.arp_type);
    UeventKV kv{};
    std::string driver;
    std::string subsystem;
    bool has_wireless = false;
    bool is_tun = false;
    bool is_bridge = false;

    if (sysfs_matches) {
        if (const auto type_str = read_first_line(base + "/type")) {
            if (const auto parsed = parse_sysfs_u64(*type_str)) {
                arp_type = static_cast<int>(parsed.value());
            }
        }
        kv = read_uevent_props(base + "/uevent");
        driver = read_symlink_basename(base + "/device/driver");
        if (driver.empty()) {
            driver = kv.driver;
        }
        subsystem = read_symlink_basename(base + "/device/subsystem");
        has_wireless = path_exists(base + "/wireless") ||
                       path_exists(base + "/phy80211");
        is_tun = path_exists(base + "/tun_flags");
        is_bridge = path_exists(base + "/bridge");

        if (const auto carrier_str = read_first_line(base + "/carrier")) {
            info.carrier_up = (*carrier_str == "1");
        } else {
            info.carrier_up = ((link.flags & IFF_LOWER_UP) != 0u) ||
                              ((link.flags & IFF_RUNNING) != 0u);
        }
        if (info.mtu == 0u) {
            if (const auto mtu_str = read_first_line(base + "/mtu")) {
                if (const auto parsed = parse_sysfs_u64(*mtu_str)) {
                    info.mtu = static_cast<uint32_t>(parsed.value());
                }
            }
        }
        if (const auto speed_str = read_first_line(base + "/speed")) {
            if (const auto mbps = parse_sysfs_u64(*speed_str);
                mbps && mbps.value() > 0u && mbps.value() < 10000000u) {
                info.link_speed_bps = mbps.value() * 1000000ULL;
            }
        }
    } else {
        info.carrier_up = ((link.flags & IFF_LOWER_UP) != 0u) ||
                          ((link.flags & IFF_RUNNING) != 0u);
    }

    LinuxInterfaceSysfsProps props{};
    props.ifname = link.ifname;
    props.arp_type = arp_type;
    props.devtype = kv.devtype;
    props.driver = driver;
    props.subsystem = subsystem;
    props.has_wireless_dir = has_wireless;
    props.is_tun_tap = is_tun;
    props.is_bridge = is_bridge;
    info.type = classify_linux_interface_props(props);
    info.is_metered_hint = (info.type == PlatformInterfaceType::Wwan ||
                            info.type == PlatformInterfaceType::UsbTether);
}

common::Result<std::vector<PlatformInterfaceInfo>> do_enumerate() {
    struct mnl_socket* raw = mnl_socket_open(NETLINK_ROUTE);
    if (raw == nullptr) {
        return common::Result<std::vector<PlatformInterfaceInfo>>::err(
            common::Error::from_errno(errno, "mnl_socket_open(NETLINK_ROUTE)"));
    }
    MnlSocketGuard nl(raw);
    if (mnl_socket_bind(nl.get(), 0, MNL_SOCKET_AUTOPID) < 0) {
        return common::Result<std::vector<PlatformInterfaceInfo>>::err(
            common::Error::from_errno(errno, "mnl_socket_bind"));
    }

    uint32_t seq = 1;
    std::vector<RawLinkEntry> links;
    if (const auto r = run_rtnetlink_dump<struct ifinfomsg>(
            nl.get(), seq++, RTM_GETLINK, AF_UNSPEC, link_dump_cb, links);
        !r) {
        return common::Result<std::vector<PlatformInterfaceInfo>>::err(
            r.error());
    }

    std::vector<RawAddrEntry> addrs;
    if (const auto r = run_rtnetlink_dump<struct ifaddrmsg>(
            nl.get(), seq++, RTM_GETADDR, AF_INET, addr_dump_cb, addrs);
        !r) {
        return common::Result<std::vector<PlatformInterfaceInfo>>::err(
            r.error());
    }
    if (const auto r = run_rtnetlink_dump<struct ifaddrmsg>(
            nl.get(), seq++, RTM_GETADDR, AF_INET6, addr_dump_cb, addrs);
        !r) {
        return common::Result<std::vector<PlatformInterfaceInfo>>::err(
            r.error());
    }

    std::vector<RawDefaultRoute> routes;
    (void)run_rtnetlink_dump<struct rtmsg>(
        nl.get(), seq++, RTM_GETROUTE, AF_INET, route_dump_cb, routes);
    (void)run_rtnetlink_dump<struct rtmsg>(
        nl.get(), seq++, RTM_GETROUTE, AF_INET6, route_dump_cb, routes);

    std::map<uint32_t, std::size_t> idx_to_pos;
    std::vector<PlatformInterfaceInfo> result;
    result.reserve(links.size());

    for (const auto& link : links) {
        PlatformInterfaceInfo info{};
        info.name = link.ifname;
        info.native_id = link.ifname;
        info.ifindex = link.ifindex;
        info.admin_up = (link.flags & IFF_UP) != 0u;
        info.mac_addr = link.mac_addr;
        info.mtu = link.mtu;
        enrich_from_sysfs(info, link);

        idx_to_pos[info.ifindex] = result.size();
        result.push_back(std::move(info));
    }

    // Add global IPv6 before link-local IPv6 so primary index [0] is global.
    for (int pass = 0; pass < 2; ++pass) {
        for (const auto& a : addrs) {
            const auto it = idx_to_pos.find(a.ifindex);
            if (it == idx_to_pos.end()) {
                continue;
            }
            auto& info = result[it->second];
            if (a.family == AF_INET) {
                if (pass == 0) {
                    info.ipv4_addrs.push_back(IpPrefix{a.ip, a.prefix_len});
                }
            } else if (a.family == AF_INET6) {
                if ((pass == 0 && !a.is_link_local) ||
                    (pass == 1 && a.is_link_local)) {
                    info.ipv6_addrs.push_back(IpPrefix{a.ip, a.prefix_len});
                }
            }
        }
    }

    // Prefer RT_TABLE_MAIN (254) gateways, otherwise accept custom JumpUp tables.
    for (int pass = 0; pass < 2; ++pass) {
        for (const auto& rt : routes) {
            const bool is_main = (rt.table_id == RT_TABLE_MAIN);
            if ((pass == 0 && !is_main) || (pass == 1 && is_main)) {
                continue;
            }
            const auto it = idx_to_pos.find(rt.ifindex);
            if (it == idx_to_pos.end()) {
                continue;
            }
            auto& info = result[it->second];
            if (rt.family == AF_INET && !info.gateway_v4.has_value()) {
                info.gateway_v4 = rt.gateway;
            } else if (rt.family == AF_INET6 && !info.gateway_v6.has_value()) {
                info.gateway_v6 = rt.gateway;
            }
        }
    }

    return common::Result<std::vector<PlatformInterfaceInfo>>::ok(
        std::move(result));
}

class LinuxNetDiscovery final : public INetDiscovery {
public:
    ~LinuxNetDiscovery() override { stop_watch(); }

    common::Result<std::vector<PlatformInterfaceInfo>> enumerate_interfaces()
        override {
        return do_enumerate();
    }

    common::Result<void> start_watch(WatchCallback on_change) override {
        if (!on_change) {
            return common::Result<void>::err(
                EINVAL, "watch callback must not be empty");
        }
        std::lock_guard<std::mutex> lock(watch_mutex_);
        if (watching_) {
            return common::Result<void>::err(
                EALREADY, "interface watcher is already running");
        }

        struct mnl_socket* raw = mnl_socket_open(NETLINK_ROUTE);
        if (raw == nullptr) {
            return common::Result<void>::err(common::Error::from_errno(
                errno, "mnl_socket_open(NETLINK_ROUTE watch)"));
        }
        MnlSocketGuard nl(raw);

        if (mnl_socket_bind(nl.get(), 0, MNL_SOCKET_AUTOPID) < 0) {
            return common::Result<void>::err(
                common::Error::from_errno(errno, "mnl_socket_bind(watch)"));
        }

        const int nl_fd = mnl_socket_get_fd(nl.get());
        const int rcvbuf = 262144;
        (void)::setsockopt(nl_fd, SOL_SOCKET, SO_RCVBUF, &rcvbuf,
                           sizeof(rcvbuf));

        const int flags = ::fcntl(nl_fd, F_GETFL, 0);
        if (flags >= 0) {
            (void)::fcntl(nl_fd, F_SETFL, flags | O_NONBLOCK);
        }

        const unsigned int groups[] = {
            RTNLGRP_LINK,
            RTNLGRP_IPV4_IFADDR,
            RTNLGRP_IPV6_IFADDR,
            RTNLGRP_IPV4_ROUTE,
            RTNLGRP_IPV6_ROUTE,
        };
        for (unsigned int grp : groups) {
            if (mnl_socket_setsockopt(nl.get(), NETLINK_ADD_MEMBERSHIP, &grp,
                                      sizeof(grp)) < 0) {
                return common::Result<void>::err(common::Error::from_errno(
                    errno, "NETLINK_ADD_MEMBERSHIP"));
            }
        }

        const int efd = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
        if (efd < 0) {
            return common::Result<void>::err(
                common::Error::from_errno(errno, "eventfd"));
        }

        stop_requested_.store(false, std::memory_order_release);

        // Transfer ownership of nl socket & eventfd to worker thread.
        watch_nl_ = nl.release();
        watch_efd_.reset(efd);
        callback_ = std::move(on_change);
        watching_ = true;

        try {
            watch_thread_ = std::thread([this]() { watch_loop(); });
        } catch (...) {
            watching_ = false;
            if (watch_nl_ != nullptr) {
                mnl_socket_close(watch_nl_);
                watch_nl_ = nullptr;
            }
            watch_efd_.reset();
            callback_ = nullptr;
            throw;
        }
        return common::Result<void>::ok();
    }

    void stop_watch() override {
        // Hold watch_mutex_ across the entire stop/join/teardown transition so
        // concurrent start_watch() or stop_watch() calls cannot observe
        // watching_ == false or destroy watch_nl_ while a watcher is active.
        std::lock_guard<std::mutex> lock(watch_mutex_);
        if (!watching_) {
            return;
        }
        stop_requested_.store(true, std::memory_order_release);
        if (watch_efd_.get() >= 0) {
            const uint64_t one = 1;
            const ssize_t wr = ::write(watch_efd_.get(), &one, sizeof(one));
            (void)wr;
        }
        if (watch_thread_.joinable()) {
            watch_thread_.join();
        }
        if (watch_nl_ != nullptr) {
            mnl_socket_close(watch_nl_);
            watch_nl_ = nullptr;
        }
        watch_efd_.reset();
        callback_ = nullptr;
        watching_ = false;
    }

private:
    void watch_loop() {
        const int nl_fd = mnl_socket_get_fd(watch_nl_);
        const int wake_fd = watch_efd_.get();
        std::vector<uint8_t> buf(MNL_SOCKET_BUFFER_SIZE * 4, 0);

        while (!stop_requested_.load(std::memory_order_acquire)) {
            struct pollfd pfds[2]{};
            pfds[0].fd = nl_fd;
            pfds[0].events = POLLIN;
            pfds[1].fd = wake_fd;
            pfds[1].events = POLLIN;

            const int pr = ::poll(pfds, 2, -1);
            if (pr < 0) {
                if (errno == EINTR) {
                    continue;
                }
                break;
            }
            if ((pfds[1].revents & POLLIN) != 0 ||
                stop_requested_.load(std::memory_order_acquire)) {
                break;
            }
            if ((pfds[0].revents & (POLLIN | POLLERR)) == 0) {
                continue;
            }

            NetworkEventKind kind = NetworkEventKind::Resync;
            uint32_t event_ifindex = 0;
            std::string event_ifname;
            bool resync = false;

            while (!stop_requested_.load(std::memory_order_acquire)) {
                const ssize_t n =
                    mnl_socket_recvfrom(watch_nl_, buf.data(), buf.size());
                if (n < 0) {
                    if (errno == EINTR) {
                        continue;
                    }
                    if (errno == EAGAIN || errno == EWOULDBLOCK) {
                        break;
                    }
                    if (errno == ENOBUFS) {
                        resync = true;
                        kind = NetworkEventKind::Resync;
                        break;
                    }
                    break;
                }
                if (n == 0) {
                    break;
                }

                std::size_t offset = 0;
                const auto total = static_cast<std::size_t>(n);
                while (offset + sizeof(struct nlmsghdr) <= total) {
                    struct nlmsghdr hdr {};
                    std::memcpy(&hdr, buf.data() + offset, sizeof(hdr));
                    if (hdr.nlmsg_len < sizeof(struct nlmsghdr) ||
                        offset + hdr.nlmsg_len > total) {
                        break;
                    }
                    if (hdr.nlmsg_type == RTM_NEWLINK) {
                        if (!resync) {
                            kind = NetworkEventKind::LinkUpdated;
                        }
                        if (hdr.nlmsg_len >=
                            NLMSG_LENGTH(sizeof(struct ifinfomsg))) {
                            struct ifinfomsg ifm {};
                            std::memcpy(&ifm,
                                        buf.data() + offset +
                                            NLMSG_HDRLEN,
                                        sizeof(ifm));
                            if (ifm.ifi_index > 0) {
                                event_ifindex =
                                    static_cast<uint32_t>(ifm.ifi_index);
                            }
                        }
                    } else if (hdr.nlmsg_type == RTM_DELLINK) {
                        if (!resync) {
                            kind = NetworkEventKind::LinkRemoved;
                        }
                        if (hdr.nlmsg_len >=
                            NLMSG_LENGTH(sizeof(struct ifinfomsg))) {
                            struct ifinfomsg ifm {};
                            std::memcpy(&ifm,
                                        buf.data() + offset +
                                            NLMSG_HDRLEN,
                                        sizeof(ifm));
                            if (ifm.ifi_index > 0) {
                                event_ifindex =
                                    static_cast<uint32_t>(ifm.ifi_index);
                            }
                        }
                    } else if (hdr.nlmsg_type == RTM_NEWADDR ||
                               hdr.nlmsg_type == RTM_DELADDR) {
                        if (!resync) {
                            kind = NetworkEventKind::AddressChanged;
                        }
                        if (hdr.nlmsg_len >=
                            NLMSG_LENGTH(sizeof(struct ifaddrmsg))) {
                            struct ifaddrmsg ifa {};
                            std::memcpy(&ifa,
                                        buf.data() + offset +
                                            NLMSG_HDRLEN,
                                        sizeof(ifa));
                            event_ifindex = ifa.ifa_index;
                        }
                    } else if (hdr.nlmsg_type == RTM_NEWROUTE ||
                               hdr.nlmsg_type == RTM_DELROUTE) {
                        if (!resync) {
                            kind = NetworkEventKind::RouteChanged;
                        }
                    }
                    offset += NLMSG_ALIGN(hdr.nlmsg_len);
                }
            }

            if (stop_requested_.load(std::memory_order_acquire)) {
                break;
            }

            auto snap_res = do_enumerate();
            if (!snap_res) {
                continue;
            }

            NetworkChangeEvent ev{};
            ev.kind = kind;
            ev.ifindex = event_ifindex;
            ev.snapshot = std::move(snap_res.value());
            if (event_ifindex != 0u) {
                for (const auto& item : ev.snapshot) {
                    if (item.ifindex == event_ifindex) {
                        ev.native_id = item.native_id;
                        ev.info = item;
                        break;
                    }
                }
            } else if (!event_ifname.empty()) {
                ev.native_id = event_ifname;
            }

            if (callback_) {
                callback_(ev);
            }
        }
    }

    std::mutex watch_mutex_{};
    bool watching_ = false;
    std::atomic<bool> stop_requested_{false};
    struct mnl_socket* watch_nl_ = nullptr;
    FdGuard watch_efd_{};
    WatchCallback callback_{};
    std::thread watch_thread_{};
};

}  // namespace

common::Result<std::unique_ptr<INetDiscovery>> create_linux_net_discovery() {
    return common::Result<std::unique_ptr<INetDiscovery>>::ok(
        std::make_unique<LinuxNetDiscovery>());
}

}  // namespace jumpup::platform::detail
