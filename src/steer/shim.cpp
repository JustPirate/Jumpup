#include "jumpup/steer/policy.hpp"
#include "jumpup/steer/steer_policy_bridge.hpp"

#include <arpa/inet.h>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <mutex>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <unistd.h>
#include <unordered_map>
#include <vector>

namespace {

using ConnectFn = int (*)(int, const struct sockaddr*, socklen_t);
using BindFn = int (*)(int, const struct sockaddr*, socklen_t);
using SetsockoptFn = int (*)(int, int, int, const void*, socklen_t);
using CloseFn = int (*)(int);
using SendtoFn = ssize_t (*)(int, const void*, size_t, int, const struct sockaddr*, socklen_t);
using SendmsgFn = ssize_t (*)(int, const struct msghdr*, int);
using GetaddrinfoFn = int (*)(const char*, const char*, const struct addrinfo*, struct addrinfo**);

pthread_once_t g_resolve_once = PTHREAD_ONCE_INIT;
ConnectFn g_real_connect = nullptr;
BindFn g_real_bind = nullptr;
SetsockoptFn g_real_setsockopt = nullptr;
CloseFn g_real_close = nullptr;
SendtoFn g_real_sendto = nullptr;
SendmsgFn g_real_sendmsg = nullptr;
GetaddrinfoFn g_real_getaddrinfo = nullptr;

std::shared_mutex g_bridge_mu;
std::atomic<JumpUpSteerCallbackFn> g_bridge_fn{nullptr};
void* g_bridge_user_data = nullptr;

constexpr int kTrackedFdLimit = 65536;
std::atomic<uint8_t> g_steered_fds[kTrackedFdLimit]{};
std::atomic<uint32_t> g_fd_gen[kTrackedFdLimit]{};

struct HighFdState {
    uint64_t key = 0;
    bool steered = false;
};

std::mutex g_high_fd_mu;
std::unordered_map<int, HighFdState> g_high_fd_keys;
std::atomic<uint64_t> g_high_fd_seq{1ull};
std::atomic<bool> g_warned_mark_fallback{false};

thread_local int g_hook_depth = 0;

struct HookDepthGuard {
    HookDepthGuard() noexcept { ++g_hook_depth; }
    ~HookDepthGuard() noexcept { --g_hook_depth; }
    HookDepthGuard(const HookDepthGuard&) = delete;
    HookDepthGuard& operator=(const HookDepthGuard&) = delete;
};

void resolve_real_symbols() noexcept {
    g_real_connect = reinterpret_cast<ConnectFn>(::dlsym(RTLD_NEXT, "connect"));
    g_real_bind = reinterpret_cast<BindFn>(::dlsym(RTLD_NEXT, "bind"));
    g_real_setsockopt = reinterpret_cast<SetsockoptFn>(::dlsym(RTLD_NEXT, "setsockopt"));
    g_real_close = reinterpret_cast<CloseFn>(::dlsym(RTLD_NEXT, "close"));
    g_real_sendto = reinterpret_cast<SendtoFn>(::dlsym(RTLD_NEXT, "sendto"));
    g_real_sendmsg = reinterpret_cast<SendmsgFn>(::dlsym(RTLD_NEXT, "sendmsg"));
    g_real_getaddrinfo = reinterpret_cast<GetaddrinfoFn>(::dlsym(RTLD_NEXT, "getaddrinfo"));
}

uint64_t current_sockfd_key(int fd) noexcept {
    if (fd >= 0 && fd < kTrackedFdLimit) {
        const uint64_t gen =
            static_cast<uint64_t>(g_fd_gen[fd].load(std::memory_order_acquire)) + 1ull;
        return (gen << 32) | static_cast<uint64_t>(static_cast<uint32_t>(fd));
    }
    if (fd >= kTrackedFdLimit) {
        std::lock_guard<std::mutex> lk(g_high_fd_mu);
        if (const auto it = g_high_fd_keys.find(fd); it != g_high_fd_keys.end()) {
            return it->second.key;
        }
        const uint64_t seq = g_high_fd_seq.fetch_add(1ull, std::memory_order_relaxed);
        const uint64_t key = (seq << 32) | static_cast<uint64_t>(static_cast<uint32_t>(fd));
        g_high_fd_keys.emplace(fd, HighFdState{key, false});
        return key;
    }
    return 0u;
}

void mark_fd_steered(int fd) noexcept {
    if (fd >= 0 && fd < kTrackedFdLimit) {
        g_steered_fds[fd].store(1u, std::memory_order_release);
        return;
    }
    if (fd >= kTrackedFdLimit) {
        std::lock_guard<std::mutex> lk(g_high_fd_mu);
        if (const auto it = g_high_fd_keys.find(fd); it != g_high_fd_keys.end()) {
            it->second.steered = true;
        } else {
            const uint64_t seq = g_high_fd_seq.fetch_add(1ull, std::memory_order_relaxed);
            const uint64_t key = (seq << 32) | static_cast<uint64_t>(static_cast<uint32_t>(fd));
            g_high_fd_keys.emplace(fd, HighFdState{key, true});
        }
    }
}

void drop_unsteered_high_fd_key(int fd) noexcept {
    if (fd >= kTrackedFdLimit) {
        std::lock_guard<std::mutex> lk(g_high_fd_mu);
        if (const auto it = g_high_fd_keys.find(fd);
            it != g_high_fd_keys.end() && !it->second.steered) {
            g_high_fd_keys.erase(it);
        }
    }
}

uint64_t take_closed_steered_key(int fd) noexcept {
    if (fd >= 0 && fd < kTrackedFdLimit) {
        if (g_steered_fds[fd].load(std::memory_order_acquire) != 0u &&
            g_steered_fds[fd].exchange(0u, std::memory_order_acq_rel) != 0u) {
            const uint64_t gen =
                static_cast<uint64_t>(g_fd_gen[fd].fetch_add(1u, std::memory_order_acq_rel)) + 1ull;
            return (gen << 32) | static_cast<uint64_t>(static_cast<uint32_t>(fd));
        }
        return 0u;
    }
    if (fd >= kTrackedFdLimit) {
        std::lock_guard<std::mutex> lk(g_high_fd_mu);
        if (const auto it = g_high_fd_keys.find(fd); it != g_high_fd_keys.end()) {
            const uint64_t key = it->second.steered ? it->second.key : 0u;
            g_high_fd_keys.erase(it);
            return key;
        }
    }
    return 0u;
}

void write_all_fd(int fd, std::string_view msg) noexcept {
    const char* ptr = msg.data();
    std::size_t rem = msg.size();
    while (rem > 0) {
        const ssize_t n = ::write(fd, ptr, rem);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        ptr += static_cast<std::size_t>(n);
        rem -= static_cast<std::size_t>(n);
    }
}

void append_log(const std::string& log_path, std::string_view line, bool also_stderr) noexcept {
    const int saved_errno = errno;

    if (!log_path.empty()) {
        const int fd = ::open(log_path.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
        if (fd >= 0) {
            write_all_fd(fd, line);
            ::close(fd);
        }
    }
    if (also_stderr) {
        write_all_fd(STDERR_FILENO, line);
    }

    errno = saved_errno;
}

std::string format_sockaddr(const struct sockaddr* addr, socklen_t addrlen) {
    if (addr == nullptr || addrlen < static_cast<socklen_t>(sizeof(sa_family_t))) {
        return "<null>";
    }
    if (addr->sa_family == AF_INET && addrlen >= static_cast<socklen_t>(sizeof(struct sockaddr_in))) {
        struct sockaddr_in sin {};
        std::memcpy(&sin, addr, sizeof(sin));
        char ip[INET_ADDRSTRLEN]{};
        if (::inet_ntop(AF_INET, &sin.sin_addr, ip, sizeof(ip)) != nullptr) {
            char buf[64]{};
            std::snprintf(buf, sizeof(buf), "%s:%u", ip, static_cast<unsigned>(ntohs(sin.sin_port)));
            return std::string(buf);
        }
    } else if (addr->sa_family == AF_INET6 &&
               addrlen >= static_cast<socklen_t>(sizeof(struct sockaddr_in6))) {
        struct sockaddr_in6 sin6 {};
        std::memcpy(&sin6, addr, sizeof(sin6));
        char ip[INET6_ADDRSTRLEN]{};
        if (::inet_ntop(AF_INET6, &sin6.sin6_addr, ip, sizeof(ip)) != nullptr) {
            char buf[96]{};
            std::snprintf(buf, sizeof(buf), "[%s]:%u", ip, static_cast<unsigned>(ntohs(sin6.sin6_port)));
            return std::string(buf);
        }
    }
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "af=%d", static_cast<int>(addr->sa_family));
    return std::string(buf);
}

struct CachedPolicyState {
    std::mutex mu{};
    bool initialized = false;
    std::string raw_policy{};
    jumpup::steer::SteerPolicy policy{};
    std::string last_mode_warning{};
};

CachedPolicyState& policy_cache() noexcept {
    static CachedPolicyState state;
    return state;
}

jumpup::steer::SteerPolicy get_current_policy(const jumpup::steer::SteerConfig& cfg) {
    const char* raw_env = std::getenv("JUMPUP_STEER_POLICY");
    const std::string raw = (raw_env != nullptr) ? std::string(raw_env) : std::string();

    auto& cache = policy_cache();
    std::lock_guard<std::mutex> lock(cache.mu);

    if (!cfg.mode_warning.empty() && cfg.mode_warning != cache.last_mode_warning) {
        cache.last_mode_warning = cfg.mode_warning;
        append_log(cfg.log_path, "jumpup_steer: " + cfg.mode_warning + "\n", true);
    }

    if (!cache.initialized || cache.raw_policy != raw) {
        cache.initialized = true;
        cache.raw_policy = raw;
        auto parsed = jumpup::steer::SteerPolicy::parse(raw);
        if (parsed) {
            cache.policy = std::move(parsed).value();
        } else {
            cache.policy = jumpup::steer::SteerPolicy{};
            append_log(cfg.log_path,
                       "jumpup_steer: malformed JUMPUP_STEER_POLICY (" + parsed.error().message +
                           "), steering disabled for invalid policy\n",
                       true);
        }
    }
    return cache.policy;
}

bool apply_steering_options(int sockfd,
                            const jumpup::steer::SteerConfig& cfg,
                            const jumpup::steer::SteerDecision& decision,
                            const char* hook_name,
                            const struct sockaddr* addr,
                            socklen_t addrlen) {
    if (g_real_setsockopt == nullptr) {
        errno = ENOSYS;
        return false;
    }

    bool do_mark = (cfg.mode == jumpup::steer::SteerMode::Mark ||
                    cfg.mode == jumpup::steer::SteerMode::Both) &&
                   decision.mark != 0u;
    bool do_bind = (cfg.mode == jumpup::steer::SteerMode::Bind ||
                    cfg.mode == jumpup::steer::SteerMode::Both) &&
                   !decision.iface.empty();

    if (do_mark) {
        const uint32_t mark = decision.mark;
        if (g_real_setsockopt(sockfd, SOL_SOCKET, SO_MARK, &mark, sizeof(mark)) != 0) {
            const int saved_errno = errno;
            if ((saved_errno == EPERM || saved_errno == EACCES) &&
                cfg.allow_unpriv_fallback && !decision.iface.empty()) {
                const bool also_stderr = !g_warned_mark_fallback.exchange(
                    true, std::memory_order_acq_rel);
                if (also_stderr || !cfg.log_path.empty()) {
                    char msg[256]{};
                    std::snprintf(msg,
                                  sizeof(msg),
                                  "jumpup_steer: %s(%s) SO_MARK=0x%x failed with %s, falling back to SO_BINDTODEVICE(%s)\n",
                                  hook_name,
                                  format_sockaddr(addr, addrlen).c_str(),
                                  mark,
                                  std::strerror(saved_errno),
                                  decision.iface.c_str());
                    append_log(cfg.log_path, msg, also_stderr);
                }
                do_bind = true;
            } else {
                char msg[256]{};
                std::snprintf(msg,
                              sizeof(msg),
                              "jumpup_steer: %s(%s) setsockopt(SO_MARK=0x%x) failed (errno=%d: %s)\n",
                              hook_name,
                              format_sockaddr(addr, addrlen).c_str(),
                              mark,
                              saved_errno,
                              std::strerror(saved_errno));
                append_log(cfg.log_path, msg, true);
                errno = saved_errno;
                return false;
            }
        }
    }

    if (do_bind) {
        char existing_dev[IFNAMSIZ]{};
        socklen_t existing_len = static_cast<socklen_t>(sizeof(existing_dev));
        bool already_bound_same = false;
        if (::getsockopt(sockfd, SOL_SOCKET, SO_BINDTODEVICE, existing_dev, &existing_len) == 0 &&
            existing_len > 0) {
            const std::size_t actual_len =
                ::strnlen(existing_dev, static_cast<std::size_t>(existing_len));
            if (std::string_view(existing_dev, actual_len) == decision.iface) {
                already_bound_same = true;
            }
        }
        if (!already_bound_same) {
            const socklen_t len = static_cast<socklen_t>(decision.iface.size() + 1);
            if (g_real_setsockopt(sockfd, SOL_SOCKET, SO_BINDTODEVICE, decision.iface.c_str(), len) != 0) {
                const int saved_errno = errno;
                char msg[256]{};
                std::snprintf(msg,
                              sizeof(msg),
                              "jumpup_steer: %s(%s) setsockopt(SO_BINDTODEVICE=%s) failed (errno=%d: %s)\n",
                              hook_name,
                              format_sockaddr(addr, addrlen).c_str(),
                              decision.iface.c_str(),
                              saved_errno,
                              std::strerror(saved_errno));
                append_log(cfg.log_path, msg, true);
                errno = saved_errno;
                return false;
            }
        }
    }

    if (!cfg.log_path.empty()) {
        char msg[256]{};
        std::snprintf(msg,
                      sizeof(msg),
                      "jumpup_steer: %s %s -> mark=0x%x iface=%s mode=%s\n",
                      hook_name,
                      format_sockaddr(addr, addrlen).c_str(),
                      decision.mark,
                      decision.iface.c_str(),
                      std::string(jumpup::steer::to_string(cfg.mode)).c_str());
        append_log(cfg.log_path, msg, false);
    }

    return true;
}

bool is_v4_mapped(const uint8_t bytes[16]) noexcept {
    for (int i = 0; i < 10; ++i) {
        if (bytes[i] != 0u) {
            return false;
        }
    }
    return bytes[10] == 0xFFu && bytes[11] == 0xFFu;
}

bool is_mptcp_socket(int sockfd) noexcept {
#if defined(__linux__) && defined(SO_PROTOCOL)
    int proto = 0;
    socklen_t len = static_cast<socklen_t>(sizeof(proto));
    if (::getsockopt(sockfd, SOL_SOCKET, SO_PROTOCOL, &proto, &len) == 0 &&
        proto == 262) {  // IPPROTO_MPTCP
        return true;
    }
#else
    (void)sockfd;
#endif
    return false;
}

uint8_t detect_socket_protocol(int sockfd) noexcept {
#ifdef SO_PROTOCOL
    int proto = 0;
    socklen_t len = static_cast<socklen_t>(sizeof(proto));
    if (::getsockopt(sockfd, SOL_SOCKET, SO_PROTOCOL, &proto, &len) == 0) {
        if (proto == IPPROTO_TCP) {
            return 1u;
        }
        if (proto == IPPROTO_UDP) {
            return 2u;
        }
        if (proto == 262) {  // IPPROTO_MPTCP
            return 3u;
        }
    }
#endif
    int stype = 0;
    socklen_t slen = static_cast<socklen_t>(sizeof(stype));
    if (::getsockopt(sockfd, SOL_SOCKET, SO_TYPE, &stype, &slen) == 0) {
        if (stype == SOCK_STREAM) {
            return 1u;
        }
        if (stype == SOCK_DGRAM) {
            return 2u;
        }
    }
    return 0u;
}

bool build_c_request(int sockfd,
                     const struct sockaddr* addr,
                     socklen_t addrlen,
                     uint8_t hook,
                     JumpUpSteerCRequest& out,
                     bool& is_special_bypass) noexcept {
    is_special_bypass = false;
    if (addr == nullptr || addrlen < static_cast<socklen_t>(sizeof(sa_family_t))) {
        return false;
    }

    std::memset(&out, 0, sizeof(out));
    out.hook = hook;

    if (addr->sa_family == AF_INET) {
        if (addrlen < static_cast<socklen_t>(sizeof(struct sockaddr_in))) {
            return false;
        }
        struct sockaddr_in sin {};
        std::memcpy(&sin, addr, sizeof(sin));
        out.family = 1u;
        out.port = ntohs(sin.sin_port);
        std::memcpy(out.addr_bytes, &sin.sin_addr, 4);

        const bool is_lo = (out.addr_bytes[0] == 127u);
        const bool is_unspec = (out.addr_bytes[0] == 0u && out.addr_bytes[1] == 0u &&
                                out.addr_bytes[2] == 0u && out.addr_bytes[3] == 0u);
        if (is_lo || is_unspec) {
            is_special_bypass = true;
        }
        out.protocol = detect_socket_protocol(sockfd);
        return true;
    }

    if (addr->sa_family == AF_INET6) {
        if (addrlen < static_cast<socklen_t>(sizeof(struct sockaddr_in6))) {
            return false;
        }
        struct sockaddr_in6 sin6 {};
        std::memcpy(&sin6, addr, sizeof(sin6));
        uint8_t raw6[16]{};
        std::memcpy(raw6, &sin6.sin6_addr, 16);
        out.port = ntohs(sin6.sin6_port);

        if (is_v4_mapped(raw6)) {
            out.family = 1u;
            std::memcpy(out.addr_bytes, raw6 + 12, 4);
            const bool is_lo = (out.addr_bytes[0] == 127u);
            const bool is_unspec = (out.addr_bytes[0] == 0u && out.addr_bytes[1] == 0u &&
                                    out.addr_bytes[2] == 0u && out.addr_bytes[3] == 0u);
            if (is_lo || is_unspec) {
                is_special_bypass = true;
            }
        } else {
            out.family = 2u;
            std::memcpy(out.addr_bytes, raw6, 16);
            bool all_zero = true;
            for (int i = 0; i < 15; ++i) {
                if (raw6[i] != 0u) {
                    all_zero = false;
                    break;
                }
            }
            const bool is_lo = (all_zero && raw6[15] == 1u);
            const bool is_unspec = (all_zero && raw6[15] == 0u);
            if (is_lo || is_unspec) {
                is_special_bypass = true;
            }
        }
        out.protocol = detect_socket_protocol(sockfd);
        return true;
    }

    return false;
}

bool socket_is_pre_marked(int sockfd) noexcept {
    uint32_t existing_mark = 0;
    socklen_t mark_len = static_cast<socklen_t>(sizeof(existing_mark));
    return ::getsockopt(sockfd, SOL_SOCKET, SO_MARK, &existing_mark, &mark_len) == 0 &&
           existing_mark != 0u;
}

bool socket_is_pre_marked_or_bound(int sockfd) noexcept {
    if (socket_is_pre_marked(sockfd)) {
        return true;
    }

    char bound_dev[IFNAMSIZ]{};
    socklen_t dev_len = static_cast<socklen_t>(sizeof(bound_dev));
    if (::getsockopt(sockfd, SOL_SOCKET, SO_BINDTODEVICE, bound_dev, &dev_len) == 0 &&
        dev_len > 0 && ::strnlen(bound_dev, static_cast<std::size_t>(dev_len)) > 0u) {
        return true;
    }
    return false;
}

bool socket_has_explicit_local_bind(int sockfd) noexcept {
    struct sockaddr_storage ss {};
    socklen_t len = static_cast<socklen_t>(sizeof(ss));
    if (::getsockname(sockfd, reinterpret_cast<struct sockaddr*>(&ss), &len) != 0) {
        return false;
    }
    if (ss.ss_family == AF_INET && len >= static_cast<socklen_t>(sizeof(struct sockaddr_in))) {
        const auto* sin = reinterpret_cast<const struct sockaddr_in*>(&ss);
        return sin->sin_port != 0 || sin->sin_addr.s_addr != htonl(INADDR_ANY);
    }
    if (ss.ss_family == AF_INET6 && len >= static_cast<socklen_t>(sizeof(struct sockaddr_in6))) {
        const auto* sin6 = reinterpret_cast<const struct sockaddr_in6*>(&ss);
        return sin6->sin6_port != 0 || !IN6_IS_ADDR_UNSPECIFIED(&sin6->sin6_addr);
    }
    return false;
}

bool bind_source_ip_before_connect(int sockfd,
                                   sa_family_t target_family,
                                   const char* bind_ip) noexcept {
    if (bind_ip == nullptr || bind_ip[0] == '\0') {
        return true;
    }
    if (g_real_bind == nullptr) {
        errno = ENOSYS;
        return false;
    }
    if (socket_has_explicit_local_bind(sockfd)) {
        return true;
    }

    if (target_family == AF_INET) {
        struct sockaddr_in sin {};
        sin.sin_family = AF_INET;
        sin.sin_port = 0;
        if (::inet_pton(AF_INET, bind_ip, &sin.sin_addr) != 1) {
            errno = EINVAL;
            return false;
        }
        return g_real_bind(sockfd,
                           reinterpret_cast<const struct sockaddr*>(&sin),
                           static_cast<socklen_t>(sizeof(sin))) == 0;
    }

    if (target_family == AF_INET6) {
        struct sockaddr_in6 sin6 {};
        sin6.sin6_family = AF_INET6;
        sin6.sin6_port = 0;
        if (::inet_pton(AF_INET6, bind_ip, &sin6.sin6_addr) != 1) {
            struct in_addr v4 {};
            if (::inet_pton(AF_INET, bind_ip, &v4) != 1) {
                errno = EINVAL;
                return false;
            }
            std::memset(&sin6.sin6_addr, 0, sizeof(sin6.sin6_addr));
            sin6.sin6_addr.s6_addr[10] = 0xFFu;
            sin6.sin6_addr.s6_addr[11] = 0xFFu;
            std::memcpy(&sin6.sin6_addr.s6_addr[12], &v4, 4);
        }
        return g_real_bind(sockfd,
                           reinterpret_cast<const struct sockaddr*>(&sin6),
                           static_cast<socklen_t>(sizeof(sin6))) == 0;
    }

    return true;
}

jumpup::steer::SteerConfig config_from_c_decision(const JumpUpSteerCDecision& cdec) {
    jumpup::steer::SteerConfig cfg{};
    cfg.disabled = false;
    switch (cdec.mode) {
        case 0u:
            cfg.mode = jumpup::steer::SteerMode::Mark;
            break;
        case 1u:
            cfg.mode = jumpup::steer::SteerMode::Bind;
            break;
        default:
            cfg.mode = jumpup::steer::SteerMode::Both;
            break;
    }
    cfg.allow_unpriv_fallback = (cdec.allow_unpriv_fallback != 0u);
    const char* log_env = std::getenv("JUMPUP_STEER_LOG");
    if (log_env != nullptr) {
        cfg.log_path = log_env;
    }
    return cfg;
}

bool is_numeric_or_localhost(const char* node) noexcept {
    if (node == nullptr || node[0] == '\0') {
        return true;
    }
    auto eq_ci = [](const char* a, const char* b) noexcept {
        while (*a != '\0' && *b != '\0') {
            char ca = *a++;
            char cb = *b++;
            if (ca >= 'A' && ca <= 'Z') {
                ca = static_cast<char>(ca - 'A' + 'a');
            }
            if (cb >= 'A' && cb <= 'Z') {
                cb = static_cast<char>(cb - 'A' + 'a');
            }
            if (ca != cb) {
                return false;
            }
        }
        return *a == '\0' && *b == '\0';
    };
    if (eq_ci(node, "localhost") || eq_ci(node, "localhost.") ||
        eq_ci(node, "localhost.localdomain") || eq_ci(node, "ip6-localhost") ||
        eq_ci(node, "ip6-loopback")) {
        return true;
    }
    struct in_addr v4 {};
    if (::inet_pton(AF_INET, node, &v4) == 1) {
        return true;
    }
    struct in6_addr v6 {};
    if (::inet_pton(AF_INET6, node, &v6) == 1) {
        return true;
    }
    const char* pct = std::strchr(node, '%');
    if (pct != nullptr) {
        const std::size_t len = static_cast<std::size_t>(pct - node);
        if (len > 0 && len < 64u) {
            char buf[64]{};
            std::memcpy(buf, node, len);
            buf[len] = '\0';
            if (::inet_pton(AF_INET6, buf, &v6) == 1) {
                return true;
            }
        }
    }
    return false;
}

bool steer_unconnected_dest(int sockfd,
                            const struct sockaddr* addr,
                            socklen_t addrlen,
                            const char* hook_name) {
    if (addr == nullptr || addrlen < static_cast<socklen_t>(sizeof(sa_family_t))) {
        return true;
    }
    if (is_mptcp_socket(sockfd)) {
        return true;
    }

    if (g_bridge_fn.load(std::memory_order_acquire) != nullptr) {
        bool handled_by_bridge = false;
        JumpUpSteerCRequest creq{};
        JumpUpSteerCDecision cdec{};
        {
            std::shared_lock<std::shared_mutex> lk(g_bridge_mu);
            const auto fn = g_bridge_fn.load(std::memory_order_acquire);
            void* ud = g_bridge_user_data;
            if (fn != nullptr) {
                handled_by_bridge = true;
                bool is_special_bypass = false;
                if (!build_c_request(sockfd, addr, addrlen, 0u, creq, is_special_bypass) ||
                    is_special_bypass || socket_is_pre_marked_or_bound(sockfd)) {
                    return true;
                }
                creq.sockfd_key = current_sockfd_key(sockfd);
                fn(ud, &creq, &cdec);
                if (cdec.allow != 0u && cdec.bypass == 0u) {
                    mark_fd_steered(sockfd);
                } else {
                    drop_unsteered_high_fd_key(sockfd);
                }
            }
        }

        if (handled_by_bridge) {
            if (cdec.allow == 0u) {
                errno = (cdec.deny_errno != 0) ? cdec.deny_errno : ENETUNREACH;
                return false;
            }
            if (cdec.bypass != 0u) {
                return true;
            }
            const auto cfg = config_from_c_decision(cdec);
            const std::size_t iface_len = ::strnlen(cdec.iface, sizeof(cdec.iface));
            jumpup::steer::SteerDecision dec{
                cdec.mark,
                std::string(cdec.iface, iface_len),
                jumpup::steer::MatchKind::Wildcard,
            };
            if (!apply_steering_options(sockfd, cfg, dec, hook_name, addr, addrlen)) {
                return false;
            }
            if (!bind_source_ip_before_connect(sockfd, addr->sa_family, cdec.bind_ip)) {
                return false;
            }
            return true;
        }
    }

    const auto cfg = jumpup::steer::load_steer_config_from_env();
    if (cfg.disabled || socket_is_pre_marked_or_bound(sockfd)) {
        return true;
    }
    const auto policy = get_current_policy(cfg);
    const auto decision = policy.match(addr, addrlen, jumpup::steer::HookKind::Connect);
    if (!decision) {
        return true;
    }
    return apply_steering_options(sockfd, cfg, *decision, hook_name, addr, addrlen);
}

struct ResolvedAddress {
    int family = AF_UNSPEC;
    uint8_t bytes[16]{};
};

struct SockPairSpec {
    int socktype = 0;
    int protocol = 0;
};

bool eq_ascii_ci(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        const unsigned char ca = static_cast<unsigned char>(a[i]);
        const unsigned char cb = static_cast<unsigned char>(b[i]);
        if (std::tolower(ca) != std::tolower(cb)) {
            return false;
        }
    }
    return true;
}

bool parse_service_port(const char* service,
                        const struct addrinfo* hints,
                        uint16_t& out_port,
                        int& out_eai_err) noexcept {
    out_port = 0;
    out_eai_err = 0;
    if (service == nullptr || service[0] == '\0') {
        return true;
    }
    bool all_digits = true;
    unsigned long val = 0;
    for (const char* p = service; *p != '\0'; ++p) {
        if (!std::isdigit(static_cast<unsigned char>(*p))) {
            all_digits = false;
            break;
        }
        val = val * 10ul + static_cast<unsigned long>(*p - '0');
        if (val > 65535ul) {
            out_eai_err = EAI_SERVICE;
            return false;
        }
    }
    if (all_digits) {
        out_port = static_cast<uint16_t>(val);
        return true;
    }
    if (hints != nullptr && (hints->ai_flags & AI_NUMERICSERV) != 0) {
        out_eai_err = EAI_NONAME;
        return false;
    }
    const char* proto_name = nullptr;
    if (hints != nullptr) {
        if (hints->ai_protocol == IPPROTO_TCP || hints->ai_socktype == SOCK_STREAM) {
            proto_name = "tcp";
        } else if (hints->ai_protocol == IPPROTO_UDP || hints->ai_socktype == SOCK_DGRAM) {
            proto_name = "udp";
        }
    }
    struct servent sbuf {};
    struct servent* sres = nullptr;
    char buf[1024]{};
    if (::getservbyname_r(service, proto_name, &sbuf, buf, sizeof(buf), &sres) == 0 &&
        sres != nullptr) {
        out_port = ntohs(static_cast<uint16_t>(sres->s_port));
        return true;
    }
    out_eai_err = EAI_SERVICE;
    return false;
}

std::vector<SockPairSpec> resolve_sock_pairs(const struct addrinfo* hints,
                                             int& out_eai_err) {
    out_eai_err = 0;
    const int stype = (hints != nullptr) ? hints->ai_socktype : 0;
    const int proto = (hints != nullptr) ? hints->ai_protocol : 0;

    if (stype != 0 && stype != SOCK_STREAM && stype != SOCK_DGRAM && stype != SOCK_RAW) {
        out_eai_err = EAI_SOCKTYPE;
        return {};
    }
    if (stype == 0 && proto == 0) {
        return {
            SockPairSpec{SOCK_STREAM, IPPROTO_TCP},
            SockPairSpec{SOCK_DGRAM, IPPROTO_UDP},
        };
    }
    if (stype == SOCK_STREAM) {
        return {SockPairSpec{SOCK_STREAM, (proto != 0) ? proto : IPPROTO_TCP}};
    }
    if (stype == SOCK_DGRAM) {
        return {SockPairSpec{SOCK_DGRAM, (proto != 0) ? proto : IPPROTO_UDP}};
    }
    if (stype != 0) {
        return {SockPairSpec{stype, proto}};
    }
    if (proto == IPPROTO_TCP) {
        return {SockPairSpec{SOCK_STREAM, IPPROTO_TCP}};
    }
    if (proto == IPPROTO_UDP) {
        return {SockPairSpec{SOCK_DGRAM, IPPROTO_UDP}};
    }
    return {SockPairSpec{0, proto}};
}

struct addrinfo* build_addrinfo_list(const std::vector<ResolvedAddress>& addrs,
                                     uint16_t port,
                                     const struct addrinfo* hints,
                                     const std::vector<SockPairSpec>& pairs) {
    struct addrinfo* head = nullptr;
    struct addrinfo* tail = nullptr;
    const int flags = (hints != nullptr) ? hints->ai_flags : 0;

    for (const auto& ra : addrs) {
        const socklen_t addr_len =
            (ra.family == AF_INET)
                ? static_cast<socklen_t>(sizeof(struct sockaddr_in))
                : static_cast<socklen_t>(sizeof(struct sockaddr_in6));

        for (const auto& sp : pairs) {
            auto* node = static_cast<struct addrinfo*>(
                std::calloc(1, sizeof(struct addrinfo) + addr_len));
            if (node == nullptr) {
                while (head != nullptr) {
                    struct addrinfo* nxt = head->ai_next;
                    std::free(head);
                    head = nxt;
                }
                return nullptr;
            }
            node->ai_flags = flags;
            node->ai_family = ra.family;
            node->ai_socktype = sp.socktype;
            node->ai_protocol = sp.protocol;
            node->ai_addrlen = addr_len;
            node->ai_addr = reinterpret_cast<struct sockaddr*>(node + 1);
            node->ai_canonname = nullptr;
            node->ai_next = nullptr;

            if (ra.family == AF_INET) {
                auto* sin = reinterpret_cast<struct sockaddr_in*>(node->ai_addr);
                sin->sin_family = AF_INET;
                sin->sin_port = htons(port);
                std::memcpy(&sin->sin_addr, ra.bytes, 4);
            } else {
                auto* sin6 = reinterpret_cast<struct sockaddr_in6*>(node->ai_addr);
                sin6->sin6_family = AF_INET6;
                sin6->sin6_port = htons(port);
                std::memcpy(&sin6->sin6_addr, ra.bytes, 16);
            }

            if (head == nullptr) {
                head = node;
                tail = node;
            } else {
                tail->ai_next = node;
                tail = node;
            }
        }
    }
    return head;
}

std::vector<ResolvedAddress> lookup_etc_hosts(const char* node, int req_family) {
    std::vector<ResolvedAddress> out;
    if (node == nullptr || node[0] == '\0') {
        return out;
    }
    std::string_view target(node);
    if (target.size() > 1u && target.back() == '.') {
        target.remove_suffix(1);
    }

    const char* hosts_env = std::getenv("JUMPUP_STEER_HOSTS_FILE");
    const char* hosts_path =
        (hosts_env != nullptr && hosts_env[0] != '\0') ? hosts_env : "/etc/hosts";
    FILE* fp = std::fopen(hosts_path, "re");
    if (fp == nullptr) {
        return out;
    }

    char line[2048]{};
    while (std::fgets(line, sizeof(line), fp) != nullptr) {
        std::string_view sv(line);
        if (const auto hash = sv.find('#'); hash != std::string_view::npos) {
            sv = sv.substr(0, hash);
        }
        std::vector<std::string_view> tokens;
        std::size_t pos = 0;
        while (pos < sv.size()) {
            while (pos < sv.size() &&
                   std::isspace(static_cast<unsigned char>(sv[pos]))) {
                ++pos;
            }
            if (pos >= sv.size()) {
                break;
            }
            const std::size_t start = pos;
            while (pos < sv.size() &&
                   !std::isspace(static_cast<unsigned char>(sv[pos]))) {
                ++pos;
            }
            tokens.push_back(sv.substr(start, pos - start));
        }
        if (tokens.size() < 2u) {
            continue;
        }

        bool name_matched = false;
        for (std::size_t i = 1; i < tokens.size(); ++i) {
            std::string_view alias = tokens[i];
            if (alias.size() > 1u && alias.back() == '.') {
                alias.remove_suffix(1);
            }
            if (eq_ascii_ci(alias, target)) {
                name_matched = true;
                break;
            }
        }
        if (!name_matched) {
            continue;
        }

        std::string ip_str(tokens[0]);
        if (const auto pct = ip_str.find('%'); pct != std::string::npos) {
            ip_str.resize(pct);
        }

        struct in_addr in4 {};
        if ((req_family == AF_UNSPEC || req_family == AF_INET) &&
            ::inet_pton(AF_INET, ip_str.c_str(), &in4) == 1) {
            ResolvedAddress ra{};
            ra.family = AF_INET;
            std::memcpy(ra.bytes, &in4, 4);
            out.push_back(ra);
            continue;
        }
        struct in6_addr in6 {};
        if ((req_family == AF_UNSPEC || req_family == AF_INET6) &&
            ::inet_pton(AF_INET6, ip_str.c_str(), &in6) == 1) {
            ResolvedAddress ra{};
            ra.family = AF_INET6;
            std::memcpy(ra.bytes, &in6, 16);
            out.push_back(ra);
        }
    }

    std::fclose(fp);
    return out;
}

struct ResolvNameserver {
    int family = AF_UNSPEC;
    uint8_t bytes[16]{};
    uint16_t port = 53;
    bool is_loopback = false;
};

std::vector<ResolvNameserver> read_resolv_nameservers() {
    std::vector<ResolvNameserver> out;
    const char* resolv_env = std::getenv("JUMPUP_STEER_RESOLV_CONF");
    const bool custom_resolv = (resolv_env != nullptr && resolv_env[0] != '\0');
    const char* path = custom_resolv ? resolv_env : "/etc/resolv.conf";

    uint16_t custom_port = 53u;
    if (custom_resolv) {
        if (const char* port_env = std::getenv("JUMPUP_STEER_DNS_PORT");
            port_env != nullptr && port_env[0] != '\0') {
            char* endp = nullptr;
            const unsigned long pv = std::strtoul(port_env, &endp, 10);
            if (endp != port_env && *endp == '\0' && pv >= 1ul && pv <= 65535ul) {
                custom_port = static_cast<uint16_t>(pv);
            }
        }
    }

    FILE* fp = std::fopen(path, "re");
    if (fp == nullptr) {
        return out;
    }

    char line[1024]{};
    while (std::fgets(line, sizeof(line), fp) != nullptr) {
        std::string_view sv(line);
        if (const auto hash = sv.find('#'); hash != std::string_view::npos) {
            sv = sv.substr(0, hash);
        }
        if (const auto semi = sv.find(';'); semi != std::string_view::npos) {
            sv = sv.substr(0, semi);
        }
        std::size_t pos = 0;
        auto next_tok = [&]() -> std::string_view {
            while (pos < sv.size() &&
                   std::isspace(static_cast<unsigned char>(sv[pos]))) {
                ++pos;
            }
            const std::size_t start = pos;
            while (pos < sv.size() &&
                   !std::isspace(static_cast<unsigned char>(sv[pos]))) {
                ++pos;
            }
            return sv.substr(start, pos - start);
        };

        const std::string_view kw = next_tok();
        if (kw != "nameserver") {
            continue;
        }
        std::string_view addr_tok = next_tok();
        if (addr_tok.empty()) {
            continue;
        }

        uint16_t ns_port = custom_port;
        std::string addr_str(addr_tok);
        if (custom_resolv) {
            if (const auto hash_port = addr_str.find('#');
                hash_port != std::string::npos) {
                const unsigned long pv =
                    std::strtoul(addr_str.c_str() + hash_port + 1, nullptr, 10);
                if (pv >= 1ul && pv <= 65535ul) {
                    ns_port = static_cast<uint16_t>(pv);
                }
                addr_str.resize(hash_port);
            }
        }
        if (const auto pct = addr_str.find('%'); pct != std::string::npos) {
            addr_str.resize(pct);
        }

        ResolvNameserver ns{};
        ns.port = ns_port;
        struct in_addr in4 {};
        if (::inet_pton(AF_INET, addr_str.c_str(), &in4) == 1) {
            ns.family = AF_INET;
            std::memcpy(ns.bytes, &in4, 4);
            ns.is_loopback = (ns.bytes[0] == 127u);
            out.push_back(ns);
            if (out.size() >= 4u) {
                break;
            }
            continue;
        }
        struct in6_addr in6 {};
        if (::inet_pton(AF_INET6, addr_str.c_str(), &in6) == 1) {
            ns.family = AF_INET6;
            std::memcpy(ns.bytes, &in6, 16);
            if (is_v4_mapped(ns.bytes)) {
                ns.family = AF_INET;
                uint8_t v4[4]{};
                std::memcpy(v4, ns.bytes + 12, 4);
                std::memset(ns.bytes, 0, sizeof(ns.bytes));
                std::memcpy(ns.bytes, v4, 4);
                ns.is_loopback = (ns.bytes[0] == 127u);
            } else {
                bool all_zero = true;
                for (int i = 0; i < 15; ++i) {
                    if (ns.bytes[i] != 0u) {
                        all_zero = false;
                        break;
                    }
                }
                ns.is_loopback = (all_zero && ns.bytes[15] == 1u);
            }
            out.push_back(ns);
            if (out.size() >= 4u) {
                break;
            }
        }
    }

    std::fclose(fp);
    return out;
}

bool encode_dns_query(const char* node,
                      uint16_t txid,
                      uint16_t qtype,
                      std::vector<uint8_t>& pkt) {
    pkt.clear();
    if (node == nullptr || node[0] == '\0') {
        return false;
    }
    std::string_view name(node);
    if (name.size() > 1u && name.back() == '.') {
        name.remove_suffix(1);
    }
    if (name.empty() || name.size() > 253u) {
        return false;
    }

    pkt.reserve(12u + name.size() + 6u);
    pkt.push_back(static_cast<uint8_t>(txid >> 8));
    pkt.push_back(static_cast<uint8_t>(txid & 0xFFu));
    pkt.push_back(0x01u);  // RD=1
    pkt.push_back(0x00u);
    pkt.push_back(0x00u);
    pkt.push_back(0x01u);  // QDCOUNT=1
    pkt.push_back(0x00u);
    pkt.push_back(0x00u);  // ANCOUNT=0
    pkt.push_back(0x00u);
    pkt.push_back(0x00u);  // NSCOUNT=0
    pkt.push_back(0x00u);
    pkt.push_back(0x00u);  // ARCOUNT=0

    std::size_t qname_bytes = 0;
    std::size_t pos = 0;
    while (pos < name.size()) {
        const auto dot = name.find('.', pos);
        const std::size_t end = (dot == std::string_view::npos) ? name.size() : dot;
        const std::size_t label_len = end - pos;
        if (label_len == 0u || label_len > 63u) {
            return false;
        }
        qname_bytes += 1u + label_len;
        if (qname_bytes + 1u > 255u) {
            return false;
        }
        pkt.push_back(static_cast<uint8_t>(label_len));
        for (std::size_t i = pos; i < end; ++i) {
            pkt.push_back(static_cast<uint8_t>(name[i]));
        }
        if (dot == std::string_view::npos) {
            break;
        }
        pos = dot + 1u;
        if (pos == name.size()) {
            return false;
        }
    }
    pkt.push_back(0x00u);
    pkt.push_back(static_cast<uint8_t>(qtype >> 8));
    pkt.push_back(static_cast<uint8_t>(qtype & 0xFFu));
    pkt.push_back(0x00u);
    pkt.push_back(0x01u);  // QCLASS=IN
    return true;
}

uint16_t read_be16(const uint8_t* p) noexcept {
    return (static_cast<uint16_t>(p[0]) << 8) | static_cast<uint16_t>(p[1]);
}

bool skip_dns_name(const uint8_t* buf, std::size_t len, std::size_t& off) noexcept {
    constexpr std::size_t kMaxSteps = 128u;
    std::size_t cur = off;
    bool jumped = false;
    std::size_t end_off = 0;

    for (std::size_t step = 0; step < kMaxSteps; ++step) {
        if (cur >= len) {
            return false;
        }
        const uint8_t tag = buf[cur];
        if (tag == 0u) {
            if (!jumped) {
                end_off = cur + 1u;
            }
            off = end_off;
            return true;
        }
        if ((tag & 0xC0u) == 0xC0u) {
            if (cur + 2u > len) {
                return false;
            }
            if (!jumped) {
                end_off = cur + 2u;
                jumped = true;
            }
            const std::size_t ptr =
                ((static_cast<std::size_t>(tag & 0x3Fu)) << 8) |
                static_cast<std::size_t>(buf[cur + 1u]);
            if (ptr >= len) {
                return false;
            }
            cur = ptr;
            continue;
        }
        if ((tag & 0xC0u) != 0u) {
            return false;
        }
        const std::size_t label_len = static_cast<std::size_t>(tag);
        if (cur + 1u + label_len > len) {
            return false;
        }
        cur += 1u + label_len;
    }
    return false;
}

bool parse_dns_response(const uint8_t* buf,
                        std::size_t len,
                        uint16_t expected_txid,
                        uint16_t expected_qtype,
                        std::vector<ResolvedAddress>& out_addrs,
                        bool& out_nxdomain) {
    out_nxdomain = false;
    if (buf == nullptr || len < 12u) {
        return false;
    }
    if (read_be16(buf) != expected_txid) {
        return false;
    }
    if ((buf[2] & 0x80u) == 0u) {
        return false;  // Not a response
    }
    const uint8_t rcode = static_cast<uint8_t>(buf[3] & 0x0Fu);
    if (rcode == 3u) {
        out_nxdomain = true;
        return true;
    }
    if (rcode != 0u) {
        return false;
    }

    const uint16_t qdcount = read_be16(buf + 4);
    const uint16_t ancount = read_be16(buf + 6);
    std::size_t off = 12u;

    for (uint16_t i = 0; i < qdcount; ++i) {
        if (!skip_dns_name(buf, len, off) || off + 4u > len) {
            return false;
        }
        off += 4u;
    }

    for (uint16_t i = 0; i < ancount; ++i) {
        if (!skip_dns_name(buf, len, off) || off + 10u > len) {
            return false;
        }
        const uint16_t rtype = read_be16(buf + off);
        const uint16_t rclass = read_be16(buf + off + 2u);
        const uint16_t rdlength = read_be16(buf + off + 8u);
        off += 10u;
        if (off + rdlength > len) {
            return false;
        }
        if (rclass == 1u && rtype == expected_qtype) {
            if (rtype == 1u && rdlength == 4u) {
                ResolvedAddress ra{};
                ra.family = AF_INET;
                std::memcpy(ra.bytes, buf + off, 4u);
                out_addrs.push_back(ra);
            } else if (rtype == 28u && rdlength == 16u) {
                ResolvedAddress ra{};
                ra.family = AF_INET6;
                std::memcpy(ra.bytes, buf + off, 16u);
                out_addrs.push_back(ra);
            }
        }
        off += rdlength;
    }
    return true;
}

JumpUpSteerCDecision query_bridge_dns_permission(int family,
                                                 const uint8_t addr_bytes[16],
                                                 uint16_t port) noexcept {
    JumpUpSteerCDecision cdec{};
    cdec.allow = 1u;
    cdec.bypass = 1u;

    std::shared_lock<std::shared_mutex> lk(g_bridge_mu);
    const auto fn = g_bridge_fn.load(std::memory_order_acquire);
    void* ud = g_bridge_user_data;
    if (fn == nullptr) {
        return cdec;
    }

    JumpUpSteerCRequest creq{};
    creq.hook = 0u;      // HookKind::Connect
    creq.family = (family == AF_INET6) ? 2u : 1u;
    creq.protocol = 2u;  // UDP
    creq.port = port;
    std::memcpy(creq.addr_bytes, addr_bytes, (family == AF_INET6) ? 16u : 4u);
    creq.sockfd_key = 0u;
    fn(ud, &creq, &cdec);
    return cdec;
}

std::atomic<uint16_t> g_dns_txid_seq{0x4200u};

int resolve_via_steered_dns(const char* node,
                            uint16_t service_port,
                            const struct addrinfo* hints,
                            const std::vector<SockPairSpec>& pairs,
                            const std::vector<ResolvNameserver>& nameservers,
                            struct addrinfo** res) {
    const int req_family = (hints != nullptr) ? hints->ai_family : AF_UNSPEC;

    bool any_family_allowed = false;
    bool has_non_loopback = false;
    bool has_loopback = false;
    bool loopback_allowed = false;

    struct ActiveQuery {
        int fd = -1;
        uint16_t txid = 0;
        uint16_t qtype = 0;
        bool done = false;
        bool nxdomain = false;
        std::vector<ResolvedAddress> addrs{};
    };
    std::vector<ActiveQuery> queries;

    auto close_all = [&]() {
        for (auto& q : queries) {
            if (q.fd >= 0) {
                if (g_real_close != nullptr) {
                    g_real_close(q.fd);
                } else {
                    ::close(q.fd);
                }
                q.fd = -1;
            }
        }
    };

    std::vector<uint16_t> qtypes;
    if (req_family == AF_UNSPEC || req_family == AF_INET) {
        qtypes.push_back(1u);  // A
    }
    if (req_family == AF_UNSPEC || req_family == AF_INET6) {
        qtypes.push_back(28u);  // AAAA
    }

    auto dispatch_for_ns = [&](const ResolvNameserver& ns,
                               const JumpUpSteerCDecision& cdec) {
        struct sockaddr_storage dst_ss {};
        socklen_t dst_len = 0;
        if (ns.family == AF_INET) {
            auto* sin = reinterpret_cast<struct sockaddr_in*>(&dst_ss);
            sin->sin_family = AF_INET;
            sin->sin_port = htons(ns.port);
            std::memcpy(&sin->sin_addr, ns.bytes, 4u);
            dst_len = static_cast<socklen_t>(sizeof(struct sockaddr_in));
        } else {
            auto* sin6 = reinterpret_cast<struct sockaddr_in6*>(&dst_ss);
            sin6->sin6_family = AF_INET6;
            sin6->sin6_port = htons(ns.port);
            std::memcpy(&sin6->sin6_addr, ns.bytes, 16u);
            dst_len = static_cast<socklen_t>(sizeof(struct sockaddr_in6));
        }

        const auto steer_cfg = config_from_c_decision(cdec);
        const std::size_t iface_len = ::strnlen(cdec.iface, sizeof(cdec.iface));
        const jumpup::steer::SteerDecision sdec{
            cdec.mark,
            std::string(cdec.iface, iface_len),
            jumpup::steer::MatchKind::Wildcard,
        };

        for (const uint16_t qt : qtypes) {
            const int fd = ::socket(ns.family, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, IPPROTO_UDP);
            if (fd < 0) {
                continue;
            }
            bool ok = true;
            if (cdec.bypass == 0u) {
                ok = apply_steering_options(
                         fd, steer_cfg, sdec, "getaddrinfo",
                         reinterpret_cast<const struct sockaddr*>(&dst_ss),
                         dst_len) &&
                     bind_source_ip_before_connect(
                         fd, static_cast<sa_family_t>(ns.family), cdec.bind_ip);
            }
            std::vector<uint8_t> pkt;
            const uint16_t txid =
                g_dns_txid_seq.fetch_add(1u, std::memory_order_relaxed);
            if (ok && encode_dns_query(node, txid, qt, pkt)) {
                const ssize_t sent =
                    (g_real_sendto != nullptr)
                        ? g_real_sendto(
                              fd, pkt.data(), pkt.size(), 0,
                              reinterpret_cast<const struct sockaddr*>(&dst_ss),
                              dst_len)
                        : ::sendto(
                              fd, pkt.data(), pkt.size(), 0,
                              reinterpret_cast<const struct sockaddr*>(&dst_ss),
                              dst_len);
                if (sent == static_cast<ssize_t>(pkt.size())) {
                    ActiveQuery aq{};
                    aq.fd = fd;
                    aq.txid = txid;
                    aq.qtype = qt;
                    queries.push_back(std::move(aq));
                    continue;
                }
            }
            if (g_real_close != nullptr) {
                g_real_close(fd);
            } else {
                ::close(fd);
            }
        }
    };

    for (const auto& ns : nameservers) {
        if (ns.is_loopback) {
            has_loopback = true;
            // Probe bridge with a non-loopback address of the same family so
            // loopback bypass doesn't mask 0-WAN lockdown.
            uint8_t probe_bytes[16]{};
            if (ns.family == AF_INET) {
                probe_bytes[0] = 198u;
                probe_bytes[1] = 51u;
                probe_bytes[2] = 100u;
                probe_bytes[3] = 1u;
            } else {
                probe_bytes[0] = 0x20u;
                probe_bytes[1] = 0x01u;
                probe_bytes[2] = 0x0du;
                probe_bytes[3] = 0xb8u;
                probe_bytes[15] = 0x01u;
            }
            const auto cdec =
                query_bridge_dns_permission(ns.family, probe_bytes, ns.port);
            if (cdec.allow != 0u) {
                any_family_allowed = true;
                loopback_allowed = true;
            }
            continue;
        }

        has_non_loopback = true;
        const auto cdec = query_bridge_dns_permission(ns.family, ns.bytes, ns.port);
        if (cdec.allow == 0u) {
            continue;
        }
        any_family_allowed = true;
        dispatch_for_ns(ns, cdec);
    }

    if (nameservers.empty()) {
        // Default loopback resolver check when /etc/resolv.conf has no nameservers.
        uint8_t probe4[16]{198u, 51u, 100u, 1u};
        const auto cdec = query_bridge_dns_permission(AF_INET, probe4, 53u);
        if (cdec.allow != 0u) {
            any_family_allowed = true;
            loopback_allowed = true;
            has_loopback = true;
        }
    }

    if (!any_family_allowed) {
        close_all();
        return EAI_AGAIN;
    }

    if (!has_non_loopback && has_loopback && loopback_allowed) {
        close_all();
        return g_real_getaddrinfo(node, nullptr, hints, res);  // handled by caller
    }

    if (queries.empty()) {
        close_all();
        return EAI_AGAIN;
    }

    constexpr int kDnsTimeoutMs = 450;
    struct timespec start_ts {};
    ::clock_gettime(CLOCK_MONOTONIC, &start_ts);

    while (true) {
        std::vector<struct pollfd> pfds;
        std::vector<std::size_t> pfd_idx;
        pfds.reserve(queries.size());
        pfd_idx.reserve(queries.size());
        for (std::size_t i = 0; i < queries.size(); ++i) {
            if (!queries[i].done && queries[i].fd >= 0) {
                pfds.push_back(pollfd{queries[i].fd, POLLIN, 0});
                pfd_idx.push_back(i);
            }
        }
        if (pfds.empty()) {
            break;
        }

        struct timespec now_ts {};
        ::clock_gettime(CLOCK_MONOTONIC, &now_ts);
        const long elapsed_ms =
            (now_ts.tv_sec - start_ts.tv_sec) * 1000l +
            (now_ts.tv_nsec - start_ts.tv_nsec) / 1000000l;
        const int remaining_ms =
            static_cast<int>(std::max(0l, static_cast<long>(kDnsTimeoutMs) - elapsed_ms));
        if (remaining_ms <= 0) {
            break;
        }

        const int prc = ::poll(pfds.data(), static_cast<nfds_t>(pfds.size()), remaining_ms);
        if (prc < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (prc == 0) {
            break;
        }

        for (std::size_t j = 0; j < pfds.size(); ++j) {
            if ((pfds[j].revents & (POLLIN | POLLERR | POLLHUP)) == 0) {
                continue;
            }
            auto& q = queries[pfd_idx[j]];
            if ((pfds[j].revents & POLLIN) != 0) {
                uint8_t rbuf[2048]{};
                const ssize_t rn = ::recvfrom(q.fd, rbuf, sizeof(rbuf), 0, nullptr, nullptr);
                if (rn > 0) {
                    bool nx = false;
                    if (parse_dns_response(rbuf, static_cast<std::size_t>(rn),
                                           q.txid, q.qtype, q.addrs, nx)) {
                        q.nxdomain = nx;
                        q.done = true;
                    }
                    continue;
                }
            }
            if ((pfds[j].revents & (POLLERR | POLLHUP)) != 0) {
                q.done = true;
            }
        }
    }

    std::vector<ResolvedAddress> collected;
    bool saw_valid_reply = false;
    bool saw_nxdomain = false;
    for (const auto& q : queries) {
        if (q.done) {
            saw_valid_reply = true;
            if (q.nxdomain) {
                saw_nxdomain = true;
            }
            for (const auto& ra : q.addrs) {
                bool dup = false;
                for (const auto& existing : collected) {
                    if (existing.family == ra.family &&
                        std::memcmp(existing.bytes, ra.bytes,
                                    (ra.family == AF_INET) ? 4u : 16u) == 0) {
                        dup = true;
                        break;
                    }
                }
                if (!dup) {
                    collected.push_back(ra);
                }
            }
        }
    }

    close_all();

    if (!collected.empty()) {
        struct addrinfo* head = build_addrinfo_list(collected, service_port, hints, pairs);
        if (head == nullptr) {
            return EAI_MEMORY;
        }
        *res = head;
        return 0;
    }

    if (saw_nxdomain || saw_valid_reply) {
        return EAI_NONAME;
    }
    return EAI_AGAIN;
}

}  // namespace

extern "C" {

__attribute__((visibility("default")))
void jumpup_steer_bridge_set_callback(JumpUpSteerCallbackFn fn,
                                      void* user_data) noexcept {
    std::unique_lock<std::shared_mutex> lk(g_bridge_mu);
    g_bridge_user_data = user_data;
    g_bridge_fn.store(fn, std::memory_order_release);
}

__attribute__((visibility("default")))
void jumpup_steer_bridge_clear_callback() noexcept {
    std::unique_lock<std::shared_mutex> lk(g_bridge_mu);
    g_bridge_fn.store(nullptr, std::memory_order_release);
    g_bridge_user_data = nullptr;
}

__attribute__((visibility("default")))
int connect(int sockfd, const struct sockaddr* addr, socklen_t addrlen) {
    ::pthread_once(&g_resolve_once, resolve_real_symbols);
    HookDepthGuard guard;

    if (g_real_connect == nullptr) {
        errno = ENOSYS;
        return -1;
    }

    if (g_hook_depth > 1) {
        return g_real_connect(sockfd, addr, addrlen);
    }

    const int entry_errno = errno;

    if (is_mptcp_socket(sockfd)) {
        errno = entry_errno;
        return g_real_connect(sockfd, addr, addrlen);
    }

    if (g_bridge_fn.load(std::memory_order_acquire) != nullptr) {
        bool handled_by_bridge = false;
        JumpUpSteerCRequest creq{};
        JumpUpSteerCDecision cdec{};
        {
            std::shared_lock<std::shared_mutex> lk(g_bridge_mu);
            const auto fn = g_bridge_fn.load(std::memory_order_acquire);
            void* ud = g_bridge_user_data;
            if (fn != nullptr) {
                handled_by_bridge = true;
                bool is_special_bypass = false;
                if (!build_c_request(sockfd, addr, addrlen, 0u, creq, is_special_bypass) ||
                    is_special_bypass || socket_is_pre_marked_or_bound(sockfd)) {
                    lk.unlock();
                    errno = entry_errno;
                    return g_real_connect(sockfd, addr, addrlen);
                }
                creq.sockfd_key = current_sockfd_key(sockfd);
                fn(ud, &creq, &cdec);
                if (cdec.allow != 0u && cdec.bypass == 0u) {
                    mark_fd_steered(sockfd);
                } else {
                    drop_unsteered_high_fd_key(sockfd);
                }
            }
        }

        if (handled_by_bridge) {
            if (cdec.allow == 0u) {
                errno = (cdec.deny_errno != 0) ? cdec.deny_errno : ENETUNREACH;
                return -1;
            }
            if (cdec.bypass != 0u) {
                errno = entry_errno;
                return g_real_connect(sockfd, addr, addrlen);
            }

            if (cdec.redirect != 0u && cdec.redirect_port != 0u &&
                addr != nullptr &&
                (addr->sa_family == AF_INET || addr->sa_family == AF_INET6) &&
                creq.protocol == 1u && creq.family == 1u) {
                uint16_t client_port = 0;
                struct sockaddr_storage lo_dst_storage {};
                socklen_t lo_dst_len = 0;

                if (addr->sa_family == AF_INET) {
                    struct sockaddr_in lo_bound {};
                    socklen_t lo_len = static_cast<socklen_t>(sizeof(lo_bound));
                    if (::getsockname(sockfd,
                                      reinterpret_cast<struct sockaddr*>(&lo_bound),
                                      &lo_len) == 0 &&
                        lo_len >= static_cast<socklen_t>(sizeof(lo_bound)) &&
                        lo_bound.sin_family == AF_INET &&
                        lo_bound.sin_port != 0u) {
                        const uint32_t bound_ip = ntohl(lo_bound.sin_addr.s_addr);
                        if (bound_ip != INADDR_ANY && bound_ip != INADDR_LOOPBACK) {
                            errno = EINVAL;
                            return -1;
                        }
                        client_port = ntohs(lo_bound.sin_port);
                    } else {
                        struct sockaddr_in lo_bind {};
                        lo_bind.sin_family = AF_INET;
                        lo_bind.sin_port = 0;
                        lo_bind.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
                        if (g_real_bind == nullptr) {
                            errno = ENOSYS;
                            return -1;
                        }
                        if (g_real_bind(
                                sockfd,
                                reinterpret_cast<const struct sockaddr*>(&lo_bind),
                                static_cast<socklen_t>(sizeof(lo_bind))) != 0) {
                            return -1;
                        }
                        lo_len = static_cast<socklen_t>(sizeof(lo_bound));
                        if (::getsockname(
                                sockfd,
                                reinterpret_cast<struct sockaddr*>(&lo_bound),
                                &lo_len) != 0) {
                            return -1;
                        }
                        client_port = ntohs(lo_bound.sin_port);
                    }
                    auto* lo_dst = reinterpret_cast<struct sockaddr_in*>(&lo_dst_storage);
                    lo_dst->sin_family = AF_INET;
                    lo_dst->sin_port = htons(cdec.redirect_port);
                    lo_dst->sin_addr.s_addr = htonl(INADDR_LOOPBACK);
                    lo_dst_len = static_cast<socklen_t>(sizeof(struct sockaddr_in));
                } else {
                    auto make_v4_mapped_lo = [](struct in6_addr& out) noexcept {
                        std::memset(&out, 0, sizeof(out));
                        out.s6_addr[10] = 0xFFu;
                        out.s6_addr[11] = 0xFFu;
                        const uint32_t lo = htonl(INADDR_LOOPBACK);
                        std::memcpy(&out.s6_addr[12], &lo, 4);
                    };

                    struct sockaddr_in6 lo_bound6 {};
                    socklen_t lo_len6 = static_cast<socklen_t>(sizeof(lo_bound6));
                    if (::getsockname(sockfd,
                                      reinterpret_cast<struct sockaddr*>(&lo_bound6),
                                      &lo_len6) == 0 &&
                        lo_len6 >= static_cast<socklen_t>(sizeof(lo_bound6)) &&
                        lo_bound6.sin6_family == AF_INET6 &&
                        lo_bound6.sin6_port != 0u) {
                        bool allowed_bind = IN6_IS_ADDR_UNSPECIFIED(&lo_bound6.sin6_addr);
                        if (!allowed_bind && is_v4_mapped(lo_bound6.sin6_addr.s6_addr)) {
                            uint32_t mapped_ip = 0;
                            std::memcpy(&mapped_ip, &lo_bound6.sin6_addr.s6_addr[12], 4);
                            mapped_ip = ntohl(mapped_ip);
                            allowed_bind =
                                (mapped_ip == INADDR_ANY || mapped_ip == INADDR_LOOPBACK);
                        }
                        if (!allowed_bind) {
                            errno = EINVAL;
                            return -1;
                        }
                        client_port = ntohs(lo_bound6.sin6_port);
                    } else {
                        struct sockaddr_in6 lo_bind6 {};
                        lo_bind6.sin6_family = AF_INET6;
                        lo_bind6.sin6_port = 0;
                        make_v4_mapped_lo(lo_bind6.sin6_addr);
                        if (g_real_bind == nullptr) {
                            errno = ENOSYS;
                            return -1;
                        }
                        if (g_real_bind(
                                sockfd,
                                reinterpret_cast<const struct sockaddr*>(&lo_bind6),
                                static_cast<socklen_t>(sizeof(lo_bind6))) != 0) {
                            return -1;
                        }
                        lo_len6 = static_cast<socklen_t>(sizeof(lo_bound6));
                        if (::getsockname(
                                sockfd,
                                reinterpret_cast<struct sockaddr*>(&lo_bound6),
                                &lo_len6) != 0) {
                            return -1;
                        }
                        client_port = ntohs(lo_bound6.sin6_port);
                    }
                    auto* lo_dst6 = reinterpret_cast<struct sockaddr_in6*>(&lo_dst_storage);
                    lo_dst6->sin6_family = AF_INET6;
                    lo_dst6->sin6_port = htons(cdec.redirect_port);
                    make_v4_mapped_lo(lo_dst6->sin6_addr);
                    lo_dst_len = static_cast<socklen_t>(sizeof(struct sockaddr_in6));
                }

                if (client_port == 0u) {
                    errno = EADDRNOTAVAIL;
                    return -1;
                }
                mark_fd_steered(sockfd);
                {
                    std::shared_lock<std::shared_mutex> lk(g_bridge_mu);
                    const auto fn = g_bridge_fn.load(std::memory_order_acquire);
                    void* ud = g_bridge_user_data;
                    if (fn != nullptr) {
                        JumpUpSteerCRequest reg_req = creq;
                        reg_req.hook = 3u;  // HookKind::RedirectRegister
                        reg_req.local_bound_port = client_port;
                        JumpUpSteerCDecision reg_dec{};
                        fn(ud, &reg_req, &reg_dec);
                    }
                }
                errno = entry_errno;
                return g_real_connect(
                    sockfd,
                    reinterpret_cast<const struct sockaddr*>(&lo_dst_storage),
                    lo_dst_len);
            }
            if (cdec.redirect != 0u) {
                errno = (cdec.deny_errno != 0) ? cdec.deny_errno : ENETUNREACH;
                return -1;
            }

            const auto cfg = config_from_c_decision(cdec);
            const std::size_t iface_len = ::strnlen(cdec.iface, sizeof(cdec.iface));
            jumpup::steer::SteerDecision dec{
                cdec.mark,
                std::string(cdec.iface, iface_len),
                jumpup::steer::MatchKind::Wildcard,
            };

            if (!apply_steering_options(sockfd, cfg, dec, "connect", addr, addrlen)) {
                return -1;
            }
            if (!bind_source_ip_before_connect(sockfd, addr->sa_family, cdec.bind_ip)) {
                return -1;
            }

            errno = entry_errno;
            return g_real_connect(sockfd, addr, addrlen);
        }
    }

    const auto cfg = jumpup::steer::load_steer_config_from_env();
    if (cfg.disabled) {
        errno = entry_errno;
        return g_real_connect(sockfd, addr, addrlen);
    }

    const auto policy = get_current_policy(cfg);
    const auto decision = policy.match(addr, addrlen, jumpup::steer::HookKind::Connect);
    if (!decision) {
        errno = entry_errno;
        return g_real_connect(sockfd, addr, addrlen);
    }

    // Detect SO_BINDTODEVICE conflict (e.g., libtorrent --outgoing-interfaces wan0 vs policy wan1).
    char bound_dev[IFNAMSIZ]{};
    socklen_t dev_len = sizeof(bound_dev);
    if (::getsockopt(sockfd, SOL_SOCKET, SO_BINDTODEVICE, bound_dev, &dev_len) == 0 && dev_len > 0) {
        const std::size_t actual_len = ::strnlen(bound_dev, static_cast<std::size_t>(dev_len));
        const std::string_view existing_dev(bound_dev, actual_len);
        if (!existing_dev.empty() && existing_dev != decision->iface) {
            char msg[256]{};
            std::snprintf(msg,
                          sizeof(msg),
                          "jumpup_steer: conflict on connect(%s): socket bound to '%.*s' but policy requires '%s'\n",
                          format_sockaddr(addr, addrlen).c_str(),
                          static_cast<int>(existing_dev.size()),
                          existing_dev.data(),
                          decision->iface.c_str());
            append_log(cfg.log_path, msg, true);
            errno = EINVAL;
            return -1;
        }
    }

    if (!apply_steering_options(sockfd, cfg, *decision, "connect", addr, addrlen)) {
        return -1;
    }

    errno = entry_errno;
    return g_real_connect(sockfd, addr, addrlen);
}

__attribute__((visibility("default")))
int bind(int sockfd, const struct sockaddr* addr, socklen_t addrlen) noexcept {
    ::pthread_once(&g_resolve_once, resolve_real_symbols);
    HookDepthGuard guard;

    if (g_real_bind == nullptr) {
        errno = ENOSYS;
        return -1;
    }

    if (g_hook_depth > 1) {
        return g_real_bind(sockfd, addr, addrlen);
    }

    const int entry_errno = errno;

    if (is_mptcp_socket(sockfd)) {
        errno = entry_errno;
        return g_real_bind(sockfd, addr, addrlen);
    }

    if (g_bridge_fn.load(std::memory_order_acquire) != nullptr) {
        bool handled_by_bridge = false;
        JumpUpSteerCDecision cdec{};
        {
            std::shared_lock<std::shared_mutex> lk(g_bridge_mu);
            const auto fn = g_bridge_fn.load(std::memory_order_acquire);
            void* ud = g_bridge_user_data;
            if (fn != nullptr) {
                handled_by_bridge = true;
                JumpUpSteerCRequest creq{};
                bool is_special_bypass = false;
                if (!build_c_request(sockfd, addr, addrlen, 1u, creq, is_special_bypass) ||
                    is_special_bypass || socket_is_pre_marked(sockfd)) {
                    lk.unlock();
                    errno = entry_errno;
                    return g_real_bind(sockfd, addr, addrlen);
                }
                fn(ud, &creq, &cdec);
            }
        }

        if (handled_by_bridge) {
            if (cdec.allow == 0u) {
                errno = (cdec.deny_errno != 0) ? cdec.deny_errno : ENETUNREACH;
                return -1;
            }
            if (cdec.bypass == 0u &&
                (cdec.mark != 0u || cdec.iface[0] != '\0')) {
                const auto cfg = config_from_c_decision(cdec);
                const std::size_t iface_len = ::strnlen(cdec.iface, sizeof(cdec.iface));
                jumpup::steer::SteerDecision dec{
                    cdec.mark,
                    std::string(cdec.iface, iface_len),
                    jumpup::steer::MatchKind::Wildcard,
                };
                if (!apply_steering_options(sockfd, cfg, dec, "bind", addr, addrlen)) {
                    return -1;
                }
            }

            errno = entry_errno;
            return g_real_bind(sockfd, addr, addrlen);
        }
    }

    const auto cfg = jumpup::steer::load_steer_config_from_env();
    if (cfg.disabled) {
        errno = entry_errno;
        return g_real_bind(sockfd, addr, addrlen);
    }

    if (socket_is_pre_marked(sockfd)) {
        errno = entry_errno;
        return g_real_bind(sockfd, addr, addrlen);
    }

    const auto policy = get_current_policy(cfg);
    const auto decision = policy.match(addr, addrlen, jumpup::steer::HookKind::Bind);
    if (!decision) {
        errno = entry_errno;
        return g_real_bind(sockfd, addr, addrlen);
    }

    if (!apply_steering_options(sockfd, cfg, *decision, "bind", addr, addrlen)) {
        return -1;
    }

    errno = entry_errno;
    return g_real_bind(sockfd, addr, addrlen);
}

__attribute__((visibility("default")))
int setsockopt(int sockfd, int level, int optname, const void* optval, socklen_t optlen) noexcept {
    ::pthread_once(&g_resolve_once, resolve_real_symbols);
    HookDepthGuard guard;

    if (g_real_setsockopt == nullptr) {
        errno = ENOSYS;
        return -1;
    }

    if (g_hook_depth > 1) {
        return g_real_setsockopt(sockfd, level, optname, optval, optlen);
    }

    const int rc = g_real_setsockopt(sockfd, level, optname, optval, optlen);
    const int call_errno = errno;

    const auto cfg = jumpup::steer::load_steer_config_from_env();
    if (!cfg.disabled && !cfg.log_path.empty() && level == SOL_SOCKET &&
        (optname == SO_MARK || optname == SO_BINDTODEVICE)) {
        char msg[256]{};
        if (optname == SO_MARK && optval != nullptr && optlen >= static_cast<socklen_t>(sizeof(uint32_t))) {
            uint32_t mark = 0;
            std::memcpy(&mark, optval, sizeof(mark));
            std::snprintf(msg,
                          sizeof(msg),
                          "jumpup_steer: setsockopt(fd=%d, SO_MARK=0x%x) -> rc=%d errno=%d\n",
                          sockfd,
                          mark,
                          rc,
                          (rc == 0) ? 0 : call_errno);
        } else {
            std::snprintf(msg,
                          sizeof(msg),
                          "jumpup_steer: setsockopt(fd=%d, SO_BINDTODEVICE) -> rc=%d errno=%d\n",
                          sockfd,
                          rc,
                          (rc == 0) ? 0 : call_errno);
        }
        append_log(cfg.log_path, msg, false);
    }

    errno = call_errno;
    return rc;
}

__attribute__((visibility("default")))
int close(int fd) {
    ::pthread_once(&g_resolve_once, resolve_real_symbols);
    HookDepthGuard guard;

    if (g_real_close == nullptr) {
        errno = ENOSYS;
        return -1;
    }

    if (g_hook_depth > 1 || fd < 0) {
        return g_real_close(fd);
    }

    const int entry_errno = errno;
    const uint64_t close_key = take_closed_steered_key(fd);
    if (close_key != 0u && g_bridge_fn.load(std::memory_order_acquire) != nullptr) {
        std::shared_lock<std::shared_mutex> lk(g_bridge_mu);
        const auto fn = g_bridge_fn.load(std::memory_order_acquire);
        void* ud = g_bridge_user_data;
        if (fn != nullptr) {
            JumpUpSteerCRequest creq{};
            creq.hook = 2u;  // HookKind::Close
            creq.sockfd_key = close_key;
            JumpUpSteerCDecision cdec{};
            fn(ud, &creq, &cdec);
        }
    }

    errno = entry_errno;
    return g_real_close(fd);
}

__attribute__((visibility("default")))
ssize_t sendto(int sockfd,
               const void* buf,
               size_t len,
               int flags,
               const struct sockaddr* dest_addr,
               socklen_t addrlen) {
    ::pthread_once(&g_resolve_once, resolve_real_symbols);
    HookDepthGuard guard;

    if (g_real_sendto == nullptr) {
        errno = ENOSYS;
        return -1;
    }
    if (g_hook_depth > 1) {
        return g_real_sendto(sockfd, buf, len, flags, dest_addr, addrlen);
    }
    const int entry_errno = errno;
    if (!steer_unconnected_dest(sockfd, dest_addr, addrlen, "sendto")) {
        return -1;
    }
    errno = entry_errno;
    return g_real_sendto(sockfd, buf, len, flags, dest_addr, addrlen);
}

__attribute__((visibility("default")))
ssize_t sendmsg(int sockfd, const struct msghdr* msg, int flags) {
    ::pthread_once(&g_resolve_once, resolve_real_symbols);
    HookDepthGuard guard;

    if (g_real_sendmsg == nullptr) {
        errno = ENOSYS;
        return -1;
    }
    if (g_hook_depth > 1) {
        return g_real_sendmsg(sockfd, msg, flags);
    }
    const int entry_errno = errno;
    const struct sockaddr* dest =
        (msg != nullptr) ? static_cast<const struct sockaddr*>(msg->msg_name)
                         : nullptr;
    const socklen_t dest_len = (msg != nullptr) ? msg->msg_namelen : 0u;
    if (!steer_unconnected_dest(sockfd, dest, dest_len, "sendmsg")) {
        return -1;
    }
    errno = entry_errno;
    return g_real_sendmsg(sockfd, msg, flags);
}

__attribute__((visibility("default")))
int getaddrinfo(const char* node,
                const char* service,
                const struct addrinfo* hints,
                struct addrinfo** res) {
    ::pthread_once(&g_resolve_once, resolve_real_symbols);
    HookDepthGuard guard;

    if (g_real_getaddrinfo == nullptr) {
        errno = ENOSYS;
        return EAI_SYSTEM;
    }
    if (g_hook_depth > 1 ||
        (hints != nullptr && (hints->ai_flags & AI_NUMERICHOST) != 0) ||
        is_numeric_or_localhost(node)) {
        return g_real_getaddrinfo(node, service, hints, res);
    }

    if (g_bridge_fn.load(std::memory_order_acquire) == nullptr) {
        return g_real_getaddrinfo(node, service, hints, res);
    }

    if (res == nullptr) {
        return EAI_NONAME;
    }
    *res = nullptr;

    const int req_family = (hints != nullptr) ? hints->ai_family : AF_UNSPEC;
    if (req_family != AF_UNSPEC && req_family != AF_INET && req_family != AF_INET6) {
        return EAI_FAMILY;
    }

    int err_code = 0;
    uint16_t service_port = 0;
    if (!parse_service_port(service, hints, service_port, err_code)) {
        return err_code;
    }
    const auto pairs = resolve_sock_pairs(hints, err_code);
    if (err_code != 0) {
        return err_code;
    }

    // 1. Check /etc/hosts locally before making any network DNS query.
    const auto hosts_addrs = lookup_etc_hosts(node, req_family);
    if (!hosts_addrs.empty()) {
        struct addrinfo* head =
            build_addrinfo_list(hosts_addrs, service_port, hints, pairs);
        if (head == nullptr) {
            return EAI_MEMORY;
        }
        *res = head;
        return 0;
    }

    // 2. Check if loopback-only resolv.conf with bridge permission should fall
    // back to g_real_getaddrinfo, otherwise resolve strictly via steered UDP:53.
    const auto nameservers = read_resolv_nameservers();
    bool has_non_loopback = false;
    bool has_loopback = false;
    bool loopback_allowed = false;
    for (const auto& ns : nameservers) {
        if (ns.is_loopback) {
            has_loopback = true;
            uint8_t probe_bytes[16]{};
            if (ns.family == AF_INET) {
                probe_bytes[0] = 198u;
                probe_bytes[1] = 51u;
                probe_bytes[2] = 100u;
                probe_bytes[3] = 1u;
            } else {
                probe_bytes[0] = 0x20u;
                probe_bytes[1] = 0x01u;
                probe_bytes[2] = 0x0du;
                probe_bytes[3] = 0xb8u;
                probe_bytes[15] = 0x01u;
            }
            const auto cdec =
                query_bridge_dns_permission(ns.family, probe_bytes, ns.port);
            if (cdec.allow != 0u) {
                loopback_allowed = true;
            }
        } else {
            has_non_loopback = true;
        }
    }
    if (nameservers.empty()) {
        uint8_t probe4[16]{198u, 51u, 100u, 1u};
        const auto cdec = query_bridge_dns_permission(AF_INET, probe4, 53u);
        if (cdec.allow == 0u) {
            return EAI_AGAIN;
        }
        return g_real_getaddrinfo(node, service, hints, res);
    }
    if (!has_non_loopback && has_loopback) {
        if (!loopback_allowed) {
            return EAI_AGAIN;
        }
        return g_real_getaddrinfo(node, service, hints, res);
    }

    const int entry_errno = errno;
    const int dns_rc = resolve_via_steered_dns(
        node, service_port, hints, pairs, nameservers, res);
    errno = entry_errno;
    return dns_rc;
}

}  // extern "C"
