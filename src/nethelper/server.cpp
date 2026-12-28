#include "jumpup/nethelper/server.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <grp.h>
#include <limits>
#include <poll.h>
#include <pwd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <utility>

namespace jumpup::nethelper {

namespace {

constexpr std::size_t kMaxTxBufferBytes = 1024u * 1024u;
constexpr std::size_t kMaxPosixLookupBufBytes = 1024u * 1024u;

bool posix_lookup_group_gid(std::string_view group_name,
                            gid_t& out_gid) noexcept {
    if (group_name.empty() ||
        group_name.find('\0') != std::string_view::npos) {
        return false;
    }
    try {
        std::string gname(group_name);
        long sys_sz = ::sysconf(_SC_GETGR_R_SIZE_MAX);
        std::size_t buf_sz =
            (sys_sz > 0) ? static_cast<std::size_t>(sys_sz) : 4096u;
        buf_sz = std::clamp<std::size_t>(buf_sz, 1024u, kMaxPosixLookupBufBytes);

        std::vector<char> buf(buf_sz);
        struct group grp{};
        struct group* res = nullptr;
        while (true) {
            const int rc = ::getgrnam_r(gname.c_str(), &grp, buf.data(),
                                        buf.size(), &res);
            if (rc == 0) {
                if (res != nullptr) {
                    out_gid = res->gr_gid;
                    return true;
                }
                return false;
            }
            if (rc == ERANGE && buf.size() < kMaxPosixLookupBufBytes) {
                buf.resize(std::min(buf.size() * 2u, kMaxPosixLookupBufBytes));
                continue;
            }
            return false;
        }
    } catch (...) {
        return false;
    }
}

GroupLookupResult posix_lookup_group_membership(
    std::string_view group_name,
    uint32_t peer_uid,
    std::optional<uint32_t> peer_gid) noexcept {
    GroupLookupResult out{};
    gid_t target_gid = 0;
    if (!posix_lookup_group_gid(group_name, target_gid)) {
        return out;
    }
    out.group_exists = true;
    out.group_gid = static_cast<uint32_t>(target_gid);

    if (peer_gid.has_value() && *peer_gid == out.group_gid) {
        out.user_in_group = true;
        return out;
    }

    try {
        long sys_sz = ::sysconf(_SC_GETPW_R_SIZE_MAX);
        std::size_t buf_sz =
            (sys_sz > 0) ? static_cast<std::size_t>(sys_sz) : 4096u;
        buf_sz = std::clamp<std::size_t>(buf_sz, 1024u, kMaxPosixLookupBufBytes);

        std::vector<char> buf(buf_sz);
        struct passwd pwd{};
        struct passwd* res = nullptr;
        while (true) {
            const int rc = ::getpwuid_r(static_cast<uid_t>(peer_uid), &pwd,
                                        buf.data(), buf.size(), &res);
            if (rc == 0) {
                break;
            }
            if (rc == ERANGE && buf.size() < kMaxPosixLookupBufBytes) {
                buf.resize(std::min(buf.size() * 2u, kMaxPosixLookupBufBytes));
                continue;
            }
            return out;
        }
        if (res == nullptr || res->pw_name == nullptr) {
            return out;
        }
        if (res->pw_gid == target_gid) {
            out.user_in_group = true;
            return out;
        }

        int ngroups = 32;
        std::vector<gid_t> groups(static_cast<std::size_t>(ngroups));
        int grc = ::getgrouplist(res->pw_name, res->pw_gid, groups.data(),
                                 &ngroups);
        if (grc < 0 && ngroups > 0 && ngroups <= 65536) {
            groups.resize(static_cast<std::size_t>(ngroups));
            grc = ::getgrouplist(res->pw_name, res->pw_gid, groups.data(),
                                 &ngroups);
        }
        if (grc >= 0 && ngroups > 0) {
            const auto count =
                std::min<std::size_t>(static_cast<std::size_t>(ngroups),
                                      groups.size());
            for (std::size_t i = 0; i < count; ++i) {
                if (groups[i] == target_gid) {
                    out.user_in_group = true;
                    break;
                }
            }
        }
    } catch (...) {
        out.user_in_group = false;
    }
    return out;
}

int set_nonblock_cloexec(int fd) noexcept {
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

int create_wake_pipe_fds(int fds[2]) noexcept {
#if defined(__linux__)
    if (::pipe2(fds, O_NONBLOCK | O_CLOEXEC) == 0) {
        return 0;
    }
    return -1;
#else
    if (::pipe(fds) != 0) {
        return -1;
    }
    if (set_nonblock_cloexec(fds[0]) != 0 ||
        set_nonblock_cloexec(fds[1]) != 0) {
        const int saved = errno;
        ::close(fds[0]);
        ::close(fds[1]);
        fds[0] = -1;
        fds[1] = -1;
        errno = saved;
        return -1;
    }
    return 0;
#endif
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

std::string make_error_line(uint64_t id, int err_no, std::string msg) {
    ResponseMessage resp{};
    resp.id = id;
    resp.ok = false;
    resp.error = common::Error{err_no, std::move(msg)};
    auto line = serialize_response_line(resp);
    if (line) {
        return std::move(line.value());
    }
    return "{\"id\":" + std::to_string(id) +
           ",\"ok\":false,\"error\":{\"errno\":" + std::to_string(err_no) +
           ",\"message\":\"internal serialization error\"}}\n";
}

}  // namespace

struct NethelperServer::ClientConn {
    uint64_t id = 0;
    int read_fd = -1;
    int write_fd = -1;
    bool is_socket = true;
    uint32_t peer_uid = 0;
    uint32_t peer_pid = 0;
    bool peer_authorized = true;
    bool close_after_flush = false;
    bool closing = false;
    std::string rx_buf{};
    std::optional<std::chrono::steady_clock::time_point> partial_line_started_at{};
    std::optional<std::chrono::steady_clock::time_point> flush_deadline{};
    std::string tx_buf{};
};

NethelperServer::NethelperServer(std::shared_ptr<INethelperBackend> backend,
                                 NethelperServerOptions options)
    : backend_(std::move(backend)), options_(std::move(options)) {}

NethelperServer::~NethelperServer() {
    stop();
}

bool NethelperServer::is_peer_authorized(uint32_t uid,
                                         std::optional<uint32_t> gid,
                                         bool is_socket) const noexcept {
    if (!options_.enforce_peer_uid_policy) {
        return true;
    }
    if (uid == 0u) {
        return true;
    }
    if (std::find(options_.allowed_uids.begin(),
                  options_.allowed_uids.end(),
                  uid) != options_.allowed_uids.end()) {
        return true;
    }
    if (!is_socket) {
        return uid >= 1000u;
    }
    if (options_.allowed_group.empty() ||
        options_.allowed_group.find('\0') != std::string::npos) {
        return false;
    }
    try {
        const GroupLookupResult res =
            options_.group_lookup_fn
                ? options_.group_lookup_fn(options_.allowed_group, uid, gid)
                : posix_lookup_group_membership(options_.allowed_group, uid,
                                                gid);
        if (!res.group_exists) {
            return false;
        }
        if (gid.has_value() && *gid == res.group_gid) {
            return true;
        }
        return res.user_in_group;
    } catch (...) {
        return false;
    }
}

bool NethelperServer::is_peer_uid_authorized(uint32_t uid) const noexcept {
    return is_peer_authorized(uid, std::nullopt, true);
}

common::Result<void> NethelperServer::create_wake_pipe() {
    if (wake_read_fd_ >= 0) {
        return common::Result<void>::ok();
    }
    int fds[2]{-1, -1};
    if (create_wake_pipe_fds(fds) != 0) {
        return common::Result<void>::err(
            common::Error::from_errno(errno, "create wake pipe"));
    }
    wake_read_fd_ = fds[0];
    wake_write_fd_.store(fds[1], std::memory_order_release);
    return common::Result<void>::ok();
}

common::Result<void> NethelperServer::prepare_unix_socket() {
    if (options_.socket_path.empty()) {
        return common::Result<void>::err(
            EINVAL, "nethelper socket_path must not be empty");
    }
    if (options_.allowed_group.find('\0') != std::string::npos) {
        return common::Result<void>::err(
            EINVAL, "nethelper allowed_group must not contain NUL");
    }
    const std::string path_str = options_.socket_path.string();
    struct sockaddr_un addr{};
    if (path_str.size() >= sizeof(addr.sun_path)) {
        return common::Result<void>::err(
            ENAMETOOLONG, "nethelper socket_path exceeds sun_path limit");
    }
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, path_str.data(), path_str.size());

    struct stat st{};
    if (::lstat(path_str.c_str(), &st) == 0) {
        if (!S_ISSOCK(st.st_mode)) {
            return common::Result<void>::err(
                EEXIST,
                "path exists and is not a socket: " + path_str);
        }

        const int probe_fd =
            ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        if (probe_fd < 0) {
            return common::Result<void>::err(
                common::Error::from_errno(errno, "socket(probe)"));
        }
        const int rc = ::connect(
            probe_fd, reinterpret_cast<const struct sockaddr*>(&addr),
            sizeof(addr));
        if (rc == 0) {
            ::close(probe_fd);
            return common::Result<void>::err(
                EADDRINUSE, "another jumpup-nethelper is already listening");
        }
        int conn_err = errno;
        if (conn_err == EINPROGRESS || conn_err == EAGAIN) {
            struct pollfd pfd{};
            pfd.fd = probe_fd;
            pfd.events = POLLOUT;
            const int prc = ::poll(&pfd, 1, 100);
            if (prc > 0) {
                int so_err = 0;
                socklen_t slen = sizeof(so_err);
                if (::getsockopt(probe_fd, SOL_SOCKET, SO_ERROR, &so_err,
                                 &slen) == 0) {
                    conn_err = so_err;
                }
            } else if (prc == 0) {
                conn_err = 0;  // Pending handshake implies live listener
            }
        }
        ::close(probe_fd);

        if (conn_err == 0) {
            return common::Result<void>::err(
                EADDRINUSE, "another jumpup-nethelper is already listening");
        }
        if (conn_err == ECONNREFUSED) {
            if (::unlink(path_str.c_str()) != 0 && errno != ENOENT) {
                return common::Result<void>::err(
                    common::Error::from_errno(errno, "unlink stale socket"));
            }
        } else if (conn_err != ENOENT) {
            return common::Result<void>::err(
                common::Error::from_errno(conn_err, "probe existing socket"));
        }
    } else if (errno != ENOENT) {
        return common::Result<void>::err(
            common::Error::from_errno(errno, "lstat socket_path"));
    }

    const int lfd =
        ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (lfd < 0) {
        return common::Result<void>::err(
            common::Error::from_errno(errno, "socket(AF_UNIX)"));
    }
    if (::bind(lfd, reinterpret_cast<const struct sockaddr*>(&addr),
               sizeof(addr)) != 0) {
        const int saved = errno;
        ::close(lfd);
        return common::Result<void>::err(
            common::Error::from_errno(saved, "bind(" + path_str + ")"));
    }

    if (::chmod(path_str.c_str(), 0600) != 0) {
        const int saved = errno;
        ::close(lfd);
        (void)::unlink(path_str.c_str());
        return common::Result<void>::err(
            common::Error::from_errno(saved, "chmod(0600, " + path_str + ")"));
    }

    struct stat post_st{};
    if (::lstat(path_str.c_str(), &post_st) != 0) {
        const int saved = errno;
        ::close(lfd);
        return common::Result<void>::err(
            common::Error::from_errno(saved, "lstat(" + path_str + ")"));
    }
    if (!S_ISSOCK(post_st.st_mode)) {
        ::close(lfd);
        return common::Result<void>::err(
            EEXIST, "bound path is not a socket: " + path_str);
    }

    mode_t target_mode = static_cast<mode_t>(options_.socket_mode);
    if (!options_.allowed_group.empty()) {
        gid_t group_gid = 0;
        if (posix_lookup_group_gid(options_.allowed_group, group_gid)) {
            if (::lchown(path_str.c_str(), static_cast<uid_t>(-1),
                         group_gid) != 0) {
                const int saved = errno;
                if (options_.require_socket_group_chown || ::geteuid() == 0) {
                    ::close(lfd);
                    (void)::unlink(path_str.c_str());
                    return common::Result<void>::err(
                        common::Error::from_errno(
                            saved, "lchown(" + path_str + ")"));
                }
                target_mode = 0600;
            }
        } else {
            if (options_.require_socket_group_chown) {
                ::close(lfd);
                (void)::unlink(path_str.c_str());
                return common::Result<void>::err(
                    ENOENT,
                    "socket group '" + options_.allowed_group +
                        "' does not exist");
            }
            target_mode = 0600;
        }
    }

    if (::chmod(path_str.c_str(), target_mode) != 0) {
        const int saved = errno;
        ::close(lfd);
        (void)::unlink(path_str.c_str());
        return common::Result<void>::err(
            common::Error::from_errno(saved, "chmod(" + path_str + ")"));
    }

    if (::listen(lfd, 16) != 0) {
        const int saved = errno;
        ::close(lfd);
        (void)::unlink(path_str.c_str());
        return common::Result<void>::err(
            common::Error::from_errno(saved, "listen(" + path_str + ")"));
    }

    listen_fd_ = lfd;
    we_bound_socket_ = true;
    return common::Result<void>::ok();
}

common::Result<void> NethelperServer::prepare_adopted_socket() {
    if (options_.adopted_listen_fd < 0) {
        return common::Result<void>::err(
            EBADF, "adopted_listen_fd must be non-negative");
    }
    struct stat st{};
    if (::fstat(options_.adopted_listen_fd, &st) != 0) {
        return common::Result<void>::err(
            common::Error::from_errno(errno, "fstat(adopted_listen_fd)"));
    }
    if (!S_ISSOCK(st.st_mode)) {
        return common::Result<void>::err(
            ENOTSOCK, "adopted_listen_fd is not a socket");
    }
    if (set_nonblock_cloexec(options_.adopted_listen_fd) != 0) {
        return common::Result<void>::err(
            common::Error::from_errno(errno, "fcntl(adopted_listen_fd)"));
    }
    listen_fd_ = options_.adopted_listen_fd;
    we_bound_socket_ = false;
    return common::Result<void>::ok();
}

common::Result<void> NethelperServer::prepare_stdio() {
    if (options_.stdio_read_fd < 0 || options_.stdio_write_fd < 0) {
        return common::Result<void>::err(
            EBADF, "stdio_read_fd and stdio_write_fd must be valid");
    }
    if (set_nonblock_cloexec(options_.stdio_read_fd) != 0 ||
        set_nonblock_cloexec(options_.stdio_write_fd) != 0) {
        return common::Result<void>::err(
            common::Error::from_errno(errno, "fcntl(stdio fds)"));
    }

    auto conn = std::make_unique<ClientConn>();
    conn->id = next_conn_id_++;
    conn->read_fd = options_.stdio_read_fd;
    conn->write_fd = options_.stdio_write_fd;
    conn->is_socket = false;
    conn->peer_uid = options_.stdio_peer_uid.value_or(
        static_cast<uint32_t>(::getuid()));
    conn->peer_pid = static_cast<uint32_t>(::getpid());
    conn->peer_authorized =
        is_peer_authorized(conn->peer_uid, std::nullopt, false);
    clients_.push_back(std::move(conn));
    return common::Result<void>::ok();
}

common::Result<void> NethelperServer::prepare() {
    if (prepared_) {
        return common::Result<void>::ok();
    }
    if (!backend_) {
        return common::Result<void>::err(
            EINVAL, "NethelperServer requires non-null INethelperBackend");
    }

    stop_requested_.store(false, std::memory_order_release);
    if (const auto wres = create_wake_pipe(); !wres) {
        return wres;
    }

    common::Result<void> res = common::Result<void>::ok();
    switch (options_.mode) {
        case NethelperServerOptions::Mode::UnixSocket:
            res = prepare_unix_socket();
            break;
        case NethelperServerOptions::Mode::AdoptedSocket:
            res = prepare_adopted_socket();
            break;
        case NethelperServerOptions::Mode::Stdio:
            res = prepare_stdio();
            break;
    }
    if (!res) {
        cleanup_resources();
        return res;
    }

    prepared_ = true;
    return common::Result<void>::ok();
}

int NethelperServer::run() {
    if (!prepared_) {
        const auto prep = prepare();
        if (!prep) {
            return 1;
        }
    }
    running_.store(true, std::memory_order_release);
    run_loop();
    running_.store(false, std::memory_order_release);
    cleanup_resources();
    return 0;
}

common::Result<void> NethelperServer::start() {
    if (running_.load(std::memory_order_acquire) || worker_.joinable()) {
        return common::Result<void>::err(
            EALREADY, "NethelperServer is already running");
    }
    const auto prep = prepare();
    if (!prep) {
        return prep;
    }
    running_.store(true, std::memory_order_release);
    worker_ = std::thread([this]() {
        run_loop();
        running_.store(false, std::memory_order_release);
        cleanup_resources();
    });
    return common::Result<void>::ok();
}

void NethelperServer::request_stop() noexcept {
    stop_requested_.store(true, std::memory_order_release);
    const int wfd = wake_write_fd_.load(std::memory_order_acquire);
    if (wfd >= 0) {
        const uint8_t b = 1u;
        const ssize_t rc = ::write(wfd, &b, 1u);
        (void)rc;
    }
}

void NethelperServer::stop() {
    request_stop();
    if (worker_.joinable()) {
        worker_.join();
    }
    if (!running_.load(std::memory_order_acquire)) {
        cleanup_resources();
    }
}

void NethelperServer::cleanup_resources() noexcept {
    if (dirty_ && backend_) {
        (void)backend_->teardown();
        dirty_ = false;
    }
    active_owner_id_ = 0;

    for (auto& c : clients_) {
        if (c->read_fd >= 0) {
            ::close(c->read_fd);
        }
        if (c->write_fd >= 0 && c->write_fd != c->read_fd) {
            ::close(c->write_fd);
        }
    }
    clients_.clear();

    if (listen_fd_ >= 0) {
        ::close(listen_fd_);
        listen_fd_ = -1;
    }
    if (we_bound_socket_ && options_.unlink_socket_on_exit &&
        !options_.socket_path.empty()) {
        (void)::unlink(options_.socket_path.string().c_str());
    }
    we_bound_socket_ = false;

    const int wfd = wake_write_fd_.exchange(-1, std::memory_order_acq_rel);
    if (wfd >= 0) {
        ::close(wfd);
    }
    if (wake_read_fd_ >= 0) {
        ::close(wake_read_fd_);
        wake_read_fd_ = -1;
    }
    prepared_ = false;
}

void NethelperServer::accept_pending_clients() {
    if (listen_fd_ < 0) {
        return;
    }
    while (true) {
#if defined(__linux__)
        const int cfd = ::accept4(listen_fd_, nullptr, nullptr,
                                  SOCK_NONBLOCK | SOCK_CLOEXEC);
#else
        const int cfd = ::accept(listen_fd_, nullptr, nullptr);
#endif
        if (cfd < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                break;
            }
            break;
        }
#if !defined(__linux__)
        if (set_nonblock_cloexec(cfd) != 0) {
            ::close(cfd);
            continue;
        }
#endif
        if (clients_.size() >= kMaxClients) {
            ::close(cfd);
            continue;
        }

        struct ucred cred{};
        socklen_t cred_len = sizeof(cred);
        if (::getsockopt(cfd, SOL_SOCKET, SO_PEERCRED, &cred, &cred_len) != 0 ||
            cred_len != sizeof(cred) ||
            cred.uid == static_cast<uid_t>(-1) ||
            cred.gid == static_cast<gid_t>(-1)) {
            ::close(cfd);
            continue;
        }

        auto conn = std::make_unique<ClientConn>();
        conn->id = next_conn_id_++;
        conn->read_fd = cfd;
        conn->write_fd = cfd;
        conn->is_socket = true;
        conn->peer_uid = static_cast<uint32_t>(cred.uid);
        conn->peer_pid = static_cast<uint32_t>(cred.pid);
        conn->peer_authorized = is_peer_authorized(
            conn->peer_uid, static_cast<uint32_t>(cred.gid), true);
        clients_.push_back(std::move(conn));
    }
}

void NethelperServer::flush_client_tx(ClientConn& conn) {
    while (!conn.tx_buf.empty()) {
        const ssize_t n =
            conn.is_socket
                ? ::send(conn.write_fd, conn.tx_buf.data(), conn.tx_buf.size(),
                         MSG_NOSIGNAL)
                : write_pipe_nosigpipe(conn.write_fd, conn.tx_buf.data(),
                                       conn.tx_buf.size());
        if (n > 0) {
            conn.tx_buf.erase(0, static_cast<std::size_t>(n));
            continue;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            break;
        }
        conn.closing = true;
        conn.tx_buf.clear();
        break;
    }
    if (conn.close_after_flush && conn.tx_buf.empty()) {
        conn.closing = true;
    }
}

ResponseMessage NethelperServer::dispatch_request(ClientConn& conn,
                                                  const RequestMessage& req,
                                                  bool& close_after_flush) {
    ResponseMessage resp{};
    resp.id = req.id;

    if (!conn.peer_authorized) {
        resp.ok = false;
        if (conn.is_socket) {
            const std::string group_label =
                options_.allowed_group.empty() ? std::string("<none>")
                                               : options_.allowed_group;
            resp.error = common::Error{
                EPERM,
                "peer UID " + std::to_string(conn.peer_uid) +
                    " is not authorized to access jumpup-nethelper (must be "
                    "root or member of '" +
                    group_label + "' group)"};
        } else {
            resp.error = common::Error{
                EPERM,
                "peer UID " + std::to_string(conn.peer_uid) +
                    " is not authorized to access jumpup-nethelper"};
        }
        close_after_flush = true;
        return resp;
    }

    if (is_mutating_operation(req.op)) {
        if (active_owner_id_ != 0 && active_owner_id_ != conn.id) {
            resp.ok = false;
            resp.error =
                common::Error{EBUSY, "another JumpUp session owns nethelper"};
            return resp;
        }

        if (req.op == Operation::ApplyWanRoute) {
            const auto& spec = std::get<platform::WanRouteSpec>(req.params);
            if (conn.peer_uid != 0u && spec.uid.has_value() &&
                *spec.uid != conn.peer_uid) {
                resp.ok = false;
                resp.error = common::Error{
                    EPERM,
                    "unprivileged client cannot set route uid to another user"};
                return resp;
            }
        }

        if (req.op == Operation::SyncAntileak) {
            const auto& policy = std::get<platform::AntileakPolicy>(req.params);
            if (conn.peer_uid != 0u) {
                if (policy.strict_unmarked) {
                    resp.ok = false;
                    resp.error = common::Error{
                        EPERM,
                        "strict_unmarked requires root/CAP_NET_ADMIN privilege"};
                    return resp;
                }
                if (policy.uid.has_value() && *policy.uid != conn.peer_uid) {
                    resp.ok = false;
                    resp.error = common::Error{
                        EPERM,
                        "unprivileged client cannot set antileak uid to "
                        "another user"};
                    return resp;
                }
            }
        }

        active_owner_id_ = conn.id;
        if (req.op != Operation::Teardown) {
            dirty_ = true;
        }
    }

    switch (req.op) {
        case Operation::Ping: {
            PingResult pr{};
            pr.protocol_version = kProtocolVersion;
            pr.pid = static_cast<uint32_t>(::getpid());
            pr.euid = static_cast<uint32_t>(::geteuid());
            pr.has_cap_net_admin = backend_->has_cap_net_admin();
            resp.ok = true;
            resp.result = to_json(pr);
            return resp;
        }
        case Operation::ApplyWanRoute: {
            const auto& spec = std::get<platform::WanRouteSpec>(req.params);
            const auto res = backend_->apply_wan_route(spec);
            if (!res) {
                resp.ok = false;
                resp.error = res.error();
            } else {
                resp.ok = true;
                resp.result = to_json(res.value());
            }
            return resp;
        }
        case Operation::RemoveWanRoute: {
            const auto& rreq = std::get<RemoveWanRouteRequest>(req.params);
            const auto res = backend_->remove_wan_route(rreq);
            if (!res) {
                resp.ok = false;
                resp.error = res.error();
            } else {
                resp.ok = true;
                resp.result = JsonValue::object();
            }
            return resp;
        }
        case Operation::SyncAntileak: {
            const auto& policy = std::get<platform::AntileakPolicy>(req.params);
            const auto res = backend_->sync_antileak(policy);
            if (!res) {
                resp.ok = false;
                resp.error = res.error();
            } else {
                resp.ok = true;
                resp.result = to_json(res.value());
            }
            return resp;
        }
        case Operation::Teardown: {
            const auto res = backend_->teardown();
            if (!res) {
                resp.ok = false;
                resp.error = res.error();
            } else {
                dirty_ = false;
                resp.ok = true;
                resp.result = JsonValue::object();
            }
            return resp;
        }
        case Operation::Status: {
            const auto res = backend_->status();
            if (!res) {
                resp.ok = false;
                resp.error = res.error();
            } else {
                resp.ok = true;
                resp.result = to_json(res.value());
            }
            return resp;
        }
        case Operation::MptcpSyncFwmarkRule: {
            const auto& spec = std::get<MptcpFwmarkRuleSpec>(req.params);
            const auto res = backend_->mptcp_sync_fwmark_rule(spec);
            if (!res) {
                resp.ok = false;
                resp.error = res.error();
            } else {
                resp.ok = true;
                resp.result = JsonValue::object();
            }
            return resp;
        }
        case Operation::MptcpRemoveFwmarkRule: {
            const auto& spec = std::get<MptcpRemoveFwmarkRuleSpec>(req.params);
            const auto res = backend_->mptcp_remove_fwmark_rule(spec);
            if (!res) {
                resp.ok = false;
                resp.error = res.error();
            } else {
                resp.ok = true;
                resp.result = JsonValue::object();
            }
            return resp;
        }
        case Operation::MptcpSyncEndpoints: {
            const auto& spec = std::get<MptcpEndpointSyncSpec>(req.params);
            const auto res = backend_->mptcp_sync_endpoints(spec);
            if (!res) {
                resp.ok = false;
                resp.error = res.error();
            } else {
                resp.ok = true;
                resp.result = JsonValue::object();
            }
            return resp;
        }
        case Operation::MptcpFlushEndpoints: {
            const auto res = backend_->mptcp_flush_endpoints();
            if (!res) {
                resp.ok = false;
                resp.error = res.error();
            } else {
                resp.ok = true;
                resp.result = JsonValue::object();
            }
            return resp;
        }
    }
    resp.ok = false;
    resp.error = common::Error{ENOSYS, "unknown operation"};
    return resp;
}

void NethelperServer::handle_client_io(ClientConn& conn, short revents) {
    if ((revents & POLLNVAL) != 0) {
        conn.closing = true;
        return;
    }

    if ((revents & POLLIN) != 0 && !conn.close_after_flush && !conn.closing) {
        char buf[4096]{};
        bool eof_seen = false;
        while (true) {
            const ssize_t n = ::read(conn.read_fd, buf, sizeof(buf));
            if (n > 0) {
                conn.rx_buf.append(buf, static_cast<std::size_t>(n));

                while (!conn.close_after_flush) {
                    const std::size_t nl = conn.rx_buf.find('\n');
                    if (nl == std::string::npos) {
                        break;
                    }
                    const std::size_t line_bytes = nl + 1u;
                    if (line_bytes > kMaxMessageBytes) {
                        conn.tx_buf.append(make_error_line(
                            0, EMSGSIZE,
                            "request line exceeds 65536 byte limit"));
                        conn.close_after_flush = true;
                        conn.flush_deadline =
                            std::chrono::steady_clock::now() +
                            std::chrono::milliseconds(500);
                        conn.rx_buf.clear();
                        break;
                    }

                    const std::string_view line_view(conn.rx_buf.data(), nl);
                    if (line_view.find('\0') != std::string_view::npos) {
                        conn.tx_buf.append(make_error_line(
                            0, EINVAL, "NUL byte in request line"));
                        conn.close_after_flush = true;
                        conn.flush_deadline =
                            std::chrono::steady_clock::now() +
                            std::chrono::milliseconds(500);
                        conn.rx_buf.clear();
                        break;
                    }

                    const auto req_res = parse_request_line(line_view);
                    conn.rx_buf.erase(0, line_bytes);

                    if (!req_res) {
                        conn.tx_buf.append(make_error_line(
                            0, req_res.error().err_no, req_res.error().message));
                        if (!conn.peer_authorized) {
                            conn.close_after_flush = true;
                            conn.flush_deadline =
                                std::chrono::steady_clock::now() +
                                std::chrono::milliseconds(500);
                        }
                    } else {
                        bool close_after = false;
                        const ResponseMessage resp = dispatch_request(
                            conn, req_res.value(), close_after);
                        auto ser = serialize_response_line(resp);
                        if (ser) {
                            conn.tx_buf.append(ser.value());
                        } else {
                            conn.tx_buf.append(make_error_line(
                                resp.id, ser.error().err_no,
                                ser.error().message));
                        }
                        if (close_after) {
                            conn.close_after_flush = true;
                            conn.flush_deadline =
                                std::chrono::steady_clock::now() +
                                std::chrono::milliseconds(500);
                        }
                    }

                    if (conn.tx_buf.size() > kMaxTxBufferBytes) {
                        conn.closing = true;
                        conn.tx_buf.clear();
                        break;
                    }
                }

                if (!conn.close_after_flush &&
                    conn.rx_buf.size() > kMaxMessageBytes) {
                    conn.tx_buf.append(make_error_line(
                        0, EMSGSIZE, "request line exceeds 65536 byte limit"));
                    conn.close_after_flush = true;
                    conn.flush_deadline =
                        std::chrono::steady_clock::now() +
                        std::chrono::milliseconds(500);
                    conn.rx_buf.clear();
                }

                if (conn.rx_buf.empty() || conn.close_after_flush) {
                    conn.partial_line_started_at.reset();
                } else if (!conn.partial_line_started_at.has_value()) {
                    conn.partial_line_started_at =
                        std::chrono::steady_clock::now();
                }

                if (conn.closing || conn.close_after_flush) {
                    break;
                }
                continue;
            }
            if (n == 0) {
                eof_seen = true;
                break;
            }
            if (errno == EINTR) {
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                break;
            }
            conn.closing = true;
            break;
        }
        if (eof_seen && conn.tx_buf.empty()) {
            conn.closing = true;
        } else if (eof_seen && !conn.tx_buf.empty()) {
            conn.close_after_flush = true;
            if (!conn.flush_deadline.has_value()) {
                conn.flush_deadline = std::chrono::steady_clock::now() +
                                      std::chrono::milliseconds(500);
            }
        }
    }

    if ((revents & (POLLERR | POLLHUP)) != 0 && (revents & POLLIN) == 0) {
        if (conn.tx_buf.empty() || (revents & POLLERR) != 0) {
            conn.closing = true;
        } else {
            conn.close_after_flush = true;
            if (!conn.flush_deadline.has_value()) {
                conn.flush_deadline = std::chrono::steady_clock::now() +
                                      std::chrono::milliseconds(500);
            }
        }
    }

    if (!conn.closing && !conn.tx_buf.empty()) {
        flush_client_tx(conn);
    }
}

void NethelperServer::close_client_at(std::size_t idx) {
    auto& c = clients_[idx];
    if (c->id == active_owner_id_) {
        if (dirty_ && backend_) {
            (void)backend_->teardown();
            dirty_ = false;
        }
        active_owner_id_ = 0;
    }
    if (c->read_fd >= 0) {
        ::close(c->read_fd);
    }
    if (c->write_fd >= 0 && c->write_fd != c->read_fd) {
        ::close(c->write_fd);
    }
    clients_.erase(clients_.begin() + static_cast<std::ptrdiff_t>(idx));
}

void NethelperServer::run_loop() {
    std::optional<std::chrono::steady_clock::time_point> idle_since;

    while (!stop_requested_.load(std::memory_order_acquire)) {
        const auto now = std::chrono::steady_clock::now();

        // Enforce partial-line timeout and flush deadlines before polling.
        for (auto& c : clients_) {
            if (!c->closing && !c->close_after_flush &&
                c->partial_line_started_at.has_value()) {
                const auto elapsed =
                    std::chrono::duration_cast<std::chrono::milliseconds>(
                        now - *c->partial_line_started_at)
                        .count();
                if (elapsed >= static_cast<int64_t>(
                                   options_.partial_line_timeout_ms)) {
                    c->tx_buf.append(make_error_line(
                        0, ETIMEDOUT, "partial line read timeout"));
                    c->close_after_flush = true;
                    c->partial_line_started_at.reset();
                    flush_client_tx(*c);
                    if (!c->tx_buf.empty()) {
                        c->flush_deadline =
                            now + std::chrono::milliseconds(100);
                    }
                }
            }
            if (!c->closing && c->close_after_flush &&
                c->flush_deadline.has_value() && now >= *c->flush_deadline) {
                c->closing = true;
            }
        }

        for (std::size_t i = clients_.size(); i > 0u; --i) {
            if (clients_[i - 1u]->closing) {
                close_client_at(i - 1u);
            }
        }

        if (options_.mode == NethelperServerOptions::Mode::Stdio &&
            clients_.empty()) {
            break;
        }

        if (options_.idle_exit_sec > 0u && clients_.empty() && !dirty_) {
            if (!idle_since.has_value()) {
                idle_since = now;
            } else {
                const auto idle_elapsed =
                    std::chrono::duration_cast<std::chrono::seconds>(
                        now - *idle_since)
                        .count();
                if (idle_elapsed >=
                    static_cast<int64_t>(options_.idle_exit_sec)) {
                    break;
                }
            }
        } else {
            idle_since.reset();
        }

        int timeout_ms = -1;
        auto consider_deadline =
            [&](std::chrono::steady_clock::time_point deadline) {
                const auto rem =
                    std::chrono::duration_cast<std::chrono::milliseconds>(
                        deadline - now)
                        .count();
                const int clamped = static_cast<int>(
                    std::clamp<long long>(rem, 1, 600000));
                if (timeout_ms < 0 || clamped < timeout_ms) {
                    timeout_ms = clamped;
                }
            };

        for (const auto& c : clients_) {
            if (c->partial_line_started_at.has_value()) {
                consider_deadline(
                    *c->partial_line_started_at +
                    std::chrono::milliseconds(options_.partial_line_timeout_ms));
            }
            if (c->flush_deadline.has_value()) {
                consider_deadline(*c->flush_deadline);
            }
        }
        if (idle_since.has_value()) {
            consider_deadline(*idle_since +
                              std::chrono::seconds(options_.idle_exit_sec));
        }

        std::vector<struct pollfd> pfds;
        pfds.reserve(2u + clients_.size() * 2u);

        const std::size_t wake_idx = pfds.size();
        pfds.push_back(pollfd{wake_read_fd_, POLLIN, 0});

        std::size_t listen_idx = static_cast<std::size_t>(-1);
        if (listen_fd_ >= 0) {
            listen_idx = pfds.size();
            pfds.push_back(pollfd{listen_fd_, POLLIN, 0});
        }

        struct ClientPollIndices {
            std::size_t read_idx = static_cast<std::size_t>(-1);
            std::size_t write_idx = static_cast<std::size_t>(-1);
        };
        std::vector<ClientPollIndices> client_pfds(clients_.size());
        for (std::size_t i = 0; i < clients_.size(); ++i) {
            const auto& c = *clients_[i];
            if (c.read_fd == c.write_fd) {
                short ev = 0;
                if (!c.close_after_flush) {
                    ev |= POLLIN;
                }
                if (!c.tx_buf.empty()) {
                    ev |= POLLOUT;
                }
                client_pfds[i].read_idx = pfds.size();
                client_pfds[i].write_idx = pfds.size();
                pfds.push_back(pollfd{c.read_fd, ev, 0});
            } else {
                if (!c.close_after_flush) {
                    client_pfds[i].read_idx = pfds.size();
                    pfds.push_back(pollfd{c.read_fd, POLLIN, 0});
                }
                if (!c.tx_buf.empty()) {
                    client_pfds[i].write_idx = pfds.size();
                    pfds.push_back(pollfd{c.write_fd, POLLOUT, 0});
                }
            }
        }

        const int prc =
            ::poll(pfds.data(), static_cast<nfds_t>(pfds.size()), timeout_ms);
        if (prc < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }

        if ((pfds[wake_idx].revents & POLLIN) != 0) {
            uint8_t drain[64]{};
            while (::read(wake_read_fd_, drain, sizeof(drain)) > 0) {
            }
        }
        if (stop_requested_.load(std::memory_order_acquire)) {
            break;
        }

        for (std::size_t i = 0; i < clients_.size(); ++i) {
            auto& c = *clients_[i];
            const auto& idx = client_pfds[i];
            short rev = 0;
            if (idx.read_idx != static_cast<std::size_t>(-1)) {
                rev |= pfds[idx.read_idx].revents;
            }
            if (idx.write_idx != static_cast<std::size_t>(-1) &&
                idx.write_idx != idx.read_idx) {
                rev |= pfds[idx.write_idx].revents;
            }
            if (rev != 0) {
                handle_client_io(c, rev);
            }
        }

        for (std::size_t i = clients_.size(); i > 0u; --i) {
            if (clients_[i - 1u]->closing) {
                close_client_at(i - 1u);
            }
        }

        if (listen_idx != static_cast<std::size_t>(-1) &&
            (pfds[listen_idx].revents & POLLIN) != 0) {
            accept_pending_clients();
        }
    }
}

}  // namespace jumpup::nethelper
