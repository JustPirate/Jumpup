#include "jumpup/ui/ui_server.hpp"

#include "jumpup/bw_meter/bw_meter.hpp"
#include "jumpup/common/types.hpp"
#include "jumpup/config/config.hpp"
#include "jumpup/config/config_manager.hpp"
#include "jumpup/diag/alerts.hpp"
#include "jumpup/diag/diagnostics.hpp"
#include "jumpup/health_mon/health_mon.hpp"
#include "jumpup/net_discover/net_discover.hpp"
#include "jumpup/peer_sched/peer_sched.hpp"
#include "jumpup/piece_sched/piece_sched.hpp"
#include "jumpup/platform/interfaces.hpp"
#include "jumpup/platform/platform.hpp"
#include "jumpup/platform/types.hpp"
#include "jumpup/recovery_mgr/recovery_mgr.hpp"
#include "jumpup/stats/json.hpp"
#include "jumpup/stats/stats.hpp"
#include "jumpup/stats/telemetry_stream.hpp"
#include "jumpup/stats/websocket.hpp"
#include "jumpup/verifier/verifier.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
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
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace {

using namespace jumpup;
using namespace jumpup::ui;
using namespace jumpup::stats;

#if defined(_WIN32)

using ClientSocket = SOCKET;
constexpr ClientSocket kInvalidClientSocket = INVALID_SOCKET;

struct WsaClientGuard {
    WsaClientGuard() noexcept {
        WSADATA wsa{};
        ok = (::WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
    }
    ~WsaClientGuard() {
        if (ok) {
            ::WSACleanup();
        }
    }
    bool ok = false;
};

void close_client_socket(ClientSocket s) noexcept {
    if (s != kInvalidClientSocket) {
        ::closesocket(s);
    }
}

int poll_read_socket(ClientSocket s, int timeout_ms) noexcept {
    WSAPOLLFD pfd{s, POLLRDNORM, 0};
    return ::WSAPoll(&pfd, 1, timeout_ms);
}

int send_client_bytes(ClientSocket s, const char* data, std::size_t len) noexcept {
    return ::send(s, data, static_cast<int>(len), 0);
}

int last_client_errno() noexcept {
    const int w = ::WSAGetLastError();
    if (w == WSAEINTR) {
        return EINTR;
    }
    if (w == WSAEWOULDBLOCK) {
        return EWOULDBLOCK;
    }
    return EIO;
}

#else

using ClientSocket = int;
constexpr ClientSocket kInvalidClientSocket = -1;

struct WsaClientGuard {
    bool ok = true;
};

void close_client_socket(ClientSocket fd) noexcept {
    if (fd >= 0) {
        ::close(fd);
    }
}

int poll_read_socket(ClientSocket fd, int timeout_ms) noexcept {
    pollfd pfd{fd, POLLIN, 0};
    while (true) {
        const int rc = ::poll(&pfd, 1, timeout_ms);
        if (rc < 0 && errno == EINTR) {
            continue;
        }
        return rc;
    }
}

ssize_t send_client_bytes(ClientSocket fd,
                          const char* data,
                          std::size_t len) noexcept {
#if defined(MSG_NOSIGNAL)
    return ::send(fd, data, len, MSG_NOSIGNAL);
#else
    return ::send(fd, data, len, 0);
#endif
}

int last_client_errno() noexcept {
    return errno;
}

#endif

class ScopedSocket {
public:
    ScopedSocket() noexcept = default;
    explicit ScopedSocket(ClientSocket s) noexcept : s_(s) {}
    ~ScopedSocket() { close_now(); }

    ScopedSocket(const ScopedSocket&) = delete;
    ScopedSocket& operator=(const ScopedSocket&) = delete;
    ScopedSocket(ScopedSocket&& other) noexcept : s_(other.s_) {
        other.s_ = kInvalidClientSocket;
    }
    ScopedSocket& operator=(ScopedSocket&& other) noexcept {
        if (this != &other) {
            close_now();
            s_ = other.s_;
            other.s_ = kInvalidClientSocket;
        }
        return *this;
    }

    void close_now() noexcept {
        if (s_ != kInvalidClientSocket) {
            close_client_socket(s_);
            s_ = kInvalidClientSocket;
        }
    }

    [[nodiscard]] ClientSocket get() const noexcept { return s_; }
    [[nodiscard]] bool valid() const noexcept {
        return s_ != kInvalidClientSocket;
    }

private:
    ClientSocket s_ = kInvalidClientSocket;
};

ClientSocket connect_tcp_127(uint16_t port) {
    const ClientSocket s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == kInvalidClientSocket) {
        return kInvalidClientSocket;
    }
#if defined(__APPLE__)
    int one = 1;
    (void)::setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (::inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr) != 1) {
        close_client_socket(s);
        return kInvalidClientSocket;
    }
    if (::connect(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) !=
        0) {
        close_client_socket(s);
        return kInvalidClientSocket;
    }
    return s;
}

bool send_all_sock(ClientSocket s, const void* data, std::size_t len) {
    const auto* ptr = static_cast<const char*>(data);
    std::size_t sent = 0;
    while (sent < len) {
        const auto rc = send_client_bytes(s, ptr + sent, len - sent);
        if (rc > 0) {
            sent += static_cast<std::size_t>(rc);
            continue;
        }
        if (rc < 0 && last_client_errno() == EINTR) {
            continue;
        }
        return false;
    }
    return true;
}

std::string lower_ascii(std::string_view sv) {
    std::string out(sv.size(), '\0');
    for (std::size_t i = 0; i < sv.size(); ++i) {
        out[i] = static_cast<char>(
            std::tolower(static_cast<unsigned char>(sv[i])));
    }
    return out;
}

std::string trim_ascii_copy(std::string_view sv) {
    while (!sv.empty() &&
           (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r')) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() &&
           (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r')) {
        sv.remove_suffix(1);
    }
    return std::string(sv);
}

struct HttpClientResponse {
    bool ok = false;
    int status_code = 0;
    std::string status_line{};
    std::string raw_headers{};
    std::map<std::string, std::string> headers{};
    std::string body{};

    [[nodiscard]] std::string header(const std::string& key) const {
        const auto it = headers.find(key);
        return (it != headers.end()) ? it->second : std::string{};
    }
};

HttpClientResponse send_raw_http_request(
    uint16_t port,
    std::string_view raw_request,
    std::chrono::milliseconds timeout = std::chrono::milliseconds(5000)) {
    HttpClientResponse out{};
    ScopedSocket sock(connect_tcp_127(port));
    if (!sock.valid()) {
        return out;
    }
    if (!send_all_sock(sock.get(), raw_request.data(), raw_request.size())) {
        return out;
    }

    std::string raw;
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    char buf[8192]{};
    while (true) {
        const auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now());
        if (rem.count() <= 0) {
            return out;
        }
        const int prc = poll_read_socket(
            sock.get(), static_cast<int>(std::min<long long>(rem.count(), 250)));
        if (prc < 0) {
            return out;
        }
        if (prc == 0) {
            continue;
        }
        const auto n = ::recv(sock.get(), buf, static_cast<int>(sizeof(buf)), 0);
        if (n > 0) {
            raw.append(buf, static_cast<std::size_t>(n));
            continue;
        }
        if (n == 0) {
            break;
        }
        const int err = last_client_errno();
        if (err == EINTR) {
            continue;
        }
        if (err == EAGAIN || err == EWOULDBLOCK) {
            continue;
        }
        break;
    }

    const std::size_t hdr_end = raw.find("\r\n\r\n");
    if (hdr_end == std::string::npos) {
        return out;
    }
    out.raw_headers = raw.substr(0, hdr_end + 4u);
    out.body = raw.substr(hdr_end + 4u);

    const std::string_view hdr_sv(raw.data(), hdr_end);
    const std::size_t first_crlf = hdr_sv.find("\r\n");
    const std::string_view sline = (first_crlf == std::string_view::npos)
                                       ? hdr_sv
                                       : hdr_sv.substr(0, first_crlf);
    out.status_line = std::string(sline);
    const std::size_t sp1 = sline.find(' ');
    if (sp1 == std::string_view::npos || sp1 + 4u > sline.size()) {
        return out;
    }
    out.status_code = std::stoi(std::string(sline.substr(sp1 + 1u, 3u)));

    if (first_crlf != std::string_view::npos) {
        std::size_t pos = first_crlf + 2u;
        while (pos < hdr_sv.size()) {
            const std::size_t next = hdr_sv.find("\r\n", pos);
            const std::size_t end =
                (next == std::string_view::npos) ? hdr_sv.size() : next;
            const std::string_view line = hdr_sv.substr(pos, end - pos);
            const std::size_t colon = line.find(':');
            if (colon != std::string_view::npos) {
                const std::string k = lower_ascii(trim_ascii_copy(line.substr(0, colon)));
                const std::string v = trim_ascii_copy(line.substr(colon + 1u));
                out.headers[k] = v;
            }
            if (next == std::string_view::npos) {
                break;
            }
            pos = next + 2u;
        }
    }
    out.ok = true;
    return out;
}

HttpClientResponse http_call(
    uint16_t port,
    std::string_view method,
    std::string_view target,
    std::string_view body = {},
    std::string_view content_type = "application/json") {
    std::string req;
    req.append(method);
    req.push_back(' ');
    req.append(target);
    req.append(" HTTP/1.1\r\nHost: 127.0.0.1:");
    req.append(std::to_string(port));
    req.append("\r\nConnection: close\r\n");
    if (!body.empty() || method == "POST") {
        req.append("Content-Type: ");
        req.append(content_type);
        req.append("\r\nContent-Length: ");
        req.append(std::to_string(body.size()));
        req.append("\r\n");
    }
    req.append("\r\n");
    req.append(body);
    return send_raw_http_request(port, req);
}

bool recv_http_upgrade_headers(
    ClientSocket sock,
    std::string& leftover_out,
    std::string& headers_out,
    std::chrono::milliseconds timeout = std::chrono::milliseconds(3000)) {
    std::string buf;
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    char tmp[4096]{};
    while (true) {
        const std::size_t pos = buf.find("\r\n\r\n");
        if (pos != std::string::npos) {
            headers_out = buf.substr(0, pos + 4u);
            leftover_out = buf.substr(pos + 4u);
            return true;
        }
        const auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now());
        if (rem.count() <= 0) {
            return false;
        }
        const int prc = poll_read_socket(sock, static_cast<int>(rem.count()));
        if (prc <= 0) {
            return false;
        }
        const auto n = ::recv(sock, tmp, static_cast<int>(sizeof(tmp)), 0);
        if (n > 0) {
            buf.append(tmp, static_cast<std::size_t>(n));
        } else {
            return false;
        }
    }
}

std::vector<uint8_t> encode_masked_client_ws_frame(
    WsOpcode opcode,
    std::string_view payload,
    bool fin = true,
    uint32_t mask_word = 0x12345678u) {
    std::vector<uint8_t> frame;
    frame.reserve(14u + payload.size());
    frame.push_back(static_cast<uint8_t>(
        (fin ? 0x80u : 0x00u) | (static_cast<uint8_t>(opcode) & 0x0Fu)));
    const std::size_t len = payload.size();
    if (len < 126u) {
        frame.push_back(static_cast<uint8_t>(0x80u | len));
    } else if (len <= 0xFFFFu) {
        frame.push_back(static_cast<uint8_t>(0x80u | 126u));
        frame.push_back(static_cast<uint8_t>((len >> 8) & 0xFFu));
        frame.push_back(static_cast<uint8_t>(len & 0xFFu));
    } else {
        frame.push_back(static_cast<uint8_t>(0x80u | 127u));
        const uint64_t ulen = static_cast<uint64_t>(len);
        for (int shift = 56; shift >= 0; shift -= 8) {
            frame.push_back(static_cast<uint8_t>((ulen >> shift) & 0xFFu));
        }
    }
    const uint8_t mask[4] = {
        static_cast<uint8_t>((mask_word >> 24) & 0xFFu),
        static_cast<uint8_t>((mask_word >> 16) & 0xFFu),
        static_cast<uint8_t>((mask_word >> 8) & 0xFFu),
        static_cast<uint8_t>(mask_word & 0xFFu),
    };
    frame.insert(frame.end(), mask, mask + 4);
    for (std::size_t i = 0; i < len; ++i) {
        frame.push_back(
            static_cast<uint8_t>(static_cast<uint8_t>(payload[i]) ^ mask[i & 3u]));
    }
    return frame;
}

std::optional<WsFrame> read_ws_frame_from_sock(
    ClientSocket sock,
    std::string& leftover,
    WsFrameDecoder& decoder,
    std::chrono::milliseconds timeout) {
    if (!leftover.empty()) {
        decoder.feed(leftover);
        leftover.clear();
    }
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    char tmp[8192]{};
    while (true) {
        const WsDecodeResult res = decoder.next_frame();
        if (res.status == WsDecodeResult::Status::FrameReady) {
            return res.frame;
        }
        if (res.status == WsDecodeResult::Status::Error) {
            return std::nullopt;
        }
        const auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now());
        if (rem.count() <= 0) {
            return std::nullopt;
        }
        const int prc = poll_read_socket(sock, static_cast<int>(rem.count()));
        if (prc <= 0) {
            return std::nullopt;
        }
        const auto n = ::recv(sock, tmp, static_cast<int>(sizeof(tmp)), 0);
        if (n > 0) {
            decoder.feed(reinterpret_cast<const uint8_t*>(tmp),
                         static_cast<std::size_t>(n));
        } else {
            return std::nullopt;
        }
    }
}

template <typename Pred>
bool wait_until(Pred&& pred, std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (pred()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return pred();
}

// ============================================================================
// Test Doubles (strictly independent of libtorrent / Boost / libnftables)
// ============================================================================

class FakeNetDiscovery final : public platform::INetDiscovery {
public:
    common::Result<std::vector<platform::PlatformInterfaceInfo>>
    enumerate_interfaces() override {
        std::lock_guard<std::mutex> lock(mutex_);
        return common::Result<std::vector<platform::PlatformInterfaceInfo>>::ok(
            interfaces_);
    }
    common::Result<void> start_watch(WatchCallback) override {
        return common::Result<void>::ok();
    }
    void stop_watch() override {}
    void set_interfaces(std::vector<platform::PlatformInterfaceInfo> next) {
        std::lock_guard<std::mutex> lock(mutex_);
        interfaces_ = std::move(next);
    }

private:
    std::mutex mutex_{};
    std::vector<platform::PlatformInterfaceInfo> interfaces_{};
};

class StubHealthMonitor final : public health_mon::IHealthMonitor {
public:
    common::Result<void> start() override { return common::Result<void>::ok(); }
    void stop() override {}
    void on_interfaces_updated(
        const std::vector<platform::PlatformInterfaceInfo>&) override {}
    common::Result<void> probe_once() override {
        return common::Result<void>::ok();
    }
    std::vector<health_mon::InterfaceHealth> snapshot() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return healths_;
    }
    std::optional<health_mon::InterfaceHealth> interface_health(
        std::string_view key) const override {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& h : healths_) {
            if (h.ifname == key || h.native_id == key) {
                return h;
            }
        }
        return std::nullopt;
    }
    SubscriptionId subscribe(health_mon::HealthTransitionCallback) override {
        return 1;
    }
    SubscriptionId subscribe_detailed(health_mon::DetailedHealthCallback) override {
        return 1;
    }
    void unsubscribe(SubscriptionId) override {}

    void set_healths(std::vector<health_mon::InterfaceHealth> next) {
        std::lock_guard<std::mutex> lock(mutex_);
        healths_ = std::move(next);
    }

private:
    mutable std::mutex mutex_{};
    std::vector<health_mon::InterfaceHealth> healths_{};
};

class StubBwMeter final : public bw_meter::IBwMeter {
public:
    common::Result<void> start() override { return common::Result<void>::ok(); }
    void stop() override {}
    common::Result<std::vector<bw_meter::InterfaceBandwidth>>
    sample_once() override {
        return common::Result<std::vector<bw_meter::InterfaceBandwidth>>::ok(
            snapshot());
    }
    std::vector<bw_meter::InterfaceBandwidth> snapshot() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return bws_;
    }
    std::optional<bw_meter::InterfaceBandwidth> interface_snapshot(
        std::string_view key) const override {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& b : bws_) {
            if (b.ifname == key || b.native_id == key) {
                return b;
            }
        }
        return std::nullopt;
    }
    void record_torrent_bytes(std::string_view, uint64_t, uint64_t) override {}
    void on_interfaces_updated(
        const std::vector<platform::PlatformInterfaceInfo>&) override {}
    void reset_metered_usage(std::string_view) override {}

    void set_bws(std::vector<bw_meter::InterfaceBandwidth> next) {
        std::lock_guard<std::mutex> lock(mutex_);
        bws_ = std::move(next);
    }

private:
    mutable std::mutex mutex_{};
    std::vector<bw_meter::InterfaceBandwidth> bws_{};
};

class FakeEngineStatsProvider final : public IEngineStatsProvider {
public:
    std::vector<TorrentTelemetrySnapshot> torrents_snapshot() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return torrents_;
    }
    std::string libtorrent_version() const override { return "2.1.3.0"; }
    std::vector<diag::SocketDiagEntry> active_peer_sockets() const override {
        diag::SocketDiagEntry s{};
        s.proto = "tcp";
        s.state = "ESTAB";
        s.local_addr = "10.0.0.2:41000";
        s.remote_addr = "198.51.100.10:6881";
        s.fwmark = 0x100Au;
        return {s};
    }

    void set_torrents(std::vector<TorrentTelemetrySnapshot> next) {
        std::lock_guard<std::mutex> lock(mutex_);
        torrents_ = std::move(next);
    }

    std::optional<TorrentDetailsSnapshot> torrent_details(
        std::string_view id_or_infohash) const override {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& d : details_) {
            if (d.summary.id == id_or_infohash ||
                d.summary.infohash == id_or_infohash) {
                return d;
            }
        }
        return std::nullopt;
    }

    void set_details(std::vector<TorrentDetailsSnapshot> next) {
        std::lock_guard<std::mutex> lock(mutex_);
        details_ = std::move(next);
    }

private:
    mutable std::mutex mutex_{};
    std::vector<TorrentTelemetrySnapshot> torrents_{};
    std::vector<TorrentDetailsSnapshot> details_{};
};

class FakeTorrentControl final : public ITorrentControl {
public:
    common::Result<UiTorrentAddResult> add_torrent_base64(
        std::string_view base64_torrent,
        std::string_view save_dir) override {
        if (base64_torrent == "invalid") {
            return common::Result<UiTorrentAddResult>::err(
                EINVAL, "invalid base64 torrent");
        }
        std::lock_guard<std::mutex> lock(mutex_);
        last_b64 = std::string(base64_torrent);
        last_save_dir = std::string(save_dir);
        UiTorrentAddResult r{};
        r.id = "b64id111";
        r.infohash = "b64id111";
        r.name = "uploaded.iso";
        r.save_dir = save_dir.empty() ? "/downloads" : std::string(save_dir);
        r.already_existed = false;
        return common::Result<UiTorrentAddResult>::ok(std::move(r));
    }

    common::Result<UiTorrentAddResult> add_magnet(
        std::string_view magnet_uri,
        std::string_view save_dir) override {
        if (magnet_uri.rfind("magnet:?", 0) != 0) {
            return common::Result<UiTorrentAddResult>::err(
                EINVAL, "invalid magnet URI");
        }
        std::lock_guard<std::mutex> lock(mutex_);
        last_magnet = std::string(magnet_uri);
        last_save_dir = std::string(save_dir);
        UiTorrentAddResult r{};
        r.id = "magid222";
        r.infohash = "magid222";
        r.name = "magnet.iso";
        r.save_dir = save_dir.empty() ? "/downloads" : std::string(save_dir);
        r.already_existed = false;
        return common::Result<UiTorrentAddResult>::ok(std::move(r));
    }

    common::Result<void> pause_torrent(std::string_view id_or_infohash) override {
        return handle_op(id_or_infohash, paused_ids);
    }

    common::Result<void> resume_torrent(std::string_view id_or_infohash) override {
        return handle_op(id_or_infohash, resumed_ids);
    }

    common::Result<void> remove_torrent(std::string_view id_or_infohash,
                                        bool delete_files) override {
        std::lock_guard<std::mutex> lock(mutex_);
        last_delete_files = delete_files;
        return handle_op_locked(id_or_infohash, removed_ids);
    }

    common::Result<void> set_file_priority(std::string_view id_or_infohash,
                                           int32_t file_index,
                                           int32_t priority) override {
        std::lock_guard<std::mutex> lock(mutex_);
        if (id_or_infohash == "missing") {
            return common::Result<void>::err(ENOENT, "torrent not found");
        }
        if (id_or_infohash == "bad-id") {
            return common::Result<void>::err(EINVAL, "invalid torrent id");
        }
        if (file_index < 0 || priority < 0 || priority > 7) {
            return common::Result<void>::err(EINVAL, "invalid file priority");
        }
        file_priority_updates.push_back(
            {std::string(id_or_infohash), file_index, priority});
        return common::Result<void>::ok();
    }

    struct FilePrioUpdate {
        std::string id{};
        int32_t index = 0;
        int32_t priority = 1;
    };

    std::string last_b64{};
    std::string last_magnet{};
    std::string last_save_dir{};
    bool last_delete_files = false;
    std::vector<std::string> paused_ids{};
    std::vector<std::string> resumed_ids{};
    std::vector<std::string> removed_ids{};
    std::vector<FilePrioUpdate> file_priority_updates{};

private:
    common::Result<void> handle_op(std::string_view id,
                                   std::vector<std::string>& log) {
        std::lock_guard<std::mutex> lock(mutex_);
        return handle_op_locked(id, log);
    }

    common::Result<void> handle_op_locked(std::string_view id,
                                          std::vector<std::string>& log) {
        if (id == "missing") {
            return common::Result<void>::err(ENOENT, "torrent not found");
        }
        if (id == "bad-id") {
            return common::Result<void>::err(EINVAL, "invalid torrent id");
        }
        if (id == "fail-500") {
            return common::Result<void>::err(EIO, "internal engine error");
        }
        log.emplace_back(id);
        return common::Result<void>::ok();
    }

    std::mutex mutex_{};
};

class FakeRouteController final : public platform::IRouteController {
public:
    common::Result<platform::WanRouteStatus> apply_wan_route(
        const platform::WanRouteSpec&,
        std::vector<std::string>*) override {
        return common::Result<platform::WanRouteStatus>::ok({});
    }
    common::Result<void> remove_wan_route(std::string_view, uint32_t) override {
        return common::Result<void>::ok();
    }
    common::Result<void> teardown() override {
        return common::Result<void>::ok();
    }
    common::Result<std::vector<platform::WanRouteStatus>> status() override {
        return common::Result<std::vector<platform::WanRouteStatus>>::ok({});
    }
};

class FakeAntiLeakController final : public platform::IAntiLeakController {
public:
    common::Result<platform::AntileakStatus> sync_antileak(
        const platform::AntileakPolicy&) override {
        return status();
    }
    common::Result<void> disable_interface(std::string_view) override {
        return common::Result<void>::ok();
    }
    common::Result<void> teardown() override {
        return common::Result<void>::ok();
    }
    common::Result<platform::AntileakStatus> status() override {
        platform::AntileakStatus st{};
        st.active = true;
        st.enforced = true;
        st.backend_name = "nftables-mock";
        return common::Result<platform::AntileakStatus>::ok(std::move(st));
    }
};

class MockCommandRunner final : public diag::ICommandRunner {
public:
    common::Result<diag::CommandOutput> run(
        const std::vector<std::string>&,
        std::chrono::milliseconds) override {
        return common::Result<diag::CommandOutput>::ok(
            diag::CommandOutput{0, "", ""});
    }
};

struct TestHarness {
    std::shared_ptr<config::ConfigManager> cfg_mgr;
    diag::AlertRingBuffer alerts{64};
    std::unique_ptr<net_discover::NetDiscover> discover;
    StubHealthMonitor health;
    StubBwMeter bw;
    FakeEngineStatsProvider engine;
    FakeTorrentControl torrent_ctrl;
    FakeRouteController route_ctrl;
    FakeAntiLeakController antileak_ctrl;
    std::shared_ptr<MockCommandRunner> runner{
        std::make_shared<MockCommandRunner>()};
    std::unique_ptr<diag::DiagnosticCollector> collector;
    std::unique_ptr<StatsAggregator> stats;

    TestHarness() {
        config::JumpUpConfig cfg{};
        cfg.interfaces["wan0"].enabled = true;
        cfg.interfaces["wan0"].cost_weight = 1.0;
        cfg.interfaces["wan0"].max_peers = 32;
        cfg.interfaces["wan0"].target_peers = 16;
        cfg.interfaces["wan0"].fwmark = 0x100Au;
        cfg.interfaces["wan0"].table_id = 1010u;

        auto cfg_res = config::ConfigManager::create_validated(cfg);
        cfg_mgr = std::move(cfg_res.value());

        auto nd = std::make_unique<FakeNetDiscovery>();
        platform::PlatformInterfaceInfo wan0{};
        wan0.name = "wan0";
        wan0.native_id = "wan0";
        wan0.ifindex = 10;
        wan0.type = platform::PlatformInterfaceType::Ethernet;
        wan0.admin_up = true;
        wan0.carrier_up = true;
        wan0.mtu = 1500;
        wan0.ipv4_addrs.push_back({"10.0.0.2", 24});
        wan0.gateway_v4 = "10.0.0.1";
        nd->set_interfaces({wan0});

        discover = std::make_unique<net_discover::NetDiscover>(
            std::move(nd), cfg_mgr, nullptr, &alerts);
        (void)discover->refresh();

        health_mon::InterfaceHealth h{};
        h.ifname = "wan0";
        h.native_id = "wan0";
        h.state = common::WanState::UP_HEALTHY;
        h.ewma_rtt_ms = 11.0;
        health.set_healths({h});

        bw_meter::InterfaceBandwidth b{};
        b.ifname = "wan0";
        b.native_id = "wan0";
        b.rx_bps = 100000.0;
        b.tx_bps = 25000.0;
        b.total_rx_bytes = 500000ULL;
        b.total_tx_bytes = 125000ULL;
        bw.set_bws({b});

        TorrentTelemetrySnapshot t{};
        t.id = "deadbeef";
        t.infohash = "deadbeef";
        t.name = "arch.iso";
        t.state = "downloading";
        t.save_dir = "/downloads";
        t.progress = 0.25;
        t.total_bytes = 4096ULL;
        t.verified_bytes = 1024ULL;
        t.dl_rate = 50000.0;
        t.ul_rate = 10000.0;
        t.active_peers = 2;
        t.peers_by_wan = {{"wan0", 2}};
        engine.set_torrents({t});

        collector = std::make_unique<diag::DiagnosticCollector>(
            &alerts, &route_ctrl, &antileak_ctrl, runner);

        StatsDependencies deps{};
        deps.config_mgr = cfg_mgr;
        deps.net_discover = discover.get();
        deps.health_mon = &health;
        deps.bw_meter = &bw;
        deps.alerts = &alerts;
        deps.diag_collector = collector.get();
        deps.engine_provider = &engine;

        StatsAggregatorOptions sopts{};
        sopts.capabilities_override = platform::PlatformCapabilities{
            platform::PlatformOs::Linux,
            "linux",
            true,
            true,
            true,
            true,
            true,
            true,
            true,
            true,
            false};
        stats = std::make_unique<StatsAggregator>(deps, sopts);
        stats->tick();
    }
};

// ============================================================================
// Tests
// ============================================================================

TEST(UiTest, LifecycleInvalidBindOccupiedPortEphemeralAndRestart) {
    WsaClientGuard wsa;
    ASSERT_TRUE(wsa.ok);

    TestHarness h;

    // Missing stats dependency -> EINVAL
    {
        UiDependencies bad_deps{};
        UiServer srv(bad_deps, UiServerOptions{});
        const auto res = srv.start();
        EXPECT_FALSE(res.has_value());
        EXPECT_EQ(res.error().err_no, EINVAL);
        EXPECT_FALSE(srv.is_running());
    }

    // Invalid bind IP -> EINVAL immediately (zero DNS lookup)
    {
        UiDependencies deps{};
        deps.config_mgr = h.cfg_mgr;
        deps.stats = h.stats.get();
        UiServerOptions opts{};
        opts.bind = "999.999.999.999";
        opts.port = 0;
        UiServer srv(deps, opts);
        const auto res = srv.start();
        EXPECT_FALSE(res.has_value());
        EXPECT_EQ(res.error().err_no, EINVAL);
        EXPECT_FALSE(srv.is_running());
    }

    // Empty bind IP -> EINVAL
    {
        UiDependencies deps{};
        deps.config_mgr = h.cfg_mgr;
        deps.stats = h.stats.get();
        UiServerOptions opts{};
        opts.bind = "";
        opts.port = 0;
        UiServer srv(deps, opts);
        const auto res = srv.start();
        EXPECT_FALSE(res.has_value());
        EXPECT_EQ(res.error().err_no, EINVAL);
    }

    // Ephemeral port 0 -> actual_port() > 0, idempotent start/stop, occupied port -> EADDRINUSE
    UiDependencies deps{};
    deps.config_mgr = h.cfg_mgr;
    deps.stats = h.stats.get();
    UiServerOptions opts{};
    opts.bind = "127.0.0.1";
    opts.port = 0;

    UiServer srv1(deps, opts);
    ASSERT_TRUE(srv1.start().has_value());
    EXPECT_TRUE(srv1.is_running());
    const uint16_t port = srv1.actual_port();
    ASSERT_NE(port, 0u);
    EXPECT_EQ(srv1.base_url(), "http://127.0.0.1:" + std::to_string(port));

    // Idempotent start()
    ASSERT_TRUE(srv1.start().has_value());
    EXPECT_EQ(srv1.actual_port(), port);

    // Second server on occupied port fails immediately with EADDRINUSE
    UiServerOptions opts2 = opts;
    opts2.port = port;
    UiServer srv2(deps, opts2);
    const auto dup_res = srv2.start();
    EXPECT_FALSE(dup_res.has_value());
    EXPECT_EQ(dup_res.error().err_no, EADDRINUSE);
    EXPECT_FALSE(srv2.is_running());

    // Idempotent stop() & clean restart
    srv1.stop();
    EXPECT_FALSE(srv1.is_running());
    EXPECT_EQ(srv1.actual_port(), 0u);
    srv1.stop();
    EXPECT_FALSE(srv1.is_running());

    ASSERT_TRUE(srv1.start().has_value());
    EXPECT_TRUE(srv1.is_running());
    EXPECT_NE(srv1.actual_port(), 0u);
    srv1.stop();
}

TEST(UiTest, StaticSpaRoutesAndOfflineContract) {
    WsaClientGuard wsa;
    ASSERT_TRUE(wsa.ok);

    TestHarness h;
    UiDependencies deps{};
    deps.config_mgr = h.cfg_mgr;
    deps.stats = h.stats.get();
    UiServerOptions opts{};
    opts.bind = "127.0.0.1";
    opts.port = 0;

    UiServer srv(deps, opts);
    ASSERT_TRUE(srv.start().has_value());
    const uint16_t port = srv.actual_port();

    const auto root_res = http_call(port, "GET", "/");
    ASSERT_TRUE(root_res.ok);
    EXPECT_EQ(root_res.status_code, 200);
    EXPECT_EQ(root_res.header("content-type"), "text/html; charset=utf-8");
    EXPECT_EQ(root_res.header("connection"), "close");
    EXPECT_EQ(root_res.header("cache-control"), "no-store");
    EXPECT_NE(root_res.body.find("<!DOCTYPE html>"), std::string::npos);
    EXPECT_NE(root_res.body.find("<html"), std::string::npos);
    EXPECT_NE(root_res.body.find("\"/api/v1/\""), std::string::npos);
    EXPECT_EQ(root_res.body.find("<script src=\"http"), std::string::npos);
    EXPECT_EQ(root_res.body.find("<link rel=\"stylesheet\" href=\"http"),
              std::string::npos);

    // Regression assertions & qBittorrent-style SPA elements:
    EXPECT_NE(root_res.body.find("ewma_block_latency_ms"), std::string::npos);
    EXPECT_EQ(root_res.body.find("ewma_latency_ms"), std::string::npos);
    EXPECT_NE(root_res.body.find("iface.max_peers != null"), std::string::npos);
    EXPECT_EQ(root_res.body.find("iface.max_peers || 64"), std::string::npos);
    EXPECT_NE(root_res.body.find("iface.target_peers != null"),
              std::string::npos);
    EXPECT_EQ(root_res.body.find("iface.target_peers || 16"),
              std::string::npos);
    EXPECT_EQ(root_res.body.find("preview-banner"), std::string::npos);
    EXPECT_EQ(root_res.body.find("preview_mode"), std::string::npos);
    EXPECT_EQ(root_res.body.find("btn-demo-toggle"), std::string::npos);
    EXPECT_EQ(root_res.body.find("demo-banner"), std::string::npos);
    EXPECT_EQ(root_res.body.find("btn-offline-demo"), std::string::npos);
    EXPECT_EQ(root_res.body.find("seedDemoData"), std::string::npos);
    EXPECT_EQ(root_res.body.find("enterDemoMode"), std::string::npos);
    EXPECT_EQ(root_res.body.find("demoMode"), std::string::npos);
    EXPECT_NE(root_res.body.find("panel-torrents"), std::string::npos);
    EXPECT_NE(root_res.body.find("panel-wans"), std::string::npos);
    EXPECT_NE(root_res.body.find("panel-settings"), std::string::npos);
    EXPECT_NE(root_res.body.find("add-torrent-modal"), std::string::npos);
    EXPECT_NE(root_res.body.find("torrent-inspector"), std::string::npos);
    EXPECT_NE(root_res.body.find("confirm-remove-modal"), std::string::npos);
    EXPECT_NE(root_res.body.find("settings-modal"), std::string::npos);
    EXPECT_NE(root_res.body.find("filter-query"), std::string::npos);
    EXPECT_NE(root_res.body.find("/api/v1/torrents/bulk"), std::string::npos);
    EXPECT_NE(root_res.body.find("/api/v1/settings"), std::string::npos);

    const auto idx_res = http_call(port, "GET", "/index.html");
    ASSERT_TRUE(idx_res.ok);
    EXPECT_EQ(idx_res.status_code, 200);
    EXPECT_EQ(idx_res.body, root_res.body);

    const auto fav_res = http_call(port, "GET", "/favicon.ico");
    ASSERT_TRUE(fav_res.ok);
    EXPECT_EQ(fav_res.status_code, 204);
    EXPECT_TRUE(fav_res.body.empty());

    const auto post_root = http_call(port, "POST", "/", "{}");
    ASSERT_TRUE(post_root.ok);
    EXPECT_EQ(post_root.status_code, 405);
    EXPECT_NE(post_root.header("allow").find("GET"), std::string::npos);

    srv.stop();
}

TEST(UiTest, RestStatusInterfacesAndPolicyMutations) {
    WsaClientGuard wsa;
    ASSERT_TRUE(wsa.ok);

    TestHarness h;
    std::atomic<int> policy_changed_count{0};

    UiDependencies deps{};
    deps.config_mgr = h.cfg_mgr;
    deps.stats = h.stats.get();
    deps.on_policy_changed = [&]() {
        policy_changed_count.fetch_add(1, std::memory_order_relaxed);
    };
    UiServerOptions opts{};
    opts.bind = "127.0.0.1";
    opts.port = 0;

    UiServer srv(deps, opts);
    ASSERT_TRUE(srv.start().has_value());
    const uint16_t port = srv.actual_port();

    // GET /api/v1/status (no preview_mode; includes general settings)
    {
        const auto r = http_call(port, "GET", "/api/v1/status");
        ASSERT_TRUE(r.ok);
        EXPECT_EQ(r.status_code, 200);
        EXPECT_EQ(r.header("content-type"), "application/json; charset=utf-8");
        const auto j = parse_json(r.body);
        ASSERT_TRUE(j.has_value());
        EXPECT_EQ(j.value().find("preview_mode"), nullptr);
        EXPECT_EQ(*j.value().find("platform")->as_string(), "linux");
        EXPECT_EQ(j.value().find("total_torrents")->as_uint64(),
                  std::optional<uint64_t>(1u));
        EXPECT_NE(j.value().find("capabilities"), nullptr);
        EXPECT_NE(j.value().find("mptcp"), nullptr);
        const auto* gen = j.value().find("general");
        ASSERT_NE(gen, nullptr);
        EXPECT_EQ(gen->find("max_connections")->as_int64(),
                  std::optional<int64_t>(200));
    }

    // GET /api/v1/interfaces & GET /api/v1/interfaces/{name}
    {
        const auto r_all = http_call(port, "GET", "/api/v1/interfaces");
        ASSERT_TRUE(r_all.ok);
        EXPECT_EQ(r_all.status_code, 200);
        const auto j = parse_json(r_all.body);
        ASSERT_TRUE(j.has_value());
        const auto* arr = j.value().find("interfaces")->as_array();
        ASSERT_NE(arr, nullptr);
        ASSERT_EQ(arr->size(), 1u);
        EXPECT_EQ(*(*arr)[0].find("ifname")->as_string(), "wan0");

        const auto r_one = http_call(port, "GET", "/api/v1/interfaces/wan0");
        ASSERT_TRUE(r_one.ok);
        EXPECT_EQ(r_one.status_code, 200);
        const auto j_one = parse_json(r_one.body);
        ASSERT_TRUE(j_one.has_value());
        EXPECT_EQ(*j_one.value().find("ifname")->as_string(), "wan0");

        const auto r_miss =
            http_call(port, "GET", "/api/v1/interfaces/nonexistent0");
        ASSERT_TRUE(r_miss.ok);
        EXPECT_EQ(r_miss.status_code, 404);
    }

    // 404 on nonexistent0 for enable/disable/config
    {
        EXPECT_EQ(
            http_call(port, "POST", "/api/v1/interfaces/nonexistent0/enable")
                .status_code,
            404);
        EXPECT_EQ(
            http_call(port, "POST", "/api/v1/interfaces/nonexistent0/disable")
                .status_code,
            404);
        EXPECT_EQ(http_call(port, "POST",
                            "/api/v1/interfaces/nonexistent0/config",
                            R"({"cost_weight": 2.0})")
                      .status_code,
                  404);
    }

    // POST /disable & POST /enable
    {
        const auto r_dis =
            http_call(port, "POST", "/api/v1/interfaces/wan0/disable");
        ASSERT_TRUE(r_dis.ok);
        EXPECT_EQ(r_dis.status_code, 200);
        const auto j_dis = parse_json(r_dis.body);
        ASSERT_TRUE(j_dis.has_value());
        EXPECT_EQ(j_dis.value().find("enabled")->as_bool(),
                  std::optional<bool>(false));
        EXPECT_EQ(*j_dis.value().find("state")->as_string(), "DISABLED_BY_USER");

        const auto r_en =
            http_call(port, "POST", "/api/v1/interfaces/wan0/enable");
        ASSERT_TRUE(r_en.ok);
        EXPECT_EQ(r_en.status_code, 200);
        const auto j_en = parse_json(r_en.body);
        ASSERT_TRUE(j_en.has_value());
        EXPECT_EQ(j_en.value().find("enabled")->as_bool(),
                  std::optional<bool>(true));
        EXPECT_GE(policy_changed_count.load(), 2);
    }

    // POST /api/v1/interfaces/wan0/config valid update
    {
        const auto r_cfg = http_call(
            port, "POST", "/api/v1/interfaces/wan0/config",
            R"({"metered":true,"metered_cap_mb":200,"cost_weight":2.5,"max_peers":24,"target_peers":12,"outbound_only":true})");
        ASSERT_TRUE(r_cfg.ok);
        EXPECT_EQ(r_cfg.status_code, 200);
        const auto j = parse_json(r_cfg.body);
        ASSERT_TRUE(j.has_value());
        EXPECT_EQ(j.value().find("metered")->as_bool(),
                  std::optional<bool>(true));
        EXPECT_EQ(j.value().find("metered_cap_mb")->as_uint64(),
                  std::optional<uint64_t>(200u));
        EXPECT_DOUBLE_EQ(
            j.value().find("cost_weight")->as_double().value_or(0.0), 2.5);
        EXPECT_EQ(j.value().find("max_peers")->as_uint64(),
                  std::optional<uint64_t>(24u));
        EXPECT_EQ(j.value().find("target_peers")->as_uint64(),
                  std::optional<uint64_t>(12u));
        EXPECT_EQ(j.value().find("outbound_only")->as_bool(),
                  std::optional<bool>(true));
    }

    // POST /api/v1/interfaces/wan0/config invalid inputs -> 400
    const std::vector<std::string_view> bad_configs = {
        "",
        "{invalid",
        "[]",
        R"({"cost_weight": -1.0})",
        R"({"cost_weight": 0.5})",
        R"({"metered": true, "is_metered": false})",
        R"({"metered_cap_mb": 10, "metered_limit_bytes": 2048})",
        R"({"metered_cap_mb": 18446744073709551615})",
        R"({"max_peers": -1})",
        R"({"max_peers": 4294967296})",
        R"({"table_id": 254})",
    };
    for (const auto body : bad_configs) {
        const auto r = http_call(
            port, "POST", "/api/v1/interfaces/wan0/config", body);
        ASSERT_TRUE(r.ok);
        EXPECT_EQ(r.status_code, 400) << "Expected 400 for body: " << body;
    }

    srv.stop();
}

TEST(UiTest, RestTorrentsLifecycleAndNullControl503) {
    WsaClientGuard wsa;
    ASSERT_TRUE(wsa.ok);

    TestHarness h;
    UiDependencies deps{};
    deps.config_mgr = h.cfg_mgr;
    deps.stats = h.stats.get();
    deps.torrent_ctrl = &h.torrent_ctrl;
    UiServerOptions opts{};
    opts.bind = "127.0.0.1";
    opts.port = 0;

    UiServer srv(deps, opts);
    ASSERT_TRUE(srv.start().has_value());
    const uint16_t port = srv.actual_port();

    // GET /api/v1/torrents & GET /api/v1/torrents/{id}
    {
        const auto r_list = http_call(port, "GET", "/api/v1/torrents");
        ASSERT_TRUE(r_list.ok);
        EXPECT_EQ(r_list.status_code, 200);
        const auto j = parse_json(r_list.body);
        ASSERT_TRUE(j.has_value());
        ASSERT_EQ(j.value().find("torrents")->as_array()->size(), 1u);

        const auto r_one = http_call(port, "GET", "/api/v1/torrents/deadbeef");
        ASSERT_TRUE(r_one.ok);
        EXPECT_EQ(r_one.status_code, 200);

        const auto r_miss = http_call(port, "GET", "/api/v1/torrents/missing");
        ASSERT_TRUE(r_miss.ok);
        EXPECT_EQ(r_miss.status_code, 404);
    }

    // POST /api/v1/torrents (base64 & magnet & magnet_uri)
    {
        const auto r_b64 = http_call(
            port, "POST", "/api/v1/torrents",
            R"({"torrent_base64":"dGVzdA==","save_dir":"/tmp/dl1"})");
        ASSERT_TRUE(r_b64.ok);
        EXPECT_EQ(r_b64.status_code, 200);
        const auto j = parse_json(r_b64.body);
        ASSERT_TRUE(j.has_value());
        EXPECT_EQ(*j.value().find("id")->as_string(), "b64id111");
        EXPECT_EQ(*j.value().find("save_dir")->as_string(), "/tmp/dl1");

        const auto r_mag = http_call(
            port, "POST", "/api/v1/torrents",
            R"({"magnet":"magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567"})");
        ASSERT_TRUE(r_mag.ok);
        EXPECT_EQ(r_mag.status_code, 200);
        const auto j_mag = parse_json(r_mag.body);
        ASSERT_TRUE(j_mag.has_value());
        EXPECT_EQ(*j_mag.value().find("id")->as_string(), "magid222");

        const auto r_mag_uri = http_call(
            port, "POST", "/api/v1/torrents",
            R"({"magnet_uri":"magnet:?xt=urn:btih:abcdef0123456789abcdef0123456789abcdef01"})");
        ASSERT_TRUE(r_mag_uri.ok);
        EXPECT_EQ(r_mag_uri.status_code, 200);
    }

    // POST /api/v1/torrents invalid -> 400
    const std::vector<std::string_view> bad_adds = {
        "",
        "{bad",
        "{}",
        R"({"torrent_base64":"dGVzdA==","magnet":"magnet:?xt=urn:btih:1234"})",
        R"({"magnet":123})",
        R"({"torrent_base64":"invalid"})",
        R"({"magnet":"not-a-magnet"})",
    };
    for (const auto body : bad_adds) {
        const auto r = http_call(port, "POST", "/api/v1/torrents", body);
        ASSERT_TRUE(r.ok);
        EXPECT_EQ(r.status_code, 400) << "Expected 400 for body: " << body;
    }

    // pause / resume / remove + delete_files + error mappings
    {
        const auto r_pause =
            http_call(port, "POST", "/api/v1/torrents/deadbeef/pause");
        EXPECT_EQ(r_pause.status_code, 200);

        const auto r_resume =
            http_call(port, "POST", "/api/v1/torrents/deadbeef/resume");
        EXPECT_EQ(r_resume.status_code, 200);

        const auto r_rem_def =
            http_call(port, "POST", "/api/v1/torrents/deadbeef/remove");
        EXPECT_EQ(r_rem_def.status_code, 200);
        EXPECT_FALSE(h.torrent_ctrl.last_delete_files);

        const auto r_rem_del = http_call(
            port, "POST", "/api/v1/torrents/deadbeef/remove",
            R"({"delete_files":true})");
        EXPECT_EQ(r_rem_del.status_code, 200);
        EXPECT_TRUE(h.torrent_ctrl.last_delete_files);

        EXPECT_EQ(http_call(port, "POST", "/api/v1/torrents/deadbeef/remove",
                            "{bad")
                      .status_code,
                  400);
        EXPECT_EQ(http_call(port, "POST", "/api/v1/torrents/deadbeef/remove",
                            R"({"delete_files":"yes"})")
                      .status_code,
                  400);

        EXPECT_EQ(
            http_call(port, "POST", "/api/v1/torrents/missing/pause").status_code,
            404);
        EXPECT_EQ(
            http_call(port, "POST", "/api/v1/torrents/bad-id/resume").status_code,
            400);
        EXPECT_EQ(
            http_call(port, "POST", "/api/v1/torrents/fail-500/remove")
                .status_code,
            500);
    }

    srv.stop();

    // torrent_ctrl == nullptr -> 503 Service Unavailable
    deps.torrent_ctrl = nullptr;
    UiServer srv_ro(deps, opts);
    ASSERT_TRUE(srv_ro.start().has_value());
    const uint16_t ro_port = srv_ro.actual_port();

    EXPECT_EQ(
        http_call(ro_port, "POST", "/api/v1/torrents",
                  R"({"magnet":"magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567"})")
            .status_code,
        503);
    EXPECT_EQ(
        http_call(ro_port, "POST", "/api/v1/torrents/deadbeef/pause")
            .status_code,
        503);
    EXPECT_EQ(
        http_call(ro_port, "POST", "/api/v1/torrents/deadbeef/resume")
            .status_code,
        503);
    EXPECT_EQ(
        http_call(ro_port, "POST", "/api/v1/torrents/deadbeef/remove")
            .status_code,
        503);

    srv_ro.stop();
}

TEST(UiTest, RestAlertsDiagnosticsMptcpAndConfig) {
    WsaClientGuard wsa;
    ASSERT_TRUE(wsa.ok);

    TestHarness h;
    for (int i = 0; i < 5; ++i) {
        h.alerts.push_alert(diag::AlertSeverity::Warning, "health_mon",
                            "TEST_ALERT", "alert " + std::to_string(i), "wan0");
    }
    h.stats->tick();

    std::atomic<int> mptcp_cb_count{0};
    UiDependencies deps{};
    deps.config_mgr = h.cfg_mgr;
    deps.stats = h.stats.get();
    deps.on_mptcp_changed = [&](const config::MptcpConfig&) {
        mptcp_cb_count.fetch_add(1, std::memory_order_relaxed);
    };
    UiServerOptions opts{};
    opts.bind = "127.0.0.1";
    opts.port = 0;

    UiServer srv(deps, opts);
    ASSERT_TRUE(srv.start().has_value());
    const uint16_t port = srv.actual_port();

    // GET /api/v1/alerts with ?limit= and ?after_id=
    {
        const auto r_all = http_call(port, "GET", "/api/v1/alerts");
        ASSERT_TRUE(r_all.ok);
        EXPECT_EQ(r_all.status_code, 200);
        const auto j_all = parse_json(r_all.body);
        ASSERT_TRUE(j_all.has_value());
        const auto* arr = j_all.value().find("alerts")->as_array();
        ASSERT_NE(arr, nullptr);
        ASSERT_EQ(arr->size(), 5u);
        std::vector<uint64_t> ids;
        ids.reserve(arr->size());
        for (const auto& entry : *arr) {
            ids.push_back(entry.find("id")->as_uint64().value_or(0u));
        }
        std::sort(ids.begin(), ids.end());
        const uint64_t second_id = ids[1];

        const auto r_lim = http_call(port, "GET", "/api/v1/alerts?limit=2");
        ASSERT_TRUE(r_lim.ok);
        EXPECT_EQ(r_lim.status_code, 200);
        const auto j_lim = parse_json(r_lim.body);
        ASSERT_TRUE(j_lim.has_value());
        EXPECT_EQ(j_lim.value().find("alerts")->as_array()->size(), 2u);

        const auto r_after = http_call(
            port, "GET",
            "/api/v1/alerts?after_id=" + std::to_string(second_id) + "&limit=2");
        ASSERT_TRUE(r_after.ok);
        EXPECT_EQ(r_after.status_code, 200);
        const auto j_after = parse_json(r_after.body);
        ASSERT_TRUE(j_after.has_value());
        const auto* after_arr = j_after.value().find("alerts")->as_array();
        ASSERT_EQ(after_arr->size(), 2u);
        for (const auto& entry : *after_arr) {
            EXPECT_GT(entry.find("id")->as_uint64().value_or(0u), second_id);
        }

        EXPECT_EQ(http_call(port, "GET", "/api/v1/alerts?limit=abc").status_code,
                  400);
    }

    // GET /api/v1/diagnostics
    {
        const auto r_diag = http_call(port, "GET", "/api/v1/diagnostics");
        ASSERT_TRUE(r_diag.ok);
        EXPECT_EQ(r_diag.status_code, 200);
        const auto j = parse_json(r_diag.body);
        ASSERT_TRUE(j.has_value());
        EXPECT_EQ(*j.value().find("libtorrent_version")->as_string(), "2.1.3.0");
        EXPECT_EQ(
            *j.value().find("firewall")->find("backend_name")->as_string(),
            "nftables-mock");
        ASSERT_EQ(j.value().find("sockets")->as_array()->size(), 1u);
    }

    // GET & POST /api/v1/mptcp
    {
        const auto r_get = http_call(port, "GET", "/api/v1/mptcp");
        ASSERT_TRUE(r_get.ok);
        EXPECT_EQ(r_get.status_code, 200);

        const auto r_post = http_call(
            port, "POST", "/api/v1/mptcp",
            R"({"enabled":true,"vps_host":"198.51.100.10","vps_port":19045,"path_manager":"userspace","fwmark":8192})");
        ASSERT_TRUE(r_post.ok);
        EXPECT_EQ(r_post.status_code, 200);
        const auto j = parse_json(r_post.body);
        ASSERT_TRUE(j.has_value());
        EXPECT_EQ(j.value().find("enabled")->as_bool(),
                  std::optional<bool>(true));
        EXPECT_EQ(*j.value().find("vps_host")->as_string(), "198.51.100.10");
        EXPECT_EQ(j.value().find("vps_port")->as_uint64(),
                  std::optional<uint64_t>(19045u));
        EXPECT_EQ(mptcp_cb_count.load(), 1);

        EXPECT_EQ(http_call(port, "POST", "/api/v1/mptcp", "{bad").status_code,
                  400);
        EXPECT_EQ(http_call(port, "POST", "/api/v1/mptcp",
                            R"({"vps_port":70000})")
                      .status_code,
                  400);
        EXPECT_EQ(
            http_call(port, "POST", "/api/v1/mptcp", R"({"fwmark":0})")
                .status_code,
            400);
    }

    // GET /api/v1/config
    {
        const auto r_cfg = http_call(port, "GET", "/api/v1/config");
        ASSERT_TRUE(r_cfg.ok);
        EXPECT_EQ(r_cfg.status_code, 200);
        const auto j = parse_json(r_cfg.body);
        ASSERT_TRUE(j.has_value());
        EXPECT_NE(j.value().find("general"), nullptr);
        EXPECT_NE(j.value().find("ui"), nullptr);
        EXPECT_NE(j.value().find("health"), nullptr);
        EXPECT_NE(j.value().find("scheduler"), nullptr);
        EXPECT_NE(j.value().find("interfaces"), nullptr);
        EXPECT_NE(j.value().find("mptcp"), nullptr);
    }

    srv.stop();
}

TEST(UiTest, ErrorMatrixMethodsHeadersAndPayloadLimit) {
    WsaClientGuard wsa;
    ASSERT_TRUE(wsa.ok);

    TestHarness h;
    UiDependencies deps{};
    deps.config_mgr = h.cfg_mgr;
    deps.stats = h.stats.get();
    UiServerOptions opts{};
    opts.bind = "127.0.0.1";
    opts.port = 0;
    opts.max_body_bytes = 64u;

    UiServer srv(deps, opts);
    ASSERT_TRUE(srv.start().has_value());
    const uint16_t port = srv.actual_port();

    // 405 Method Not Allowed + Allow header
    {
        const auto r1 = http_call(port, "DELETE", "/api/v1/status");
        ASSERT_TRUE(r1.ok);
        EXPECT_EQ(r1.status_code, 405);
        EXPECT_NE(r1.header("allow").find("GET"), std::string::npos);

        const auto r2 =
            http_call(port, "GET", "/api/v1/interfaces/wan0/disable");
        ASSERT_TRUE(r2.ok);
        EXPECT_EQ(r2.status_code, 405);
        EXPECT_NE(r2.header("allow").find("POST"), std::string::npos);
    }

    // 404 unknown route
    {
        const auto r = http_call(port, "GET", "/api/v1/does/not/exist");
        ASSERT_TRUE(r.ok);
        EXPECT_EQ(r.status_code, 404);
    }

    // 400 on negative / non-numeric / conflicting duplicate Content-Length and chunked TE
    {
        const auto r_neg = send_raw_http_request(
            port,
            "POST /api/v1/mptcp HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: -5\r\n\r\n");
        ASSERT_TRUE(r_neg.ok);
        EXPECT_EQ(r_neg.status_code, 400);

        const auto r_alpha = send_raw_http_request(
            port,
            "POST /api/v1/mptcp HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: abc\r\n\r\n");
        ASSERT_TRUE(r_alpha.ok);
        EXPECT_EQ(r_alpha.status_code, 400);

        const auto r_dup = send_raw_http_request(
            port,
            "POST /api/v1/mptcp HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 2\r\nContent-Length: 5\r\n\r\n{}");
        ASSERT_TRUE(r_dup.ok);
        EXPECT_EQ(r_dup.status_code, 400);

        const auto r_chunked = send_raw_http_request(
            port,
            "POST /api/v1/mptcp HTTP/1.1\r\nHost: 127.0.0.1\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n\r\n");
        ASSERT_TRUE(r_chunked.ok);
        EXPECT_EQ(r_chunked.status_code, 400);
    }

    // 413 Payload Too Large when Content-Length > max_body_bytes (checked before allocating)
    {
        const auto r_big = send_raw_http_request(
            port,
            "POST /api/v1/mptcp HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 1024\r\n\r\n");
        ASSERT_TRUE(r_big.ok);
        EXPECT_EQ(r_big.status_code, 413);
    }

    srv.stop();
}

TEST(UiTest, WebSocketUpgradeCadenceNotifyPingCloseAndAbruptDisconnect) {
    WsaClientGuard wsa;
    ASSERT_TRUE(wsa.ok);

    TestHarness h;
    UiDependencies deps{};
    deps.config_mgr = h.cfg_mgr;
    deps.stats = h.stats.get();
    UiServerOptions opts{};
    opts.bind = "127.0.0.1";
    opts.port = 0;
    opts.ws_push_interval = std::chrono::milliseconds(1000);

    UiServer srv(deps, opts);
    ASSERT_TRUE(srv.start().has_value());
    const uint16_t port = srv.actual_port();

    // Non-upgrade GET /api/v1/ws -> 426; POST /api/v1/ws -> 405
    {
        const auto r426 = http_call(port, "GET", "/api/v1/ws");
        ASSERT_TRUE(r426.ok);
        EXPECT_EQ(r426.status_code, 426);
        EXPECT_EQ(r426.header("upgrade"), "websocket");

        const auto r405 = http_call(port, "POST", "/api/v1/ws", "{}");
        ASSERT_TRUE(r405.ok);
        EXPECT_EQ(r405.status_code, 405);
    }

    // Valid RFC 6455 handshake + 3-frame ~1s cadence check [1.2s, 3.5s]
    ScopedSocket ws(connect_tcp_127(port));
    ASSERT_TRUE(ws.valid());
    const std::string ws_req =
        "GET /api/v1/ws HTTP/1.1\r\n"
        "Host: 127.0.0.1:" +
        std::to_string(port) +
        "\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
        "Sec-WebSocket-Version: 13\r\n\r\n";
    ASSERT_TRUE(send_all_sock(ws.get(), ws_req.data(), ws_req.size()));

    std::string leftover;
    std::string upgrade_hdrs;
    ASSERT_TRUE(recv_http_upgrade_headers(ws.get(), leftover, upgrade_hdrs));
    EXPECT_NE(upgrade_hdrs.find("HTTP/1.1 101 Switching Protocols"),
              std::string::npos);
    EXPECT_NE(
        upgrade_hdrs.find("Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo="),
        std::string::npos);

    WsFrameDecoder dec(1024u * 1024u, false);
    const auto t_start = std::chrono::steady_clock::now();

    const auto f0 = read_ws_frame_from_sock(
        ws.get(), leftover, dec, std::chrono::milliseconds(2000));
    ASSERT_TRUE(f0.has_value());
    EXPECT_EQ(f0->opcode, WsOpcode::Text);
    const auto j0 = parse_json(f0->payload);
    ASSERT_TRUE(j0.has_value());
    ASSERT_NE(j0.value().find("sequence"), nullptr);
    ASSERT_NE(j0.value().find("status"), nullptr);
    ASSERT_NE(j0.value().find("interfaces"), nullptr);
    ASSERT_NE(j0.value().find("torrents"), nullptr);
    ASSERT_NE(j0.value().find("alerts"), nullptr);
    ASSERT_NE(j0.value().find("mptcp"), nullptr);

    const auto f1 = read_ws_frame_from_sock(
        ws.get(), leftover, dec, std::chrono::milliseconds(2500));
    ASSERT_TRUE(f1.has_value());
    EXPECT_EQ(f1->opcode, WsOpcode::Text);

    const auto f2 = read_ws_frame_from_sock(
        ws.get(), leftover, dec, std::chrono::milliseconds(2500));
    ASSERT_TRUE(f2.has_value());
    EXPECT_EQ(f2->opcode, WsOpcode::Text);

    const auto elapsed_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t_start)
            .count();
    EXPECT_GE(elapsed_ms, 1200);
    EXPECT_LE(elapsed_ms, 3500);

    // Ping -> Pong
    const auto ping = encode_masked_client_ws_frame(WsOpcode::Ping, "hb-ui");
    ASSERT_TRUE(send_all_sock(ws.get(), ping.data(), ping.size()));
    std::optional<WsFrame> pong;
    for (int i = 0; i < 8; ++i) {
        const auto f = read_ws_frame_from_sock(
            ws.get(), leftover, dec, std::chrono::milliseconds(1500));
        ASSERT_TRUE(f.has_value());
        if (f->opcode == WsOpcode::Pong) {
            pong = f;
            break;
        }
    }
    ASSERT_TRUE(pong.has_value());
    EXPECT_EQ(pong->payload, "hb-ui");

    // notify_now() push on REST mutation delivers updated state promptly
    const auto dis_res =
        http_call(port, "POST", "/api/v1/interfaces/wan0/disable");
    ASSERT_EQ(dis_res.status_code, 200);
    bool saw_disabled = false;
    for (int i = 0; i < 8; ++i) {
        const auto f = read_ws_frame_from_sock(
            ws.get(), leftover, dec, std::chrono::milliseconds(1000));
        ASSERT_TRUE(f.has_value());
        if (f->opcode != WsOpcode::Text) {
            continue;
        }
        const auto j = parse_json(f->payload);
        ASSERT_TRUE(j.has_value());
        const auto* arr = j.value().find("interfaces")->as_array();
        if (arr != nullptr && !arr->empty() &&
            (*arr)[0].find("enabled")->as_bool() == std::optional<bool>(false)) {
            saw_disabled = true;
            break;
        }
    }
    EXPECT_TRUE(saw_disabled);

    // Close handshake -> clean disconnect
    const std::string close_payload = {0x03, static_cast<char>(0xE8)};
    const auto close_f =
        encode_masked_client_ws_frame(WsOpcode::Close, close_payload);
    ASSERT_TRUE(send_all_sock(ws.get(), close_f.data(), close_f.size()));
    bool got_close = false;
    for (int i = 0; i < 8; ++i) {
        const auto f = read_ws_frame_from_sock(
            ws.get(), leftover, dec, std::chrono::milliseconds(1000));
        if (!f.has_value()) {
            break;
        }
        if (f->opcode == WsOpcode::Close) {
            got_close = true;
            break;
        }
    }
    EXPECT_TRUE(got_close);
    ws.close_now();
    EXPECT_TRUE(wait_until(
        [&]() { return srv.active_ws_clients() == 0u; },
        std::chrono::milliseconds(1500)));

    // Abrupt TCP disconnect without Close frame cleans up client cleanly
    {
        ScopedSocket ws2(connect_tcp_127(port));
        ASSERT_TRUE(ws2.valid());
        ASSERT_TRUE(send_all_sock(ws2.get(), ws_req.data(), ws_req.size()));
        std::string l2, h2;
        ASSERT_TRUE(recv_http_upgrade_headers(ws2.get(), l2, h2));
        EXPECT_TRUE(wait_until(
            [&]() { return srv.active_ws_clients() == 1u; },
            std::chrono::milliseconds(1500)));
        ws2.close_now();
    }
    EXPECT_TRUE(wait_until(
        [&]() { return srv.active_ws_clients() == 0u; },
        std::chrono::milliseconds(1500)));

    srv.stop();
}

TEST(UiTest, ConcurrentRestLoadAndCleanStopTeardown) {
    WsaClientGuard wsa;
    ASSERT_TRUE(wsa.ok);

    TestHarness h;
    UiDependencies deps{};
    deps.config_mgr = h.cfg_mgr;
    deps.stats = h.stats.get();
    deps.torrent_ctrl = &h.torrent_ctrl;
    UiServerOptions opts{};
    opts.bind = "127.0.0.1";
    opts.port = 0;
    opts.ws_push_interval = std::chrono::milliseconds(50);
    opts.worker_threads = 4;

    UiServer srv(deps, opts);
    ASSERT_TRUE(srv.start().has_value());
    const uint16_t port = srv.actual_port();

    // Connect 2 active WS clients that remain open through concurrent REST load & stop().
    const std::string ws_req =
        "GET /api/v1/ws HTTP/1.1\r\n"
        "Host: 127.0.0.1:" +
        std::to_string(port) +
        "\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
        "Sec-WebSocket-Version: 13\r\n\r\n";

    ScopedSocket ws1(connect_tcp_127(port));
    ScopedSocket ws2(connect_tcp_127(port));
    ASSERT_TRUE(ws1.valid());
    ASSERT_TRUE(ws2.valid());
    ASSERT_TRUE(send_all_sock(ws1.get(), ws_req.data(), ws_req.size()));
    ASSERT_TRUE(send_all_sock(ws2.get(), ws_req.data(), ws_req.size()));
    std::string l1, h1, l2, h2;
    ASSERT_TRUE(recv_http_upgrade_headers(ws1.get(), l1, h1));
    ASSERT_TRUE(recv_http_upgrade_headers(ws2.get(), l2, h2));

    // Launch 6 concurrent HTTP client threads issuing REST requests.
    std::atomic<int> failures{0};
    std::vector<std::thread> clients;
    for (int t = 0; t < 6; ++t) {
        clients.emplace_back([&, t]() {
            for (int i = 0; i < 15; ++i) {
                const int kind = (t + i) % 5;
                HttpClientResponse r;
                if (kind == 0) {
                    r = http_call(port, "GET", "/api/v1/status");
                } else if (kind == 1) {
                    r = http_call(port, "GET", "/api/v1/interfaces");
                } else if (kind == 2) {
                    r = http_call(port, "POST", "/api/v1/interfaces/wan0/enable");
                } else if (kind == 3) {
                    r = http_call(port, "GET", "/api/v1/alerts");
                } else {
                    r = http_call(port, "GET", "/api/v1/config");
                }
                if (!r.ok || r.status_code != 200) {
                    failures.fetch_add(1, std::memory_order_relaxed);
                }
            }
        });
    }
    for (auto& th : clients) {
        th.join();
    }
    EXPECT_EQ(failures.load(), 0);

    // Also hold an idle HTTP socket open without sending a request, then stop().
    ScopedSocket idle_http(connect_tcp_127(port));
    ASSERT_TRUE(idle_http.valid());

    const auto stop_t0 = std::chrono::steady_clock::now();
    srv.stop();
    const auto stop_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - stop_t0)
            .count();
    EXPECT_FALSE(srv.is_running());
    EXPECT_EQ(srv.active_ws_clients(), 0u);
    EXPECT_LT(stop_ms, 2000);
}

TEST(UiTest, ConcurrentRestMutationsAndWsUpgradesDuringStopCycles) {
    WsaClientGuard wsa;
    ASSERT_TRUE(wsa.ok);

    TestHarness h;
    UiDependencies deps{};
    deps.config_mgr = h.cfg_mgr;
    deps.stats = h.stats.get();
    deps.torrent_ctrl = &h.torrent_ctrl;
    UiServerOptions opts{};
    opts.bind = "127.0.0.1";
    opts.port = 0;
    opts.ws_push_interval = std::chrono::milliseconds(15);
    opts.request_timeout = std::chrono::milliseconds(500);
    opts.worker_threads = 4;

    UiServer srv(deps, opts);

    for (int cycle = 0; cycle < 15; ++cycle) {
        ASSERT_TRUE(srv.start().has_value());
        const uint16_t port = srv.actual_port();
        ASSERT_NE(port, 0u);

        std::atomic<bool> stop_clients{false};
        std::vector<std::thread> clients;

        for (int t = 0; t < 3; ++t) {
            clients.emplace_back([&, t]() {
                int i = 0;
                while (!stop_clients.load(std::memory_order_acquire)) {
                    if ((t + i) % 3 == 0) {
                        (void)http_call(port, "POST",
                                        "/api/v1/interfaces/wan0/enable");
                    } else if ((t + i) % 3 == 1) {
                        (void)http_call(port, "POST",
                                        "/api/v1/interfaces/wan0/disable");
                    } else {
                        (void)http_call(
                            port, "POST", "/api/v1/torrents",
                            R"({"magnet":"magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567"})");
                    }
                    ++i;
                }
            });
        }

        clients.emplace_back([&]() {
            const std::string ws_req =
                "GET /api/v1/ws HTTP/1.1\r\n"
                "Host: 127.0.0.1:" +
                std::to_string(port) +
                "\r\n"
                "Upgrade: websocket\r\n"
                "Connection: Upgrade\r\n"
                "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                "Sec-WebSocket-Version: 13\r\n\r\n";
            while (!stop_clients.load(std::memory_order_acquire)) {
                ScopedSocket ws(connect_tcp_127(port));
                if (ws.valid()) {
                    (void)send_all_sock(ws.get(), ws_req.data(), ws_req.size());
                    std::string leftover;
                    std::string hdrs;
                    (void)recv_http_upgrade_headers(
                        ws.get(), leftover, hdrs,
                        std::chrono::milliseconds(100));
                }
            }
        });

        std::this_thread::sleep_for(std::chrono::milliseconds(15));
        srv.stop();
        EXPECT_FALSE(srv.is_running());
        EXPECT_EQ(srv.actual_port(), 0u);
        EXPECT_EQ(srv.active_ws_clients(), 0u);

        stop_clients.store(true, std::memory_order_release);
        for (auto& th : clients) {
            th.join();
        }
    }

    // Also verify concurrent start() / stop() serialization on UiServer.
    std::thread starter([&]() {
        for (int i = 0; i < 10; ++i) {
            (void)srv.start();
            std::this_thread::yield();
        }
    });
    std::thread stopper([&]() {
        for (int i = 0; i < 10; ++i) {
            srv.stop();
            std::this_thread::yield();
        }
    });
    starter.join();
    stopper.join();
    srv.stop();
    EXPECT_FALSE(srv.is_running());
    EXPECT_EQ(srv.actual_port(), 0u);
}

TEST(UiTest, TorrentDetailsFilesBulkAndSettingsEndpoints) {
    WsaClientGuard wsa;
    ASSERT_TRUE(wsa.ok);

    TestHarness h;
    TorrentDetailsSnapshot det{};
    det.summary.id = "deadbeef";
    det.summary.infohash = "deadbeef";
    det.summary.name = "arch.iso";
    det.summary.state = "downloading";
    det.summary.save_dir = "/downloads";
    det.summary.progress = 0.25;
    det.summary.total_bytes = 4096ULL;
    det.summary.verified_bytes = 1024ULL;
    det.summary.peers_by_wan = {{"wan0", 2}};
    det.trackers.push_back(TorrentTrackerSnapshot{
        "https://tracker.example.org/announce", 0, "working", 5, 120, "ok"});
    det.peers.push_back(TorrentPeerSnapshot{
        "198.51.100.2:6881", "10.0.0.2:41000", "wan0", "libtorrent", "tcp",
        "I D", 50000.0, 10000.0, 1.0});
    det.files.push_back(
        TorrentFileSnapshot{0, "archlinux.iso", 4096ULL, 0.25, 1});
    h.engine.set_details({det});

    std::atomic<int> policy_changed_count{0};
    UiDependencies deps{};
    deps.config_mgr = h.cfg_mgr;
    deps.stats = h.stats.get();
    deps.torrent_ctrl = &h.torrent_ctrl;
    deps.on_policy_changed = [&]() {
        policy_changed_count.fetch_add(1, std::memory_order_relaxed);
    };
    UiServerOptions opts{};
    opts.bind = "127.0.0.1";
    opts.port = 0;

    UiServer srv(deps, opts);
    ASSERT_TRUE(srv.start().has_value());
    const uint16_t port = srv.actual_port();

    // GET /api/v1/torrents/{id}/details
    {
        const auto r_det =
            http_call(port, "GET", "/api/v1/torrents/deadbeef/details");
        ASSERT_TRUE(r_det.ok);
        EXPECT_EQ(r_det.status_code, 200);
        const auto j = parse_json(r_det.body);
        ASSERT_TRUE(j.has_value());
        EXPECT_EQ(*j.value().find("summary")->find("id")->as_string(),
                  "deadbeef");
        ASSERT_EQ(j.value().find("trackers")->as_array()->size(), 1u);
        ASSERT_EQ(j.value().find("peers")->as_array()->size(), 1u);
        EXPECT_EQ(*(*j.value().find("peers")->as_array())[0]
                       .find("wan_ifname")
                       ->as_string(),
                  "wan0");
        ASSERT_EQ(j.value().find("files")->as_array()->size(), 1u);

        EXPECT_EQ(
            http_call(port, "GET", "/api/v1/torrents/missing/details")
                .status_code,
            404);
        EXPECT_EQ(
            http_call(port, "POST", "/api/v1/torrents/deadbeef/details", "{}")
                .status_code,
            405);
    }

    // POST /api/v1/torrents/{id}/files
    {
        const auto r_single = http_call(
            port, "POST", "/api/v1/torrents/deadbeef/files",
            R"({"index":0,"priority":4})");
        ASSERT_TRUE(r_single.ok);
        EXPECT_EQ(r_single.status_code, 200);

        const auto r_batch = http_call(
            port, "POST", "/api/v1/torrents/deadbeef/files",
            R"({"priorities":[{"index":0,"priority":7},{"index":1,"priority":0}]})");
        ASSERT_TRUE(r_batch.ok);
        EXPECT_EQ(r_batch.status_code, 200);
        ASSERT_EQ(h.torrent_ctrl.file_priority_updates.size(), 3u);
        EXPECT_EQ(h.torrent_ctrl.file_priority_updates[0].priority, 4);
        EXPECT_EQ(h.torrent_ctrl.file_priority_updates[1].priority, 7);
        EXPECT_EQ(h.torrent_ctrl.file_priority_updates[2].priority, 0);

        EXPECT_EQ(http_call(port, "GET", "/api/v1/torrents/deadbeef/files")
                      .status_code,
                  405);
        EXPECT_EQ(http_call(port, "POST", "/api/v1/torrents/deadbeef/files",
                            R"({"index":-1,"priority":1})")
                      .status_code,
                  400);
        EXPECT_EQ(http_call(port, "POST", "/api/v1/torrents/deadbeef/files",
                            R"({"index":0,"priority":9})")
                      .status_code,
                  400);
        EXPECT_EQ(http_call(port, "POST", "/api/v1/torrents/missing/files",
                            R"({"index":0,"priority":1})")
                      .status_code,
                  404);
    }

    // POST /api/v1/torrents/bulk (must dispatch before generic {id} GET!)
    {
        EXPECT_EQ(
            http_call(port, "GET", "/api/v1/torrents/bulk").status_code, 405);

        const auto r_bulk_ids = http_call(
            port, "POST", "/api/v1/torrents/bulk",
            R"({"action":"pause","ids":["deadbeef","missing"]})");
        ASSERT_TRUE(r_bulk_ids.ok);
        EXPECT_EQ(r_bulk_ids.status_code, 200);
        const auto jb = parse_json(r_bulk_ids.body);
        ASSERT_TRUE(jb.has_value());
        EXPECT_EQ(jb.value().find("ok")->as_bool(), std::optional<bool>(false));
        EXPECT_EQ(jb.value().find("affected")->as_uint64(),
                  std::optional<uint64_t>(1u));
        ASSERT_EQ(jb.value().find("errors")->as_array()->size(), 1u);

        const auto r_bulk_all = http_call(
            port, "POST", "/api/v1/torrents/bulk",
            R"({"action":"remove","all":true,"delete_files":true})");
        ASSERT_TRUE(r_bulk_all.ok);
        EXPECT_EQ(r_bulk_all.status_code, 200);
        const auto ja = parse_json(r_bulk_all.body);
        ASSERT_TRUE(ja.has_value());
        EXPECT_EQ(ja.value().find("ok")->as_bool(), std::optional<bool>(true));
        EXPECT_EQ(ja.value().find("affected")->as_uint64(),
                  std::optional<uint64_t>(1u));
        EXPECT_TRUE(h.torrent_ctrl.last_delete_files);

        EXPECT_EQ(http_call(port, "POST", "/api/v1/torrents/bulk",
                            R"({"action":"bogus","all":true})")
                      .status_code,
                  400);
        EXPECT_EQ(http_call(port, "POST", "/api/v1/torrents/bulk",
                            R"({"action":"pause"})")
                      .status_code,
                  400);
    }

    // GET & POST /api/v1/settings (reflected in /api/v1/config & /api/v1/status)
    {
        const auto r_get = http_call(port, "GET", "/api/v1/settings");
        ASSERT_TRUE(r_get.ok);
        EXPECT_EQ(r_get.status_code, 200);

        const auto r_post = http_call(
            port, "POST", "/api/v1/settings",
            R"({"max_download_rate_bps":2097152,"max_upload_rate_bps":524288,"max_connections":320,"max_connections_per_torrent":64,"enable_pex":false,"enable_lsd":true})");
        ASSERT_TRUE(r_post.ok);
        EXPECT_EQ(r_post.status_code, 200);
        const auto js = parse_json(r_post.body);
        ASSERT_TRUE(js.has_value());
        EXPECT_EQ(js.value().find("max_download_rate_bps")->as_int64(),
                  std::optional<int64_t>(2097152));
        EXPECT_EQ(js.value().find("max_upload_rate_bps")->as_int64(),
                  std::optional<int64_t>(524288));
        EXPECT_EQ(js.value().find("max_connections")->as_int64(),
                  std::optional<int64_t>(320));
        EXPECT_EQ(js.value().find("max_connections_per_torrent")->as_int64(),
                  std::optional<int64_t>(64));
        EXPECT_EQ(js.value().find("enable_pex")->as_bool(),
                  std::optional<bool>(false));
        EXPECT_EQ(js.value().find("enable_lsd")->as_bool(),
                  std::optional<bool>(true));
        EXPECT_GE(policy_changed_count.load(), 1);

        const auto r_cfg = http_call(port, "GET", "/api/v1/config");
        ASSERT_TRUE(r_cfg.ok);
        const auto jc = parse_json(r_cfg.body);
        ASSERT_TRUE(jc.has_value());
        EXPECT_EQ(jc.value().find("general")->find("max_download_rate_bps")->as_int64(),
                  std::optional<int64_t>(2097152));

        const auto r_st = http_call(port, "GET", "/api/v1/status");
        ASSERT_TRUE(r_st.ok);
        const auto jst = parse_json(r_st.body);
        ASSERT_TRUE(jst.has_value());
        EXPECT_EQ(jst.value().find("general")->find("enable_lsd")->as_bool(),
                  std::optional<bool>(true));

        EXPECT_EQ(http_call(port, "POST", "/api/v1/settings",
                            R"({"max_download_rate_bps":-1})")
                      .status_code,
                  400);
        EXPECT_EQ(http_call(port, "POST", "/api/v1/settings",
                            R"({"max_connections":-5})")
                      .status_code,
                  400);
        EXPECT_EQ(http_call(port, "POST", "/api/v1/settings",
                            R"({"enable_pex":"yes"})")
                      .status_code,
                  400);
        EXPECT_EQ(http_call(port, "DELETE", "/api/v1/settings").status_code,
                  405);
    }

    srv.stop();

    // Default ITorrentControl::set_file_priority -> 501, nullptr -> 503
    class MinimalTorrentControl final : public ITorrentControl {
    public:
        common::Result<UiTorrentAddResult> add_torrent_base64(
            std::string_view, std::string_view) override {
            return common::Result<UiTorrentAddResult>::err(ENOTSUP, "no");
        }
        common::Result<UiTorrentAddResult> add_magnet(
            std::string_view, std::string_view) override {
            return common::Result<UiTorrentAddResult>::err(ENOTSUP, "no");
        }
        common::Result<void> pause_torrent(std::string_view) override {
            return common::Result<void>::ok();
        }
        common::Result<void> resume_torrent(std::string_view) override {
            return common::Result<void>::ok();
        }
        common::Result<void> remove_torrent(std::string_view, bool) override {
            return common::Result<void>::ok();
        }
    } min_ctrl;

    deps.torrent_ctrl = &min_ctrl;
    UiServer srv_min(deps, opts);
    ASSERT_TRUE(srv_min.start().has_value());
    EXPECT_EQ(http_call(srv_min.actual_port(), "POST",
                        "/api/v1/torrents/deadbeef/files",
                        R"({"index":0,"priority":1})")
                  .status_code,
              501);
    srv_min.stop();

    deps.torrent_ctrl = nullptr;
    UiServer srv_null(deps, opts);
    ASSERT_TRUE(srv_null.start().has_value());
    EXPECT_EQ(http_call(srv_null.actual_port(), "POST",
                        "/api/v1/torrents/bulk",
                        R"({"action":"pause","all":true})")
                  .status_code,
              503);
    EXPECT_EQ(http_call(srv_null.actual_port(), "POST",
                        "/api/v1/torrents/deadbeef/files",
                        R"({"index":0,"priority":1})")
                  .status_code,
              503);
    srv_null.stop();
}

}  // namespace
