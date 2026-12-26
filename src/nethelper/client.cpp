#include "jumpup/nethelper/client.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <limits>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <utility>

namespace jumpup::nethelper {

namespace {

int set_cloexec_nonblock(int fd) noexcept {
    const int fd_flags = ::fcntl(fd, F_GETFD, 0);
    if (fd_flags < 0 || ::fcntl(fd, F_SETFD, fd_flags | FD_CLOEXEC) != 0) {
        return -1;
    }
    const int fl_flags = ::fcntl(fd, F_GETFL, 0);
    if (fl_flags < 0 || ::fcntl(fd, F_SETFL, fl_flags | O_NONBLOCK) != 0) {
        return -1;
    }
    return 0;
}

int create_cloexec_pipe(int fds[2]) noexcept {
#if defined(__linux__)
    return ::pipe2(fds, O_CLOEXEC);
#else
    if (::pipe(fds) != 0) {
        return -1;
    }
    for (int i = 0; i < 2; ++i) {
        const int flags = ::fcntl(fds[i], F_GETFD, 0);
        if (flags < 0 || ::fcntl(fds[i], F_SETFD, flags | FD_CLOEXEC) != 0) {
            const int saved = errno;
            ::close(fds[0]);
            ::close(fds[1]);
            fds[0] = -1;
            fds[1] = -1;
            errno = saved;
            return -1;
        }
    }
    return 0;
#endif
}

int remaining_poll_ms(std::chrono::steady_clock::time_point deadline) noexcept {
    const auto now = std::chrono::steady_clock::now();
    if (now >= deadline) {
        return 0;
    }
    const auto ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now)
            .count();
    return static_cast<int>(std::clamp<long long>(ms, 1, 600000));
}

ssize_t write_pipe_nosigpipe(int fd, const void* buf, std::size_t len) noexcept {
    sigset_t sigpipe_mask;
    sigemptyset(&sigpipe_mask);
    sigaddset(&sigpipe_mask, SIGPIPE);
    sigset_t old_mask;
    const bool masked =
        (::pthread_sigmask(SIG_BLOCK, &sigpipe_mask, &old_mask) == 0);
    const bool was_blocked =
        masked && (sigismember(&old_mask, SIGPIPE) == 1);

    const ssize_t n = ::write(fd, buf, len);
    const int saved_errno = errno;

    if (masked && !was_blocked) {
        if (n < 0 && saved_errno == EPIPE) {
            sigset_t pending;
            sigemptyset(&pending);
            if (::sigpending(&pending) == 0 &&
                sigismember(&pending, SIGPIPE) == 1) {
                struct timespec zero_ts{0, 0};
                while (::sigtimedwait(&sigpipe_mask, nullptr, &zero_ts) < 0 &&
                       errno == EINTR) {
                }
            }
        }
        (void)::pthread_sigmask(SIG_SETMASK, &old_mask, nullptr);
    }
    errno = saved_errno;
    return n;
}

bool is_executable_file(const std::filesystem::path& p) noexcept {
    if (p.empty()) {
        return false;
    }
    std::error_code ec;
    if (!std::filesystem::exists(p, ec) || ec ||
        std::filesystem::is_directory(p, ec) || ec) {
        return false;
    }
    return ::access(p.c_str(), X_OK) == 0;
}

std::optional<std::filesystem::path> find_in_path(std::string_view name) {
    const char* path_env = std::getenv("PATH");
    if (path_env == nullptr || path_env[0] == '\0') {
        return std::nullopt;
    }
    std::string_view sv(path_env);
    std::size_t pos = 0;
    while (pos <= sv.size()) {
        const std::size_t colon = sv.find(':', pos);
        const std::size_t end =
            (colon == std::string_view::npos) ? sv.size() : colon;
        const std::string_view dir = sv.substr(pos, end - pos);
        if (!dir.empty()) {
            const std::filesystem::path cand =
                std::filesystem::path(dir) / std::string(name);
            if (is_executable_file(cand)) {
                return cand;
            }
        }
        if (colon == std::string_view::npos) {
            break;
        }
        pos = colon + 1u;
    }
    return std::nullopt;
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

platform::AntileakPolicy map_antileak_policy(const route::AntileakPolicy& src) {
    platform::AntileakPolicy out{};
    out.uid = src.uid;
    out.strict_unmarked = src.strict_unmarked;
    out.block_dns_leaks = src.block_dns_leaks;
    out.allowed_wans.reserve(src.allowed_bindings.size());
    for (const auto& b : src.allowed_bindings) {
        platform::AllowedWanBinding wb{};
        wb.native_id = b.ifname;
        wb.display_name = b.ifname;
        wb.fwmark = b.fwmark;
        out.allowed_wans.push_back(std::move(wb));
    }
    out.denied_native_ids = src.denied_ifaces;
    return out;
}

class NethelperRouteController final : public platform::IRouteController {
public:
    explicit NethelperRouteController(std::shared_ptr<NethelperClient> client)
        : client_(std::move(client)) {}

    common::Result<platform::WanRouteStatus> apply_wan_route(
        const platform::WanRouteSpec& spec,
        std::vector<std::string>* warnings) override {
        if (!client_) {
            return common::Result<platform::WanRouteStatus>::err(
                EINVAL, "NethelperClient is null");
        }
        auto res = client_->apply_wan_route(spec);
        if (!res) {
            return common::Result<platform::WanRouteStatus>::err(res.error());
        }
        if (warnings != nullptr) {
            warnings->insert(warnings->end(), res.value().warnings.begin(),
                             res.value().warnings.end());
        }
        return common::Result<platform::WanRouteStatus>::ok(
            std::move(res.value().route_status));
    }

    common::Result<void> remove_wan_route(std::string_view iface_native_id,
                                          uint32_t ifindex) override {
        if (!client_) {
            return common::Result<void>::err(EINVAL, "NethelperClient is null");
        }
        return client_->remove_wan_route(iface_native_id, ifindex);
    }

    common::Result<void> teardown() override {
        if (!client_) {
            return common::Result<void>::err(EINVAL, "NethelperClient is null");
        }
        return client_->teardown();
    }

    common::Result<std::vector<platform::WanRouteStatus>> status() override {
        if (!client_) {
            return common::Result<std::vector<platform::WanRouteStatus>>::err(
                EINVAL, "NethelperClient is null");
        }
        auto res = client_->status();
        if (!res) {
            return common::Result<std::vector<platform::WanRouteStatus>>::err(
                res.error());
        }
        std::vector<platform::WanRouteStatus> out;
        out.reserve(res.value().interfaces.size());
        for (const auto& iface : res.value().interfaces) {
            platform::WanRouteStatus st = map_route_status(iface);
            st.warnings = res.value().warnings;
            out.push_back(std::move(st));
        }
        return common::Result<std::vector<platform::WanRouteStatus>>::ok(
            std::move(out));
    }

private:
    std::shared_ptr<NethelperClient> client_;
};

class NethelperAntiLeakController final : public platform::IAntiLeakController {
public:
    explicit NethelperAntiLeakController(
        std::shared_ptr<NethelperClient> client)
        : client_(std::move(client)) {}

    common::Result<platform::AntileakStatus> sync_antileak(
        const platform::AntileakPolicy& policy) override {
        if (!client_) {
            return common::Result<platform::AntileakStatus>::err(
                EINVAL, "NethelperClient is null");
        }
        platform::AntileakPolicy sanitized = policy;
        if (sanitized.strict_unmarked && ::geteuid() != 0) {
            sanitized.strict_unmarked = false;
            if (!warned_strict_clamp_.exchange(true)) {
                std::fprintf(
                    stderr,
                    "[jumpup-nethelper-client] warning: clamping "
                    "strict_unmarked=false when running unprivileged\n");
            }
        }

        auto res = client_->sync_antileak(sanitized);
        if (!res) {
            return common::Result<platform::AntileakStatus>::err(res.error());
        }
        platform::AntileakStatus out{};
        out.active = true;
        out.enforced = true;
        out.backend_name = "nftables";
        out.detail = "table inet jumpup_antileak";
        out.policy = map_antileak_policy(res.value());
        return common::Result<platform::AntileakStatus>::ok(std::move(out));
    }

    common::Result<void> disable_interface(
        std::string_view iface_native_id) override {
        if (!client_) {
            return common::Result<void>::err(EINVAL, "NethelperClient is null");
        }
        return client_->remove_wan_route(iface_native_id, 0u);
    }

    common::Result<void> teardown() override {
        if (!client_) {
            return common::Result<void>::err(EINVAL, "NethelperClient is null");
        }
        return client_->teardown();
    }

    common::Result<platform::AntileakStatus> status() override {
        if (!client_) {
            return common::Result<platform::AntileakStatus>::err(
                EINVAL, "NethelperClient is null");
        }
        auto res = client_->status();
        if (!res) {
            return common::Result<platform::AntileakStatus>::err(res.error());
        }
        platform::AntileakStatus out{};
        out.active = res.value().antileak_active;
        out.enforced = res.value().antileak_active;
        out.backend_name = "nftables";
        out.detail = res.value().antileak_active
                         ? "table inet jumpup_antileak active"
                         : "table inet jumpup_antileak inactive";
        out.policy = map_antileak_policy(res.value().antileak_policy);
        return common::Result<platform::AntileakStatus>::ok(std::move(out));
    }

private:
    std::shared_ptr<NethelperClient> client_;
    std::atomic<bool> warned_strict_clamp_{false};
};

}  // namespace

NethelperClient::NethelperClient(int read_fd,
                                 int write_fd,
                                 bool is_socket,
                                 pid_t child_pid,
                                 std::chrono::milliseconds rpc_timeout) noexcept
    : read_fd_(read_fd),
      write_fd_(write_fd),
      is_socket_(is_socket),
      child_pid_(child_pid),
      rpc_timeout_(rpc_timeout) {}

NethelperClient::~NethelperClient() {
    close();
}

common::Result<std::shared_ptr<NethelperClient>> NethelperClient::connect_unix(
    const std::filesystem::path& socket_path,
    std::chrono::milliseconds rpc_timeout) {
    if (socket_path.empty()) {
        return common::Result<std::shared_ptr<NethelperClient>>::err(
            EINVAL, "nethelper socket_path must not be empty");
    }
    const std::string path_str = socket_path.string();
    struct sockaddr_un addr{};
    if (path_str.size() >= sizeof(addr.sun_path)) {
        return common::Result<std::shared_ptr<NethelperClient>>::err(
            ENAMETOOLONG, "nethelper socket_path exceeds sun_path limit");
    }
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, path_str.data(), path_str.size());

    const int fd =
        ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return common::Result<std::shared_ptr<NethelperClient>>::err(
            common::Error::from_errno(errno, "socket(AF_UNIX)"));
    }

    const int rc = ::connect(
        fd, reinterpret_cast<const struct sockaddr*>(&addr), sizeof(addr));
    if (rc != 0) {
        if (errno != EINPROGRESS && errno != EAGAIN) {
            const int saved = errno;
            ::close(fd);
            return common::Result<std::shared_ptr<NethelperClient>>::err(
                common::Error::from_errno(saved, "connect(" + path_str + ")"));
        }
        const auto deadline = std::chrono::steady_clock::now() + rpc_timeout;
        while (true) {
            const int rem = remaining_poll_ms(deadline);
            if (rem <= 0) {
                ::close(fd);
                return common::Result<std::shared_ptr<NethelperClient>>::err(
                    ETIMEDOUT, "connect(" + path_str + ") timed out");
            }
            struct pollfd pfd{fd, POLLOUT, 0};
            const int prc = ::poll(&pfd, 1, rem);
            if (prc < 0) {
                if (errno == EINTR) {
                    continue;
                }
                const int saved = errno;
                ::close(fd);
                return common::Result<std::shared_ptr<NethelperClient>>::err(
                    common::Error::from_errno(saved, "poll(connect)"));
            }
            if (prc == 0) {
                ::close(fd);
                return common::Result<std::shared_ptr<NethelperClient>>::err(
                    ETIMEDOUT, "connect(" + path_str + ") timed out");
            }
            int so_err = 0;
            socklen_t slen = sizeof(so_err);
            if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &so_err, &slen) != 0) {
                const int saved = errno;
                ::close(fd);
                return common::Result<std::shared_ptr<NethelperClient>>::err(
                    common::Error::from_errno(saved, "getsockopt(SO_ERROR)"));
            }
            if (so_err != 0) {
                ::close(fd);
                return common::Result<std::shared_ptr<NethelperClient>>::err(
                    common::Error::from_errno(so_err,
                                              "connect(" + path_str + ")"));
            }
            break;
        }
    }

    return common::Result<std::shared_ptr<NethelperClient>>::ok(
        std::shared_ptr<NethelperClient>(
            new NethelperClient(fd, fd, true, -1, rpc_timeout)));
}

common::Result<std::shared_ptr<NethelperClient>> NethelperClient::spawn_stdio(
    const std::vector<std::string>& argv,
    std::chrono::milliseconds rpc_timeout) {
    if (argv.empty() || argv[0].empty()) {
        return common::Result<std::shared_ptr<NethelperClient>>::err(
            EINVAL, "spawn_stdio requires non-empty argv");
    }

    int to_child[2]{-1, -1};
    int from_child[2]{-1, -1};
    if (create_cloexec_pipe(to_child) != 0) {
        return common::Result<std::shared_ptr<NethelperClient>>::err(
            common::Error::from_errno(errno, "pipe(to_child)"));
    }
    if (create_cloexec_pipe(from_child) != 0) {
        const int saved = errno;
        ::close(to_child[0]);
        ::close(to_child[1]);
        return common::Result<std::shared_ptr<NethelperClient>>::err(
            common::Error::from_errno(saved, "pipe(from_child)"));
    }

    std::vector<std::string> storage = argv;
    std::vector<char*> c_args;
    c_args.reserve(storage.size() + 1u);
    for (auto& s : storage) {
        c_args.push_back(s.data());
    }
    c_args.push_back(nullptr);

    const pid_t pid = ::fork();
    if (pid < 0) {
        const int saved = errno;
        ::close(to_child[0]);
        ::close(to_child[1]);
        ::close(from_child[0]);
        ::close(from_child[1]);
        return common::Result<std::shared_ptr<NethelperClient>>::err(
            common::Error::from_errno(saved, "fork"));
    }

    if (pid == 0) {
        ::close(to_child[1]);
        ::close(from_child[0]);
        if (to_child[0] != STDIN_FILENO) {
            (void)::dup2(to_child[0], STDIN_FILENO);
            ::close(to_child[0]);
        } else {
            (void)::fcntl(STDIN_FILENO, F_SETFD, 0);
        }
        if (from_child[1] != STDOUT_FILENO) {
            (void)::dup2(from_child[1], STDOUT_FILENO);
            ::close(from_child[1]);
        } else {
            (void)::fcntl(STDOUT_FILENO, F_SETFD, 0);
        }
        ::execvp(c_args[0], c_args.data());
        const int err = errno;
        ::_exit(err == ENOENT ? 127 : 126);
    }

    // Close child-side FDs in parent immediately.
    ::close(to_child[0]);
    ::close(from_child[1]);

    if (set_cloexec_nonblock(from_child[0]) != 0 ||
        set_cloexec_nonblock(to_child[1]) != 0) {
        const int saved = errno;
        ::close(from_child[0]);
        ::close(to_child[1]);
        int st = 0;
        if (::kill(pid, SIGKILL) == 0) {
            while (::waitpid(pid, &st, 0) < 0 && errno == EINTR) {
            }
        } else {
            while (::waitpid(pid, &st, WNOHANG) < 0 && errno == EINTR) {
            }
        }
        return common::Result<std::shared_ptr<NethelperClient>>::err(
            common::Error::from_errno(saved, "fcntl(stdio pipes)"));
    }

    return common::Result<std::shared_ptr<NethelperClient>>::ok(
        std::shared_ptr<NethelperClient>(new NethelperClient(
            from_child[0], to_child[1], false, pid, rpc_timeout)));
}

common::Result<std::shared_ptr<NethelperClient>> NethelperClient::from_fds(
    int read_fd,
    int write_fd,
    bool is_socket,
    std::chrono::milliseconds rpc_timeout) {
    if (read_fd < 0 || write_fd < 0) {
        return common::Result<std::shared_ptr<NethelperClient>>::err(
            EBADF, "invalid file descriptor");
    }
    if (set_cloexec_nonblock(read_fd) != 0 ||
        (write_fd != read_fd && set_cloexec_nonblock(write_fd) != 0)) {
        return common::Result<std::shared_ptr<NethelperClient>>::err(
            common::Error::from_errno(errno, "fcntl(from_fds)"));
    }
    return common::Result<std::shared_ptr<NethelperClient>>::ok(
        std::shared_ptr<NethelperClient>(
            new NethelperClient(read_fd, write_fd, is_socket, -1, rpc_timeout)));
}

void NethelperClient::close() noexcept {
    std::lock_guard<std::mutex> lock(mu_);
    close_locked();
}

void NethelperClient::close_locked() noexcept {
    // Close parent pipe/socket FDs BEFORE waitpid() to send EOF and avoid deadlock.
    if (write_fd_ >= 0) {
        ::close(write_fd_);
    }
    if (read_fd_ >= 0 && read_fd_ != write_fd_) {
        ::close(read_fd_);
    }
    write_fd_ = -1;
    read_fd_ = -1;
    rx_buf_.clear();

    if (child_pid_ > 0) {
        int st = 0;
        bool reaped = false;
        for (int i = 0; i < 15; ++i) {
            const pid_t w = ::waitpid(child_pid_, &st, WNOHANG);
            if (w == child_pid_ || (w < 0 && errno != EINTR)) {
                reaped = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        if (!reaped) {
            if (::kill(child_pid_, SIGTERM) != 0) {
                // Cannot signal child (e.g., EPERM on setuid-root pkexec or ESRCH):
                // avoid wasting 500ms polling and do a non-blocking reap & detach.
                while (::waitpid(child_pid_, &st, WNOHANG) < 0 &&
                       errno == EINTR) {
                }
                reaped = true;
            } else {
                for (int i = 0; i < 25; ++i) {
                    const pid_t w = ::waitpid(child_pid_, &st, WNOHANG);
                    if (w == child_pid_ || (w < 0 && errno != EINTR)) {
                        reaped = true;
                        break;
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(20));
                }
            }
        }
        if (!reaped) {
            if (::kill(child_pid_, SIGKILL) == 0) {
                while (::waitpid(child_pid_, &st, 0) < 0 && errno == EINTR) {
                }
            } else {
                // EPERM (e.g., setuid-root pkexec) or other error: do NOT block
                // forever in waitpid(..., 0); reap non-blocking and detach.
                while (::waitpid(child_pid_, &st, WNOHANG) < 0 &&
                       errno == EINTR) {
                }
            }
        }
        child_pid_ = -1;
    }
}

bool NethelperClient::is_connected() const noexcept {
    std::lock_guard<std::mutex> lock(mu_);
    return read_fd_ >= 0 && write_fd_ >= 0;
}

common::Result<ResponseMessage> NethelperClient::call_rpc(
    Operation op,
    RequestParams params,
    std::optional<std::chrono::milliseconds> timeout_override) {
    std::lock_guard<std::mutex> lock(mu_);
    if (read_fd_ < 0 || write_fd_ < 0) {
        return common::Result<ResponseMessage>::err(
            ENOTCONN, "nethelper client is disconnected");
    }

    RequestMessage req{};
    req.id = next_id_++;
    req.op = op;
    req.params = std::move(params);

    const auto line_res = serialize_request_line(req);
    if (!line_res) {
        return common::Result<ResponseMessage>::err(line_res.error());
    }
    const std::string& wire = line_res.value();

    const std::chrono::milliseconds timeout =
        timeout_override.value_or(rpc_timeout_);
    const auto deadline = std::chrono::steady_clock::now() + timeout;

    std::size_t sent = 0;
    while (sent < wire.size()) {
        const ssize_t n =
            is_socket_
                ? ::send(write_fd_, wire.data() + sent, wire.size() - sent,
                         MSG_NOSIGNAL)
                : write_pipe_nosigpipe(write_fd_, wire.data() + sent,
                                       wire.size() - sent);
        if (n > 0) {
            sent += static_cast<std::size_t>(n);
            continue;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            const int rem = remaining_poll_ms(deadline);
            if (rem <= 0) {
                close_locked();
                return common::Result<ResponseMessage>::err(
                    ETIMEDOUT, "timed out writing request to jumpup-nethelper");
            }
            struct pollfd pfd{write_fd_, POLLOUT, 0};
            const int prc = ::poll(&pfd, 1, rem);
            if (prc < 0 && errno == EINTR) {
                continue;
            }
            if (prc <= 0) {
                close_locked();
                return common::Result<ResponseMessage>::err(
                    prc == 0 ? ETIMEDOUT : errno,
                    "write poll failed on jumpup-nethelper");
            }
            continue;
        }
        const int saved = (n == 0) ? EPIPE : errno;
        close_locked();
        return common::Result<ResponseMessage>::err(
            common::Error::from_errno(saved, "write to jumpup-nethelper"));
    }

    char buf[4096]{};
    while (true) {
        const std::size_t nl = rx_buf_.find('\n');
        if (nl != std::string::npos) {
            if (nl + 1u > kMaxMessageBytes) {
                close_locked();
                return common::Result<ResponseMessage>::err(
                    EMSGSIZE,
                    "response from jumpup-nethelper exceeded 65536 bytes");
            }
            const std::string line = rx_buf_.substr(0, nl);
            rx_buf_.erase(0, nl + 1u);

            auto parsed = parse_response_line(line);
            if (!parsed) {
                return common::Result<ResponseMessage>::err(parsed.error());
            }
            if (parsed.value().id != req.id) {
                return common::Result<ResponseMessage>::err(
                    EPROTO, "mismatched response id from jumpup-nethelper");
            }
            if (!parsed.value().ok) {
                return common::Result<ResponseMessage>::err(
                    parsed.value().error);
            }
            return parsed;
        }

        if (rx_buf_.size() >= kMaxMessageBytes) {
            close_locked();
            return common::Result<ResponseMessage>::err(
                EMSGSIZE,
                "response from jumpup-nethelper exceeded 65536 bytes");
        }

        const int rem = remaining_poll_ms(deadline);
        if (rem <= 0) {
            close_locked();
            return common::Result<ResponseMessage>::err(
                ETIMEDOUT,
                "timed out waiting for response from jumpup-nethelper");
        }

        struct pollfd pfd{read_fd_, POLLIN, 0};
        const int prc = ::poll(&pfd, 1, rem);
        if (prc < 0) {
            if (errno == EINTR) {
                continue;
            }
            const int saved = errno;
            close_locked();
            return common::Result<ResponseMessage>::err(
                common::Error::from_errno(saved, "poll(read)"));
        }
        if (prc == 0) {
            close_locked();
            return common::Result<ResponseMessage>::err(
                ETIMEDOUT,
                "timed out waiting for response from jumpup-nethelper");
        }

        const ssize_t n = ::read(read_fd_, buf, sizeof(buf));
        if (n > 0) {
            if (std::memchr(buf, '\0', static_cast<std::size_t>(n)) != nullptr) {
                close_locked();
                return common::Result<ResponseMessage>::err(
                    EINVAL, "NUL byte in response from jumpup-nethelper");
            }
            rx_buf_.append(buf, static_cast<std::size_t>(n));
            continue;
        }
        if (n == 0) {
            close_locked();
            return common::Result<ResponseMessage>::err(
                ECONNRESET, "jumpup-nethelper closed connection");
        }
        if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
            continue;
        }
        const int saved = errno;
        close_locked();
        return common::Result<ResponseMessage>::err(
            common::Error::from_errno(saved, "read from jumpup-nethelper"));
    }
}

common::Result<PingResult> NethelperClient::ping(
    std::optional<std::chrono::milliseconds> timeout_override) {
    auto resp = call_rpc(Operation::Ping, std::monostate{}, timeout_override);
    if (!resp) {
        return common::Result<PingResult>::err(resp.error());
    }
    return parse_ping_result(resp.value().result);
}

common::Result<ApplyWanRouteResult> NethelperClient::apply_wan_route(
    const platform::WanRouteSpec& spec) {
    auto resp = call_rpc(Operation::ApplyWanRoute, spec);
    if (!resp) {
        return common::Result<ApplyWanRouteResult>::err(resp.error());
    }
    return parse_apply_wan_route_result(resp.value().result);
}

common::Result<void> NethelperClient::remove_wan_route(std::string_view ifname,
                                                       uint32_t ifindex) {
    RemoveWanRouteRequest req{std::string(ifname), ifindex};
    auto resp = call_rpc(Operation::RemoveWanRoute, std::move(req));
    if (!resp) {
        return common::Result<void>::err(resp.error());
    }
    return common::Result<void>::ok();
}

common::Result<route::AntileakPolicy> NethelperClient::sync_antileak(
    const platform::AntileakPolicy& policy) {
    auto resp = call_rpc(Operation::SyncAntileak, policy);
    if (!resp) {
        return common::Result<route::AntileakPolicy>::err(resp.error());
    }
    return parse_route_antileak_policy(resp.value().result);
}

common::Result<void> NethelperClient::teardown() {
    auto resp = call_rpc(Operation::Teardown, std::monostate{});
    if (!resp) {
        return common::Result<void>::err(resp.error());
    }
    return common::Result<void>::ok();
}

common::Result<route::RouteSystemStatus> NethelperClient::status() {
    auto resp = call_rpc(Operation::Status, std::monostate{});
    if (!resp) {
        return common::Result<route::RouteSystemStatus>::err(resp.error());
    }
    return parse_route_system_status(resp.value().result);
}

common::Result<void> NethelperClient::sync_mptcp_fwmark_rule(uint32_t fwmark,
                                                             uint32_t table_id,
                                                             uint32_t priority,
                                                             bool ipv4,
                                                             bool ipv6) {
    MptcpFwmarkRuleSpec spec{fwmark, table_id, priority, ipv4, ipv6};
    auto resp = call_rpc(Operation::MptcpSyncFwmarkRule, spec);
    if (!resp) {
        return common::Result<void>::err(resp.error());
    }
    return common::Result<void>::ok();
}

common::Result<void> NethelperClient::remove_mptcp_fwmark_rule(
    uint32_t fwmark,
    uint32_t priority) {
    MptcpRemoveFwmarkRuleSpec spec{fwmark, priority};
    auto resp = call_rpc(Operation::MptcpRemoveFwmarkRule, spec);
    if (!resp) {
        return common::Result<void>::err(resp.error());
    }
    return common::Result<void>::ok();
}

common::Result<void> NethelperClient::sync_mptcp_endpoints(
    const std::vector<MptcpEndpointItem>& endpoints,
    uint8_t max_subflows) {
    MptcpEndpointSyncSpec spec{endpoints, max_subflows};
    auto resp = call_rpc(Operation::MptcpSyncEndpoints, std::move(spec));
    if (!resp) {
        return common::Result<void>::err(resp.error());
    }
    return common::Result<void>::ok();
}

common::Result<void> NethelperClient::flush_mptcp_endpoints() {
    auto resp = call_rpc(Operation::MptcpFlushEndpoints, std::monostate{});
    if (!resp) {
        return common::Result<void>::err(resp.error());
    }
    return common::Result<void>::ok();
}

common::Result<std::unique_ptr<platform::IRouteController>>
create_nethelper_route_controller(std::shared_ptr<NethelperClient> client) {
    if (!client) {
        return common::Result<std::unique_ptr<platform::IRouteController>>::err(
            EINVAL, "NethelperClient must not be null");
    }
    return common::Result<std::unique_ptr<platform::IRouteController>>::ok(
        std::make_unique<NethelperRouteController>(std::move(client)));
}

common::Result<std::unique_ptr<platform::IAntiLeakController>>
create_nethelper_antileak_controller(std::shared_ptr<NethelperClient> client) {
    if (!client) {
        return common::Result<
            std::unique_ptr<platform::IAntiLeakController>>::err(
            EINVAL, "NethelperClient must not be null");
    }
    return common::Result<std::unique_ptr<platform::IAntiLeakController>>::ok(
        std::make_unique<NethelperAntiLeakController>(std::move(client)));
}

std::optional<std::filesystem::path> find_nethelper_binary(
    const std::filesystem::path& daemon_executable_path,
    bool prefer_sibling) {
    auto resolve_daemon_base = [&]() -> std::filesystem::path {
        std::filesystem::path exe_path = daemon_executable_path;
        if (exe_path.empty() || !exe_path.has_parent_path()) {
            std::error_code ec;
            const auto self_exe =
                std::filesystem::read_symlink("/proc/self/exe", ec);
            if (!ec && !self_exe.empty()) {
                exe_path = self_exe;
            }
        }
        if (!exe_path.empty()) {
            std::error_code ec;
            const auto abs = std::filesystem::weakly_canonical(exe_path, ec);
            return (!ec && abs.has_parent_path()) ? abs.parent_path()
                                                  : exe_path.parent_path();
        }
        return {};
    };

    auto check_relative_paths =
        [](const std::filesystem::path& base)
            -> std::optional<std::filesystem::path> {
        if (base.empty()) {
            return std::nullopt;
        }
        const auto sibling = base / "jumpup-nethelper";
        if (is_executable_file(sibling)) {
            return sibling;
        }
        if (base.has_parent_path() && base != base.root_path()) {
            const std::filesystem::path prefix = base.parent_path();
            const auto rel_libexec =
                prefix / "libexec" / "jumpup" / "jumpup-nethelper";
            if (is_executable_file(rel_libexec)) {
                return rel_libexec;
            }
            const auto rel_lib =
                prefix / "lib" / "jumpup" / "jumpup-nethelper";
            if (is_executable_file(rel_lib)) {
                return rel_lib;
            }
        }
        return std::nullopt;
    };

    const std::filesystem::path base = resolve_daemon_base();
    if (prefer_sibling) {
        if (auto rel = check_relative_paths(base); rel.has_value()) {
            return rel;
        }
    }

#ifdef JUMPUP_NETHELPER_INSTALL_PATH
    {
        const std::filesystem::path install_path(JUMPUP_NETHELPER_INSTALL_PATH);
        if (is_executable_file(install_path)) {
            return install_path;
        }
    }
#endif
    static constexpr const char* kHostInstallPaths[] = {
        "/usr/local/libexec/jumpup/jumpup-nethelper",
        "/usr/libexec/jumpup/jumpup-nethelper",
        "/usr/lib/jumpup/jumpup-nethelper",
    };
    for (const char* host_path : kHostInstallPaths) {
        const std::filesystem::path candidate(host_path);
        if (is_executable_file(candidate)) {
            return candidate;
        }
    }

    if (!prefer_sibling) {
        if (auto rel = check_relative_paths(base); rel.has_value()) {
            return rel;
        }
    }
    return find_in_path("jumpup-nethelper");
}

std::optional<std::filesystem::path> find_pkexec_binary() {
    return find_in_path("pkexec");
}

}  // namespace jumpup::nethelper
