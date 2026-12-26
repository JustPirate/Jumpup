#include "jumpup/stats/telemetry_stream.hpp"

#include "jumpup/stats/json.hpp"
#include "jumpup/stats/websocket.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace jumpup::stats {

namespace {

constexpr std::size_t kMaxClientQueueFrames = 8u;
constexpr std::size_t kMaxClientQueueBytes = 256u * 1024u;
constexpr std::size_t kMaxWsHeaderBytes = 16384u;
constexpr std::size_t kMaxWsControlFrameBytes = 65536u;

#if defined(_WIN32)

using SocketHandle = SOCKET;
constexpr SocketHandle kInvalidSocket = INVALID_SOCKET;

class WsaSessionGuard {
public:
    WsaSessionGuard() noexcept = default;
    ~WsaSessionGuard() { release(); }

    WsaSessionGuard(const WsaSessionGuard&) = delete;
    WsaSessionGuard& operator=(const WsaSessionGuard&) = delete;

    common::Result<void> acquire() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (acquired_) {
            return common::Result<void>::ok();
        }
        if (refcount_ == 0u) {
            WSADATA wsa{};
            const int rc = ::WSAStartup(MAKEWORD(2, 2), &wsa);
            if (rc != 0) {
                return common::Result<void>::err(
                    EIO, "WSAStartup(2.2) failed with code " + std::to_string(rc));
            }
        }
        ++refcount_;
        acquired_ = true;
        return common::Result<void>::ok();
    }

    void release() noexcept {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!acquired_) {
            return;
        }
        acquired_ = false;
        if (refcount_ > 0u) {
            --refcount_;
            if (refcount_ == 0u) {
                ::WSACleanup();
            }
        }
    }

private:
    bool acquired_ = false;
    static inline std::mutex mutex_{};
    static inline std::size_t refcount_ = 0;
};

int wsa_error_to_errno(int wsa_err) noexcept {
    switch (wsa_err) {
        case WSAEADDRINUSE:
            return EADDRINUSE;
        case WSAEADDRNOTAVAIL:
            return EADDRNOTAVAIL;
        case WSAEACCES:
            return EACCES;
        case WSAEINVAL:
            return EINVAL;
        case WSAEWOULDBLOCK:
            return EWOULDBLOCK;
        case WSAECONNRESET:
            return ECONNRESET;
        case WSAECONNABORTED:
            return ECONNABORTED;
        case WSAENOTCONN:
            return ENOTCONN;
        case WSAESHUTDOWN:
            return EPIPE;
        default:
            return EIO;
    }
}

void close_socket(SocketHandle s) noexcept {
    if (s != kInvalidSocket) {
        ::closesocket(s);
    }
}

bool set_nonblocking(SocketHandle s) noexcept {
    u_long mode = 1;
    return ::ioctlsocket(s, FIONBIO, &mode) == 0;
}

void configure_accepted_socket(SocketHandle s) noexcept {
    (void)set_nonblocking(s);
}

bool set_listen_socket_options(SocketHandle s) noexcept {
    BOOL opt = TRUE;
    return ::setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                        reinterpret_cast<const char*>(&opt), sizeof(opt)) == 0;
}

int last_socket_errno() noexcept {
    return wsa_error_to_errno(::WSAGetLastError());
}

bool is_would_block(int err) noexcept {
    return err == EWOULDBLOCK || err == EAGAIN;
}

int send_nonblocking(SocketHandle s, const char* data, std::size_t len) noexcept {
    const int chunk = static_cast<int>(
        std::min<std::size_t>(len, 65536u));
    return ::send(s, data, chunk, 0);
}

#else

using SocketHandle = int;
constexpr SocketHandle kInvalidSocket = -1;

void close_socket(SocketHandle fd) noexcept {
    if (fd >= 0) {
        ::close(fd);
    }
}

bool set_cloexec(SocketHandle fd) noexcept {
    const int flags = ::fcntl(fd, F_GETFD, 0);
    if (flags < 0) {
        return false;
    }
    return ::fcntl(fd, F_SETFD, flags | FD_CLOEXEC) == 0;
}

bool set_nonblocking(SocketHandle fd) noexcept {
    const int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags < 0) {
        return false;
    }
    return ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

void configure_accepted_socket(SocketHandle fd) noexcept {
    (void)set_cloexec(fd);
    (void)set_nonblocking(fd);
#if defined(__APPLE__)
    int one = 1;
    (void)::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#elif !defined(__linux__) && defined(SO_NOSIGPIPE)
    int one = 1;
    (void)::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
}

bool set_listen_socket_options(SocketHandle fd) noexcept {
    int one = 1;
    return ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one)) == 0;
}

int last_socket_errno() noexcept {
    return errno;
}

bool is_would_block(int err) noexcept {
    return err == EAGAIN || err == EWOULDBLOCK;
}

ssize_t send_nonblocking(SocketHandle fd,
                         const char* data,
                         std::size_t len) noexcept {
#if defined(__linux__)
    return ::send(fd, data, len, MSG_NOSIGNAL);
#elif defined(MSG_NOSIGNAL)
    return ::send(fd, data, len, MSG_NOSIGNAL);
#else
    return ::send(fd, data, len, 0);
#endif
}

#endif

std::string ascii_lower(std::string_view sv) {
    std::string out(sv.size(), '\0');
    for (std::size_t i = 0; i < sv.size(); ++i) {
        out[i] = static_cast<char>(
            std::tolower(static_cast<unsigned char>(sv[i])));
    }
    return out;
}

std::string_view trim_ascii(std::string_view sv) noexcept {
    while (!sv.empty() &&
           (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r')) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() &&
           (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r')) {
        sv.remove_suffix(1);
    }
    return sv;
}

bool header_has_token(std::string_view value, std::string_view token_lower) {
    std::size_t pos = 0;
    while (pos < value.size()) {
        const std::size_t comma = value.find(',', pos);
        const std::size_t end =
            (comma == std::string_view::npos) ? value.size() : comma;
        const std::string_view part = trim_ascii(value.substr(pos, end - pos));
        if (ascii_lower(part) == token_lower) {
            return true;
        }
        if (comma == std::string_view::npos) {
            break;
        }
        pos = comma + 1u;
    }
    return false;
}

struct ParsedBindAddr {
    int family = AF_INET;
    sockaddr_storage storage{};
#if defined(_WIN32)
    int addrlen = 0;
#else
    socklen_t addrlen = 0;
#endif
};

common::Result<ParsedBindAddr> parse_numeric_bind_addr(std::string_view bind_ip,
                                                       uint16_t port) {
    std::string effective =
        (bind_ip == "localhost") ? std::string("127.0.0.1")
                                 : std::string(bind_ip);
    if (effective.empty()) {
        return common::Result<ParsedBindAddr>::err(
            EINVAL, "ws_bind address must not be empty");
    }

    ParsedBindAddr out{};
    sockaddr_in sin4{};
    if (::inet_pton(AF_INET, effective.c_str(), &sin4.sin_addr) == 1) {
        sin4.sin_family = AF_INET;
        sin4.sin_port = htons(port);
        std::memcpy(&out.storage, &sin4, sizeof(sin4));
        out.family = AF_INET;
        out.addrlen = sizeof(sin4);
        return common::Result<ParsedBindAddr>::ok(out);
    }

    sockaddr_in6 sin6{};
    if (::inet_pton(AF_INET6, effective.c_str(), &sin6.sin6_addr) == 1) {
        sin6.sin6_family = AF_INET6;
        sin6.sin6_port = htons(port);
        std::memcpy(&out.storage, &sin6, sizeof(sin6));
        out.family = AF_INET6;
        out.addrlen = sizeof(sin6);
        return common::Result<ParsedBindAddr>::ok(out);
    }

    return common::Result<ParsedBindAddr>::err(
        EINVAL, "ws_bind must be a numeric IPv4/IPv6 literal or 'localhost'");
}

struct OutboundChunk {
    std::string data{};
    std::size_t offset = 0;
};

struct SocketClient {
    enum class Kind : uint8_t {
        WebSocket = 0,
        UnixIpc = 1
    };

    SocketHandle sock = kInvalidSocket;
    Kind kind = Kind::WebSocket;
    bool handshake_done = false;
    bool closing_after_flush = false;
    bool evict = false;

    std::string handshake_buf{};
    WsFrameDecoder decoder{kMaxWsControlFrameBytes, true};

    std::deque<OutboundChunk> send_queue{};
    std::size_t queued_bytes = 0;
    std::chrono::steady_clock::time_point last_periodic_push_at{};

    bool enqueue_bytes(std::string bytes) {
        if (evict || closing_after_flush) {
            return false;
        }
        if (send_queue.size() >= kMaxClientQueueFrames ||
            queued_bytes + bytes.size() > kMaxClientQueueBytes) {
            evict = true;
            return false;
        }
        queued_bytes += bytes.size();
        send_queue.push_back(OutboundChunk{std::move(bytes), 0u});
        return true;
    }

    bool enqueue_ws_frame(WsOpcode opcode, std::string_view payload) {
        const auto encoded = encode_ws_frame(opcode, payload, true);
        std::string s(reinterpret_cast<const char*>(encoded.data()),
                      encoded.size());
        return enqueue_bytes(std::move(s));
    }

    bool enqueue_ws_close(uint16_t code, std::string_view reason = {}) {
        const auto encoded = encode_ws_close_frame(code, reason);
        std::string s(reinterpret_cast<const char*>(encoded.data()),
                      encoded.size());
        const bool ok = enqueue_bytes(std::move(s));
        closing_after_flush = true;
        return ok;
    }
};

#if defined(_WIN32)
struct WinPipeClient {
    HANDLE pipe = INVALID_HANDLE_VALUE;
    OVERLAPPED overlap{};
    OVERLAPPED write_overlap{};
    bool connected = false;
    bool subscribed = false;
    bool connect_pending = false;
    bool write_pending = false;
    bool evict = false;
    std::deque<OutboundChunk> send_queue{};
    std::size_t queued_bytes = 0;
    std::chrono::steady_clock::time_point last_periodic_push_at{};

    bool enqueue_line(std::string line) {
        if (evict || !subscribed) {
            return false;
        }
        if (send_queue.size() >= kMaxClientQueueFrames ||
            queued_bytes + line.size() > kMaxClientQueueBytes) {
            evict = true;
            return false;
        }
        queued_bytes += line.size();
        send_queue.push_back(OutboundChunk{std::move(line), 0u});
        return true;
    }
};
#endif

}  // namespace

struct TelemetryStream::Impl {
    Impl(StatsAggregator& agg, TelemetryStreamOptions opts)
        : aggregator(agg), options(std::move(opts)) {
        if (options.push_interval.count() < 10) {
            options.push_interval = std::chrono::milliseconds(10);
        }
        if (options.max_clients == 0u) {
            options.max_clients = 64u;
        }
    }

    ~Impl() { stop(); }

    common::Result<void> start() {
        std::unique_lock<std::mutex> lock(lifecycle_mutex);
        while (stopping) {
            lifecycle_cv.wait(lock);
        }
        if (running.load(std::memory_order_acquire)) {
            return common::Result<void>::ok();
        }

#if defined(_WIN32)
        auto wsa_res = wsa_guard.acquire();
        if (!wsa_res) {
            return wsa_res;
        }
#endif

        auto fail_cleanup = [this]() {
            close_listeners_and_wakeup();
#if defined(_WIN32)
            close_win_pipes();
            wsa_guard.release();
#endif
            actual_ws_port.store(0, std::memory_order_release);
        };

        auto wake_res = create_wakeup_channel();
        if (!wake_res) {
            fail_cleanup();
            return wake_res;
        }

        if (options.enable_ws_server) {
            auto ws_res = bind_ws_listener();
            if (!ws_res) {
                fail_cleanup();
                return ws_res;
            }
        }

        if (options.enable_ipc_server) {
            auto ipc_res = bind_ipc_listener();
            if (!ipc_res) {
                fail_cleanup();
                return ipc_res;
            }
        }

        // Seed initial serialized snapshot.
        {
            const SystemSnapshot snap = aggregator.snapshot();
            const std::string json = dump_json(to_json(snap));
            std::lock_guard<std::mutex> slock(snapshot_mutex);
            latest_json = json;
            latest_sequence = snap.sequence;
        }

        notify_pending.store(false, std::memory_order_release);
        stop_requested.store(false, std::memory_order_release);
        running.store(true, std::memory_order_release);

        try {
            worker = std::thread([this]() { run_loop(); });
        } catch (...) {
            running.store(false, std::memory_order_release);
            stop_requested.store(true, std::memory_order_release);
            fail_cleanup();
            return common::Result<void>::err(
                ENOMEM, "failed to launch TelemetryStream worker thread");
        }

        return common::Result<void>::ok();
    }

    void stop() {
        std::unique_lock<std::mutex> lock(lifecycle_mutex);
        while (stopping) {
            lifecycle_cv.wait(lock);
        }
        if (!running.load(std::memory_order_acquire) && !worker.joinable()) {
            return;
        }
        stopping = true;
        stop_requested.store(true, std::memory_order_release);
        signal_wakeup(true);

        std::thread to_join = std::move(worker);
        lock.unlock();

        if (to_join.joinable()) {
            to_join.join();
        }

        lock.lock();
        running.store(false, std::memory_order_release);
        close_all_clients();
        close_listeners_and_wakeup();
#if defined(_WIN32)
        close_win_pipes();
        wsa_guard.release();
#endif
        actual_ws_port.store(0, std::memory_order_release);
        stopping = false;
        lifecycle_cv.notify_all();
    }

    uint64_t subscribe(FrameCallback cb) {
        if (!cb) {
            return 0u;
        }
        std::lock_guard<std::mutex> lock(sub_mutex);
        const uint64_t id = next_sub_id++;
        subscribers.emplace(id, std::move(cb));
        total_subscriber_count.fetch_add(1u, std::memory_order_relaxed);
        return id;
    }

    void unsubscribe(uint64_t id) {
        if (id == 0u) {
            return;
        }
        std::lock_guard<std::mutex> lock(sub_mutex);
        if (subscribers.erase(id) > 0u) {
            total_subscriber_count.fetch_sub(1u, std::memory_order_relaxed);
        }
    }

    void notify_now() {
        if (!running.load(std::memory_order_acquire) ||
            stop_requested.load(std::memory_order_acquire)) {
            return;
        }
        notify_pending.store(true, std::memory_order_release);
        signal_wakeup(false);
    }

    std::string latest_snapshot_json() const {
        std::lock_guard<std::mutex> lock(snapshot_mutex);
        return latest_json;
    }

    std::size_t subscriber_count() const {
        return total_subscriber_count.load(std::memory_order_acquire);
    }

    StatsAggregator& aggregator;
    TelemetryStreamOptions options;

    mutable std::mutex lifecycle_mutex{};
    std::condition_variable lifecycle_cv{};
    bool stopping = false;
    mutable std::mutex wake_mutex{};
    std::atomic<bool> running{false};
    std::atomic<bool> stop_requested{false};
    std::atomic<bool> notify_pending{false};
    std::thread worker{};

    mutable std::mutex snapshot_mutex{};
    std::string latest_json{};
    uint64_t latest_sequence = 0;

    mutable std::mutex sub_mutex{};
    uint64_t next_sub_id = 1;
    std::map<uint64_t, FrameCallback> subscribers{};

    std::atomic<uint16_t> actual_ws_port{0};
    std::atomic<std::size_t> total_subscriber_count{0};

    SocketHandle ws_listen = kInvalidSocket;
    SocketHandle ipc_listen = kInvalidSocket;
    bool ipc_socket_created = false;

#if defined(_WIN32)
    WsaSessionGuard wsa_guard{};
    SocketHandle wake_recv = kInvalidSocket;
    SocketHandle wake_send = kInvalidSocket;
    std::vector<std::unique_ptr<WinPipeClient>> win_pipes{};
#else
    int wake_pipe[2]{-1, -1};
#endif

    std::vector<std::unique_ptr<SocketClient>> clients{};

private:
    common::Result<void> create_wakeup_channel() {
#if defined(_WIN32)
        wake_recv = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (wake_recv == kInvalidSocket) {
            return common::Result<void>::err(
                last_socket_errno(), "failed to create wakeup recv socket");
        }
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = 0;
        ::inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
        if (::bind(wake_recv, reinterpret_cast<const sockaddr*>(&addr),
                   sizeof(addr)) != 0) {
            return common::Result<void>::err(
                last_socket_errno(), "failed to bind wakeup recv socket");
        }
        int namelen = sizeof(addr);
        if (::getsockname(wake_recv, reinterpret_cast<sockaddr*>(&addr),
                          &namelen) != 0) {
            return common::Result<void>::err(
                last_socket_errno(), "getsockname failed on wakeup socket");
        }
        (void)set_nonblocking(wake_recv);

        wake_send = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (wake_send == kInvalidSocket) {
            return common::Result<void>::err(
                last_socket_errno(), "failed to create wakeup send socket");
        }
        if (::connect(wake_send, reinterpret_cast<const sockaddr*>(&addr),
                      sizeof(addr)) != 0) {
            return common::Result<void>::err(
                last_socket_errno(), "failed to connect wakeup send socket");
        }
        (void)set_nonblocking(wake_send);
        return common::Result<void>::ok();
#else
#if defined(__linux__)
        if (::pipe2(wake_pipe, O_NONBLOCK | O_CLOEXEC) != 0) {
            return common::Result<void>::err(
                common::Error::from_errno(errno, "pipe2(wakeup)"));
        }
#else
        if (::pipe(wake_pipe) != 0) {
            return common::Result<void>::err(
                common::Error::from_errno(errno, "pipe(wakeup)"));
        }
        for (int i = 0; i < 2; ++i) {
            if (!set_cloexec(wake_pipe[i]) || !set_nonblocking(wake_pipe[i])) {
                return common::Result<void>::err(
                    common::Error::from_errno(errno, "fcntl(wakeup)"));
            }
        }
#endif
        return common::Result<void>::ok();
#endif
    }

    void signal_wakeup(bool for_stop = false) noexcept {
        std::lock_guard<std::mutex> wlock(wake_mutex);
        if (!for_stop && (stop_requested.load(std::memory_order_acquire) ||
                          !running.load(std::memory_order_acquire))) {
            return;
        }
#if defined(_WIN32)
        if (wake_send != kInvalidSocket) {
            const char byte = 1;
            (void)::send(wake_send, &byte, 1, 0);
        }
#else
        if (wake_pipe[1] >= 0) {
            const char byte = 1;
            const ssize_t rc = ::write(wake_pipe[1], &byte, 1);
            (void)rc;
        }
#endif
    }

    void drain_wakeup() noexcept {
#if defined(_WIN32)
        if (wake_recv != kInvalidSocket) {
            char buf[128]{};
            while (::recv(wake_recv, buf, static_cast<int>(sizeof(buf)), 0) > 0) {
            }
        }
#else
        if (wake_pipe[0] >= 0) {
            char buf[128]{};
            while (::read(wake_pipe[0], buf, sizeof(buf)) > 0) {
            }
        }
#endif
    }

    common::Result<void> bind_ws_listener() {
        auto parsed = parse_numeric_bind_addr(options.ws_bind, options.ws_port);
        if (!parsed) {
            return common::Result<void>::err(parsed.error());
        }
        const auto& addr = parsed.value();

        ws_listen = ::socket(addr.family, SOCK_STREAM, IPPROTO_TCP);
        if (ws_listen == kInvalidSocket) {
            return common::Result<void>::err(
                last_socket_errno(), "failed to create WebSocket listen socket");
        }

        (void)set_listen_socket_options(ws_listen);
        (void)set_nonblocking(ws_listen);
#if !defined(_WIN32)
        (void)set_cloexec(ws_listen);
#endif

        if (::bind(ws_listen,
                   reinterpret_cast<const sockaddr*>(&addr.storage),
                   addr.addrlen) != 0) {
            return common::Result<void>::err(
                last_socket_errno(),
                "failed to bind WebSocket listener on " + options.ws_bind +
                    ":" + std::to_string(options.ws_port));
        }

        if (::listen(ws_listen, 64) != 0) {
            return common::Result<void>::err(
                last_socket_errno(), "listen() failed on WebSocket socket");
        }

        sockaddr_storage bound{};
#if defined(_WIN32)
        int blen = sizeof(bound);
#else
        socklen_t blen = sizeof(bound);
#endif
        if (::getsockname(ws_listen, reinterpret_cast<sockaddr*>(&bound),
                          &blen) == 0) {
            if (bound.ss_family == AF_INET) {
                actual_ws_port.store(
                    ntohs(reinterpret_cast<const sockaddr_in*>(&bound)->sin_port),
                    std::memory_order_release);
            } else if (bound.ss_family == AF_INET6) {
                actual_ws_port.store(
                    ntohs(reinterpret_cast<const sockaddr_in6*>(&bound)->sin6_port),
                    std::memory_order_release);
            }
        }
        return common::Result<void>::ok();
    }

    common::Result<void> bind_ipc_listener() {
        if (options.ipc_endpoint.empty()) {
            return common::Result<void>::err(
                EINVAL, "ipc_endpoint must not be empty when enable_ipc_server=true");
        }

#if defined(_WIN32)
        if (options.ipc_endpoint.rfind("\\\\.\\pipe\\", 0) != 0) {
            return common::Result<void>::err(
                EINVAL, "Windows ipc_endpoint must start with \\\\.\\pipe\\");
        }
        auto pending = create_pending_win_pipe();
        if (!pending) {
            return common::Result<void>::err(pending.error());
        }
        win_pipes.push_back(std::move(pending.value()));
        return common::Result<void>::ok();
#else
        if (options.ipc_endpoint.size() >= 104u) {
            return common::Result<void>::err(
                EINVAL, "POSIX AF_UNIX ipc_endpoint must be < 104 bytes");
        }

        struct stat st{};
        if (::lstat(options.ipc_endpoint.c_str(), &st) == 0) {
            if (!S_ISSOCK(st.st_mode)) {
                return common::Result<void>::err(
                    EEXIST, "ipc_endpoint exists and is not a UNIX socket");
            }
            // Check if an active listener is already serving on it.
            const int probe_fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
            if (probe_fd >= 0) {
                sockaddr_un probe_addr{};
                probe_addr.sun_family = AF_UNIX;
                std::strncpy(probe_addr.sun_path, options.ipc_endpoint.c_str(),
                             sizeof(probe_addr.sun_path) - 1u);
                const int rc = ::connect(
                    probe_fd,
                    reinterpret_cast<const sockaddr*>(&probe_addr),
                    sizeof(probe_addr));
                ::close(probe_fd);
                if (rc == 0) {
                    return common::Result<void>::err(
                        EADDRINUSE, "ipc_endpoint already in use");
                }
            }
            if (::unlink(options.ipc_endpoint.c_str()) != 0) {
                return common::Result<void>::err(
                    common::Error::from_errno(errno, "unlink stale ipc socket"));
            }
        }

        ipc_listen = ::socket(AF_UNIX, SOCK_STREAM, 0);
        if (ipc_listen < 0) {
            return common::Result<void>::err(
                common::Error::from_errno(errno, "socket(AF_UNIX)"));
        }
        (void)set_cloexec(ipc_listen);
        (void)set_nonblocking(ipc_listen);

        sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        std::strncpy(addr.sun_path, options.ipc_endpoint.c_str(),
                     sizeof(addr.sun_path) - 1u);
        if (::bind(ipc_listen, reinterpret_cast<const sockaddr*>(&addr),
                   sizeof(addr)) != 0) {
            return common::Result<void>::err(
                common::Error::from_errno(errno, "bind(AF_UNIX)"));
        }
        (void)::chmod(options.ipc_endpoint.c_str(), 0600);
        ipc_socket_created = true;
        if (::listen(ipc_listen, 64) != 0) {
            return common::Result<void>::err(
                common::Error::from_errno(errno, "listen(AF_UNIX)"));
        }
        return common::Result<void>::ok();
#endif
    }

#if defined(_WIN32)
    common::Result<std::unique_ptr<WinPipeClient>> create_pending_win_pipe() {
        HANDLE h = ::CreateNamedPipeA(
            options.ipc_endpoint.c_str(),
            PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
            PIPE_UNLIMITED_INSTANCES,
            65536,
            4096,
            0,
            nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            return common::Result<std::unique_ptr<WinPipeClient>>::err(
                EIO, "CreateNamedPipeA failed for " + options.ipc_endpoint);
        }
        auto pc = std::make_unique<WinPipeClient>();
        pc->pipe = h;
        pc->overlap.hEvent = ::CreateEventA(nullptr, TRUE, FALSE, nullptr);
        pc->write_overlap.hEvent = ::CreateEventA(nullptr, TRUE, FALSE, nullptr);
        if (pc->overlap.hEvent == nullptr || pc->write_overlap.hEvent == nullptr) {
            if (pc->overlap.hEvent != nullptr) {
                ::CloseHandle(pc->overlap.hEvent);
            }
            if (pc->write_overlap.hEvent != nullptr) {
                ::CloseHandle(pc->write_overlap.hEvent);
            }
            ::CloseHandle(h);
            return common::Result<std::unique_ptr<WinPipeClient>>::err(
                ENOMEM, "CreateEventA failed for Named Pipe");
        }
        const BOOL ok = ::ConnectNamedPipe(h, &pc->overlap);
        if (ok) {
            pc->connected = true;
        } else {
            const DWORD err = ::GetLastError();
            if (err == ERROR_PIPE_CONNECTED) {
                pc->connected = true;
            } else if (err == ERROR_IO_PENDING) {
                pc->connect_pending = true;
            } else {
                ::CloseHandle(pc->overlap.hEvent);
                ::CloseHandle(pc->write_overlap.hEvent);
                ::CloseHandle(h);
                return common::Result<std::unique_ptr<WinPipeClient>>::err(
                    EIO, "ConnectNamedPipe failed");
            }
        }
        return common::Result<std::unique_ptr<WinPipeClient>>::ok(std::move(pc));
    }

    void close_single_win_pipe(WinPipeClient& pc) noexcept {
        if (pc.subscribed) {
            total_subscriber_count.fetch_sub(1u, std::memory_order_relaxed);
            pc.subscribed = false;
        }
        if (pc.pipe != INVALID_HANDLE_VALUE) {
            ::CancelIoEx(pc.pipe, nullptr);
            if (pc.connect_pending) {
                DWORD transferred = 0;
                (void)::GetOverlappedResult(pc.pipe, &pc.overlap, &transferred,
                                            TRUE);
                pc.connect_pending = false;
            }
            if (pc.write_pending) {
                DWORD written = 0;
                (void)::GetOverlappedResult(pc.pipe, &pc.write_overlap,
                                            &written, TRUE);
                pc.write_pending = false;
            }
            ::DisconnectNamedPipe(pc.pipe);
            ::CloseHandle(pc.pipe);
            pc.pipe = INVALID_HANDLE_VALUE;
        }
        if (pc.overlap.hEvent != nullptr) {
            ::CloseHandle(pc.overlap.hEvent);
            pc.overlap.hEvent = nullptr;
        }
        if (pc.write_overlap.hEvent != nullptr) {
            ::CloseHandle(pc.write_overlap.hEvent);
            pc.write_overlap.hEvent = nullptr;
        }
    }

    void close_win_pipes() noexcept {
        for (auto& pc : win_pipes) {
            close_single_win_pipe(*pc);
        }
        win_pipes.clear();
    }
#endif

    void close_all_clients() noexcept {
        for (auto& c : clients) {
            if (c->kind == SocketClient::Kind::UnixIpc || c->handshake_done) {
                total_subscriber_count.fetch_sub(1u, std::memory_order_relaxed);
            }
            close_socket(c->sock);
            c->sock = kInvalidSocket;
        }
        clients.clear();
    }

    void close_listeners_and_wakeup() noexcept {
        close_socket(ws_listen);
        ws_listen = kInvalidSocket;
        close_socket(ipc_listen);
        ipc_listen = kInvalidSocket;
#if !defined(_WIN32)
        if (ipc_socket_created && !options.ipc_endpoint.empty()) {
            ::unlink(options.ipc_endpoint.c_str());
            ipc_socket_created = false;
        }
#endif
        std::lock_guard<std::mutex> wlock(wake_mutex);
#if defined(_WIN32)
        close_socket(wake_recv);
        wake_recv = kInvalidSocket;
        close_socket(wake_send);
        wake_send = kInvalidSocket;
#else
        for (int i = 0; i < 2; ++i) {
            if (wake_pipe[i] >= 0) {
                ::close(wake_pipe[i]);
                wake_pipe[i] = -1;
            }
        }
#endif
    }

    std::size_t active_network_clients() const noexcept {
        std::size_t count = clients.size();
#if defined(_WIN32)
        for (const auto& pc : win_pipes) {
            if (pc->subscribed) {
                ++count;
            }
        }
#endif
        return count;
    }

    void accept_pending_ws(const std::string& current_json) {
        if (ws_listen == kInvalidSocket) {
            return;
        }
        while (true) {
            sockaddr_storage peer{};
#if defined(_WIN32)
            int plen = sizeof(peer);
#else
            socklen_t plen = sizeof(peer);
#endif
            const SocketHandle conn = ::accept(
                ws_listen, reinterpret_cast<sockaddr*>(&peer), &plen);
            if (conn == kInvalidSocket) {
                const int err = last_socket_errno();
                if (!is_would_block(err) && err != EINTR) {
                    break;
                }
                if (is_would_block(err)) {
                    break;
                }
                continue;
            }
            (void)current_json;
            if (active_network_clients() >= options.max_clients) {
                close_socket(conn);
                continue;
            }
            configure_accepted_socket(conn);
            auto c = std::make_unique<SocketClient>();
            c->sock = conn;
            c->kind = SocketClient::Kind::WebSocket;
            clients.push_back(std::move(c));
        }
    }

    void accept_pending_ipc(const std::string& current_json) {
#if !defined(_WIN32)
        if (ipc_listen < 0) {
            return;
        }
        while (true) {
            const int conn = ::accept(ipc_listen, nullptr, nullptr);
            if (conn < 0) {
                if (errno == EINTR) {
                    continue;
                }
                break;
            }
            if (active_network_clients() >= options.max_clients) {
                close_socket(conn);
                continue;
            }
            configure_accepted_socket(conn);
            auto c = std::make_unique<SocketClient>();
            c->sock = conn;
            c->kind = SocketClient::Kind::UnixIpc;
            c->handshake_done = true;
            c->last_periodic_push_at = std::chrono::steady_clock::now();
            c->enqueue_bytes(current_json + "\n");
            total_subscriber_count.fetch_add(1u, std::memory_order_relaxed);
            clients.push_back(std::move(c));
        }
#else
        (void)current_json;
#endif
    }

#if defined(_WIN32)
    void poll_win_pipes(const std::string& current_json) {
        if (!options.enable_ipc_server) {
            return;
        }
        bool need_new_listener = true;
        for (auto& pc : win_pipes) {
            if (!pc->connected && pc->connect_pending) {
                DWORD transferred = 0;
                if (::GetOverlappedResult(pc->pipe, &pc->overlap, &transferred,
                                          FALSE)) {
                    pc->connect_pending = false;
                    pc->connected = true;
                } else {
                    const DWORD err = ::GetLastError();
                    if (err == ERROR_IO_INCOMPLETE) {
                        need_new_listener = false;
                    } else {
                        pc->connect_pending = false;
                        pc->evict = true;
                    }
                }
            }
            if (pc->connected && !pc->subscribed && !pc->evict) {
                if (active_network_clients() >= options.max_clients) {
                    pc->evict = true;
                } else {
                    pc->subscribed = true;
                    pc->last_periodic_push_at =
                        std::chrono::steady_clock::now();
                    total_subscriber_count.fetch_add(
                        1u, std::memory_order_relaxed);
                    pc->enqueue_line(current_json + "\n");
                }
            }
        }
        if (need_new_listener && active_network_clients() < options.max_clients) {
            auto next = create_pending_win_pipe();
            if (next) {
                win_pipes.push_back(std::move(next.value()));
            }
        }

        // Flush queued pipe writes non-blockingly using overlapped WriteFile.
        for (auto& pc : win_pipes) {
            if (!pc->subscribed || pc->evict) {
                continue;
            }
            if (pc->write_pending) {
                DWORD written = 0;
                if (::GetOverlappedResult(pc->pipe, &pc->write_overlap, &written,
                                          FALSE)) {
                    pc->write_pending = false;
                    if (!pc->send_queue.empty()) {
                        auto& front = pc->send_queue.front();
                        front.offset += written;
                        pc->queued_bytes -= written;
                        if (front.offset >= front.data.size()) {
                            pc->send_queue.pop_front();
                        }
                    }
                } else {
                    const DWORD err = ::GetLastError();
                    if (err == ERROR_IO_INCOMPLETE) {
                        continue;
                    }
                    pc->write_pending = false;
                    pc->evict = true;
                    continue;
                }
            }
            while (!pc->send_queue.empty() && !pc->write_pending) {
                auto& front = pc->send_queue.front();
                const DWORD rem =
                    static_cast<DWORD>(front.data.size() - front.offset);
                ::ResetEvent(pc->write_overlap.hEvent);
                DWORD written = 0;
                if (::WriteFile(pc->pipe, front.data.data() + front.offset,
                                rem, &written, &pc->write_overlap)) {
                    front.offset += written;
                    pc->queued_bytes -= written;
                    if (front.offset >= front.data.size()) {
                        pc->send_queue.pop_front();
                    }
                } else {
                    const DWORD err = ::GetLastError();
                    if (err == ERROR_IO_PENDING) {
                        pc->write_pending = true;
                    } else {
                        pc->evict = true;
                    }
                    break;
                }
            }
        }

        // Evict closed/stalled pipes.
        for (auto it = win_pipes.begin(); it != win_pipes.end();) {
            if ((*it)->evict) {
                close_single_win_pipe(*(*it));
                it = win_pipes.erase(it);
            } else {
                ++it;
            }
        }
    }
#endif

    void handle_ws_handshake(SocketClient& c, const std::string& current_json) {
        const std::size_t hdr_end = c.handshake_buf.find("\r\n\r\n");
        if (hdr_end == std::string::npos) {
            if (c.handshake_buf.size() > kMaxWsHeaderBytes) {
                c.handshake_buf.clear();
                c.enqueue_bytes(
                    "HTTP/1.1 400 Bad Request\r\nConnection: close\r\n"
                    "Content-Length: 0\r\n\r\n");
                c.closing_after_flush = true;
            }
            return;
        }
        if (hdr_end > kMaxWsHeaderBytes) {
            c.handshake_buf.clear();
            c.enqueue_bytes(
                "HTTP/1.1 400 Bad Request\r\nConnection: close\r\n"
                "Content-Length: 0\r\n\r\n");
            c.closing_after_flush = true;
            return;
        }

        const std::string req_storage = c.handshake_buf.substr(0, hdr_end);
        const std::string leftover = c.handshake_buf.substr(hdr_end + 4u);
        c.handshake_buf.clear();
        const std::string_view req(req_storage);

        const std::size_t first_crlf = req.find("\r\n");
        const std::string_view req_line =
            (first_crlf == std::string_view::npos) ? req
                                                   : req.substr(0, first_crlf);

        const std::size_t sp1 = req_line.find(' ');
        const std::size_t sp2 =
            (sp1 == std::string_view::npos) ? std::string_view::npos
                                            : req_line.find(' ', sp1 + 1u);
        if (sp1 == std::string_view::npos || sp2 == std::string_view::npos) {
            c.enqueue_bytes(
                "HTTP/1.1 400 Bad Request\r\nConnection: close\r\n"
                "Content-Length: 0\r\n\r\n");
            c.closing_after_flush = true;
            return;
        }

        const std::string_view method = req_line.substr(0, sp1);
        std::string_view target = req_line.substr(sp1 + 1u, sp2 - sp1 - 1u);
        const std::size_t qpos = target.find('?');
        if (qpos != std::string_view::npos) {
            target = target.substr(0, qpos);
        }

        if (method != "GET") {
            c.enqueue_bytes(
                "HTTP/1.1 405 Method Not Allowed\r\nAllow: GET\r\n"
                "Connection: close\r\nContent-Length: 0\r\n\r\n");
            c.closing_after_flush = true;
            return;
        }
        if (target != "/api/v1/ws" && target != "/") {
            c.enqueue_bytes(
                "HTTP/1.1 404 Not Found\r\nConnection: close\r\n"
                "Content-Length: 0\r\n\r\n");
            c.closing_after_flush = true;
            return;
        }

        std::string upgrade_val;
        std::string conn_val;
        std::string ws_key;
        std::string ws_ver;
        if (first_crlf != std::string_view::npos) {
            std::size_t line_pos = first_crlf + 2u;
            while (line_pos < req.size()) {
                const std::size_t next_crlf = req.find("\r\n", line_pos);
                const std::size_t line_end =
                    (next_crlf == std::string_view::npos) ? req.size()
                                                          : next_crlf;
                const std::string_view line =
                    req.substr(line_pos, line_end - line_pos);
                const std::size_t colon = line.find(':');
                if (colon != std::string_view::npos) {
                    const std::string name =
                        ascii_lower(trim_ascii(line.substr(0, colon)));
                    const std::string_view val =
                        trim_ascii(line.substr(colon + 1u));
                    if (name == "upgrade") {
                        upgrade_val = ascii_lower(val);
                    } else if (name == "connection") {
                        if (!conn_val.empty()) {
                            conn_val.push_back(',');
                        }
                        conn_val.append(val);
                    } else if (name == "sec-websocket-key") {
                        ws_key = std::string(val);
                    } else if (name == "sec-websocket-version") {
                        ws_ver = std::string(val);
                    }
                }
                if (next_crlf == std::string_view::npos) {
                    break;
                }
                line_pos = next_crlf + 2u;
            }
        }

        if (upgrade_val != "websocket" ||
            !header_has_token(conn_val, "upgrade") ||
            ws_key.empty() || ws_ver != "13") {
            c.enqueue_bytes(
                "HTTP/1.1 426 Upgrade Required\r\n"
                "Upgrade: websocket\r\n"
                "Connection: close\r\n"
                "Sec-WebSocket-Version: 13\r\n"
                "Content-Length: 0\r\n\r\n");
            c.closing_after_flush = true;
            return;
        }

        const std::string accept = compute_websocket_accept(ws_key);
        std::string resp =
            "HTTP/1.1 101 Switching Protocols\r\n"
            "Upgrade: websocket\r\n"
            "Connection: Upgrade\r\n"
            "Sec-WebSocket-Accept: " +
            accept + "\r\n\r\n";

        c.handshake_done = true;
        c.last_periodic_push_at = std::chrono::steady_clock::now();
        total_subscriber_count.fetch_add(1u, std::memory_order_relaxed);
        c.enqueue_bytes(std::move(resp));
        c.enqueue_ws_frame(WsOpcode::Text, current_json);

        if (!leftover.empty()) {
            c.decoder.feed(leftover);
            process_ws_frames(c);
        }
    }

    void process_ws_frames(SocketClient& c) {
        while (!c.evict && !c.closing_after_flush) {
            const WsDecodeResult res = c.decoder.next_frame();
            if (res.status == WsDecodeResult::Status::NeedMoreData) {
                break;
            }
            if (res.status == WsDecodeResult::Status::Error) {
                c.enqueue_ws_close(res.close_code, res.error_message);
                break;
            }
            const WsFrame& f = *res.frame;
            if (f.opcode == WsOpcode::Ping) {
                c.enqueue_ws_frame(WsOpcode::Pong, f.payload);
            } else if (f.opcode == WsOpcode::Close) {
                c.enqueue_ws_close(1000);
                break;
            }
        }
    }

    void read_from_client(SocketClient& c, const std::string& current_json) {
        char buf[8192]{};
        while (!c.evict) {
            const auto n = ::recv(c.sock, buf, static_cast<int>(sizeof(buf)), 0);
            if (n > 0) {
                if (c.kind == SocketClient::Kind::UnixIpc) {
                    continue;  // Discard client input on telemetry-only IPC.
                }
                if (!c.handshake_done) {
                    c.handshake_buf.append(buf, static_cast<std::size_t>(n));
                    handle_ws_handshake(c, current_json);
                    if (c.closing_after_flush || c.evict) {
                        break;
                    }
                } else {
                    c.decoder.feed(
                        reinterpret_cast<const uint8_t*>(buf),
                        static_cast<std::size_t>(n));
                    process_ws_frames(c);
                    if (c.closing_after_flush || c.evict) {
                        break;
                    }
                }
                continue;
            }
            if (n == 0) {
                c.evict = true;
                break;
            }
            const int err = last_socket_errno();
            if (err == EINTR) {
                continue;
            }
            if (is_would_block(err)) {
                break;
            }
            c.evict = true;
            break;
        }
    }

    void flush_client(SocketClient& c) {
        while (!c.evict && !c.send_queue.empty()) {
            auto& front = c.send_queue.front();
            const std::size_t rem = front.data.size() - front.offset;
            const auto n = send_nonblocking(
                c.sock, front.data.data() + front.offset, rem);
            if (n > 0) {
                const std::size_t sent = static_cast<std::size_t>(n);
                front.offset += sent;
                c.queued_bytes -= sent;
                if (front.offset >= front.data.size()) {
                    c.send_queue.pop_front();
                }
                continue;
            }
            if (n == 0) {
                c.evict = true;
                break;
            }
            const int err = last_socket_errno();
            if (err == EINTR) {
                continue;
            }
            if (is_would_block(err)) {
                break;
            }
            c.evict = true;
            break;
        }
        if (c.closing_after_flush && c.send_queue.empty()) {
            c.evict = true;
        }
    }

    std::pair<uint64_t, std::string> capture_and_publish_subscribers() {
        if (options.tick_aggregator) {
            aggregator.tick();
        }
        const SystemSnapshot snap = aggregator.snapshot();
        std::string payload = dump_json(to_json(snap));
        {
            std::lock_guard<std::mutex> lock(snapshot_mutex);
            latest_json = payload;
            latest_sequence = snap.sequence;
        }

        std::vector<FrameCallback> cbs;
        {
            std::lock_guard<std::mutex> lock(sub_mutex);
            cbs.reserve(subscribers.size());
            for (const auto& [id, cb] : subscribers) {
                (void)id;
                if (cb) {
                    cbs.push_back(cb);
                }
            }
        }
        for (const auto& cb : cbs) {
            cb(snap.sequence, payload);
        }
        return {snap.sequence, std::move(payload)};
    }

    void broadcast_to_clients(const std::string& payload,
                              bool is_periodic,
                              std::chrono::steady_clock::time_point now) {
        const auto min_periodic_spacing = (options.push_interval * 85) / 100;

        std::optional<std::string> ws_encoded;
        auto get_ws_bytes = [&]() -> const std::string& {
            if (!ws_encoded.has_value()) {
                const auto frame = encode_ws_frame(WsOpcode::Text, payload, true);
                ws_encoded.emplace(
                    reinterpret_cast<const char*>(frame.data()), frame.size());
            }
            return *ws_encoded;
        };

        for (auto& c : clients) {
            if (c->evict || c->closing_after_flush || !c->handshake_done) {
                continue;
            }
            if (is_periodic &&
                (now - c->last_periodic_push_at) < min_periodic_spacing) {
                continue;
            }
            if (c->kind == SocketClient::Kind::WebSocket) {
                if (c->enqueue_bytes(get_ws_bytes()) && is_periodic) {
                    c->last_periodic_push_at = now;
                }
            } else {
                if (c->enqueue_bytes(payload + "\n") && is_periodic) {
                    c->last_periodic_push_at = now;
                }
            }
        }

#if defined(_WIN32)
        for (auto& pc : win_pipes) {
            if (!pc->subscribed || pc->evict) {
                continue;
            }
            if (is_periodic &&
                (now - pc->last_periodic_push_at) < min_periodic_spacing) {
                continue;
            }
            if (pc->enqueue_line(payload + "\n") && is_periodic) {
                pc->last_periodic_push_at = now;
            }
        }
#endif
    }

    void evict_dead_clients() {
        for (auto it = clients.begin(); it != clients.end();) {
            if ((*it)->evict) {
                if ((*it)->kind == SocketClient::Kind::UnixIpc ||
                    (*it)->handshake_done) {
                    total_subscriber_count.fetch_sub(
                        1u, std::memory_order_relaxed);
                }
                close_socket((*it)->sock);
                (*it)->sock = kInvalidSocket;
                it = clients.erase(it);
            } else {
                ++it;
            }
        }
    }

    void run_loop() {
        auto next_periodic_tick =
            std::chrono::steady_clock::now() + options.push_interval;

        while (!stop_requested.load(std::memory_order_acquire)) {
            const auto now_before_poll = std::chrono::steady_clock::now();
            auto rem_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                              next_periodic_tick - now_before_poll)
                              .count();
            if (rem_ms < 0) {
                rem_ms = 0;
            }
#if defined(_WIN32)
            if (options.enable_ipc_server && rem_ms > 20) {
                rem_ms = 20;
            }
#endif
            const int timeout_ms = static_cast<int>(
                std::min<long long>(rem_ms, 5000));

#if defined(_WIN32)
            std::vector<WSAPOLLFD> pfds;
            pfds.reserve(3u + clients.size());
            if (wake_recv != kInvalidSocket) {
                pfds.push_back(WSAPOLLFD{wake_recv, POLLRDNORM, 0});
            }
            if (ws_listen != kInvalidSocket) {
                pfds.push_back(WSAPOLLFD{ws_listen, POLLRDNORM, 0});
            }
            const std::size_t client_start = pfds.size();
            for (const auto& c : clients) {
                SHORT ev = POLLRDNORM;
                if (!c->send_queue.empty()) {
                    ev |= POLLWRNORM;
                }
                pfds.push_back(WSAPOLLFD{c->sock, ev, 0});
            }
            if (!pfds.empty()) {
                const int rc = ::WSAPoll(
                    pfds.data(), static_cast<ULONG>(pfds.size()), timeout_ms);
                (void)rc;
            }
#else
            std::vector<pollfd> pfds;
            pfds.reserve(3u + clients.size());
            if (wake_pipe[0] >= 0) {
                pfds.push_back(pollfd{wake_pipe[0], POLLIN, 0});
            }
            if (ws_listen >= 0) {
                pfds.push_back(pollfd{ws_listen, POLLIN, 0});
            }
            if (ipc_listen >= 0) {
                pfds.push_back(pollfd{ipc_listen, POLLIN, 0});
            }
            const std::size_t client_start = pfds.size();
            for (const auto& c : clients) {
                short ev = POLLIN;
                if (!c->send_queue.empty()) {
                    ev |= POLLOUT;
                }
                pfds.push_back(pollfd{c->sock, ev, 0});
            }
            const int rc = ::poll(
                pfds.data(), static_cast<nfds_t>(pfds.size()), timeout_ms);
            (void)rc;
#endif

            if (stop_requested.load(std::memory_order_acquire)) {
                break;
            }

            drain_wakeup();

            std::string current_json = latest_snapshot_json();
            accept_pending_ws(current_json);
            accept_pending_ipc(current_json);
#if defined(_WIN32)
            poll_win_pipes(current_json);
#endif

            for (std::size_t i = 0; i < clients.size() &&
                                    (client_start + i) < pfds.size();
                 ++i) {
                auto& c = *clients[i];
                const auto rev = pfds[client_start + i].revents;
#if defined(_WIN32)
                if (rev & (POLLERR | POLLNVAL)) {
                    c.evict = true;
                    continue;
                }
                if (rev & POLLRDNORM) {
                    read_from_client(c, current_json);
                }
                if (!c.evict && (rev & POLLHUP) && c.send_queue.empty()) {
                    c.evict = true;
                    continue;
                }
                if (!c.evict && ((rev & POLLWRNORM) || !c.send_queue.empty())) {
                    flush_client(c);
                }
#else
                if (rev & (POLLERR | POLLNVAL)) {
                    c.evict = true;
                    continue;
                }
                if (rev & POLLIN) {
                    read_from_client(c, current_json);
                }
                if (!c.evict && (rev & POLLHUP) && c.send_queue.empty()) {
                    c.evict = true;
                    continue;
                }
                if (!c.evict && ((rev & POLLOUT) || !c.send_queue.empty())) {
                    flush_client(c);
                }
#endif
            }
            evict_dead_clients();

            if (notify_pending.exchange(false, std::memory_order_acq_rel)) {
                auto [seq, payload] = capture_and_publish_subscribers();
                (void)seq;
                current_json = payload;
                broadcast_to_clients(
                    payload, false, std::chrono::steady_clock::now());
            }

            const auto now = std::chrono::steady_clock::now();
            if (now >= next_periodic_tick) {
                next_periodic_tick += options.push_interval;
                if (next_periodic_tick <= now) {
                    next_periodic_tick = now + options.push_interval;
                }
                auto [seq, payload] = capture_and_publish_subscribers();
                (void)seq;
                broadcast_to_clients(payload, true, now);
            }

            for (auto& c : clients) {
                if (!c->evict && !c->send_queue.empty()) {
                    flush_client(*c);
                }
            }
            evict_dead_clients();
#if defined(_WIN32)
            poll_win_pipes(latest_snapshot_json());
#endif
        }
    }
};

TelemetryStream::TelemetryStream(StatsAggregator& aggregator,
                                 TelemetryStreamOptions opts)
    : impl_(std::make_unique<Impl>(aggregator, std::move(opts))) {}

TelemetryStream::~TelemetryStream() {
    stop();
}

common::Result<void> TelemetryStream::start() {
    return impl_->start();
}

void TelemetryStream::stop() {
    impl_->stop();
}

bool TelemetryStream::is_running() const noexcept {
    return impl_->running.load(std::memory_order_acquire);
}

uint64_t TelemetryStream::subscribe(FrameCallback cb) {
    return impl_->subscribe(std::move(cb));
}

void TelemetryStream::unsubscribe(uint64_t id) {
    impl_->unsubscribe(id);
}

void TelemetryStream::notify_now() {
    impl_->notify_now();
}

std::string TelemetryStream::latest_snapshot_json() const {
    return impl_->latest_snapshot_json();
}

uint16_t TelemetryStream::ws_port() const noexcept {
    return impl_->actual_ws_port.load(std::memory_order_acquire);
}

std::string TelemetryStream::ipc_endpoint() const {
    return impl_->options.ipc_endpoint;
}

std::size_t TelemetryStream::subscriber_count() const {
    return impl_->subscriber_count();
}

}  // namespace jumpup::stats
