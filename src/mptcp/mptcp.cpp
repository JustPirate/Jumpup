#include "jumpup/mptcp/mptcp.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <limits>
#include <set>
#include <utility>

#if defined(__linux__)
#include "jumpup/route/netlink_codec.hpp"
#include "jumpup/route/types.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <libmnl/libmnl.h>
#include <linux/fib_rules.h>

// libmnl < 1.0.5 (e.g., Debian bookworm) omits MNL_SOCKET_DUMP_SIZE (32 KiB).
#ifndef MNL_SOCKET_DUMP_SIZE
#define MNL_SOCKET_DUMP_SIZE 32768
#endif
#include <linux/mptcp.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#ifndef IPPROTO_MPTCP
#define IPPROTO_MPTCP 262
#endif
#ifndef SOL_MPTCP
#define SOL_MPTCP 284
#endif
#ifndef MPTCP_INFO
#define MPTCP_INFO 1
#endif
#ifndef MPTCP_INFO_FLAG_FALLBACK
#define MPTCP_INFO_FLAG_FALLBACK 1U
#endif
#endif

namespace jumpup::mptcp {

namespace {

bool is_link_local_ipv6(std::string_view addr) noexcept {
    if (addr.size() < 4u) {
        return false;
    }
    auto lower = [](char c) {
        return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    };
    return lower(addr[0]) == 'f' && lower(addr[1]) == 'e' &&
           lower(addr[2]) == '8' && lower(addr[3]) == '0';
}

bool same_mptcp_config(const config::MptcpConfig& a,
                       const config::MptcpConfig& b) noexcept {
    return a.enabled == b.enabled && a.vps_host == b.vps_host &&
           a.vps_port == b.vps_port && a.path_manager == b.path_manager &&
           a.fwmark == b.fwmark;
}

#if defined(__linux__)

std::string trim_ascii(std::string_view sv) {
    std::size_t b = 0;
    while (b < sv.size() &&
           std::isspace(static_cast<unsigned char>(sv[b])) != 0) {
        ++b;
    }
    std::size_t e = sv.size();
    while (e > b &&
           std::isspace(static_cast<unsigned char>(sv[e - 1])) != 0) {
        --e;
    }
    return std::string(sv.substr(b, e - b));
}

std::string read_proc_line(const char* path) {
    std::ifstream ifs(path);
    if (!ifs.is_open()) {
        return {};
    }
    std::string line;
    if (!std::getline(ifs, line)) {
        return {};
    }
    return trim_ascii(line);
}

int remaining_timeout_ms(
    std::chrono::steady_clock::time_point deadline) noexcept {
    const auto now = std::chrono::steady_clock::now();
    if (now >= deadline) {
        return 0;
    }
    const auto ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now)
            .count();
    if (ms > static_cast<int64_t>(std::numeric_limits<int>::max())) {
        return std::numeric_limits<int>::max();
    }
    return static_cast<int>(ms);
}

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

struct RuleDumpCtx {
    std::vector<route::RuleSpec> rules{};
};

int rule_dump_cb(const struct nlmsghdr* nlh, void* data) {
    auto* ctx = static_cast<RuleDumpCtx*>(data);
    auto parsed = route::parse_rule_msg(nlh);
    if (parsed) {
        ctx->rules.push_back(std::move(parsed.value()));
    }
    return MNL_CB_OK;
}

common::Result<std::vector<route::RuleSpec>> netlink_list_rules(
    int family,
    uint32_t& seq) {
    const uint32_t s = ++seq;
    const auto req = route::build_dump_rules_msg(family, s);
    if (!req) {
        return common::Result<std::vector<route::RuleSpec>>::err(req.error());
    }

    struct mnl_socket* raw = mnl_socket_open(NETLINK_ROUTE);
    if (raw == nullptr) {
        return common::Result<std::vector<route::RuleSpec>>::err(
            common::Error::from_errno(errno, "RTM_GETRULE"));
    }
    MnlSocketGuard nl(raw);
    if (mnl_socket_bind(nl.get(), 0, MNL_SOCKET_AUTOPID) < 0) {
        return common::Result<std::vector<route::RuleSpec>>::err(
            common::Error::from_errno(errno, "RTM_GETRULE"));
    }
    int one = 1;
    (void)mnl_socket_setsockopt(nl.get(), NETLINK_EXT_ACK, &one, sizeof(one));

    if (mnl_socket_sendto(nl.get(), req.value().data(), req.value().size()) <
        0) {
        return common::Result<std::vector<route::RuleSpec>>::err(
            common::Error::from_errno(errno, "RTM_GETRULE"));
    }

    const unsigned int portid = mnl_socket_get_portid(nl.get());
    std::vector<uint8_t> rx_buf(MNL_SOCKET_DUMP_SIZE, 0);
    RuleDumpCtx ctx{};

    while (true) {
        const ssize_t ret =
            mnl_socket_recvfrom(nl.get(), rx_buf.data(), rx_buf.size());
        if (ret < 0) {
            if (errno == EINTR) {
                continue;
            }
            return common::Result<std::vector<route::RuleSpec>>::err(
                common::Error::from_errno(errno, "RTM_GETRULE"));
        }
        if (ret == 0) {
            break;
        }
        const int cb_ret =
            mnl_cb_run(rx_buf.data(), static_cast<size_t>(ret), s, portid,
                       rule_dump_cb, &ctx);
        if (cb_ret < 0) {
            return common::Result<std::vector<route::RuleSpec>>::err(
                common::Error::from_errno(errno, "RTM_GETRULE"));
        }
        if (cb_ret == MNL_CB_STOP) {
            break;
        }
    }
    return common::Result<std::vector<route::RuleSpec>>::ok(
        std::move(ctx.rules));
}

common::Result<void> netlink_send_rule(uint16_t type,
                                       uint16_t flags,
                                       const route::RuleSpec& spec,
                                       uint32_t& seq) {
    const uint32_t s = ++seq;
    const auto msg = route::build_rule_msg(type, flags, s, spec);
    if (!msg) {
        return common::Result<void>::err(msg.error());
    }

    const char* op_name = (type == RTM_DELRULE) ? "RTM_DELRULE" : "RTM_NEWRULE";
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
    (void)mnl_socket_setsockopt(nl.get(), NETLINK_EXT_ACK, &one, sizeof(one));

    if (mnl_socket_sendto(nl.get(), msg.value().data(), msg.value().size()) <
        0) {
        return common::Result<void>::err(
            common::Error::from_errno(errno, op_name));
    }

    const unsigned int portid = mnl_socket_get_portid(nl.get());
    std::vector<uint8_t> rx_buf(
        static_cast<std::size_t>(MNL_SOCKET_BUFFER_SIZE), 0);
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
        const int cb_ret = mnl_cb_run(rx_buf.data(), static_cast<size_t>(ret),
                                      s, portid, nullptr, nullptr);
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

bool bind_mptcp_socket_to_primary(int fd,
                                  int ai_family,
                                  std::string_view primary_ifname,
                                  std::string_view primary_ipv4,
                                  std::string_view primary_ipv6,
                                  int& out_err,
                                  std::string& out_msg) {
    if (primary_ifname.empty() || !common::is_valid_ifname(primary_ifname)) {
        out_err = EPERM;
        out_msg =
            "unprivileged MPTCP fallback requires valid primary interface";
        return false;
    }

    std::string_view bind_ip;
    if (ai_family == AF_INET) {
        bind_ip = primary_ipv4;
    } else if (ai_family == AF_INET6) {
        bind_ip = primary_ipv6;
    }
    if (bind_ip.empty()) {
        out_err = EADDRNOTAVAIL;
        out_msg = "no matching primary WAN IP for address family";
        return false;
    }

    const std::string dev(primary_ifname);
    if (::setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, dev.c_str(),
                     static_cast<socklen_t>(dev.size() + 1u)) < 0) {
        out_err = errno;
        out_msg = std::strerror(out_err);
        return false;
    }

    const std::string ip_str(bind_ip);
    if (ai_family == AF_INET) {
        struct sockaddr_in sin{};
        sin.sin_family = AF_INET;
        sin.sin_port = 0;
        if (::inet_pton(AF_INET, ip_str.c_str(), &sin.sin_addr) != 1) {
            out_err = EINVAL;
            out_msg = "invalid primary IPv4 address";
            return false;
        }
        if (::bind(fd, reinterpret_cast<const struct sockaddr*>(&sin),
                   sizeof(sin)) < 0) {
            out_err = errno;
            out_msg = std::strerror(out_err);
            return false;
        }
    } else if (ai_family == AF_INET6) {
        struct sockaddr_in6 sin6{};
        sin6.sin6_family = AF_INET6;
        sin6.sin6_port = 0;
        if (::inet_pton(AF_INET6, ip_str.c_str(), &sin6.sin6_addr) != 1) {
            out_err = EINVAL;
            out_msg = "invalid primary IPv6 address";
            return false;
        }
        if (::bind(fd, reinterpret_cast<const struct sockaddr*>(&sin6),
                   sizeof(sin6)) < 0) {
            out_err = errno;
            out_msg = std::strerror(out_err);
            return false;
        }
    } else {
        out_err = EAFNOSUPPORT;
        out_msg = "unsupported address family for MPTCP primary bind";
        return false;
    }

    return true;
}

class LinuxMptcpNetlinkOps final : public IMptcpNetlinkOps {
public:
    LinuxMptcpNetlinkOps(diag::Logger* logger,
                         std::shared_ptr<diag::ICommandRunner> cmd_runner,
                         bool allow_unpriv_fallback)
        : logger_(logger),
          cmd_runner_(cmd_runner ? std::move(cmd_runner)
                                 : diag::default_command_runner()),
          allow_unpriv_fallback_(allow_unpriv_fallback) {}

    bool is_kernel_mptcp_enabled() const override {
        const std::string val = read_proc_line("/proc/sys/net/mptcp/enabled");
        if (val.empty()) {
            return false;
        }
        uint64_t parsed = 0;
        const auto [ptr, ec] =
            std::from_chars(val.data(), val.data() + val.size(), parsed, 10);
        if (ec != std::errc{} || ptr != val.data() + val.size() ||
            parsed == 0u) {
            return false;
        }
        const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC,
                                IPPROTO_MPTCP);
        if (fd < 0) {
            return false;
        }
        ::close(fd);
        return true;
    }

    std::string read_path_manager() const override {
        return read_proc_line("/proc/sys/net/mptcp/path_manager");
    }

    common::Result<void> sync_fwmark_rule(uint32_t fwmark,
                                          uint32_t table_id,
                                          uint32_t priority,
                                          bool ipv4,
                                          bool ipv6) override {
        if (fwmark == 0u) {
            return common::Result<void>::err(
                EINVAL, "MPTCP fwmark must be non-zero");
        }
        if (common::is_reserved_table_id(table_id)) {
            return common::Result<void>::err(
                EINVAL, "MPTCP rule target table_id must not be reserved");
        }
        if (priority == 0u || priority >= common::kMainRulePriority) {
            return common::Result<void>::err(
                ERANGE, "MPTCP rule priority must be in [1, 32765]");
        }

        std::lock_guard<std::mutex> lock(ops_mutex_);
        std::array<int, 2> families{};
        std::size_t n_fam = 0;
        if (ipv4) {
            families[n_fam++] = AF_INET;
        }
        if (ipv6) {
            families[n_fam++] = AF_INET6;
        }

        for (std::size_t i = 0; i < n_fam; ++i) {
            const int family = families[i];
            auto existing = netlink_list_rules(family, seq_);
            if (!existing) {
                if (family == AF_INET6 &&
                    existing.error().err_no == EAFNOSUPPORT) {
                    continue;
                }
                return common::Result<void>::err(existing.error());
            }

            bool exact_found = false;
            for (const auto& r : existing.value()) {
                if (r.protocol != common::kJumpUpRouteProto ||
                    !r.fwmark.has_value() || *r.fwmark != fwmark) {
                    continue;
                }
                const uint32_t mask = r.fwmask.value_or(common::kMarkMask);
                if (!exact_found && r.table_id == table_id &&
                    r.priority == priority && mask == common::kMarkMask &&
                    r.action == FR_ACT_TO_TBL) {
                    exact_found = true;
                    continue;
                }
                auto del_res = netlink_send_rule(
                    RTM_DELRULE, NLM_F_REQUEST | NLM_F_ACK, r, seq_);
                if (!del_res && del_res.error().err_no != ENOENT) {
                    return del_res;
                }
            }

            if (!exact_found) {
                route::RuleSpec desired{};
                desired.family = family;
                desired.table_id = table_id;
                desired.action = FR_ACT_TO_TBL;
                desired.protocol = common::kJumpUpRouteProto;
                desired.priority = priority;
                desired.fwmark = fwmark;
                desired.fwmask = common::kMarkMask;
                auto add_res = netlink_send_rule(
                    RTM_NEWRULE,
                    NLM_F_REQUEST | NLM_F_ACK | NLM_F_CREATE | NLM_F_EXCL,
                    desired, seq_);
                if (!add_res && add_res.error().err_no != EEXIST) {
                    return add_res;
                }
            }
        }
        return common::Result<void>::ok();
    }

    common::Result<void> remove_fwmark_rule(uint32_t fwmark,
                                            uint32_t priority) override {
        (void)priority;
        if (fwmark == 0u) {
            return common::Result<void>::ok();
        }
        std::lock_guard<std::mutex> lock(ops_mutex_);
        for (const int family : {AF_INET, AF_INET6}) {
            auto existing = netlink_list_rules(family, seq_);
            if (!existing) {
                if (existing.error().err_no == EAFNOSUPPORT) {
                    continue;
                }
                return common::Result<void>::err(existing.error());
            }
            for (const auto& r : existing.value()) {
                if (r.protocol != common::kJumpUpRouteProto ||
                    !r.fwmark.has_value() || *r.fwmark != fwmark) {
                    continue;
                }
                auto del_res = netlink_send_rule(
                    RTM_DELRULE, NLM_F_REQUEST | NLM_F_ACK, r, seq_);
                if (!del_res && del_res.error().err_no != ENOENT) {
                    return del_res;
                }
            }
        }
        return common::Result<void>::ok();
    }

    common::Result<void> sync_mptcp_endpoints(
        const std::vector<MptcpEndpointSpec>& endpoints,
        uint8_t max_subflows) override {
        std::lock_guard<std::mutex> lock(ops_mutex_);
        if (!cmd_runner_) {
            return common::Result<void>::err(
                EINVAL, "command runner unavailable for ip mptcp");
        }

        const std::string lim_str =
            std::to_string(static_cast<unsigned int>(max_subflows));
        const auto lim_res = cmd_runner_->run(
            {"ip", "mptcp", "limits", "set", "subflows", lim_str,
             "add_addr_accepted", lim_str});
        if (!lim_res) {
            return common::Result<void>::err(lim_res.error());
        }
        if (lim_res.value().exit_code != 0) {
            return common::Result<void>::err(
                EIO, "ip mptcp limits set failed: " +
                         trim_ascii(lim_res.value().stderr_text));
        }

        const auto flush_res =
            cmd_runner_->run({"ip", "mptcp", "endpoint", "flush"});
        if (!flush_res) {
            return common::Result<void>::err(flush_res.error());
        }
        if (flush_res.value().exit_code != 0) {
            return common::Result<void>::err(
                EIO, "ip mptcp endpoint flush failed: " +
                         trim_ascii(flush_res.value().stderr_text));
        }

        for (const auto& ep : endpoints) {
            if (!common::is_valid_ifname(ep.ifname) || ep.ip.empty()) {
                continue;
            }
            std::vector<std::string> args = {
                "ip", "mptcp", "endpoint", "add", ep.ip, "dev", ep.ifname};
            if (ep.id > 0u) {
                args.emplace_back("id");
                args.push_back(std::to_string(static_cast<unsigned int>(ep.id)));
            }
            args.emplace_back("subflow");
            const auto add_res = cmd_runner_->run(args);
            if (!add_res) {
                return common::Result<void>::err(add_res.error());
            }
            if (add_res.value().exit_code != 0) {
                return common::Result<void>::err(
                    EIO, "ip mptcp endpoint add failed for " + ep.ifname +
                             ": " + trim_ascii(add_res.value().stderr_text));
            }
        }
        return common::Result<void>::ok();
    }

    common::Result<void> flush_mptcp_endpoints() override {
        std::lock_guard<std::mutex> lock(ops_mutex_);
        if (!cmd_runner_) {
            return common::Result<void>::ok();
        }
        const auto res = cmd_runner_->run({"ip", "mptcp", "endpoint", "flush"});
        if (!res) {
            return common::Result<void>::err(res.error());
        }
        if (res.value().exit_code != 0) {
            return common::Result<void>::err(
                EIO, "ip mptcp endpoint flush failed: " +
                         trim_ascii(res.value().stderr_text));
        }
        return common::Result<void>::ok();
    }

    void set_primary_bind_context(std::string_view ifname,
                                  std::string_view ipv4,
                                  std::string_view ipv6) override {
        std::lock_guard<std::mutex> lock(bind_ctx_mutex_);
        primary_ifname_ = std::string(ifname);
        primary_ipv4_ = std::string(ipv4);
        primary_ipv6_ = std::string(ipv6);
    }

    MptcpProbeResult probe_vps_mptcp(std::string_view host,
                                     uint16_t port,
                                     uint32_t fwmark,
                                     std::chrono::milliseconds timeout,
                                     bool check_socks5) override {
        MptcpProbeResult out{};
        if (host.empty() || port == 0u) {
            out.err_no = EINVAL;
            out.error = "empty VPS host or zero port";
            return out;
        }

        std::string host_str(host);
        if (host_str.size() >= 2u && host_str.front() == '[' &&
            host_str.back() == ']') {
            host_str = host_str.substr(1u, host_str.size() - 2u);
        }
        const std::string port_str =
            std::to_string(static_cast<unsigned int>(port));

        struct addrinfo hints{};
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        struct addrinfo* ai_list = nullptr;
        const int gai_rc =
            ::getaddrinfo(host_str.c_str(), port_str.c_str(), &hints, &ai_list);
        if (gai_rc != 0 || ai_list == nullptr) {
            out.err_no = (gai_rc == EAI_SYSTEM) ? errno : EHOSTUNREACH;
            out.error = (gai_rc != 0) ? ::gai_strerror(gai_rc)
                                      : "getaddrinfo returned no addresses";
            return out;
        }

        struct AddrGuard {
            struct addrinfo* p = nullptr;
            ~AddrGuard() {
                if (p != nullptr) {
                    ::freeaddrinfo(p);
                }
            }
        } ai_guard{ai_list};

        const auto deadline =
            std::chrono::steady_clock::now() +
            std::max(timeout, std::chrono::milliseconds(50));
        std::string primary_ifname;
        std::string primary_ipv4;
        std::string primary_ipv6;
        {
            std::lock_guard<std::mutex> lock(bind_ctx_mutex_);
            primary_ifname = primary_ifname_;
            primary_ipv4 = primary_ipv4_;
            primary_ipv6 = primary_ipv6_;
        }
        int last_err = ETIMEDOUT;
        std::string last_msg = "VPS connection failed";

        for (struct addrinfo* rp = ai_list; rp != nullptr; rp = rp->ai_next) {
            const int fd = ::socket(rp->ai_family,
                                    SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC,
                                    IPPROTO_MPTCP);
            if (fd < 0) {
                last_err = errno;
                last_msg = std::strerror(last_err);
                continue;
            }
            struct FdGuard {
                int fd = -1;
                ~FdGuard() {
                    if (fd >= 0) {
                        ::close(fd);
                    }
                }
            } fd_guard{fd};

            if (fwmark != 0u) {
                if (::setsockopt(fd, SOL_SOCKET, SO_MARK, &fwmark,
                                 sizeof(fwmark)) < 0) {
                    const int mark_err = errno;
                    if ((mark_err == EPERM || mark_err == EACCES) &&
                        allow_unpriv_fallback_) {
                        if (!warned_so_mark_.exchange(true) &&
                            logger_ != nullptr) {
                            logger_->warn(
                                "mptcp",
                                "SO_MARK failed with EPERM; binding MPTCP "
                                "probe socket to primary WAN interface and IP");
                        }
                        if (!bind_mptcp_socket_to_primary(
                                fd, rp->ai_family, primary_ifname, primary_ipv4,
                                primary_ipv6, last_err, last_msg)) {
                            continue;
                        }
                    } else {
                        last_err = mark_err;
                        last_msg = std::strerror(mark_err);
                        continue;
                    }
                }
            }

            int conn_rc = ::connect(fd, rp->ai_addr, rp->ai_addrlen);
            if (conn_rc < 0 && errno != EINPROGRESS) {
                last_err = errno;
                last_msg = std::strerror(last_err);
                continue;
            }
            if (conn_rc < 0) {
                bool connected = false;
                while (true) {
                    const int rem_ms = remaining_timeout_ms(deadline);
                    if (rem_ms <= 0) {
                        last_err = ETIMEDOUT;
                        last_msg = "MPTCP probe connect timed out";
                        break;
                    }
                    struct pollfd pfd{};
                    pfd.fd = fd;
                    pfd.events = POLLOUT;
                    const int prc = ::poll(&pfd, 1, rem_ms);
                    if (prc < 0) {
                        if (errno == EINTR) {
                            continue;
                        }
                        last_err = errno;
                        last_msg = std::strerror(last_err);
                        break;
                    }
                    if (prc == 0) {
                        last_err = ETIMEDOUT;
                        last_msg = "MPTCP probe connect timed out";
                        break;
                    }
                    int so_err = 0;
                    socklen_t so_len = sizeof(so_err);
                    if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &so_err,
                                     &so_len) < 0) {
                        last_err = errno;
                        last_msg = std::strerror(last_err);
                        break;
                    }
                    if (so_err != 0) {
                        last_err = so_err;
                        last_msg = std::strerror(so_err);
                        break;
                    }
                    connected = true;
                    break;
                }
                if (!connected) {
                    continue;
                }
            }

            out.reachable = true;
            out.err_no = 0;
            out.error.clear();

            struct mptcp_info minfo{};
            socklen_t mlen = sizeof(minfo);
            constexpr socklen_t kMinFlagsEnd =
                static_cast<socklen_t>(offsetof(struct mptcp_info, mptcpi_flags) +
                                       sizeof(minfo.mptcpi_flags));
            if (::getsockopt(fd, SOL_MPTCP, MPTCP_INFO, &minfo, &mlen) == 0 &&
                mlen >= kMinFlagsEnd) {
                const bool fallback =
                    (minfo.mptcpi_flags & MPTCP_INFO_FLAG_FALLBACK) != 0u;
                out.mptcp_capable = !fallback;
                out.subflows = minfo.mptcpi_subflows;
                if (fallback) {
                    out.error = "VPS fell back to plain TCP (non-MPTCP)";
                }
            } else {
                out.mptcp_capable = false;
                out.error = "MPTCP_INFO unavailable (plain TCP fallback)";
            }

            if (out.mptcp_capable && check_socks5) {
                const std::array<uint8_t, 3> greeting{0x05u, 0x01u, 0x00u};
                const ssize_t sent = ::send(
                    fd, greeting.data(), greeting.size(), MSG_NOSIGNAL);
                if (sent == static_cast<ssize_t>(greeting.size())) {
                    const auto s5_deadline =
                        std::chrono::steady_clock::now() +
                        std::chrono::milliseconds(150);
                    while (true) {
                        const int rem = remaining_timeout_ms(s5_deadline);
                        if (rem <= 0) {
                            break;
                        }
                        struct pollfd pfd{};
                        pfd.fd = fd;
                        pfd.events = POLLIN;
                        const int prc = ::poll(&pfd, 1, rem);
                        if (prc < 0) {
                            if (errno == EINTR) {
                                continue;
                            }
                            break;
                        }
                        if (prc == 0) {
                            break;
                        }
                        std::array<uint8_t, 8> reply{};
                        const ssize_t n =
                            ::recv(fd, reply.data(), reply.size(), 0);
                        if (n >= 2 && reply[0] == 0x05u && reply[1] == 0x00u) {
                            out.socks5_supported = true;
                        }
                        break;
                    }
                }
            }

            return out;
        }

        out.reachable = false;
        out.mptcp_capable = false;
        out.err_no = last_err;
        out.error = std::move(last_msg);
        return out;
    }

private:
    diag::Logger* logger_ = nullptr;
    std::shared_ptr<diag::ICommandRunner> cmd_runner_{};
    bool allow_unpriv_fallback_ = true;
    std::mutex ops_mutex_{};
    uint32_t seq_ = 1;
    std::mutex bind_ctx_mutex_{};
    std::string primary_ifname_{};
    std::string primary_ipv4_{};
    std::string primary_ipv6_{};
    std::atomic<bool> warned_so_mark_{false};
};

#else

class StubMptcpNetlinkOps final : public IMptcpNetlinkOps {
public:
    bool is_kernel_mptcp_enabled() const override { return false; }
    std::string read_path_manager() const override { return {}; }

    common::Result<void> sync_fwmark_rule(uint32_t,
                                          uint32_t,
                                          uint32_t,
                                          bool,
                                          bool) override {
        return common::Result<void>::err(
            ENOTSUP, "MPTCP policy rules are only supported on Linux");
    }

    common::Result<void> remove_fwmark_rule(uint32_t, uint32_t) override {
        return common::Result<void>::ok();
    }

    common::Result<void> sync_mptcp_endpoints(
        const std::vector<MptcpEndpointSpec>&,
        uint8_t) override {
        return common::Result<void>::err(
            ENOTSUP, "MPTCP endpoints are only supported on Linux");
    }

    common::Result<void> flush_mptcp_endpoints() override {
        return common::Result<void>::ok();
    }

    MptcpProbeResult probe_vps_mptcp(std::string_view,
                                     uint16_t,
                                     uint32_t,
                                     std::chrono::milliseconds,
                                     bool) override {
        MptcpProbeResult res{};
        res.err_no = ENOTSUP;
        res.error = "MPTCP is only supported on Linux";
        return res;
    }
};

#endif

}  // namespace

struct MptcpManager::RelayImpl {
#if defined(__linux__)
    struct Session {
        enum class State : uint8_t {
            Connecting,
            Socks5SendingGreeting,
            Socks5ReadingGreeting,
            Socks5SendingConnect,
            Socks5ReadingConnect,
            Relaying
        };

        int client_fd = -1;
        int upstream_fd = -1;
        State state = State::Connecting;
        bool use_socks5 = false;
        std::string orig_ip{};
        uint16_t orig_port = 0;
        std::chrono::steady_clock::time_point handshake_deadline{};

        std::vector<uint8_t> hs_out{};
        std::size_t hs_out_off = 0;
        std::vector<uint8_t> hs_in{};
        std::size_t hs_expected_len = 0;

        std::vector<uint8_t> c2u_buf{};
        std::size_t c2u_off = 0;
        std::vector<uint8_t> u2c_buf{};
        std::size_t u2c_off = 0;

        bool client_eof = false;
        bool upstream_eof = false;
        bool client_shut_wr = false;
        bool upstream_shut_wr = false;
        bool counted_ok = false;
    };

    static constexpr std::size_t kMaxRelayBufBytes = 64u * 1024u;

    int listen_fd = -1;
    int wake_rd_fd = -1;
    int wake_wr_fd = -1;
    std::atomic<bool> stop_requested{false};
    std::thread thread{};
    std::vector<Session> sessions{};
    std::atomic<bool> warned_so_mark{false};

    static void close_fd(int& fd) noexcept {
        if (fd >= 0) {
            ::close(fd);
            fd = -1;
        }
    }

    static void close_session(Session& s) noexcept {
        close_fd(s.client_fd);
        close_fd(s.upstream_fd);
    }

    void wake() noexcept {
        if (wake_wr_fd >= 0) {
            const uint8_t b = 1u;
            const ssize_t rc = ::write(wake_wr_fd, &b, 1);
            (void)rc;
        }
    }

    void drain_wake() noexcept {
        if (wake_rd_fd < 0) {
            return;
        }
        std::array<uint8_t, 64> buf{};
        while (::read(wake_rd_fd, buf.data(), buf.size()) > 0) {
        }
    }
#else
#endif
};

std::unique_ptr<IMptcpNetlinkOps> create_default_mptcp_ops(
    diag::Logger* logger,
    std::shared_ptr<diag::ICommandRunner> cmd_runner,
    bool allow_unpriv_fallback) {
#if defined(__linux__)
    return std::make_unique<LinuxMptcpNetlinkOps>(
        logger, std::move(cmd_runner), allow_unpriv_fallback);
#else
    (void)logger;
    (void)cmd_runner;
    (void)allow_unpriv_fallback;
    return std::make_unique<StubMptcpNetlinkOps>();
#endif
}

MptcpManager::MptcpManager(std::shared_ptr<config::ConfigManager> config_mgr,
                           net_discover::INetDiscoveryService* net_discover,
                           health_mon::IHealthMonitor* health_mon,
                           diag::Logger* logger,
                           diag::AlertRingBuffer* alerts,
                           std::unique_ptr<IMptcpNetlinkOps> ops,
                           MptcpOptions opts)
    : config_mgr_(std::move(config_mgr)),
      net_discover_(net_discover),
      health_mon_(health_mon),
      logger_(logger),
      alerts_(alerts),
      ops_(ops ? std::move(ops)
               : create_default_mptcp_ops(logger_, nullptr,
                                          opts.allow_unpriv_fallback)),
      opts_(std::move(opts)),
      relay_(std::make_unique<RelayImpl>()) {
    if (config_mgr_ != nullptr) {
        cfg_ = config_mgr_->snapshot().mptcp;
    }
    kernel_supported_.store(ops_->is_kernel_mptcp_enabled(),
                            std::memory_order_release);
}

MptcpManager::~MptcpManager() {
    stop();
}

common::Result<void> MptcpManager::start() {
    std::lock_guard<std::mutex> lc_lock(lifecycle_mutex_);
    if (running_) {
        return common::Result<void>::ok();
    }

    if (config_mgr_ != nullptr) {
        std::lock_guard<std::mutex> lock(state_mutex_);
        cfg_ = config_mgr_->snapshot().mptcp;
    }

    stop_requested_.store(false, std::memory_order_release);
    wan_dirty_.store(false, std::memory_order_release);

    if (config_mgr_ != nullptr) {
        config_sub_id_ = config_mgr_->subscribe(
            [this](const config::ConfigChangeEvent& ev) {
                if (ev.changed_interface.has_value()) {
                    {
                        std::lock_guard<std::mutex> wl(wake_mutex_);
                        wan_dirty_.store(true, std::memory_order_release);
                    }
                    wake_cv_.notify_all();
                } else {
                    on_config_changed(ev.config.mptcp);
                }
            });
    }
    if (net_discover_ != nullptr) {
        discover_sub_id_ = net_discover_->subscribe(
            [this](const net_discover::NetDiscoveryEvent&) {
                {
                    std::lock_guard<std::mutex> wl(wake_mutex_);
                    wan_dirty_.store(true, std::memory_order_release);
                }
                wake_cv_.notify_all();
            });
    }
    if (health_mon_ != nullptr) {
        health_sub_id_ = health_mon_->subscribe(
            [this](std::string_view, common::WanState, common::WanState) {
                {
                    std::lock_guard<std::mutex> wl(wake_mutex_);
                    wan_dirty_.store(true, std::memory_order_release);
                }
                wake_cv_.notify_all();
            });
    }

    sync_internal(true);

    running_ = true;
    probe_thread_ = std::thread(&MptcpManager::probe_loop, this);
    return common::Result<void>::ok();
}

void MptcpManager::stop() {
    std::lock_guard<std::mutex> lc_lock(lifecycle_mutex_);
    if (config_mgr_ != nullptr && config_sub_id_ != 0) {
        config_mgr_->unsubscribe(config_sub_id_);
        config_sub_id_ = 0;
    }
    if (net_discover_ != nullptr && discover_sub_id_ != 0) {
        net_discover_->unsubscribe(discover_sub_id_);
        discover_sub_id_ = 0;
    }
    if (health_mon_ != nullptr && health_sub_id_ != 0) {
        health_mon_->unsubscribe(health_sub_id_);
        health_sub_id_ = 0;
    }

    if (running_) {
        {
            std::lock_guard<std::mutex> wl(wake_mutex_);
            stop_requested_.store(true, std::memory_order_release);
        }
        wake_cv_.notify_all();
        if (probe_thread_.joinable()) {
            probe_thread_.join();
        }
        running_ = false;
    }

    stop_relay();

    {
        std::lock_guard<std::mutex> sl(sync_mutex_);
        config::MptcpConfig cur_cfg;
        uint32_t fwmark_to_remove = 0;
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            cur_cfg = cfg_;
            fwmark_to_remove =
                rules_installed_ ? installed_fwmark_ : cur_cfg.fwmark;
            rules_installed_ = false;
            endpoints_installed_ = false;
            last_synced_endpoints_.clear();
            last_synced_max_subflows_ = 0;
            socks5_probed_for_endpoint_ = false;
            socks5_supported_.store(false, std::memory_order_release);
            active_fwmark_val_.store(0u, std::memory_order_release);
            tunnel_active_.store(false, std::memory_order_release);
            consecutive_relay_failures_.store(0u, std::memory_order_release);
            fallback_alert_emitted_ = false;
        }

        if (opts_.manage_kernel_endpoints && ops_) {
            (void)ops_->flush_mptcp_endpoints();
        }
        if (fwmark_to_remove != 0u && ops_) {
            (void)ops_->remove_fwmark_rule(fwmark_to_remove,
                                           opts_.rule_priority);
        }
    }

    {
        std::lock_guard<std::mutex> rl(redirect_mutex_);
        redirects_by_port_.clear();
        port_by_sockfd_.clear();
    }
}

void MptcpManager::probe_loop() {
    while (!stop_requested_.load(std::memory_order_acquire)) {
        std::unique_lock<std::mutex> lock(wake_mutex_);
        const auto wait_dur =
            std::max(opts_.probe_interval, std::chrono::milliseconds(50));
        wake_cv_.wait_for(lock, wait_dur, [this]() {
            return stop_requested_.load(std::memory_order_acquire) ||
                   wan_dirty_.load(std::memory_order_acquire);
        });
        if (stop_requested_.load(std::memory_order_acquire)) {
            break;
        }
        lock.unlock();
        tick();
    }
}

void MptcpManager::tick() {
    const bool dirty = wan_dirty_.exchange(false, std::memory_order_acq_rel);
    bool should_probe = dirty;
    if (!should_probe) {
        std::lock_guard<std::mutex> lock(state_mutex_);
        const auto now = std::chrono::steady_clock::now();
        if (!has_last_sync_ ||
            (now - last_probe_at_) >= opts_.probe_interval) {
            should_probe = true;
        }
    }
    sync_internal(should_probe);
}

void MptcpManager::on_config_changed(const config::MptcpConfig& cfg) {
    bool skip_duplicate = false;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        const bool endpoint_changed =
            (cfg_.vps_host != cfg.vps_host) || (cfg_.vps_port != cfg.vps_port);
        if (endpoint_changed || cfg_.fwmark != cfg.fwmark || !cfg.enabled) {
            socks5_probed_for_endpoint_ = false;
            socks5_supported_.store(false, std::memory_order_release);
            consecutive_relay_failures_.store(0u, std::memory_order_release);
            fallback_alert_emitted_ = false;
        }
        const auto now = std::chrono::steady_clock::now();
        if (has_last_sync_ && same_mptcp_config(last_synced_cfg_, cfg) &&
            (now - last_probe_at_) < std::chrono::milliseconds(100)) {
            skip_duplicate = true;
        }
        cfg_ = cfg;
    }

    if (skip_duplicate) {
        return;
    }

    sync_internal(true);
    {
        std::lock_guard<std::mutex> wl(wake_mutex_);
        wake_cv_.notify_all();
    }
}

void MptcpManager::sync_now() {
    wan_dirty_.store(false, std::memory_order_release);
    sync_internal(true);
}

void MptcpManager::sync_internal(bool force_probe) {
    std::lock_guard<std::mutex> sl(sync_mutex_);

    config::MptcpConfig cfg;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        cfg = cfg_;
    }

    const bool kernel_ok = ops_ && ops_->is_kernel_mptcp_enabled();
    kernel_supported_.store(kernel_ok, std::memory_order_release);

    const bool config_valid =
        cfg.enabled && !cfg.vps_host.empty() && cfg.vps_port != 0u &&
        cfg.fwmark != 0u;

    if (!config_valid || !kernel_ok) {
        deactivate_locked(cfg, kernel_ok, false, {});
        return;
    }

    const auto active_wans = collect_active_wans();
    const auto primary = select_primary_wan(active_wans);
    if (!primary.has_value()) {
        deactivate_locked(cfg, kernel_ok, false, {});
        return;
    }

    // Update upstream target metadata used by relay sessions.
    {
        std::lock_guard<std::mutex> ul(upstream_cfg_mutex_);
        relay_vps_host_ = cfg.vps_host;
        relay_vps_port_ = cfg.vps_port;
        relay_fwmark_ = cfg.fwmark;
        relay_primary_ifname_ = primary->ifname;
        relay_primary_ipv4_ = primary->ipv4;
        relay_primary_ipv6_ = primary->ipv6;
    }
    if (ops_) {
        ops_->set_primary_bind_context(primary->ifname, primary->ipv4,
                                       primary->ipv6);
    }

    // Ensure priority-20000 fwmark rule points to the primary WAN table.
    const bool rule_ipv4 = !primary->ipv4.empty() || primary->ipv6.empty();
    const bool rule_ipv6 = !primary->ipv6.empty();

    bool need_rule_sync = false;
    uint32_t old_fwmark = 0;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (!rules_installed_ || installed_fwmark_ != cfg.fwmark ||
            installed_table_id_ != primary->table_id ||
            installed_ipv4_ != rule_ipv4 || installed_ipv6_ != rule_ipv6) {
            need_rule_sync = true;
            if (rules_installed_ && installed_fwmark_ != cfg.fwmark) {
                old_fwmark = installed_fwmark_;
            }
        }
    }

    if (old_fwmark != 0u) {
        (void)ops_->remove_fwmark_rule(old_fwmark, opts_.rule_priority);
        std::lock_guard<std::mutex> lock(state_mutex_);
        rules_installed_ = false;
        installed_fwmark_ = 0;
        installed_table_id_ = 0;
        installed_ipv4_ = false;
        installed_ipv6_ = false;
    }
    const uint32_t prev_fwmark =
        active_fwmark_val_.exchange(cfg.fwmark, std::memory_order_acq_rel);
    bool rule_sync_ok = false;
    if (need_rule_sync) {
        const auto rule_res = ops_->sync_fwmark_rule(
            cfg.fwmark, primary->table_id, opts_.rule_priority, rule_ipv4,
            rule_ipv6);
        if (!rule_res) {
            if (logger_ != nullptr) {
                logger_->warn("mptcp", "Failed to sync MPTCP fwmark rule",
                              {{"error", rule_res.error().message}});
            }
            bool already_installed = false;
            {
                std::lock_guard<std::mutex> lock(state_mutex_);
                already_installed = rules_installed_;
            }
            if (!already_installed) {
                active_fwmark_val_.store(
                    (old_fwmark != 0u) ? 0u : prev_fwmark,
                    std::memory_order_release);
            }
        } else {
            rule_sync_ok = true;
            std::lock_guard<std::mutex> lock(state_mutex_);
            rules_installed_ = true;
            installed_fwmark_ = cfg.fwmark;
            installed_table_id_ = primary->table_id;
            installed_ipv4_ = rule_ipv4;
            installed_ipv6_ = rule_ipv6;
        }
    }

    if (opts_.on_fwmark_rules_changed &&
        (prev_fwmark != cfg.fwmark || (need_rule_sync && rule_sync_ok))) {
        opts_.on_fwmark_rules_changed();
    }

    // Sync kernel MPTCP endpoints when enabled and endpoints changed.
    if (opts_.manage_kernel_endpoints) {
        const auto endpoints = build_endpoint_specs(active_wans);
        const uint8_t max_subflows = static_cast<uint8_t>(
            std::clamp<std::size_t>(endpoints.size(), 2u, 8u));
        bool need_ep_sync = false;
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            if (!endpoints_installed_ ||
                last_synced_endpoints_ != endpoints ||
                last_synced_max_subflows_ != max_subflows) {
                need_ep_sync = true;
            }
        }
        if (need_ep_sync) {
            const auto ep_res =
                ops_->sync_mptcp_endpoints(endpoints, max_subflows);
            if (!ep_res) {
                if (logger_ != nullptr) {
                    logger_->warn("mptcp", "Failed to sync MPTCP endpoints",
                                  {{"error", ep_res.error().message}});
                }
            } else {
                std::lock_guard<std::mutex> lock(state_mutex_);
                endpoints_installed_ = true;
                last_synced_endpoints_ = endpoints;
                last_synced_max_subflows_ = max_subflows;
            }
        }
    }

    if (!force_probe) {
        std::lock_guard<std::mutex> lock(state_mutex_);
        has_last_sync_ = true;
        last_synced_cfg_ = cfg;
        return;
    }

    bool do_socks5_probe = false;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        do_socks5_probe = !socks5_probed_for_endpoint_;
    }

    const MptcpProbeResult probe_res = ops_->probe_vps_mptcp(
        cfg.vps_host, cfg.vps_port, cfg.fwmark, opts_.probe_timeout,
        do_socks5_probe);

    const auto now = std::chrono::steady_clock::now();
    bool cfg_still_matches = true;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        cfg_still_matches =
            (cfg_.enabled == cfg.enabled && cfg_.vps_host == cfg.vps_host &&
             cfg_.vps_port == cfg.vps_port && cfg_.fwmark == cfg.fwmark);
        if (cfg_still_matches) {
            has_last_sync_ = true;
            last_synced_cfg_ = cfg;
            last_probe_at_ = now;
            if (probe_res.reachable && probe_res.mptcp_capable &&
                do_socks5_probe) {
                socks5_probed_for_endpoint_ = true;
                socks5_supported_.store(probe_res.socks5_supported,
                                        std::memory_order_release);
            }
        }
    }
    if (!cfg_still_matches) {
        return;
    }

    if (probe_res.reachable && probe_res.mptcp_capable) {
        consecutive_relay_failures_.store(0u, std::memory_order_release);
        bool relay_ready = true;
        if (opts_.start_local_relay) {
            relay_ready = ensure_relay_started(cfg);
        }
        if (relay_ready) {
            set_tunnel_active_state(true, false, {});
        } else {
            set_tunnel_active_state(
                false, true,
                "Failed to start local MPTCP relay; falling back to direct "
                "multi-WAN");
        }
    } else {
        std::string reason = probe_res.error.empty()
                                 ? "VPS unreachable or not MPTCP-capable"
                                 : probe_res.error;
        set_tunnel_active_state(false, true, reason);
    }
}

void MptcpManager::deactivate_locked(const config::MptcpConfig& cfg,
                                     bool kernel_supported,
                                     bool emit_fallback_alert,
                                     std::string_view alert_reason) {
    stop_relay();

    uint32_t old_fwmark = 0;
    bool need_ep_flush = false;
    uint32_t prev_fwmark = 0;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        has_last_sync_ = true;
        last_synced_cfg_ = cfg;
        last_probe_at_ = std::chrono::steady_clock::now();
        kernel_supported_.store(kernel_supported, std::memory_order_release);
        prev_fwmark = active_fwmark_val_.exchange(0u, std::memory_order_acq_rel);
        if (rules_installed_) {
            old_fwmark = installed_fwmark_;
            rules_installed_ = false;
            installed_fwmark_ = 0;
            installed_table_id_ = 0;
        } else if (cfg.fwmark != 0u) {
            old_fwmark = cfg.fwmark;
        }
        if (endpoints_installed_) {
            need_ep_flush = true;
            endpoints_installed_ = false;
            last_synced_endpoints_.clear();
            last_synced_max_subflows_ = 0;
        }
        consecutive_relay_failures_.store(0u, std::memory_order_release);
    }

    set_tunnel_active_state(false, emit_fallback_alert, alert_reason);

    {
        std::lock_guard<std::mutex> ul(upstream_cfg_mutex_);
        relay_primary_ifname_.clear();
        relay_primary_ipv4_.clear();
        relay_primary_ipv6_.clear();
    }
    if (ops_) {
        ops_->set_primary_bind_context({}, {}, {});
    }

    if (need_ep_flush && opts_.manage_kernel_endpoints && ops_) {
        (void)ops_->flush_mptcp_endpoints();
    }
    if (old_fwmark != 0u && ops_) {
        (void)ops_->remove_fwmark_rule(old_fwmark, opts_.rule_priority);
    }
    if (prev_fwmark != 0u && opts_.on_fwmark_rules_changed) {
        opts_.on_fwmark_rules_changed();
    }
}

void MptcpManager::set_tunnel_active_state(bool active,
                                           bool emit_fallback_alert,
                                           std::string_view reason) {
    const bool prev = tunnel_active_.exchange(active, std::memory_order_acq_rel);
    if (active) {
        std::lock_guard<std::mutex> lock(state_mutex_);
        fallback_alert_emitted_ = false;
        if (!prev && logger_ != nullptr) {
            logger_->info("mptcp", "MPTCP VPS tunnel active",
                          {{"vps_host", cfg_.vps_host},
                           {"vps_port", std::to_string(cfg_.vps_port)}});
        }
    } else if (emit_fallback_alert) {
        bool should_emit = false;
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            if (prev || !fallback_alert_emitted_) {
                fallback_alert_emitted_ = true;
                should_emit = true;
            }
        }
        if (should_emit) {
            if (logger_ != nullptr) {
                logger_->warn("mptcp", "MPTCP fallback to Architecture A",
                              {{"reason", std::string(reason)}});
            }
            if (alerts_ != nullptr) {
                alerts_->push_alert(diag::AlertSeverity::Warning, "mptcp",
                                    "MPTCP_FALLBACK", reason);
            }
        }
    }
}

std::vector<MptcpManager::ActiveWanCandidate>
MptcpManager::collect_active_wans() const {
    std::vector<ActiveWanCandidate> out;
    if (net_discover_ == nullptr) {
        return out;
    }

    const auto discovered = net_discover_->snapshot();
    for (const auto& d : discovered) {
        if (!d.is_eligible_wan || !d.policy.enabled) {
            continue;
        }
        if (!d.platform_info.admin_up || !d.platform_info.carrier_up) {
            continue;
        }

        const std::string ifname = !d.platform_info.native_id.empty()
                                       ? d.platform_info.native_id
                                       : d.platform_info.name;
        if (!common::is_valid_ifname(ifname)) {
            continue;
        }

        double stability = 1.0;
        double rtt_ms = 0.0;
        if (health_mon_ != nullptr) {
            auto h = health_mon_->interface_health(ifname);
            if (!h.has_value() && !d.platform_info.name.empty() &&
                d.platform_info.name != ifname) {
                h = health_mon_->interface_health(d.platform_info.name);
            }
            if (!h.has_value() || !common::is_schedulable_wan_state(h->state)) {
                continue;
            }
            stability = h->stability_score;
            rtt_ms = h->ewma_rtt_ms;
        }

        std::string v4;
        if (!d.platform_info.ipv4_addrs.empty()) {
            v4 = d.platform_info.ipv4_addrs.front().address;
        }
        std::string v6;
        for (const auto& addr : d.platform_info.ipv6_addrs) {
            if (!is_link_local_ipv6(addr.address)) {
                v6 = addr.address;
                break;
            }
        }
        if (v4.empty() && v6.empty()) {
            continue;
        }

        uint32_t table_id = d.effective_table_id;
        if (table_id == 0u && d.platform_info.ifindex > 0u) {
            const auto tbl = common::table_for_ifindex(
                static_cast<int>(d.platform_info.ifindex));
            if (tbl) {
                table_id = tbl.value();
            }
        }
        if (table_id == 0u || common::is_reserved_table_id(table_id)) {
            continue;
        }

        ActiveWanCandidate c{};
        c.ifname = ifname;
        c.ipv4 = std::move(v4);
        c.ipv6 = std::move(v6);
        c.ifindex = d.platform_info.ifindex;
        c.table_id = table_id;
        c.is_metered = d.policy.is_metered;
        c.cost_weight = d.policy.cost_weight;
        c.link_speed_bps = d.platform_info.link_speed_bps;
        c.stability_score = stability;
        c.ewma_rtt_ms = rtt_ms;
        out.push_back(std::move(c));
    }

    std::sort(out.begin(), out.end(),
              [](const ActiveWanCandidate& a, const ActiveWanCandidate& b) {
                  if (a.ifindex != b.ifindex) {
                      return a.ifindex < b.ifindex;
                  }
                  return a.ifname < b.ifname;
              });
    return out;
}

std::optional<MptcpManager::ActiveWanCandidate>
MptcpManager::select_primary_wan(const std::vector<ActiveWanCandidate>& wans) {
    if (wans.empty()) {
        return std::nullopt;
    }
    auto best = std::min_element(
        wans.begin(), wans.end(),
        [](const ActiveWanCandidate& a, const ActiveWanCandidate& b) {
            if (a.is_metered != b.is_metered) {
                return !a.is_metered;
            }
            if (std::abs(a.cost_weight - b.cost_weight) > 1e-6) {
                return a.cost_weight < b.cost_weight;
            }
            if (a.link_speed_bps != b.link_speed_bps) {
                return a.link_speed_bps > b.link_speed_bps;
            }
            if (std::abs(a.stability_score - b.stability_score) > 1e-6) {
                return a.stability_score > b.stability_score;
            }
            if (a.ewma_rtt_ms > 0.0 && b.ewma_rtt_ms > 0.0 &&
                std::abs(a.ewma_rtt_ms - b.ewma_rtt_ms) > 1e-3) {
                return a.ewma_rtt_ms < b.ewma_rtt_ms;
            }
            if (a.ifindex != b.ifindex) {
                return a.ifindex < b.ifindex;
            }
            return a.ifname < b.ifname;
        });
    return *best;
}

std::vector<MptcpEndpointSpec> MptcpManager::build_endpoint_specs(
    const std::vector<ActiveWanCandidate>& wans) {
    std::vector<MptcpEndpointSpec> specs;
    uint8_t next_id = 1;
    for (const auto& w : wans) {
        if (!w.ipv4.empty() && next_id < 255u) {
            specs.push_back(MptcpEndpointSpec{
                w.ifname, w.ipv4, false, next_id++, w.table_id});
        }
        if (!w.ipv6.empty() && next_id < 255u) {
            specs.push_back(MptcpEndpointSpec{
                w.ifname, w.ipv6, true, next_id++, w.table_id});
        }
    }
    return specs;
}

stats::MptcpStatusSnapshot MptcpManager::mptcp_status() const {
    const bool supported =
        ops_ ? ops_->is_kernel_mptcp_enabled()
             : kernel_supported_.load(std::memory_order_acquire);
    config::MptcpConfig cfg;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        cfg = cfg_;
    }
    stats::MptcpStatusSnapshot snap{};
    snap.supported = supported;
    snap.enabled = cfg.enabled;
    snap.tunnel_active = tunnel_active_.load(std::memory_order_acquire);
    snap.vps_host = std::move(cfg.vps_host);
    snap.vps_port = cfg.vps_port;
    snap.path_manager =
        cfg.path_manager.empty() ? std::string("kernel") : std::move(cfg.path_manager);
    snap.fwmark = cfg.fwmark;
    return snap;
}

uint16_t MptcpManager::local_relay_port() const noexcept {
    return relay_port_.load(std::memory_order_acquire);
}

std::optional<uint32_t> MptcpManager::active_fwmark() const noexcept {
    const uint32_t mark = active_fwmark_val_.load(std::memory_order_acquire);
    if (mark == 0u) {
        return std::nullopt;
    }
    return mark;
}

bool MptcpManager::tunnel_active() const noexcept {
    return tunnel_active_.load(std::memory_order_acquire);
}

void MptcpManager::sweep_expired_redirects_locked(
    std::chrono::steady_clock::time_point now) {
    for (auto it = redirects_by_port_.begin(); it != redirects_by_port_.end();) {
        if (now > it->second.expiry) {
            const uint64_t key = it->second.sockfd_key;
            const auto sk_it = port_by_sockfd_.find(key);
            if (sk_it != port_by_sockfd_.end() && sk_it->second == it->first) {
                port_by_sockfd_.erase(sk_it);
            }
            it = redirects_by_port_.erase(it);
        } else {
            ++it;
        }
    }
}

void MptcpManager::register_redirect(uint64_t sockfd_key,
                                     uint16_t client_port,
                                     std::string orig_ip,
                                     uint16_t orig_port) {
    if (client_port == 0u || orig_ip.empty() || orig_port == 0u) {
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(redirect_mutex_);
    sweep_expired_redirects_locked(now);

    if (const auto old_it = port_by_sockfd_.find(sockfd_key);
        old_it != port_by_sockfd_.end()) {
        const uint16_t old_port = old_it->second;
        if (const auto p_it = redirects_by_port_.find(old_port);
            p_it != redirects_by_port_.end() &&
            p_it->second.sockfd_key == sockfd_key) {
            redirects_by_port_.erase(p_it);
        }
        port_by_sockfd_.erase(old_it);
    }

    RedirectEntry entry{};
    entry.sockfd_key = sockfd_key;
    entry.client_port = client_port;
    entry.orig_ip = std::move(orig_ip);
    entry.orig_port = orig_port;
    entry.expiry = now + std::chrono::seconds(10);

    redirects_by_port_[client_port] = std::move(entry);
    port_by_sockfd_[sockfd_key] = client_port;
}

void MptcpManager::unregister_redirect(uint64_t sockfd_key) {
    std::lock_guard<std::mutex> lock(redirect_mutex_);
    const auto sk_it = port_by_sockfd_.find(sockfd_key);
    if (sk_it == port_by_sockfd_.end()) {
        return;
    }
    const uint16_t port = sk_it->second;
    if (const auto p_it = redirects_by_port_.find(port);
        p_it != redirects_by_port_.end() &&
        p_it->second.sockfd_key == sockfd_key) {
        redirects_by_port_.erase(p_it);
    }
    port_by_sockfd_.erase(sk_it);
}

std::optional<MptcpManager::RedirectEntry> MptcpManager::pop_redirect_for_port(
    uint16_t client_port) {
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(redirect_mutex_);
    sweep_expired_redirects_locked(now);
    const auto it = redirects_by_port_.find(client_port);
    if (it == redirects_by_port_.end()) {
        return std::nullopt;
    }
    RedirectEntry entry = std::move(it->second);
    const auto sk_it = port_by_sockfd_.find(entry.sockfd_key);
    if (sk_it != port_by_sockfd_.end() && sk_it->second == client_port) {
        port_by_sockfd_.erase(sk_it);
    }
    redirects_by_port_.erase(it);
    return entry;
}

#if defined(__linux__)

namespace {

std::vector<uint8_t> build_socks5_connect_request(std::string_view orig_ip,
                                                  uint16_t orig_port) {
    std::vector<uint8_t> req;
    req.reserve(24);
    req.push_back(0x05u);
    req.push_back(0x01u);  // CONNECT
    req.push_back(0x00u);

    std::array<uint8_t, 4> v4{};
    std::array<uint8_t, 16> v6{};
    const std::string host_str(orig_ip);
    if (::inet_pton(AF_INET, host_str.c_str(), v4.data()) == 1) {
        req.push_back(0x01u);
        req.insert(req.end(), v4.begin(), v4.end());
    } else if (::inet_pton(AF_INET6, host_str.c_str(), v6.data()) == 1) {
        req.push_back(0x04u);
        req.insert(req.end(), v6.begin(), v6.end());
    } else {
        const uint8_t dlen = static_cast<uint8_t>(
            std::min<std::size_t>(host_str.size(), 255u));
        req.push_back(0x03u);
        req.push_back(dlen);
        req.insert(req.end(), host_str.begin(),
                   host_str.begin() + static_cast<std::ptrdiff_t>(dlen));
    }
    req.push_back(static_cast<uint8_t>((orig_port >> 8) & 0xFFu));
    req.push_back(static_cast<uint8_t>(orig_port & 0xFFu));
    return req;
}

bool flush_out_buf(int fd,
                   std::vector<uint8_t>& buf,
                   std::size_t& off,
                   bool& fatal_err) {
    fatal_err = false;
    while (off < buf.size()) {
        const ssize_t n =
            ::send(fd, buf.data() + off, buf.size() - off, MSG_NOSIGNAL);
        if (n > 0) {
            off += static_cast<std::size_t>(n);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            break;
        } else {
            fatal_err = true;
            return false;
        }
    }
    if (off >= buf.size()) {
        buf.clear();
        off = 0;
    } else if (off >= 16384u) {
        buf.erase(buf.begin(),
                  buf.begin() + static_cast<std::ptrdiff_t>(off));
        off = 0;
    }
    return true;
}

}  // namespace

bool MptcpManager::ensure_relay_started(const config::MptcpConfig& cfg) {
    (void)cfg;
    std::lock_guard<std::mutex> rl(relay_lifecycle_mutex_);
    if (relay_->listen_fd >= 0 && relay_port_.load(std::memory_order_acquire) != 0u) {
        return true;
    }

    int wake_fds[2] = {-1, -1};
    if (::pipe2(wake_fds, O_NONBLOCK | O_CLOEXEC) < 0) {
        return false;
    }

    const int lfd =
        ::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, IPPROTO_TCP);
    if (lfd < 0) {
        RelayImpl::close_fd(wake_fds[0]);
        RelayImpl::close_fd(wake_fds[1]);
        return false;
    }

    int one = 1;
    (void)::setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(opts_.relay_port);
    if (::inet_pton(AF_INET, opts_.relay_bind_ip.c_str(), &addr.sin_addr) != 1) {
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    }

    if (::bind(lfd, reinterpret_cast<const struct sockaddr*>(&addr),
               sizeof(addr)) < 0 ||
        ::listen(lfd, 128) < 0) {
        ::close(lfd);
        RelayImpl::close_fd(wake_fds[0]);
        RelayImpl::close_fd(wake_fds[1]);
        return false;
    }

    struct sockaddr_in bound{};
    socklen_t blen = sizeof(bound);
    if (::getsockname(lfd, reinterpret_cast<struct sockaddr*>(&bound), &blen) <
        0) {
        ::close(lfd);
        RelayImpl::close_fd(wake_fds[0]);
        RelayImpl::close_fd(wake_fds[1]);
        return false;
    }
    const uint16_t bound_port = ntohs(bound.sin_port);
    if (bound_port == 0u) {
        ::close(lfd);
        RelayImpl::close_fd(wake_fds[0]);
        RelayImpl::close_fd(wake_fds[1]);
        return false;
    }

    relay_->listen_fd = lfd;
    relay_->wake_rd_fd = wake_fds[0];
    relay_->wake_wr_fd = wake_fds[1];
    relay_->stop_requested.store(false, std::memory_order_release);
    relay_port_.store(bound_port, std::memory_order_release);

    relay_->thread = std::thread([this]() {
        auto record_upstream_failure = [this](std::string_view reason) {
            const uint32_t fails =
                consecutive_relay_failures_.fetch_add(1u,
                                                      std::memory_order_acq_rel) +
                1u;
            if (fails >= 2u) {
                set_tunnel_active_state(false, true, reason);
            }
        };

        auto open_upstream = [&](RelayImpl::Session& sess) -> bool {
            std::string host;
            uint16_t port = 0;
            uint32_t fwmark = 0;
            std::string primary_ifname;
            std::string primary_ipv4;
            std::string primary_ipv6;
            {
                std::lock_guard<std::mutex> ul(upstream_cfg_mutex_);
                host = relay_vps_host_;
                port = relay_vps_port_;
                fwmark = relay_fwmark_;
                primary_ifname = relay_primary_ifname_;
                primary_ipv4 = relay_primary_ipv4_;
                primary_ipv6 = relay_primary_ipv6_;
            }
            if (host.empty() || port == 0u) {
                return false;
            }
            if (host.size() >= 2u && host.front() == '[' && host.back() == ']') {
                host = host.substr(1u, host.size() - 2u);
            }

            const std::string port_str =
                std::to_string(static_cast<unsigned int>(port));
            struct addrinfo hints{};
            hints.ai_family = AF_UNSPEC;
            hints.ai_socktype = SOCK_STREAM;
            struct addrinfo* ai_list = nullptr;
            if (::getaddrinfo(host.c_str(), port_str.c_str(), &hints,
                              &ai_list) != 0 ||
                ai_list == nullptr) {
                return false;
            }

            int ufd = -1;
            for (struct addrinfo* rp = ai_list; rp != nullptr; rp = rp->ai_next) {
                const int fd = ::socket(
                    rp->ai_family, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC,
                    IPPROTO_MPTCP);
                if (fd < 0) {
                    continue;
                }
                if (fwmark != 0u) {
                    if (::setsockopt(fd, SOL_SOCKET, SO_MARK, &fwmark,
                                     sizeof(fwmark)) < 0) {
                        const int me = errno;
                        if ((me == EPERM || me == EACCES) &&
                            opts_.allow_unpriv_fallback) {
                            if (!relay_->warned_so_mark.exchange(true) &&
                                logger_ != nullptr) {
                                logger_->warn(
                                    "mptcp",
                                    "Relay SO_MARK EPERM; binding MPTCP "
                                    "upstream socket to primary WAN interface "
                                    "and IP");
                            }
                            int bind_err = 0;
                            std::string bind_msg;
                            if (!bind_mptcp_socket_to_primary(
                                    fd, rp->ai_family, primary_ifname,
                                    primary_ipv4, primary_ipv6, bind_err,
                                    bind_msg)) {
                                ::close(fd);
                                continue;
                            }
                        } else {
                            ::close(fd);
                            continue;
                        }
                    }
                }
                const int rc = ::connect(fd, rp->ai_addr, rp->ai_addrlen);
                if (rc == 0 || errno == EINPROGRESS) {
                    ufd = fd;
                    sess.state =
                        (rc == 0)
                            ? (sess.use_socks5
                                   ? RelayImpl::Session::State::Socks5SendingGreeting
                                   : RelayImpl::Session::State::Relaying)
                            : RelayImpl::Session::State::Connecting;
                    break;
                }
                ::close(fd);
            }
            ::freeaddrinfo(ai_list);

            if (ufd < 0) {
                return false;
            }
            sess.upstream_fd = ufd;
            sess.handshake_deadline =
                std::chrono::steady_clock::now() +
                std::max(opts_.probe_timeout, std::chrono::milliseconds(2000));
            if (sess.state == RelayImpl::Session::State::Socks5SendingGreeting) {
                sess.hs_out = {0x05u, 0x01u, 0x00u};
                sess.hs_out_off = 0;
            } else if (sess.state == RelayImpl::Session::State::Relaying) {
                sess.counted_ok = true;
                consecutive_relay_failures_.store(0u, std::memory_order_release);
            }
            return true;
        };

        while (!relay_->stop_requested.load(std::memory_order_acquire)) {
            std::vector<struct pollfd> pfds;
            pfds.reserve(2u + relay_->sessions.size() * 2u);
            pfds.push_back(pollfd{relay_->wake_rd_fd, POLLIN, 0});
            pfds.push_back(pollfd{relay_->listen_fd, POLLIN, 0});

            struct SessIdx {
                std::size_t session_idx = 0;
                std::size_t client_pfd = std::numeric_limits<std::size_t>::max();
                std::size_t upstream_pfd =
                    std::numeric_limits<std::size_t>::max();
            };
            std::vector<SessIdx> idx_map(relay_->sessions.size());

            for (std::size_t i = 0; i < relay_->sessions.size(); ++i) {
                auto& s = relay_->sessions[i];
                idx_map[i].session_idx = i;
                short c_ev = 0;
                short u_ev = 0;
                switch (s.state) {
                    case RelayImpl::Session::State::Connecting:
                        u_ev = POLLOUT;
                        break;
                    case RelayImpl::Session::State::Socks5SendingGreeting:
                    case RelayImpl::Session::State::Socks5SendingConnect:
                        u_ev = POLLOUT;
                        break;
                    case RelayImpl::Session::State::Socks5ReadingGreeting:
                    case RelayImpl::Session::State::Socks5ReadingConnect:
                        u_ev = POLLIN;
                        break;
                    case RelayImpl::Session::State::Relaying:
                        if (!s.client_eof &&
                            s.c2u_buf.size() < RelayImpl::kMaxRelayBufBytes) {
                            c_ev |= POLLIN;
                        }
                        if (s.u2c_off < s.u2c_buf.size()) {
                            c_ev |= POLLOUT;
                        }
                        if (!s.upstream_eof &&
                            s.u2c_buf.size() < RelayImpl::kMaxRelayBufBytes) {
                            u_ev |= POLLIN;
                        }
                        if (s.c2u_off < s.c2u_buf.size()) {
                            u_ev |= POLLOUT;
                        }
                        break;
                }
                if (s.client_fd >= 0 && (c_ev != 0 || s.state == RelayImpl::Session::State::Relaying)) {
                    idx_map[i].client_pfd = pfds.size();
                    pfds.push_back(pollfd{s.client_fd, c_ev, 0});
                }
                if (s.upstream_fd >= 0) {
                    idx_map[i].upstream_pfd = pfds.size();
                    pfds.push_back(pollfd{s.upstream_fd, u_ev, 0});
                }
            }

            const int poll_timeout = relay_->sessions.empty() ? 1000 : 250;
            const int prc = ::poll(
                pfds.data(), static_cast<nfds_t>(pfds.size()), poll_timeout);
            if (prc < 0) {
                if (errno == EINTR) {
                    continue;
                }
                break;
            }
            if (relay_->stop_requested.load(std::memory_order_acquire)) {
                break;
            }

            if ((pfds[0].revents & POLLIN) != 0) {
                relay_->drain_wake();
            }

            // Accept incoming loopback connections.
            if ((pfds[1].revents & POLLIN) != 0) {
                while (!relay_->stop_requested.load(std::memory_order_acquire)) {
                    struct sockaddr_in peer_addr{};
                    socklen_t plen = sizeof(peer_addr);
                    const int cfd = ::accept4(
                        relay_->listen_fd,
                        reinterpret_cast<struct sockaddr*>(&peer_addr), &plen,
                        SOCK_NONBLOCK | SOCK_CLOEXEC);
                    if (cfd < 0) {
                        if (errno == EINTR) {
                            continue;
                        }
                        break;
                    }
                    int nodelay = 1;
                    (void)::setsockopt(cfd, IPPROTO_TCP, TCP_NODELAY, &nodelay,
                                       sizeof(nodelay));

                    const uint16_t peer_port = ntohs(peer_addr.sin_port);
                    auto redir = pop_redirect_for_port(peer_port);

                    RelayImpl::Session sess{};
                    sess.client_fd = cfd;
                    sess.use_socks5 =
                        socks5_supported_.load(std::memory_order_acquire);
                    if (redir.has_value()) {
                        sess.orig_ip = std::move(redir->orig_ip);
                        sess.orig_port = redir->orig_port;
                    } else if (sess.use_socks5) {
                        ::close(cfd);
                        continue;
                    }

                    if (!open_upstream(sess)) {
                        ::close(cfd);
                        record_upstream_failure(
                            "MPTCP relay upstream connect failed");
                        continue;
                    }
                    relay_->sessions.push_back(std::move(sess));
                }
            }

            const auto now = std::chrono::steady_clock::now();
            const std::size_t polled_count = idx_map.size();
            std::vector<RelayImpl::Session> kept;
            kept.reserve(relay_->sessions.size());

            for (std::size_t i = 0; i < polled_count; ++i) {
                auto& s = relay_->sessions[i];
                bool close_sess = false;
                bool handshake_failed = false;

                const short c_rev =
                    (idx_map[i].client_pfd < pfds.size())
                        ? pfds[idx_map[i].client_pfd].revents
                        : 0;
                const short u_rev =
                    (idx_map[i].upstream_pfd < pfds.size())
                        ? pfds[idx_map[i].upstream_pfd].revents
                        : 0;

                if ((u_rev & (POLLERR | POLLNVAL)) != 0) {
                    if (s.state != RelayImpl::Session::State::Relaying) {
                        handshake_failed = true;
                    }
                    close_sess = true;
                } else if ((c_rev & (POLLERR | POLLNVAL)) != 0) {
                    close_sess = true;
                }

                if (!close_sess &&
                    s.state != RelayImpl::Session::State::Relaying &&
                    now > s.handshake_deadline) {
                    handshake_failed = true;
                    close_sess = true;
                }

                if (!close_sess &&
                    s.state == RelayImpl::Session::State::Connecting &&
                    (u_rev & (POLLOUT | POLLHUP)) != 0) {
                    int so_err = 0;
                    socklen_t slen = sizeof(so_err);
                    if (::getsockopt(s.upstream_fd, SOL_SOCKET, SO_ERROR,
                                     &so_err, &slen) < 0 ||
                        so_err != 0) {
                        handshake_failed = true;
                        close_sess = true;
                    } else if (s.use_socks5) {
                        s.state =
                            RelayImpl::Session::State::Socks5SendingGreeting;
                        s.hs_out = {0x05u, 0x01u, 0x00u};
                        s.hs_out_off = 0;
                    } else {
                        s.state = RelayImpl::Session::State::Relaying;
                        s.counted_ok = true;
                        consecutive_relay_failures_.store(
                            0u, std::memory_order_release);
                    }
                }

                if (!close_sess &&
                    s.state ==
                        RelayImpl::Session::State::Socks5SendingGreeting) {
                    bool ferr = false;
                    flush_out_buf(s.upstream_fd, s.hs_out, s.hs_out_off, ferr);
                    if (ferr) {
                        handshake_failed = true;
                        close_sess = true;
                    } else if (s.hs_out.empty()) {
                        s.state =
                            RelayImpl::Session::State::Socks5ReadingGreeting;
                        s.hs_in.clear();
                    }
                }

                if (!close_sess &&
                    s.state ==
                        RelayImpl::Session::State::Socks5ReadingGreeting &&
                    (u_rev & (POLLIN | POLLHUP)) != 0) {
                    std::array<uint8_t, 16> tmp{};
                    const ssize_t n =
                        ::recv(s.upstream_fd, tmp.data(), tmp.size(), 0);
                    if (n > 0) {
                        s.hs_in.insert(s.hs_in.end(), tmp.begin(),
                                       tmp.begin() + n);
                        if (s.hs_in.size() >= 2u) {
                            if (s.hs_in[0] != 0x05u || s.hs_in[1] != 0x00u) {
                                handshake_failed = true;
                                close_sess = true;
                            } else {
                                s.hs_in.clear();
                                s.hs_out = build_socks5_connect_request(
                                    s.orig_ip, s.orig_port);
                                s.hs_out_off = 0;
                                s.state = RelayImpl::Session::State::
                                    Socks5SendingConnect;
                            }
                        }
                    } else if (n == 0 ||
                               (errno != EINTR && errno != EAGAIN &&
                                errno != EWOULDBLOCK)) {
                        handshake_failed = true;
                        close_sess = true;
                    }
                }

                if (!close_sess &&
                    s.state ==
                        RelayImpl::Session::State::Socks5SendingConnect) {
                    bool ferr = false;
                    flush_out_buf(s.upstream_fd, s.hs_out, s.hs_out_off, ferr);
                    if (ferr) {
                        handshake_failed = true;
                        close_sess = true;
                    } else if (s.hs_out.empty()) {
                        s.state =
                            RelayImpl::Session::State::Socks5ReadingConnect;
                        s.hs_in.clear();
                        s.hs_expected_len = 0;
                    }
                }

                if (!close_sess &&
                    s.state ==
                        RelayImpl::Session::State::Socks5ReadingConnect &&
                    (u_rev & (POLLIN | POLLHUP)) != 0) {
                    std::array<uint8_t, 512> tmp{};
                    const ssize_t n =
                        ::recv(s.upstream_fd, tmp.data(), tmp.size(), 0);
                    if (n > 0) {
                        s.hs_in.insert(s.hs_in.end(), tmp.begin(),
                                       tmp.begin() + n);
                        if (s.hs_in.size() >= 4u) {
                            if (s.hs_in[0] != 0x05u || s.hs_in[1] != 0x00u) {
                                handshake_failed = true;
                                close_sess = true;
                            } else if (s.hs_expected_len == 0u) {
                                const uint8_t atyp = s.hs_in[3];
                                if (atyp == 0x01u) {
                                    s.hs_expected_len = 10u;
                                } else if (atyp == 0x04u) {
                                    s.hs_expected_len = 22u;
                                } else if (atyp == 0x03u) {
                                    if (s.hs_in.size() >= 5u) {
                                        s.hs_expected_len =
                                            7u + static_cast<std::size_t>(
                                                     s.hs_in[4]);
                                    }
                                } else {
                                    handshake_failed = true;
                                    close_sess = true;
                                }
                            }
                        }
                        if (!close_sess && s.hs_expected_len > 0u &&
                            s.hs_in.size() >= s.hs_expected_len) {
                            if (s.hs_in.size() > s.hs_expected_len) {
                                s.u2c_buf.insert(
                                    s.u2c_buf.end(),
                                    s.hs_in.begin() +
                                        static_cast<std::ptrdiff_t>(
                                            s.hs_expected_len),
                                    s.hs_in.end());
                            }
                            s.hs_in.clear();
                            s.state = RelayImpl::Session::State::Relaying;
                            s.counted_ok = true;
                            consecutive_relay_failures_.store(
                                0u, std::memory_order_release);
                        }
                    } else if (n == 0 ||
                               (errno != EINTR && errno != EAGAIN &&
                                errno != EWOULDBLOCK)) {
                        handshake_failed = true;
                        close_sess = true;
                    }
                }

                if (!close_sess &&
                    s.state == RelayImpl::Session::State::Relaying) {
                    if ((c_rev & (POLLIN | POLLHUP)) != 0 && !s.client_eof &&
                        s.c2u_buf.size() < RelayImpl::kMaxRelayBufBytes) {
                        std::array<uint8_t, 16384> tmp{};
                        const std::size_t avail =
                            RelayImpl::kMaxRelayBufBytes - s.c2u_buf.size();
                        const ssize_t n = ::recv(
                            s.client_fd, tmp.data(),
                            std::min(tmp.size(), avail), 0);
                        if (n > 0) {
                            s.c2u_buf.insert(s.c2u_buf.end(), tmp.begin(),
                                             tmp.begin() + n);
                        } else if (n == 0) {
                            s.client_eof = true;
                        } else if (errno != EINTR && errno != EAGAIN &&
                                   errno != EWOULDBLOCK) {
                            close_sess = true;
                        }
                    }

                    if (!close_sess && (u_rev & (POLLIN | POLLHUP)) != 0 &&
                        !s.upstream_eof &&
                        s.u2c_buf.size() < RelayImpl::kMaxRelayBufBytes) {
                        std::array<uint8_t, 16384> tmp{};
                        const std::size_t avail =
                            RelayImpl::kMaxRelayBufBytes - s.u2c_buf.size();
                        const ssize_t n = ::recv(
                            s.upstream_fd, tmp.data(),
                            std::min(tmp.size(), avail), 0);
                        if (n > 0) {
                            s.u2c_buf.insert(s.u2c_buf.end(), tmp.begin(),
                                             tmp.begin() + n);
                        } else if (n == 0) {
                            s.upstream_eof = true;
                        } else if (errno != EINTR && errno != EAGAIN &&
                                   errno != EWOULDBLOCK) {
                            close_sess = true;
                        }
                    }

                    if (!close_sess && s.c2u_off < s.c2u_buf.size()) {
                        bool ferr = false;
                        flush_out_buf(s.upstream_fd, s.c2u_buf, s.c2u_off,
                                      ferr);
                        if (ferr) {
                            close_sess = true;
                        }
                    }

                    if (!close_sess && s.u2c_off < s.u2c_buf.size()) {
                        bool ferr = false;
                        flush_out_buf(s.client_fd, s.u2c_buf, s.u2c_off, ferr);
                        if (ferr) {
                            close_sess = true;
                        }
                    }

                    if (!close_sess && s.client_eof &&
                        s.c2u_off >= s.c2u_buf.size() && !s.upstream_shut_wr) {
                        (void)::shutdown(s.upstream_fd, SHUT_WR);
                        s.upstream_shut_wr = true;
                    }
                    if (!close_sess && s.upstream_eof &&
                        s.u2c_off >= s.u2c_buf.size() && !s.client_shut_wr) {
                        (void)::shutdown(s.client_fd, SHUT_WR);
                        s.client_shut_wr = true;
                    }

                    if (s.client_eof && s.upstream_eof &&
                        s.c2u_off >= s.c2u_buf.size() &&
                        s.u2c_off >= s.u2c_buf.size()) {
                        close_sess = true;
                    }
                }

                if (handshake_failed) {
                    record_upstream_failure(
                        "MPTCP upstream handshake/SOCKS5 failed");
                }

                if (close_sess) {
                    RelayImpl::close_session(s);
                } else {
                    kept.push_back(std::move(s));
                }
            }
            for (std::size_t i = polled_count; i < relay_->sessions.size();
                 ++i) {
                kept.push_back(std::move(relay_->sessions[i]));
            }
            relay_->sessions = std::move(kept);
        }

        for (auto& s : relay_->sessions) {
            RelayImpl::close_session(s);
        }
        relay_->sessions.clear();
    });

    return true;
}

void MptcpManager::stop_relay() {
    std::lock_guard<std::mutex> rl(relay_lifecycle_mutex_);
    relay_port_.store(0u, std::memory_order_release);
    if (!relay_) {
        return;
    }
    relay_->stop_requested.store(true, std::memory_order_release);
    relay_->wake();
    if (relay_->thread.joinable()) {
        relay_->thread.join();
    }
    RelayImpl::close_fd(relay_->listen_fd);
    RelayImpl::close_fd(relay_->wake_rd_fd);
    RelayImpl::close_fd(relay_->wake_wr_fd);
}

#else

bool MptcpManager::ensure_relay_started(const config::MptcpConfig& cfg) {
    (void)cfg;
    relay_port_.store(0u, std::memory_order_release);
    return false;
}

void MptcpManager::stop_relay() {
    relay_port_.store(0u, std::memory_order_release);
}

#endif

}  // namespace jumpup::mptcp
