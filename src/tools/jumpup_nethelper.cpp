#include "jumpup/common/types.hpp"
#include "jumpup/nethelper/protocol.hpp"
#include "jumpup/nethelper/server.hpp"
#include "jumpup/route/netlink_codec.hpp"
#include "jumpup/route/route_manager.hpp"
#include "jumpup/route/types.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <grp.h>
#include <iostream>
#include <libmnl/libmnl.h>
#include <limits>

// libmnl < 1.0.5 (e.g., Debian bookworm) omits MNL_SOCKET_DUMP_SIZE (32 KiB).
#ifndef MNL_SOCKET_DUMP_SIZE
#define MNL_SOCKET_DUMP_SIZE 32768
#endif
#include <linux/fib_rules.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <map>
#include <memory>
#include <net/if.h>
#include <optional>
#include <poll.h>
#include <set>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {

using namespace jumpup;

constexpr int kSdListenFdsStart = 3;
constexpr std::size_t kMaxStderrBytes = 65536u;

std::atomic<nethelper::NethelperServer*> g_active_server{nullptr};

void handle_termination_signal(int /*sig*/) noexcept {
    if (auto* srv = g_active_server.load(std::memory_order_acquire)) {
        srv->request_stop();
    }
}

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

bool parse_strict_u32(std::string_view s, uint32_t& out) noexcept {
    if (s.empty()) {
        return false;
    }
    for (const char ch : s) {
        if (ch < '0' || ch > '9') {
            return false;
        }
    }
    uint64_t val = 0;
    const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), val, 10);
    if (ec != std::errc{} || ptr != s.data() + s.size() ||
        val > std::numeric_limits<uint32_t>::max()) {
        return false;
    }
    out = static_cast<uint32_t>(val);
    return true;
}

bool is_valid_group_name(std::string_view s) noexcept {
    if (s.empty()) {
        return false;
    }
    for (const char ch : s) {
        const auto uch = static_cast<unsigned char>(ch);
        if (ch == '\0' || std::iscntrl(uch) != 0 || std::isspace(uch) != 0) {
            return false;
        }
    }
    return true;
}

bool system_group_exists(const std::string& group_name) noexcept {
    if (group_name.empty()) {
        return false;
    }
    std::vector<char> buf(4096);
    struct group grp{};
    struct group* res = nullptr;
    while (true) {
        const int rc = ::getgrnam_r(group_name.c_str(), &grp, buf.data(),
                                    buf.size(), &res);
        if (rc == 0) {
            return res != nullptr;
        }
        if (rc == ERANGE && buf.size() < 1024u * 1024u) {
            buf.resize(buf.size() * 2u);
            continue;
        }
        return false;
    }
}

bool detect_cap_net_admin() noexcept {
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
                    constexpr uint64_t kCapNetAdminBit = (uint64_t{1} << 12);
                    return (cap_eff & kCapNetAdminBit) != 0;
                }
                break;
            }
        }
    }
    return ::geteuid() == 0;
}

bool is_kernel_mptcp_enabled() noexcept {
    std::ifstream ifs("/proc/sys/net/mptcp/enabled");
    if (!ifs.is_open()) {
        return false;
    }
    std::string val;
    if (!std::getline(ifs, val)) {
        return false;
    }
    return trim_ascii(val) == "1";
}

bool is_benign_mptcp_flush_errno(int err_no) noexcept {
    return err_no == EIO || err_no == EAFNOSUPPORT ||
           err_no == EOPNOTSUPP || err_no == ENOENT;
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

common::Result<std::vector<route::RuleSpec>> netlink_list_rules(int family,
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

    if (mnl_socket_sendto(nl.get(), req.value().data(), req.value().size()) < 0) {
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
        const int cb_ret = mnl_cb_run(rx_buf.data(), static_cast<size_t>(ret),
                                      s, portid, rule_dump_cb, &ctx);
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

    if (mnl_socket_sendto(nl.get(), msg.value().data(), msg.value().size()) < 0) {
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

struct ExecResult {
    int exit_code = -1;
    std::string stderr_text{};
};

common::Result<ExecResult> exec_ip_no_shell(
    const std::vector<std::string>& args,
    std::chrono::milliseconds timeout = std::chrono::milliseconds(5000)) {
    if (args.empty() || args[0].empty()) {
        return common::Result<ExecResult>::err(EINVAL, "empty command args");
    }

    int err_pipe[2]{-1, -1};
    if (::pipe2(err_pipe, O_CLOEXEC) != 0) {
        return common::Result<ExecResult>::err(
            common::Error::from_errno(errno, "pipe2(stderr)"));
    }

    std::vector<std::string> storage = args;
    std::vector<char*> c_args;
    c_args.reserve(storage.size() + 1u);
    for (auto& s : storage) {
        c_args.push_back(s.data());
    }
    c_args.push_back(nullptr);

    const pid_t pid = ::fork();
    if (pid < 0) {
        const int saved = errno;
        ::close(err_pipe[0]);
        ::close(err_pipe[1]);
        return common::Result<ExecResult>::err(
            common::Error::from_errno(saved, "fork"));
    }

    if (pid == 0) {
        ::close(err_pipe[0]);
        const int devnull_in = ::open("/dev/null", O_RDONLY);
        if (devnull_in >= 0) {
            (void)::dup2(devnull_in, STDIN_FILENO);
            if (devnull_in > STDERR_FILENO) {
                ::close(devnull_in);
            }
        }
        const int devnull_out = ::open("/dev/null", O_WRONLY);
        if (devnull_out >= 0) {
            (void)::dup2(devnull_out, STDOUT_FILENO);
            if (devnull_out > STDERR_FILENO) {
                ::close(devnull_out);
            }
        }
        if (err_pipe[1] != STDERR_FILENO) {
            (void)::dup2(err_pipe[1], STDERR_FILENO);
            ::close(err_pipe[1]);
        } else {
            (void)::fcntl(STDERR_FILENO, F_SETFD, 0);
        }
        ::execvp(c_args[0], c_args.data());
        const int err = errno;
        ::_exit(err == ENOENT ? 127 : 126);
    }

    ::close(err_pipe[1]);
    const int fl = ::fcntl(err_pipe[0], F_GETFL, 0);
    if (fl >= 0) {
        (void)::fcntl(err_pipe[0], F_SETFL, fl | O_NONBLOCK);
    }

    ExecResult out{};
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    char buf[1024]{};
    bool err_open = true;
    while (err_open) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            ::close(err_pipe[0]);
            (void)::kill(pid, SIGKILL);
            int st = 0;
            while (::waitpid(pid, &st, 0) < 0 && errno == EINTR) {
            }
            return common::Result<ExecResult>::err(
                ETIMEDOUT, "command timed out: " + args[0]);
        }
        const auto rem_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now)
                .count();
        struct pollfd pfd{err_pipe[0], POLLIN, 0};
        const int prc =
            ::poll(&pfd, 1, static_cast<int>(std::clamp<long long>(rem_ms, 1, 60000)));
        if (prc < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (prc == 0) {
            continue;
        }
        while (true) {
            const ssize_t n = ::read(err_pipe[0], buf, sizeof(buf));
            if (n > 0) {
                if (out.stderr_text.size() < kMaxStderrBytes) {
                    const std::size_t keep = std::min<std::size_t>(
                        static_cast<std::size_t>(n),
                        kMaxStderrBytes - out.stderr_text.size());
                    out.stderr_text.append(buf, keep);
                }
                continue;
            }
            if (n == 0) {
                err_open = false;
                break;
            }
            if (errno == EINTR) {
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                break;
            }
            err_open = false;
            break;
        }
    }
    ::close(err_pipe[0]);

    int status = 0;
    while (::waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            return common::Result<ExecResult>::err(
                common::Error::from_errno(errno, "waitpid"));
        }
    }
    if (WIFEXITED(status)) {
        out.exit_code = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        out.exit_code = 128 + WTERMSIG(status);
    }
    return common::Result<ExecResult>::ok(std::move(out));
}

platform::WanRouteStatus map_route_status(
    const route::InterfaceRouteStatus& src) {
    platform::WanRouteStatus out{};
    out.native_id = src.ifname;
    out.ifindex = src.ifindex > 0 ? static_cast<uint32_t>(src.ifindex) : 0u;
    out.active = true;
    out.link_up = src.link_up;
    out.fwmark = src.fwmark;
    out.table_id = src.table_id;
    out.rp_filter = src.rp_filter;
    out.ipv4_rules = src.ipv4_rules;
    out.ipv6_rules = src.ipv6_rules;
    out.ipv4_routes = src.ipv4_routes;
    out.ipv6_routes = src.ipv6_routes;
    return out;
}

class LinuxNethelperBackend final : public nethelper::INethelperBackend {
public:
    explicit LinuxNethelperBackend(std::unique_ptr<route::RouteManager> mgr)
        : route_mgr_(std::move(mgr)),
          cap_net_admin_(detect_cap_net_admin()) {}

    bool has_cap_net_admin() const noexcept override { return cap_net_admin_; }

    common::Result<nethelper::ApplyWanRouteResult> apply_wan_route(
        const platform::WanRouteSpec& spec) override {
        if (!route_mgr_) {
            return common::Result<nethelper::ApplyWanRouteResult>::err(
                EINVAL, "RouteManager is null");
        }
        route::WanRouteConfig cfg{};
        cfg.ifname = spec.native_id;
        cfg.table_id = spec.table_id;
        cfg.fwmark = spec.fwmark;
        cfg.priority = spec.priority;
        cfg.uid = spec.uid;
        cfg.preserve_fwmarks = spec.preserve_fwmarks;

        if (spec.ipv4_cidr.has_value()) {
            const std::string cidr_text =
                spec.ipv4_cidr->address + "/" +
                std::to_string(spec.ipv4_cidr->prefix_len);
            const auto parsed = route::parse_cidr(cidr_text, AF_INET);
            if (!parsed) {
                return common::Result<nethelper::ApplyWanRouteResult>::err(
                    parsed.error());
            }
            cfg.ipv4_cidr = parsed.value();
        }
        if (spec.gateway_v4.has_value()) {
            const auto parsed = route::parse_ip(*spec.gateway_v4, AF_INET);
            if (!parsed) {
                return common::Result<nethelper::ApplyWanRouteResult>::err(
                    parsed.error());
            }
            cfg.ipv4_gateway = parsed.value();
        }
        if (spec.ipv6_cidr.has_value()) {
            const std::string cidr_text =
                spec.ipv6_cidr->address + "/" +
                std::to_string(spec.ipv6_cidr->prefix_len);
            const auto parsed = route::parse_cidr(cidr_text, AF_INET6);
            if (!parsed) {
                return common::Result<nethelper::ApplyWanRouteResult>::err(
                    parsed.error());
            }
            cfg.ipv6_cidr = parsed.value();
        }
        if (spec.gateway_v6.has_value()) {
            const auto parsed = route::parse_ip(*spec.gateway_v6, AF_INET6);
            if (!parsed) {
                return common::Result<nethelper::ApplyWanRouteResult>::err(
                    parsed.error());
            }
            cfg.ipv6_gateway = parsed.value();
        }

        nethelper::ApplyWanRouteResult out{};
        const auto res = route_mgr_->up(cfg, &out.warnings);
        if (!res) {
            return common::Result<nethelper::ApplyWanRouteResult>::err(
                res.error());
        }
        out.route_status = map_route_status(res.value());
        return common::Result<nethelper::ApplyWanRouteResult>::ok(
            std::move(out));
    }

    common::Result<void> remove_wan_route(
        const nethelper::RemoveWanRouteRequest& req) override {
        if (!route_mgr_) {
            return common::Result<void>::err(EINVAL, "RouteManager is null");
        }
        std::string ifname = req.ifname;
        if (ifname.empty() && req.ifindex > 0u) {
            char buf[IF_NAMESIZE]{};
            if (::if_indextoname(req.ifindex, buf) == nullptr) {
                return common::Result<void>::err(
                    ENODEV, "if_indextoname failed for ifindex");
            }
            ifname = buf;
        }
        return route_mgr_->disable(ifname);
    }

    common::Result<route::AntileakPolicy> sync_antileak(
        const platform::AntileakPolicy& policy) override {
        if (!route_mgr_) {
            return common::Result<route::AntileakPolicy>::err(
                EINVAL, "RouteManager is null");
        }
        route::SyncAntileakRequest req{};
        req.uid = policy.uid;
        req.strict_unmarked = policy.strict_unmarked;
        req.block_dns_leaks = policy.block_dns_leaks;
        req.allow_ifaces.reserve(policy.allowed_wans.size());
        for (const auto& w : policy.allowed_wans) {
            req.allow_ifaces.push_back(w.native_id);
        }
        req.deny_ifaces = policy.denied_native_ids;
        req.extra_bindings.reserve(policy.extra_bindings.size());
        for (const auto& eb : policy.extra_bindings) {
            req.extra_bindings.push_back(
                route::AllowedBinding{eb.fwmark, eb.native_id});
        }
        return route_mgr_->sync_antileak(req);
    }

    common::Result<void> teardown() override {
        common::Result<void> first_err = common::Result<void>::ok();

        if (route_mgr_) {
            const auto r = route_mgr_->teardown();
            if (!r && first_err) {
                first_err = r;
            }
        }

        if (mptcp_endpoints_dirty_) {
            const auto r = mptcp_flush_endpoints();
            if (!r && first_err) {
                first_err = r;
            }
        }

        const auto rules_copy = active_mptcp_rules_;
        for (const auto& rule : rules_copy) {
            const auto r = mptcp_remove_fwmark_rule(rule);
            if (!r && first_err) {
                first_err = r;
            }
        }
        active_mptcp_rules_.clear();
        return first_err;
    }

    common::Result<route::RouteSystemStatus> status() override {
        if (!route_mgr_) {
            return common::Result<route::RouteSystemStatus>::err(
                EINVAL, "RouteManager is null");
        }
        return route_mgr_->status();
    }

    common::Result<void> mptcp_sync_fwmark_rule(
        const nethelper::MptcpFwmarkRuleSpec& spec) override {
        std::array<int, 2> families{};
        std::size_t n_fam = 0;
        if (spec.ipv4) {
            families[n_fam++] = AF_INET;
        }
        if (spec.ipv6) {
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
                    !r.fwmark.has_value() || *r.fwmark != spec.fwmark) {
                    continue;
                }
                const uint32_t mask = r.fwmask.value_or(common::kMarkMask);
                if (!exact_found && r.table_id == spec.table_id &&
                    r.priority == spec.priority && mask == common::kMarkMask &&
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
                desired.table_id = spec.table_id;
                desired.action = FR_ACT_TO_TBL;
                desired.protocol = common::kJumpUpRouteProto;
                desired.priority = spec.priority;
                desired.fwmark = spec.fwmark;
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

        const auto it = std::find_if(
            active_mptcp_rules_.begin(), active_mptcp_rules_.end(),
            [&](const nethelper::MptcpRemoveFwmarkRuleSpec& x) {
                return x.fwmark == spec.fwmark && x.priority == spec.priority;
            });
        if (it == active_mptcp_rules_.end()) {
            active_mptcp_rules_.push_back(nethelper::MptcpRemoveFwmarkRuleSpec{
                spec.fwmark, spec.priority});
        }
        return common::Result<void>::ok();
    }

    common::Result<void> mptcp_remove_fwmark_rule(
        const nethelper::MptcpRemoveFwmarkRuleSpec& spec) override {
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
                    !r.fwmark.has_value() || *r.fwmark != spec.fwmark) {
                    continue;
                }
                auto del_res = netlink_send_rule(
                    RTM_DELRULE, NLM_F_REQUEST | NLM_F_ACK, r, seq_);
                if (!del_res && del_res.error().err_no != ENOENT) {
                    return del_res;
                }
            }
        }

        std::erase_if(active_mptcp_rules_,
                      [&](const nethelper::MptcpRemoveFwmarkRuleSpec& x) {
                          return x.fwmark == spec.fwmark;
                      });
        return common::Result<void>::ok();
    }

    common::Result<void> mptcp_sync_endpoints(
        const nethelper::MptcpEndpointSyncSpec& spec) override {
        const std::string lim_str =
            std::to_string(static_cast<unsigned int>(spec.max_subflows));
        const auto lim_res = exec_ip_no_shell(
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
            exec_ip_no_shell({"ip", "mptcp", "endpoint", "flush"});
        if (!flush_res) {
            return common::Result<void>::err(flush_res.error());
        }
        if (flush_res.value().exit_code != 0) {
            return common::Result<void>::err(
                EIO, "ip mptcp endpoint flush failed: " +
                         trim_ascii(flush_res.value().stderr_text));
        }

        mptcp_endpoints_dirty_ = true;
        for (const auto& ep : spec.endpoints) {
            std::vector<std::string> args = {
                "ip", "mptcp", "endpoint", "add", ep.ip, "dev", ep.ifname};
            if (ep.id > 0u) {
                args.emplace_back("id");
                args.push_back(
                    std::to_string(static_cast<unsigned int>(ep.id)));
            }
            args.emplace_back("subflow");
            const auto add_res = exec_ip_no_shell(args);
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

    common::Result<void> mptcp_flush_endpoints() override {
        const auto res = exec_ip_no_shell({"ip", "mptcp", "endpoint", "flush"});
        if (!res) {
            return common::Result<void>::err(res.error());
        }
        if (res.value().exit_code != 0) {
            return common::Result<void>::err(
                EIO, "ip mptcp endpoint flush failed: " +
                         trim_ascii(res.value().stderr_text));
        }
        mptcp_endpoints_dirty_ = false;
        return common::Result<void>::ok();
    }

    bool has_stale_mptcp_fwmark_rules() {
        struct TableRuleSummary {
            std::set<uint32_t> fwmarks{};
            bool has_src = false;
            bool has_high_prio_fwmark = false;
        };
        std::map<std::pair<int, common::RouteTableId>, TableRuleSummary> tables;

        for (const int family : {AF_INET, AF_INET6}) {
            auto rules_res = netlink_list_rules(family, seq_);
            if (!rules_res) {
                if (family == AF_INET6 &&
                    rules_res.error().err_no == EAFNOSUPPORT) {
                    continue;
                }
                std::cerr << "jumpup-nethelper: warning: failed to inspect "
                             "netlink rules during startup recovery ("
                          << rules_res.error().err_no
                          << "): " << rules_res.error().message << "\n";
                return false;
            }
            for (const auto& r : rules_res.value()) {
                if (r.protocol != common::kJumpUpRouteProto) {
                    continue;
                }
                auto& summary = tables[{family, r.table_id}];
                if (r.src.has_value()) {
                    summary.has_src = true;
                }
                if (r.fwmark.has_value()) {
                    summary.fwmarks.insert(*r.fwmark);
                    if (r.priority.has_value() &&
                        *r.priority >= common::kSrcRulePrioBase) {
                        summary.has_high_prio_fwmark = true;
                    }
                }
            }
        }

        for (const auto& [key, summary] : tables) {
            (void)key;
            if (summary.fwmarks.empty()) {
                continue;
            }
            if (summary.has_high_prio_fwmark || summary.fwmarks.size() > 1u) {
                return true;
            }
            if (!summary.has_src && summary.fwmarks.count(0x2000u) != 0u) {
                return true;
            }
        }
        return false;
    }

private:
    std::unique_ptr<route::RouteManager> route_mgr_;
    bool cap_net_admin_ = false;
    uint32_t seq_ = 1;
    bool mptcp_endpoints_dirty_ = false;
    std::vector<nethelper::MptcpRemoveFwmarkRuleSpec> active_mptcp_rules_{};
};

void recover_stale_state_on_startup(LinuxNethelperBackend& backend) {
    if (!backend.has_cap_net_admin()) {
        std::cerr << "jumpup-nethelper: Skipping startup crash-recovery "
                     "cleanup (CAP_NET_ADMIN not held)\n";
        return;
    }

    const bool stale_mptcp_rules = backend.has_stale_mptcp_fwmark_rules();
    const bool mptcp_enabled = is_kernel_mptcp_enabled();

    bool ok = true;
    const auto td_res = backend.teardown();
    if (!td_res) {
        ok = false;
        std::cerr << "jumpup-nethelper: warning: startup crash-recovery "
                     "teardown partial failure ("
                  << td_res.error().err_no << "): " << td_res.error().message
                  << "\n";
    }

    if (stale_mptcp_rules && mptcp_enabled) {
        const auto flush_res = backend.mptcp_flush_endpoints();
        if (!flush_res) {
            if (is_benign_mptcp_flush_errno(flush_res.error().err_no)) {
                std::cerr << "jumpup-nethelper: warning: startup MPTCP "
                             "endpoint flush non-fatal ("
                          << flush_res.error().err_no
                          << "): " << flush_res.error().message << "\n";
            } else {
                ok = false;
                std::cerr << "jumpup-nethelper: warning: startup MPTCP "
                             "endpoint flush failed ("
                          << flush_res.error().err_no
                          << "): " << flush_res.error().message << "\n";
            }
        }
    }

    if (ok) {
        std::cerr << "jumpup-nethelper: Startup crash-recovery cleanup "
                     "completed\n";
    }
}

void print_help(std::string_view prog) {
    std::cout << "Usage: " << prog << " [OPTIONS]\n\n"
              << "Privileged networking helper for JumpUp.\n\n"
              << "Options:\n"
              << "  --socket <path>       Listen on AF_UNIX socket (default: "
              << nethelper::kDefaultSocketPath << ")\n"
              << "  --systemd             Use systemd socket activation (LISTEN_PID/LISTEN_FDS)\n"
              << "  --stdio               Serve single NDJSON session over stdin/stdout\n"
              << "  --idle-exit-sec <N>   Exit cleanly after N seconds idle (default: 30 with --systemd, 0 otherwise)\n"
              << "  --allow-uid <uid>     Allow specific UID to connect\n"
              << "  --allow-group <name>  Allow members of POSIX group on socket (default: "
              << nethelper::kDefaultSocketGroup << ")\n"
              << "  -v, --version         Print version and exit\n"
              << "  -h, --help            Print this help and exit\n";
}

common::Result<int> adopt_systemd_listen_fd() {
    const char* pid_env = std::getenv("LISTEN_PID");
    const char* fds_env = std::getenv("LISTEN_FDS");
    if (pid_env == nullptr || fds_env == nullptr) {
        return common::Result<int>::err(
            EINVAL,
            "--systemd requires LISTEN_PID and LISTEN_FDS environment variables");
    }

    uint32_t env_pid = 0;
    if (!parse_strict_u32(pid_env, env_pid) ||
        static_cast<pid_t>(env_pid) != ::getpid()) {
        return common::Result<int>::err(
            EINVAL, "LISTEN_PID does not match current process PID");
    }

    uint32_t num_fds = 0;
    if (!parse_strict_u32(fds_env, num_fds) || num_fds < 1u) {
        return common::Result<int>::err(
            EINVAL, "LISTEN_FDS must be >= 1");
    }

    ::unsetenv("LISTEN_PID");
    ::unsetenv("LISTEN_FDS");
    ::unsetenv("LISTEN_FDNAMES");
    return common::Result<int>::ok(kSdListenFdsStart);
}

common::Result<uint32_t> resolve_stdio_peer_uid() {
    if (::geteuid() == 0) {
        const char* pkexec_uid = std::getenv("PKEXEC_UID");
        if (pkexec_uid != nullptr && pkexec_uid[0] != '\0') {
            uint32_t parsed = 0;
            if (!parse_strict_u32(pkexec_uid, parsed)) {
                return common::Result<uint32_t>::err(
                    EINVAL, "invalid PKEXEC_UID environment value");
            }
            return common::Result<uint32_t>::ok(parsed);
        }
    }
    return common::Result<uint32_t>::ok(static_cast<uint32_t>(::getuid()));
}

}  // namespace

int main(int argc, char** argv) {
    std::signal(SIGPIPE, SIG_IGN);

    nethelper::NethelperServerOptions opts{};
    bool saw_mode_socket = false;
    bool saw_mode_systemd = false;
    bool saw_mode_stdio = false;
    std::optional<uint32_t> explicit_idle_exit_sec{};

    const std::string_view prog =
        (argc > 0 && argv != nullptr && argv[0] != nullptr && argv[0][0] != '\0')
            ? std::string_view(argv[0])
            : std::string_view("jumpup-nethelper");

    for (int i = 1; i < argc; ++i) {
        if (argv[i] == nullptr) {
            std::cerr << "jumpup-nethelper: null argument\n";
            return 2;
        }
        const std::string_view arg(argv[i]);
        if (arg == "-h" || arg == "--help") {
            print_help(prog);
            return 0;
        }
        if (arg == "-v" || arg == "--version") {
            std::cout << "jumpup-nethelper 1.0.0\n";
            return 0;
        }
        if (arg == "--systemd") {
            saw_mode_systemd = true;
            opts.mode = nethelper::NethelperServerOptions::Mode::AdoptedSocket;
            opts.unlink_socket_on_exit = false;
            continue;
        }
        if (arg == "--stdio") {
            saw_mode_stdio = true;
            opts.mode = nethelper::NethelperServerOptions::Mode::Stdio;
            opts.unlink_socket_on_exit = false;
            continue;
        }
        if (arg == "--socket") {
            if (i + 1 >= argc || argv[i + 1] == nullptr ||
                argv[i + 1][0] == '\0') {
                std::cerr << "jumpup-nethelper: --socket requires a path\n";
                return 2;
            }
            saw_mode_socket = true;
            opts.mode = nethelper::NethelperServerOptions::Mode::UnixSocket;
            opts.socket_path = argv[++i];
            continue;
        }
        if (arg == "--idle-exit-sec") {
            if (i + 1 >= argc || argv[i + 1] == nullptr) {
                std::cerr << "jumpup-nethelper: --idle-exit-sec requires an integer\n";
                return 2;
            }
            uint32_t val = 0;
            if (!parse_strict_u32(argv[++i], val)) {
                std::cerr << "jumpup-nethelper: invalid --idle-exit-sec value\n";
                return 2;
            }
            explicit_idle_exit_sec = val;
            continue;
        }
        if (arg == "--allow-uid") {
            if (i + 1 >= argc || argv[i + 1] == nullptr) {
                std::cerr << "jumpup-nethelper: --allow-uid requires a UID\n";
                return 2;
            }
            uint32_t uid = 0;
            if (!parse_strict_u32(argv[++i], uid)) {
                std::cerr << "jumpup-nethelper: invalid --allow-uid value\n";
                return 2;
            }
            opts.allowed_uids.push_back(uid);
            continue;
        }
        if (arg == "--allow-group") {
            if (i + 1 >= argc || argv[i + 1] == nullptr) {
                std::cerr
                    << "jumpup-nethelper: --allow-group requires a group name\n";
                return 2;
            }
            const std::string_view gname(argv[++i]);
            if (!is_valid_group_name(gname)) {
                std::cerr
                    << "jumpup-nethelper: invalid --allow-group value\n";
                return 2;
            }
            opts.allowed_group = std::string(gname);
            opts.require_socket_group_chown = true;
            continue;
        }
        std::cerr << "jumpup-nethelper: unknown option '" << arg << "'\n";
        return 2;
    }

    const int mode_count = (saw_mode_socket ? 1 : 0) +
                           (saw_mode_systemd ? 1 : 0) +
                           (saw_mode_stdio ? 1 : 0);
    if (mode_count > 1) {
        std::cerr << "jumpup-nethelper: --socket, --systemd, and --stdio are mutually exclusive\n";
        return 2;
    }

    if (explicit_idle_exit_sec.has_value()) {
        opts.idle_exit_sec = *explicit_idle_exit_sec;
    } else if (saw_mode_systemd) {
        opts.idle_exit_sec = 30u;
    }

    if (opts.mode == nethelper::NethelperServerOptions::Mode::AdoptedSocket) {
        const auto fd_res = adopt_systemd_listen_fd();
        if (!fd_res) {
            std::cerr << "jumpup-nethelper: " << fd_res.error().message
                      << "\n";
            return 1;
        }
        opts.adopted_listen_fd = fd_res.value();
    } else if (opts.mode == nethelper::NethelperServerOptions::Mode::Stdio) {
        const auto uid_res = resolve_stdio_peer_uid();
        if (!uid_res) {
            std::cerr << "jumpup-nethelper: " << uid_res.error().message
                      << "\n";
            return 1;
        }
        opts.stdio_peer_uid = uid_res.value();

        const int proto_in = ::fcntl(STDIN_FILENO, F_DUPFD_CLOEXEC, 3);
        const int proto_out = ::fcntl(STDOUT_FILENO, F_DUPFD_CLOEXEC, 3);
        if (proto_in < 0 || proto_out < 0) {
            std::cerr << "jumpup-nethelper: failed to duplicate stdio FDs\n";
            if (proto_in >= 0) ::close(proto_in);
            if (proto_out >= 0) ::close(proto_out);
            return 1;
        }

        const int devnull_r = ::open("/dev/null", O_RDONLY);
        const int devnull_w = ::open("/dev/null", O_WRONLY);
        if (devnull_r >= 0) {
            (void)::dup2(devnull_r, STDIN_FILENO);
            if (devnull_r > STDERR_FILENO) {
                ::close(devnull_r);
            }
        }
        if (devnull_w >= 0) {
            (void)::dup2(devnull_w, STDOUT_FILENO);
            if (devnull_w > STDERR_FILENO) {
                ::close(devnull_w);
            }
        }
        opts.stdio_read_fd = proto_in;
        opts.stdio_write_fd = proto_out;
    }

    auto mgr_res = route::RouteManager::create_linux();
    if (!mgr_res) {
        std::cerr << "jumpup-nethelper: RouteManager::create_linux failed: "
                  << mgr_res.error().message << "\n";
        return 1;
    }

    if (opts.mode == nethelper::NethelperServerOptions::Mode::UnixSocket &&
        !opts.require_socket_group_chown && !opts.allowed_group.empty() &&
        ::geteuid() == 0 && !system_group_exists(opts.allowed_group)) {
        std::cerr << "jumpup-nethelper: warning: group '" << opts.allowed_group
                  << "' does not exist; socket will remain restricted to root "
                     "(mode 0600)\n";
    }

    auto backend =
        std::make_shared<LinuxNethelperBackend>(std::move(mgr_res.value()));
    nethelper::NethelperServer server(backend, opts);

    const auto prep_res = server.prepare();
    if (!prep_res) {
        std::cerr << "jumpup-nethelper: failed to initialize server ("
                  << prep_res.error().err_no << "): "
                  << prep_res.error().message << "\n";
        return 1;
    }

    recover_stale_state_on_startup(*backend);

    g_active_server.store(&server, std::memory_order_release);
    struct sigaction sa{};
    sa.sa_handler = handle_termination_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    (void)::sigaction(SIGINT, &sa, nullptr);
    (void)::sigaction(SIGTERM, &sa, nullptr);

    const int rc = server.run();
    g_active_server.store(nullptr, std::memory_order_release);
    return rc;
}
