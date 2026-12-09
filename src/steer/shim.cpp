#include "jumpup/steer/policy.hpp"
#include "jumpup/steer/steer_policy_bridge.hpp"

#include <arpa/inet.h>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <mutex>
#include <net/if.h>
#include <netinet/in.h>
#include <pthread.h>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <unistd.h>
#include <unordered_map>

namespace {

using ConnectFn = int (*)(int, const struct sockaddr*, socklen_t);
using BindFn = int (*)(int, const struct sockaddr*, socklen_t);
using SetsockoptFn = int (*)(int, int, int, const void*, socklen_t);
using CloseFn = int (*)(int);

pthread_once_t g_resolve_once = PTHREAD_ONCE_INIT;
ConnectFn g_real_connect = nullptr;
BindFn g_real_bind = nullptr;
SetsockoptFn g_real_setsockopt = nullptr;
CloseFn g_real_close = nullptr;

std::shared_mutex g_bridge_mu;
std::atomic<JumpUpSteerCallbackFn> g_bridge_fn{nullptr};
void* g_bridge_user_data = nullptr;

constexpr int kTrackedFdLimit = 65536;
std::atomic<uint8_t> g_steered_fds[kTrackedFdLimit]{};
std::atomic<uint32_t> g_fd_gen[kTrackedFdLimit]{};

std::mutex g_high_fd_mu;
std::unordered_map<int, uint64_t> g_high_fd_keys;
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
            return it->second;
        }
        const uint64_t seq = g_high_fd_seq.fetch_add(1ull, std::memory_order_relaxed);
        const uint64_t key = (seq << 32) | static_cast<uint64_t>(static_cast<uint32_t>(fd));
        g_high_fd_keys.emplace(fd, key);
        return key;
    }
    return 0u;
}

void mark_fd_steered(int fd) noexcept {
    if (fd >= 0 && fd < kTrackedFdLimit) {
        g_steered_fds[fd].store(1u, std::memory_order_release);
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
            const uint64_t key = it->second;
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
                } else if (sockfd >= kTrackedFdLimit) {
                    (void)take_closed_steered_key(sockfd);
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
                addr != nullptr && addr->sa_family == AF_INET &&
                creq.protocol == 1u && creq.family == 1u) {
                struct sockaddr_in lo_bound {};
                socklen_t lo_len = static_cast<socklen_t>(sizeof(lo_bound));
                uint16_t client_port = 0;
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
                struct sockaddr_in lo_dst {};
                lo_dst.sin_family = AF_INET;
                lo_dst.sin_port = htons(cdec.redirect_port);
                lo_dst.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
                errno = entry_errno;
                return g_real_connect(
                    sockfd,
                    reinterpret_cast<const struct sockaddr*>(&lo_dst),
                    static_cast<socklen_t>(sizeof(lo_dst)));
            }
            if (cdec.redirect != 0u) {
                errno = entry_errno;
                return g_real_connect(sockfd, addr, addrlen);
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

}  // extern "C"
