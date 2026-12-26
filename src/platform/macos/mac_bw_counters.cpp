#ifdef __APPLE__

#include "mac_internal.hpp"

#include <cerrno>
#include <chrono>
#include <cstring>
#include <net/if.h>
#include <net/if_dl.h>
#include <net/route.h>
#include <string>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <vector>

namespace jumpup::platform::detail {

namespace {

common::Result<std::vector<InterfaceCounters>> read_all_iflist2() {
    int mib[6] = {CTL_NET, PF_ROUTE, 0, 0, NET_RT_IFLIST2, 0};
    std::size_t len = 0;
    std::vector<uint8_t> buf;

    bool fetched = false;
    for (int attempt = 0; attempt < 4; ++attempt) {
        if (::sysctl(mib, 6, nullptr, &len, nullptr, 0) != 0) {
            return common::Result<std::vector<InterfaceCounters>>::err(
                common::Error::from_errno(errno, "sysctl(NET_RT_IFLIST2 size)"));
        }
        buf.assign(len + 4096u, 0u);
        std::size_t out_len = buf.size();
        if (::sysctl(mib, 6, buf.data(), &out_len, nullptr, 0) == 0) {
            len = out_len;
            fetched = true;
            break;
        }
        if (errno != ENOMEM) {
            return common::Result<std::vector<InterfaceCounters>>::err(
                common::Error::from_errno(errno, "sysctl(NET_RT_IFLIST2)"));
        }
    }
    if (!fetched) {
        return common::Result<std::vector<InterfaceCounters>>::err(
            ENOMEM, "sysctl(NET_RT_IFLIST2) buffer repeatedly exceeded capacity");
    }

    std::vector<InterfaceCounters> result;
    const auto now = std::chrono::steady_clock::now();
    std::size_t offset = 0;
    while (offset + sizeof(struct if_msghdr) <= len) {
        struct if_msghdr hdr {};
        std::memcpy(&hdr, buf.data() + offset, sizeof(hdr));
        if (hdr.ifm_msglen == 0u || offset + hdr.ifm_msglen > len) {
            break;
        }

        if (hdr.ifm_type == RTM_IFINFO2 &&
            hdr.ifm_msglen >= sizeof(struct if_msghdr2)) {
            struct if_msghdr2 if2 {};
            std::memcpy(&if2, buf.data() + offset, sizeof(if2));

            std::string ifname;
            if ((if2.ifm_addrs & RTA_IFP) != 0 &&
                offset + sizeof(struct if_msghdr2) + sizeof(struct sockaddr_dl) <=
                    offset + hdr.ifm_msglen) {
                struct sockaddr_dl sdl {};
                std::memcpy(&sdl, buf.data() + offset + sizeof(struct if_msghdr2),
                            sizeof(sdl));
                if (sdl.sdl_family == AF_LINK && sdl.sdl_nlen > 0 &&
                    sdl.sdl_nlen <= sizeof(sdl.sdl_data)) {
                    ifname.assign(sdl.sdl_data, sdl.sdl_nlen);
                }
            }
            if (ifname.empty() && if2.ifm_index > 0) {
                char name_buf[IF_NAMESIZE]{};
                if (::if_indextoname(if2.ifm_index, name_buf) != nullptr) {
                    ifname = name_buf;
                }
            }

            if (!ifname.empty()) {
                InterfaceCounters c{};
                c.native_id = std::move(ifname);
                c.ifindex = static_cast<uint32_t>(if2.ifm_index);
                c.rx_bytes = static_cast<uint64_t>(if2.ifm_data.ifi_ibytes);
                c.tx_bytes = static_cast<uint64_t>(if2.ifm_data.ifi_obytes);
                c.rx_packets = static_cast<uint64_t>(if2.ifm_data.ifi_ipackets);
                c.tx_packets = static_cast<uint64_t>(if2.ifm_data.ifi_opackets);
                c.rx_errors = static_cast<uint64_t>(if2.ifm_data.ifi_ierrors);
                c.tx_errors = static_cast<uint64_t>(if2.ifm_data.ifi_oerrors);
                c.rx_dropped = static_cast<uint64_t>(if2.ifm_data.ifi_iqdrops);
                c.tx_dropped = 0u;
                c.timestamp = now;
                result.push_back(std::move(c));
            }
        }

        offset += hdr.ifm_msglen;
    }

    return common::Result<std::vector<InterfaceCounters>>::ok(
        std::move(result));
}

class MacBwCounters final : public IBwCounters {
public:
    common::Result<InterfaceCounters> read_counters(
        std::string_view iface_native_id) override {
        const auto valid =
            validate_native_id(iface_native_id, PlatformOs::MacOs);
        if (!valid) {
            return common::Result<InterfaceCounters>::err(valid.error());
        }
        const auto all = read_all_iflist2();
        if (!all) {
            return common::Result<InterfaceCounters>::err(all.error());
        }
        for (const auto& c : all.value()) {
            if (c.native_id == iface_native_id) {
                return common::Result<InterfaceCounters>::ok(c);
            }
        }
        return common::Result<InterfaceCounters>::err(
            ENODEV,
            "interface not found on macOS: " + std::string(iface_native_id));
    }

    common::Result<std::vector<InterfaceCounters>> read_all_counters() override {
        return read_all_iflist2();
    }
};

}  // namespace

common::Result<std::unique_ptr<IBwCounters>> create_mac_bw_counters() {
    return common::Result<std::unique_ptr<IBwCounters>>::ok(
        std::make_unique<MacBwCounters>());
}

}  // namespace jumpup::platform::detail

#endif  // __APPLE__
