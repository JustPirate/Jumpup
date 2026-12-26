#include "jumpup/route/route_manager.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <ifaddrs.h>
#include <libmnl/libmnl.h>
#include <linux/netlink.h>

// libmnl < 1.0.5 (e.g., Debian bookworm) omits MNL_SOCKET_DUMP_SIZE (32 KiB).
#ifndef MNL_SOCKET_DUMP_SIZE
#define MNL_SOCKET_DUMP_SIZE 32768
#endif
#include <map>
#include <memory>
#include <netinet/in.h>
#include <string>
#include <vector>

namespace jumpup::route {

namespace {

class MnlSocketGuard {
public:
    explicit MnlSocketGuard(struct mnl_socket* sock) noexcept : sock_(sock) {}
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

template <typename Item, typename ParseFn>
struct DumpContext {
    std::vector<Item> items{};
    ParseFn parse_fn;
};

template <typename Item, typename ParseFn>
int dump_cb(const struct nlmsghdr* nlh, void* data) {
    auto* ctx = static_cast<DumpContext<Item, ParseFn>*>(data);
    auto parsed = ctx->parse_fn(nlh);
    if (parsed) {
        ctx->items.push_back(std::move(parsed.value()));
    }
    return MNL_CB_OK;
}

class MnlNetlinkClient final : public INetlinkClient {
public:
    common::Result<std::vector<LinkInfo>> list_links() override {
        const uint32_t seq = ++seq_;
        const auto req = build_dump_links_msg(seq);
        if (!req) {
            return common::Result<std::vector<LinkInfo>>::err(req.error());
        }
        return run_dump<LinkInfo>(
            req.value(), seq, "RTM_GETLINK",
            [](const struct nlmsghdr* nlh) { return parse_link_msg(nlh); });
    }

    common::Result<std::vector<RouteSpec>> list_routes(int family) override {
        const uint32_t seq = ++seq_;
        const auto req = build_dump_routes_msg(family, seq);
        if (!req) {
            return common::Result<std::vector<RouteSpec>>::err(req.error());
        }
        return run_dump<RouteSpec>(
            req.value(), seq, "RTM_GETROUTE",
            [](const struct nlmsghdr* nlh) { return parse_route_msg(nlh); });
    }

    common::Result<std::vector<RuleSpec>> list_rules(int family) override {
        const uint32_t seq = ++seq_;
        const auto req = build_dump_rules_msg(family, seq);
        if (!req) {
            return common::Result<std::vector<RuleSpec>>::err(req.error());
        }
        return run_dump<RuleSpec>(
            req.value(), seq, "RTM_GETRULE",
            [](const struct nlmsghdr* nlh) { return parse_rule_msg(nlh); });
    }

    common::Result<void> send_route(uint16_t type,
                                    uint16_t flags,
                                    const RouteSpec& spec) override {
        const uint32_t seq = ++seq_;
        const auto msg = build_route_msg(type, flags, seq, spec);
        if (!msg) {
            return common::Result<void>::err(msg.error());
        }
        return send_ack(msg.value(), seq,
                        (type == RTM_DELROUTE) ? "RTM_DELROUTE" : "RTM_NEWROUTE");
    }

    common::Result<void> send_rule(uint16_t type,
                                   uint16_t flags,
                                   const RuleSpec& spec) override {
        const uint32_t seq = ++seq_;
        const auto msg = build_rule_msg(type, flags, seq, spec);
        if (!msg) {
            return common::Result<void>::err(msg.error());
        }
        return send_ack(msg.value(), seq,
                        (type == RTM_DELRULE) ? "RTM_DELRULE" : "RTM_NEWRULE");
    }

    std::vector<InterfaceLocalAddrs> list_interface_addrs() override {
        std::vector<InterfaceLocalAddrs> out;
        struct ifaddrs* ifa = nullptr;
        if (::getifaddrs(&ifa) != 0 || ifa == nullptr) {
            return out;
        }
        std::map<std::string, InterfaceLocalAddrs> by_name;
        for (struct ifaddrs* cur = ifa; cur != nullptr; cur = cur->ifa_next) {
            if (cur->ifa_name == nullptr || cur->ifa_addr == nullptr) {
                continue;
            }
            const std::string name(cur->ifa_name);
            if (name == "lo") {
                continue;
            }
            if (cur->ifa_addr->sa_family == AF_INET) {
                const auto* sin =
                    reinterpret_cast<const struct sockaddr_in*>(cur->ifa_addr);
                const uint32_t host_ip = ntohl(sin->sin_addr.s_addr);
                if ((host_ip >> 24) == 127u) {
                    continue;
                }
                char buf[INET_ADDRSTRLEN]{};
                if (::inet_ntop(AF_INET, &sin->sin_addr, buf, sizeof(buf)) !=
                    nullptr) {
                    by_name[name].ifname = name;
                    by_name[name].ipv4_addrs.emplace_back(buf);
                }
            } else if (cur->ifa_addr->sa_family == AF_INET6) {
                const auto* sin6 =
                    reinterpret_cast<const struct sockaddr_in6*>(cur->ifa_addr);
                if (IN6_IS_ADDR_LOOPBACK(&sin6->sin6_addr) ||
                    IN6_IS_ADDR_LINKLOCAL(&sin6->sin6_addr)) {
                    continue;
                }
                char buf[INET6_ADDRSTRLEN]{};
                if (::inet_ntop(AF_INET6, &sin6->sin6_addr, buf, sizeof(buf)) !=
                    nullptr) {
                    by_name[name].ifname = name;
                    by_name[name].ipv6_addrs.emplace_back(buf);
                }
            }
        }
        ::freeifaddrs(ifa);
        for (auto& [k, v] : by_name) {
            (void)k;
            out.push_back(std::move(v));
        }
        return out;
    }

private:
    template <typename Item, typename ParseFn>
    common::Result<std::vector<Item>> run_dump(const std::vector<uint8_t>& req,
                                               uint32_t seq,
                                               const char* op_name,
                                               ParseFn parse_fn) {
        struct mnl_socket* raw = mnl_socket_open(NETLINK_ROUTE);
        if (raw == nullptr) {
            return common::Result<std::vector<Item>>::err(
                common::Error::from_errno(errno, op_name));
        }
        MnlSocketGuard nl(raw);
        if (mnl_socket_bind(nl.get(), 0, MNL_SOCKET_AUTOPID) < 0) {
            return common::Result<std::vector<Item>>::err(
                common::Error::from_errno(errno, op_name));
        }
        int one = 1;
        (void)mnl_socket_setsockopt(nl.get(), NETLINK_EXT_ACK, &one,
                                    sizeof(one));

        if (mnl_socket_sendto(nl.get(), req.data(), req.size()) < 0) {
            return common::Result<std::vector<Item>>::err(
                common::Error::from_errno(errno, op_name));
        }

        const unsigned int portid = mnl_socket_get_portid(nl.get());
        std::vector<uint8_t> rx_buf(MNL_SOCKET_DUMP_SIZE, 0);
        DumpContext<Item, ParseFn> ctx{{}, parse_fn};

        while (true) {
            const ssize_t ret =
                mnl_socket_recvfrom(nl.get(), rx_buf.data(), rx_buf.size());
            if (ret < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return common::Result<std::vector<Item>>::err(
                    common::Error::from_errno(errno, op_name));
            }
            if (ret == 0) {
                break;
            }
            const int cb_ret =
                mnl_cb_run(rx_buf.data(), static_cast<size_t>(ret), seq, portid,
                           dump_cb<Item, ParseFn>, &ctx);
            if (cb_ret < 0) {
                return common::Result<std::vector<Item>>::err(
                    common::Error::from_errno(errno, op_name));
            }
            if (cb_ret == MNL_CB_STOP) {
                break;
            }
        }
        return common::Result<std::vector<Item>>::ok(std::move(ctx.items));
    }

    common::Result<void> send_ack(const std::vector<uint8_t>& req,
                                  uint32_t seq,
                                  const char* op_name) {
        struct mnl_socket* raw = mnl_socket_open(NETLINK_ROUTE);
        if (raw == nullptr) {
            return common::Result<void>::err(
                common::Error::from_errno(errno, op_name));
        }
        MnlSocketGuard nl(raw);
        if (mnl_socket_bind(nl.get(), 0, MNL_SOCKET_AUTOPID) < 0) {
            return common::Result<void>::err(
                common::Error::from_errno(errno, op_name));
        }
        int one = 1;
        (void)mnl_socket_setsockopt(nl.get(), NETLINK_EXT_ACK, &one,
                                    sizeof(one));

        if (mnl_socket_sendto(nl.get(), req.data(), req.size()) < 0) {
            return common::Result<void>::err(
                common::Error::from_errno(errno, op_name));
        }

        const unsigned int portid = mnl_socket_get_portid(nl.get());
        std::vector<uint8_t> rx_buf(static_cast<std::size_t>(MNL_SOCKET_BUFFER_SIZE),
                                    0);

        while (true) {
            const ssize_t ret =
                mnl_socket_recvfrom(nl.get(), rx_buf.data(), rx_buf.size());
            if (ret < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return common::Result<void>::err(
                    common::Error::from_errno(errno, op_name));
            }
            if (ret == 0) {
                break;
            }
            const int cb_ret = mnl_cb_run(
                rx_buf.data(), static_cast<size_t>(ret), seq, portid, nullptr,
                nullptr);
            if (cb_ret < 0) {
                return common::Result<void>::err(
                    common::Error::from_errno(errno, op_name));
            }
            if (cb_ret == MNL_CB_STOP) {
                break;
            }
        }
        return common::Result<void>::ok();
    }

    uint32_t seq_ = 1;
};

}  // namespace

std::unique_ptr<INetlinkClient> create_mnl_netlink_client() {
    return std::make_unique<MnlNetlinkClient>();
}

}  // namespace jumpup::route
