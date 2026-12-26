#ifdef __APPLE__

#include "mac_common.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <cerrno>
#include <charconv>
#include <cstdlib>
#include <crt_externs.h>
#include <fcntl.h>
#include <net/if.h>
#include <set>
#include <spawn.h>
#include <sstream>
#include <sys/wait.h>
#include <unistd.h>

namespace jumpup::platform::detail::mac {

namespace {

constexpr const char* kPfctlPath = "/sbin/pfctl";
constexpr const char* kPfAnchorName = "com.apple/jumpup_antileak";

std::string parse_pf_token(std::string_view output) {
    // pfctl -E outputs e.g. "Token : 1234567890123456789"
    const std::size_t pos = output.find("Token");
    if (pos == std::string_view::npos) {
        return {};
    }
    const std::size_t colon = output.find(':', pos);
    if (colon == std::string_view::npos) {
        return {};
    }
    std::string_view rest = output.substr(colon + 1);
    while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t')) {
        rest.remove_prefix(1);
    }
    std::size_t end = 0;
    while (end < rest.size() && rest[end] >= '0' && rest[end] <= '9') {
        ++end;
    }
    return std::string(rest.substr(0, end));
}

std::optional<uint32_t> parse_positive_uid_env(const char* name) noexcept {
    const char* raw = std::getenv(name);
    if (raw == nullptr || raw[0] == '\0') {
        return std::nullopt;
    }
    const std::string_view sv(raw);
    for (const char ch : sv) {
        if (ch < '0' || ch > '9') {
            return std::nullopt;
        }
    }
    uint32_t val = 0;
    const auto [ptr, ec] =
        std::from_chars(sv.data(), sv.data() + sv.size(), val, 10);
    if (ec != std::errc{} || ptr != sv.data() + sv.size() || val == 0u) {
        return std::nullopt;
    }
    return val;
}

}  // namespace

bool is_valid_ip_literal(std::string_view text) noexcept {
    if (text.empty() || text.size() > INET6_ADDRSTRLEN) {
        return false;
    }
    const std::string str(text);
    struct in_addr a4 {};
    struct in6_addr a6 {};
    return (::inet_pton(AF_INET, str.c_str(), &a4) == 1) ||
           (::inet_pton(AF_INET6, str.c_str(), &a6) == 1);
}

common::Result<PfExecResult> run_pfctl(const std::vector<std::string>& args,
                                       std::string_view stdin_data) {
    int in_pipe[2]{-1, -1};
    int out_pipe[2]{-1, -1};
    int err_pipe[2]{-1, -1};

    auto close_pair = [](int p[2]) {
        if (p[0] >= 0) {
            ::close(p[0]);
            p[0] = -1;
        }
        if (p[1] >= 0) {
            ::close(p[1]);
            p[1] = -1;
        }
    };

    if (::pipe(in_pipe) != 0 || ::pipe(out_pipe) != 0 ||
        ::pipe(err_pipe) != 0) {
        const int err = errno;
        close_pair(in_pipe);
        close_pair(out_pipe);
        close_pair(err_pipe);
        return common::Result<PfExecResult>::err(
            common::Error::from_errno(err, "pipe(pfctl)"));
    }

    posix_spawn_file_actions_t actions;
    ::posix_spawn_file_actions_init(&actions);
    ::posix_spawn_file_actions_adddup2(&actions, in_pipe[0], STDIN_FILENO);
    ::posix_spawn_file_actions_adddup2(&actions, out_pipe[1], STDOUT_FILENO);
    ::posix_spawn_file_actions_adddup2(&actions, err_pipe[1], STDERR_FILENO);
    ::posix_spawn_file_actions_addclose(&actions, in_pipe[0]);
    ::posix_spawn_file_actions_addclose(&actions, in_pipe[1]);
    ::posix_spawn_file_actions_addclose(&actions, out_pipe[0]);
    ::posix_spawn_file_actions_addclose(&actions, out_pipe[1]);
    ::posix_spawn_file_actions_addclose(&actions, err_pipe[0]);
    ::posix_spawn_file_actions_addclose(&actions, err_pipe[1]);

    std::vector<std::string> argv_storage;
    argv_storage.reserve(args.size() + 1u);
    argv_storage.push_back(kPfctlPath);
    for (const auto& a : args) {
        argv_storage.push_back(a);
    }
    std::vector<char*> argv_ptrs;
    argv_ptrs.reserve(argv_storage.size() + 1u);
    for (auto& s : argv_storage) {
        argv_ptrs.push_back(s.data());
    }
    argv_ptrs.push_back(nullptr);

    pid_t pid = -1;
    char** envp = *::_NSGetEnviron();
    const int spawn_rc = ::posix_spawn(&pid, kPfctlPath, &actions, nullptr,
                                       argv_ptrs.data(), envp);
    ::posix_spawn_file_actions_destroy(&actions);

    ::close(in_pipe[0]);
    ::close(out_pipe[1]);
    ::close(err_pipe[1]);

    if (spawn_rc != 0) {
        ::close(in_pipe[1]);
        ::close(out_pipe[0]);
        ::close(err_pipe[0]);
        return common::Result<PfExecResult>::err(
            common::Error::from_errno(spawn_rc, "posix_spawn(/sbin/pfctl)"));
    }

    std::size_t written = 0;
    while (written < stdin_data.size()) {
        const ssize_t n = ::write(in_pipe[1], stdin_data.data() + written,
                                  stdin_data.size() - written);
        if (n > 0) {
            written += static_cast<std::size_t>(n);
            continue;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        break;
    }
    ::close(in_pipe[1]);

    auto read_all = [](int fd) {
        std::string out;
        char buf[1024]{};
        while (true) {
            const ssize_t n = ::read(fd, buf, sizeof(buf));
            if (n > 0) {
                out.append(buf, static_cast<std::size_t>(n));
                continue;
            }
            if (n < 0 && errno == EINTR) {
                continue;
            }
            break;
        }
        ::close(fd);
        return out;
    };

    PfExecResult res{};
    res.stdout_text = read_all(out_pipe[0]);
    res.stderr_text = read_all(err_pipe[0]);

    int status = 0;
    while (::waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            return common::Result<PfExecResult>::err(
                common::Error::from_errno(errno, "waitpid(pfctl)"));
        }
    }
    res.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    return common::Result<PfExecResult>::ok(std::move(res));
}

std::shared_ptr<MacPfAnchorManager> MacPfAnchorManager::shared() {
    static auto instance = std::make_shared<MacPfAnchorManager>();
    return instance;
}

common::Result<void> MacPfAnchorManager::ensure_pf_enabled_locked() {
    if (pf_token_.has_value()) {
        return common::Result<void>::ok();
    }
    const auto res = run_pfctl({"-E"});
    if (!res) {
        return common::Result<void>::err(res.error());
    }
    const std::string combined =
        res.value().stdout_text + "\n" + res.value().stderr_text;
    const std::string token = parse_pf_token(combined);
    if (res.value().exit_code != 0 && token.empty()) {
        return common::Result<void>::err(
            EPERM, "pfctl -E failed: " + res.value().stderr_text);
    }
    if (!token.empty()) {
        pf_token_ = token;
    }
    return common::Result<void>::ok();
}

std::optional<uint32_t> MacPfAnchorManager::resolve_effective_uid_locked()
    const noexcept {
    if (policy_.uid.has_value() && *policy_.uid > 0u) {
        return *policy_.uid;
    }
    if (const auto env_uid = parse_positive_uid_env("JUMPUP_PF_UID")) {
        return env_uid;
    }
    if (const auto sudo_uid = parse_positive_uid_env("SUDO_UID")) {
        return sudo_uid;
    }
    const uid_t real_uid = ::getuid();
    if (real_uid > 0) {
        return static_cast<uint32_t>(real_uid);
    }
    for (const auto& rt : routes_) {
        if (rt.uid.has_value() && *rt.uid > 0u) {
            return *rt.uid;
        }
    }
    return std::nullopt;
}

std::string MacPfAnchorManager::render_rules_locked(uint32_t uid) const {
    std::ostringstream oss;
    oss << "# JumpUp macOS PF anti-leak & route-to anchor\n";
    oss << "pass out quick on lo0 all\n";

    const std::string uid_clause = " user " + std::to_string(uid);

    for (const auto& rt : routes_) {
        const bool is_denied =
            std::find(policy_.denied_native_ids.begin(),
                      policy_.denied_native_ids.end(),
                      rt.native_id) != policy_.denied_native_ids.end();
        if (is_denied) {
            continue;
        }
        if (rt.gateway_v4.has_value() && rt.ipv4_cidr.has_value()) {
            std::string src_v4;
            if (is_usable_wan_ipv4(rt.ipv4_cidr->address, &src_v4)) {
                oss << "pass out quick route-to (" << rt.native_id << " "
                    << *rt.gateway_v4 << ") inet from " << src_v4 << " to any"
                    << uid_clause << "\n";
            }
        }
        if (rt.gateway_v6.has_value() && rt.ipv6_cidr.has_value()) {
            std::string src_v6;
            if (is_usable_wan_ipv6(rt.ipv6_cidr->address, &src_v6)) {
                oss << "pass out quick route-to (" << rt.native_id << " "
                    << *rt.gateway_v6 << ") inet6 from " << src_v6
                    << " to any" << uid_clause << "\n";
            }
        }
    }

    for (const auto& allowed : policy_.allowed_wans) {
        oss << "pass out quick on " << allowed.native_id << " all"
            << uid_clause << "\n";
    }
    for (const auto& denied : policy_.denied_native_ids) {
        oss << "block drop out quick on " << denied << " all" << uid_clause
            << "\n";
    }
    if (policy_.strict_unmarked) {
        oss << "block drop out quick all" << uid_clause << "\n";
    }
    return oss.str();
}

common::Result<void> MacPfAnchorManager::commit_rules_locked() {
    if (::geteuid() != 0) {
        return common::Result<void>::err(
            EPERM,
            "macOS pf anti-leak/routing requires root privileges (geteuid() != 0)");
    }
    const auto uid = resolve_effective_uid_locked();
    if (!uid.has_value() || *uid == 0u) {
        return common::Result<void>::err(
            EINVAL,
            "macOS pf rules require a non-zero UID (set policy.uid, JUMPUP_PF_UID, or SUDO_UID); refusing unscoped host-wide rules");
    }
    if (const auto en = ensure_pf_enabled_locked(); !en) {
        return en;
    }
    const std::string rules = render_rules_locked(*uid);
    const auto res = run_pfctl({"-a", kPfAnchorName, "-f", "-"}, rules);
    if (!res) {
        return common::Result<void>::err(res.error());
    }
    if (res.value().exit_code != 0) {
        return common::Result<void>::err(
            EPERM, "pfctl rule load failed: " + res.value().stderr_text);
    }
    return common::Result<void>::ok();
}

common::Result<WanRouteStatus> MacPfAnchorManager::apply_route(
    const WanRouteSpec& spec) {
    if (::geteuid() != 0) {
        return common::Result<WanRouteStatus>::err(
            EPERM, "macOS route/pf modification requires root privileges");
    }
    const auto valid = validate_native_id(spec.native_id, PlatformOs::MacOs);
    if (!valid) {
        return common::Result<WanRouteStatus>::err(valid.error());
    }
    if (spec.gateway_v4.has_value() && !is_valid_ip_literal(*spec.gateway_v4)) {
        return common::Result<WanRouteStatus>::err(EINVAL,
                                                   "invalid gateway_v4 IP");
    }
    if (spec.gateway_v6.has_value() && !is_valid_ip_literal(*spec.gateway_v6)) {
        return common::Result<WanRouteStatus>::err(EINVAL,
                                                   "invalid gateway_v6 IP");
    }

    std::lock_guard<std::mutex> lock(mutex_);
    auto prev_routes = routes_;
    std::erase_if(routes_, [&](const WanRouteSpec& r) {
        return r.native_id == spec.native_id;
    });
    routes_.push_back(spec);

    if (const auto res = commit_rules_locked(); !res) {
        routes_ = std::move(prev_routes);
        return common::Result<WanRouteStatus>::err(res.error());
    }

    const unsigned int idx = ::if_nametoindex(spec.native_id.c_str());
    WanRouteStatus st{};
    st.native_id = spec.native_id;
    st.ifindex = static_cast<uint32_t>(idx);
    st.active = true;
    st.link_up = (idx != 0u);
    st.ipv4_routes = spec.gateway_v4.has_value() ? 1u : 0u;
    st.ipv6_routes = spec.gateway_v6.has_value() ? 1u : 0u;
    return common::Result<WanRouteStatus>::ok(std::move(st));
}

common::Result<void> MacPfAnchorManager::remove_route(
    std::string_view iface_native_id, uint32_t ifindex) {
    if (::geteuid() != 0) {
        return common::Result<void>::err(
            EPERM, "macOS route/pf removal requires root privileges");
    }
    std::string target(iface_native_id);
    if (target.empty() && ifindex > 0u) {
        char buf[IF_NAMESIZE]{};
        if (::if_indextoname(ifindex, buf) != nullptr) {
            target = buf;
        }
    }
    if (target.empty()) {
        return common::Result<void>::err(
            EINVAL, "iface_native_id or valid ifindex is required");
    }

    std::lock_guard<std::mutex> lock(mutex_);
    std::erase_if(routes_, [&](const WanRouteSpec& r) {
        return r.native_id == target;
    });
    return commit_rules_locked();
}

common::Result<std::vector<WanRouteStatus>>
MacPfAnchorManager::route_status() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<WanRouteStatus> out;
    out.reserve(routes_.size());
    for (const auto& r : routes_) {
        WanRouteStatus st{};
        st.native_id = r.native_id;
        st.ifindex = static_cast<uint32_t>(::if_nametoindex(r.native_id.c_str()));
        st.active = true;
        st.link_up = (st.ifindex != 0u);
        st.ipv4_routes = r.gateway_v4.has_value() ? 1u : 0u;
        st.ipv6_routes = r.gateway_v6.has_value() ? 1u : 0u;
        out.push_back(std::move(st));
    }
    return common::Result<std::vector<WanRouteStatus>>::ok(std::move(out));
}

common::Result<AntileakStatus> MacPfAnchorManager::sync_antileak(
    const AntileakPolicy& policy) {
    if (::geteuid() != 0) {
        return common::Result<AntileakStatus>::err(
            EPERM, "macOS pf anti-leak requires root privileges");
    }
    std::set<std::string> allowed_ids;
    for (const auto& w : policy.allowed_wans) {
        if (const auto v = validate_native_id(w.native_id, PlatformOs::MacOs);
            !v) {
            return common::Result<AntileakStatus>::err(v.error());
        }
        allowed_ids.insert(w.native_id);
    }
    for (const auto& d : policy.denied_native_ids) {
        if (const auto v = validate_native_id(d, PlatformOs::MacOs); !v) {
            return common::Result<AntileakStatus>::err(v.error());
        }
        if (allowed_ids.find(d) != allowed_ids.end()) {
            return common::Result<AntileakStatus>::err(
                EINVAL,
                "macOS pf anti-leak interface '" + d +
                    "' cannot appear in both allowed_wans and denied_native_ids");
        }
    }

    std::lock_guard<std::mutex> lock(mutex_);
    auto prev_policy = policy_;
    policy_ = policy;
    if (const auto res = commit_rules_locked(); !res) {
        policy_ = std::move(prev_policy);
        return common::Result<AntileakStatus>::err(res.error());
    }
    antileak_active_ = true;

    AntileakStatus st{};
    st.active = true;
    st.enforced = true;
    st.backend_name = "pf";
    st.detail = "anchor com.apple/jumpup_antileak active";
    st.policy = policy_;
    return common::Result<AntileakStatus>::ok(std::move(st));
}

common::Result<void> MacPfAnchorManager::disable_interface(
    std::string_view iface_native_id) {
    if (::geteuid() != 0) {
        return common::Result<void>::err(
            EPERM, "macOS pf disable_interface requires root privileges");
    }
    if (const auto v = validate_native_id(iface_native_id, PlatformOs::MacOs);
        !v) {
        return v;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    auto prev_policy = policy_;
    auto prev_routes = routes_;
    std::erase_if(routes_, [&](const WanRouteSpec& r) {
        return r.native_id == iface_native_id;
    });
    std::erase_if(policy_.allowed_wans, [&](const AllowedWanBinding& b) {
        return b.native_id == iface_native_id;
    });
    if (std::find(policy_.denied_native_ids.begin(),
                  policy_.denied_native_ids.end(),
                  iface_native_id) == policy_.denied_native_ids.end()) {
        policy_.denied_native_ids.emplace_back(iface_native_id);
    }
    const auto res = commit_rules_locked();
    if (!res) {
        policy_ = std::move(prev_policy);
        routes_ = std::move(prev_routes);
    }
    return res;
}

common::Result<AntileakStatus> MacPfAnchorManager::antileak_status() {
    std::lock_guard<std::mutex> lock(mutex_);
    AntileakStatus st{};
    st.active = antileak_active_;
    st.enforced = antileak_active_;
    st.backend_name = "pf";
    st.detail = antileak_active_
                    ? "anchor com.apple/jumpup_antileak active"
                    : "anchor com.apple/jumpup_antileak inactive";
    st.policy = policy_;
    return common::Result<AntileakStatus>::ok(std::move(st));
}

common::Result<void> MacPfAnchorManager::teardown() {
    if (::geteuid() != 0) {
        return common::Result<void>::err(
            EPERM, "macOS pf teardown requires root privileges");
    }
    std::lock_guard<std::mutex> lock(mutex_);
    (void)run_pfctl({"-a", kPfAnchorName, "-F", "all"});
    if (pf_token_.has_value()) {
        (void)run_pfctl({"-X", *pf_token_});
        pf_token_.reset();
    }
    routes_.clear();
    policy_ = AntileakPolicy{};
    antileak_active_ = false;
    return common::Result<void>::ok();
}

}  // namespace jumpup::platform::detail::mac

#endif  // __APPLE__
