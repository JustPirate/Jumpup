#include "linux_internal.hpp"

#include <cerrno>
#include <cstring>
#include <fstream>
#include <libmnl/libmnl.h>
#include <net/if.h>  // Must precede <linux/if.h> for glibc/UAPI compat

// libmnl < 1.0.5 (e.g., Debian bookworm) omits MNL_SOCKET_DUMP_SIZE (32 KiB).
#ifndef MNL_SOCKET_DUMP_SIZE
#define MNL_SOCKET_DUMP_SIZE 32768
#endif
#include <linux/if.h>
#include <linux/if_link.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <optional>
#include <string>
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

private:
    struct mnl_socket* sock_;
};

std::optional<uint64_t> read_sysfs_u64_file(const std::string& path) {
    std::ifstream ifs(path);
    if (!ifs.is_open()) {
        return std::nullopt;
    }
    std::string line;
    if (!std::getline(ifs, line)) {
        return std::nullopt;
    }
    const auto parsed = parse_sysfs_u64(line);
    if (!parsed) {
        return std::nullopt;
    }
    return parsed.value();
}

bool sysfs_matches_current_netns(std::string_view ifname, uint32_t expected_idx) {
    if (expected_idx == 0u) {
        return false;
    }
    std::string path = "/sys/class/net/";
    path.append(ifname);
    path.append("/ifindex");
    const auto sysfs_idx = read_sysfs_u64_file(path);
    return sysfs_idx.has_value() &&
           *sysfs_idx == static_cast<uint64_t>(expected_idx);
}

std::optional<InterfaceCounters> read_sysfs_counters_if_matching(
    std::string_view ifname, uint32_t ifindex) {
    if (!sysfs_matches_current_netns(ifname, ifindex)) {
        return std::nullopt;
    }
    const std::string base = "/sys/class/net/" + std::string(ifname) + "/statistics/";
    const auto rx_b = read_sysfs_u64_file(base + "rx_bytes");
    const auto tx_b = read_sysfs_u64_file(base + "tx_bytes");
    const auto rx_p = read_sysfs_u64_file(base + "rx_packets");
    const auto tx_p = read_sysfs_u64_file(base + "tx_packets");
    if (!rx_b || !tx_b || !rx_p || !tx_p) {
        return std::nullopt;
    }

    InterfaceCounters c{};
    c.native_id = std::string(ifname);
    c.ifindex = ifindex;
    c.rx_bytes = *rx_b;
    c.tx_bytes = *tx_b;
    c.rx_packets = *rx_p;
    c.tx_packets = *tx_p;
    c.rx_errors = read_sysfs_u64_file(base + "rx_errors").value_or(0u);
    c.tx_errors = read_sysfs_u64_file(base + "tx_errors").value_or(0u);
    c.rx_dropped = read_sysfs_u64_file(base + "rx_dropped").value_or(0u);
    c.tx_dropped = read_sysfs_u64_file(base + "tx_dropped").value_or(0u);
    c.timestamp = std::chrono::steady_clock::now();
    return c;
}

int parse_link_stats_attr_cb(const struct nlattr* attr, void* data) {
    const struct nlattr** tb = static_cast<const struct nlattr**>(data);
    const int type = mnl_attr_get_type(attr);
    if (mnl_attr_type_valid(attr, IFLA_MAX) < 0) {
        return MNL_CB_OK;
    }
    if (type == IFLA_IFNAME || type == IFLA_STATS64) {
        tb[type] = attr;
    }
    return MNL_CB_OK;
}

int link_stats_dump_cb(const struct nlmsghdr* nlh, void* data) {
    auto* out = static_cast<std::vector<InterfaceCounters>*>(data);
    if (nlh->nlmsg_type != RTM_NEWLINK) {
        return MNL_CB_OK;
    }
    struct ifinfomsg ifm {};
    if (nlh->nlmsg_len < NLMSG_LENGTH(sizeof(ifm))) {
        return MNL_CB_OK;
    }
    std::memcpy(&ifm, mnl_nlmsg_get_payload(nlh), sizeof(ifm));

    const struct nlattr* tb[IFLA_MAX + 1]{};
    if (mnl_attr_parse(nlh, sizeof(ifm), parse_link_stats_attr_cb, tb) < 0) {
        return MNL_CB_OK;
    }
    if (tb[IFLA_IFNAME] == nullptr) {
        return MNL_CB_OK;
    }
    const char* name_ptr = mnl_attr_get_str(tb[IFLA_IFNAME]);
    if (name_ptr == nullptr || name_ptr[0] == '\0') {
        return MNL_CB_OK;
    }

    InterfaceCounters c{};
    c.native_id = name_ptr;
    c.ifindex = static_cast<uint32_t>(ifm.ifi_index);
    c.timestamp = std::chrono::steady_clock::now();

    if (tb[IFLA_STATS64] != nullptr &&
        mnl_attr_get_payload_len(tb[IFLA_STATS64]) >=
            sizeof(struct rtnl_link_stats64)) {
        struct rtnl_link_stats64 st {};
        std::memcpy(&st, mnl_attr_get_payload(tb[IFLA_STATS64]), sizeof(st));
        c.rx_bytes = st.rx_bytes;
        c.tx_bytes = st.tx_bytes;
        c.rx_packets = st.rx_packets;
        c.tx_packets = st.tx_packets;
        c.rx_errors = st.rx_errors;
        c.tx_errors = st.tx_errors;
        c.rx_dropped = st.rx_dropped;
        c.tx_dropped = st.tx_dropped;
        out->push_back(std::move(c));
    } else if (auto sysfs = read_sysfs_counters_if_matching(c.native_id, c.ifindex)) {
        out->push_back(std::move(*sysfs));
    }
    return MNL_CB_OK;
}

common::Result<std::vector<InterfaceCounters>> dump_netlink_counters() {
    struct mnl_socket* raw = mnl_socket_open(NETLINK_ROUTE);
    if (raw == nullptr) {
        return common::Result<std::vector<InterfaceCounters>>::err(
            common::Error::from_errno(errno, "mnl_socket_open(NETLINK_ROUTE)"));
    }
    MnlSocketGuard nl(raw);
    if (mnl_socket_bind(nl.get(), 0, MNL_SOCKET_AUTOPID) < 0) {
        return common::Result<std::vector<InterfaceCounters>>::err(
            common::Error::from_errno(errno, "mnl_socket_bind"));
    }

    std::vector<uint8_t> req_buf(MNL_SOCKET_BUFFER_SIZE, 0);
    struct nlmsghdr* nlh = mnl_nlmsg_put_header(req_buf.data());
    nlh->nlmsg_type = RTM_GETLINK;
    nlh->nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP;
    nlh->nlmsg_seq = 1u;
    auto* ifm = static_cast<struct ifinfomsg*>(
        mnl_nlmsg_put_extra_header(nlh, sizeof(struct ifinfomsg)));
    ifm->ifi_family = AF_UNSPEC;

    if (mnl_socket_sendto(nl.get(), nlh, nlh->nlmsg_len) < 0) {
        return common::Result<std::vector<InterfaceCounters>>::err(
            common::Error::from_errno(errno, "mnl_socket_sendto(RTM_GETLINK)"));
    }

    const unsigned int portid = mnl_socket_get_portid(nl.get());
    std::vector<uint8_t> rx_buf(MNL_SOCKET_DUMP_SIZE, 0);
    std::vector<InterfaceCounters> out;

    while (true) {
        const ssize_t ret =
            mnl_socket_recvfrom(nl.get(), rx_buf.data(), rx_buf.size());
        if (ret < 0) {
            if (errno == EINTR) {
                continue;
            }
            return common::Result<std::vector<InterfaceCounters>>::err(
                common::Error::from_errno(errno, "mnl_socket_recvfrom"));
        }
        if (ret == 0) {
            break;
        }
        const int cb_ret =
            mnl_cb_run(rx_buf.data(), static_cast<size_t>(ret), 1u, portid,
                       link_stats_dump_cb, &out);
        if (cb_ret < 0) {
            return common::Result<std::vector<InterfaceCounters>>::err(
                common::Error::from_errno(errno, "mnl_cb_run(RTM_GETLINK)"));
        }
        if (cb_ret == MNL_CB_STOP) {
            break;
        }
    }

    return common::Result<std::vector<InterfaceCounters>>::ok(std::move(out));
}

class LinuxBwCounters final : public IBwCounters {
public:
    common::Result<InterfaceCounters> read_counters(
        std::string_view iface_native_id) override {
        const auto valid =
            validate_native_id(iface_native_id, PlatformOs::Linux);
        if (!valid) {
            return common::Result<InterfaceCounters>::err(valid.error());
        }

        const std::string ifname(iface_native_id);
        const uint32_t idx =
            static_cast<uint32_t>(::if_nametoindex(ifname.c_str()));
        if (idx == 0u) {
            return common::Result<InterfaceCounters>::err(
                ENODEV, "interface does not exist: " + ifname);
        }

        if (auto sysfs = read_sysfs_counters_if_matching(ifname, idx)) {
            return common::Result<InterfaceCounters>::ok(std::move(*sysfs));
        }

        const auto all = dump_netlink_counters();
        if (!all) {
            return common::Result<InterfaceCounters>::err(all.error());
        }
        for (const auto& entry : all.value()) {
            if (entry.native_id == ifname) {
                return common::Result<InterfaceCounters>::ok(entry);
            }
        }
        return common::Result<InterfaceCounters>::err(
            ENODEV, "interface counters unavailable for: " + ifname);
    }

    common::Result<std::vector<InterfaceCounters>> read_all_counters() override {
        return dump_netlink_counters();
    }
};

}  // namespace

common::Result<std::unique_ptr<IBwCounters>> create_linux_bw_counters() {
    return common::Result<std::unique_ptr<IBwCounters>>::ok(
        std::make_unique<LinuxBwCounters>());
}

}  // namespace jumpup::platform::detail
