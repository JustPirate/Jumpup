#include "jumpup/steer/policy.hpp"

#include <arpa/inet.h>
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
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <unistd.h>

namespace {

using ConnectFn = int (*)(int, const struct sockaddr*, socklen_t);
using BindFn = int (*)(int, const struct sockaddr*, socklen_t);
using SetsockoptFn = int (*)(int, int, int, const void*, socklen_t);

pthread_once_t g_resolve_once = PTHREAD_ONCE_INIT;
ConnectFn g_real_connect = nullptr;
BindFn g_real_bind = nullptr;
SetsockoptFn g_real_setsockopt = nullptr;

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
                    cfg.mode == jumpup::steer::SteerMode::Both);
    bool do_bind = (cfg.mode == jumpup::steer::SteerMode::Bind ||
                    cfg.mode == jumpup::steer::SteerMode::Both);

    if (do_mark) {
        const uint32_t mark = decision.mark;
        if (g_real_setsockopt(sockfd, SOL_SOCKET, SO_MARK, &mark, sizeof(mark)) != 0) {
            const int saved_errno = errno;
            if ((saved_errno == EPERM || saved_errno == EACCES) && cfg.allow_unpriv_fallback) {
                char msg[256]{};
                std::snprintf(msg,
                              sizeof(msg),
                              "jumpup_steer: %s(%s) SO_MARK=0x%x failed with %s, falling back to SO_BINDTODEVICE(%s)\n",
                              hook_name,
                              format_sockaddr(addr, addrlen).c_str(),
                              mark,
                              std::strerror(saved_errno),
                              decision.iface.c_str());
                append_log(cfg.log_path, msg, true);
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

}  // namespace

extern "C" {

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
    const auto cfg = jumpup::steer::load_steer_config_from_env();
    if (cfg.disabled) {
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

}  // extern "C"
