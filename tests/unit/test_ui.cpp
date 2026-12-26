#include "jumpup/ui/ui_server.hpp"

#include "jumpup/bw_meter/bw_meter.hpp"
#include "jumpup/common/crypto.hpp"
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
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <unordered_map>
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

    // Consumer UI polish & tab identity contracts (Section 14):
    EXPECT_NE(root_res.body.find("<title>JumpUp</title>"), std::string::npos);
    EXPECT_NE(root_res.body.find("/favicon.svg"), std::string::npos);
    EXPECT_NE(root_res.body.find("/manifest.webmanifest"), std::string::npos);
    EXPECT_NE(root_res.body.find("Downloads"), std::string::npos);
    EXPECT_NE(root_res.body.find("Connections"), std::string::npos);
    EXPECT_NE(root_res.body.find("Settings"), std::string::npos);
    EXPECT_NE(root_res.body.find("Free Disk Space"), std::string::npos);
    EXPECT_EQ(root_res.body.find("LIVE #"), std::string::npos);
    EXPECT_EQ(root_res.body.find("fmtBitRate"), std::string::npos);

    const auto idx_res = http_call(port, "GET", "/index.html");
    ASSERT_TRUE(idx_res.ok);
    EXPECT_EQ(idx_res.status_code, 200);
    EXPECT_EQ(idx_res.body, root_res.body);

    const auto fav_res = http_call(port, "GET", "/favicon.ico");
    ASSERT_TRUE(fav_res.ok);
    EXPECT_EQ(fav_res.status_code, 204);
    EXPECT_TRUE(fav_res.body.empty());

    // GET /favicon.svg -> 200 image/svg+xml matching packaging/icons/jumpup.svg; POST -> 405
    {
        const auto fav_svg = http_call(port, "GET", "/favicon.svg");
        ASSERT_TRUE(fav_svg.ok);
        EXPECT_EQ(fav_svg.status_code, 200);
        EXPECT_EQ(fav_svg.header("content-type").rfind("image/svg+xml", 0), 0u)
            << fav_svg.header("content-type");
        EXPECT_FALSE(fav_svg.body.empty());
        EXPECT_NE(fav_svg.body.find("<svg "), std::string::npos);
        EXPECT_NE(fav_svg.body.find("</svg>"), std::string::npos);

        std::filesystem::path svg_path =
            std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() /
            "packaging" / "icons" / "jumpup.svg";
        std::error_code ec;
        if (!std::filesystem::exists(svg_path, ec)) {
            auto cur = std::filesystem::current_path(ec);
            for (int depth = 0; depth < 5 && !cur.empty(); ++depth) {
                const auto cand = cur / "packaging" / "icons" / "jumpup.svg";
                if (std::filesystem::exists(cand, ec)) {
                    svg_path = cand;
                    break;
                }
                cur = cur.parent_path();
            }
        }
        if (std::filesystem::exists(svg_path, ec)) {
            std::ifstream ifs(svg_path, std::ios::binary);
            ASSERT_TRUE(ifs.is_open()) << svg_path;
            std::ostringstream oss;
            oss << ifs.rdbuf();
            std::string expected_svg = oss.str();
            expected_svg.erase(
                std::remove(expected_svg.begin(), expected_svg.end(), '\r'),
                expected_svg.end());
            EXPECT_EQ(fav_svg.body, expected_svg);
        }

        const auto post_svg = http_call(port, "POST", "/favicon.svg", "{}");
        ASSERT_TRUE(post_svg.ok);
        EXPECT_EQ(post_svg.status_code, 405);
        EXPECT_NE(post_svg.header("allow").find("GET"), std::string::npos);
    }

    // GET /manifest.webmanifest -> 200 application/manifest+json; POST -> 405
    {
        const auto mf = http_call(port, "GET", "/manifest.webmanifest");
        ASSERT_TRUE(mf.ok);
        EXPECT_EQ(mf.status_code, 200);
        EXPECT_EQ(
            mf.header("content-type").rfind("application/manifest+json", 0), 0u)
            << mf.header("content-type");
        const auto jm = parse_json(mf.body);
        ASSERT_TRUE(jm.has_value()) << mf.body;
        const auto* display = jm.value().find("display");
        ASSERT_NE(display, nullptr);
        ASSERT_NE(display->as_string(), nullptr);
        EXPECT_EQ(*display->as_string(), "standalone");
        const auto* icons = jm.value().find("icons");
        ASSERT_NE(icons, nullptr);
        ASSERT_NE(icons->as_array(), nullptr);
        ASSERT_FALSE(icons->as_array()->empty());
        bool has_svg_icon = false;
        bool has_192_icon = false;
        bool has_512_icon = false;
        for (const auto& icon : *icons->as_array()) {
            const auto* src = icon.find("src");
            if (src != nullptr && src->as_string() != nullptr) {
                if (*src->as_string() == "/favicon.svg") {
                    has_svg_icon = true;
                } else if (*src->as_string() == "/icon-192.png") {
                    has_192_icon = true;
                } else if (*src->as_string() == "/icon-512.png") {
                    has_512_icon = true;
                }
            }
        }
        EXPECT_TRUE(has_svg_icon);
        EXPECT_TRUE(has_192_icon);
        EXPECT_TRUE(has_512_icon);

        for (const char* png_path : {"/icon-192.png", "/icon-512.png"}) {
            const auto png_res = http_call(port, "GET", png_path);
            ASSERT_TRUE(png_res.ok);
            EXPECT_EQ(png_res.status_code, 200);
            EXPECT_EQ(png_res.header("content-type"), "image/png");
            ASSERT_GE(png_res.body.size(), 8u);
            EXPECT_EQ(png_res.body.substr(0, 4), "\x89PNG");
        }

        const auto post_mf =
            http_call(port, "POST", "/manifest.webmanifest", "{}");
        ASSERT_TRUE(post_mf.ok);
        EXPECT_EQ(post_mf.status_code, 405);
        EXPECT_NE(post_mf.header("allow").find("GET"), std::string::npos);
    }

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
        const auto dl1_path =
            (std::filesystem::temp_directory_path() / "jumpup_ui_dl1")
                .lexically_normal();
        const auto r_b64 = http_call(
            port, "POST", "/api/v1/torrents",
            std::string(R"({"torrent_base64":"dGVzdA==","save_dir":")") +
                dl1_path.generic_string() + R"("})");
        ASSERT_TRUE(r_b64.ok);
        ASSERT_EQ(r_b64.status_code, 200) << r_b64.body;
        const auto j = parse_json(r_b64.body);
        ASSERT_TRUE(j.has_value());
        ASSERT_NE(j.value().find("id"), nullptr);
        ASSERT_NE(j.value().find("id")->as_string(), nullptr);
        EXPECT_EQ(*j.value().find("id")->as_string(), "b64id111");
        ASSERT_NE(j.value().find("save_dir"), nullptr);
        ASSERT_NE(j.value().find("save_dir")->as_string(), nullptr);
        EXPECT_EQ(*j.value().find("save_dir")->as_string(), dl1_path.string());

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

// ============================================================================
// Milestone M4 Security, Auth, CSRF, Host/Origin & REST Contract Tests
// ============================================================================

HttpClientResponse send_raw_on_connected_socket(
    ClientSocket sock,
    std::string_view raw_request,
    std::chrono::milliseconds timeout = std::chrono::milliseconds(5000)) {
    HttpClientResponse out{};
    if (sock == kInvalidClientSocket) {
        return out;
    }
    if (!send_all_sock(sock, raw_request.data(), raw_request.size())) {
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
            sock, static_cast<int>(std::min<long long>(rem.count(), 250)));
        if (prc < 0) {
            return out;
        }
        if (prc == 0) {
            continue;
        }
        const auto n = ::recv(sock, buf, static_cast<int>(sizeof(buf)), 0);
        if (n > 0) {
            raw.append(buf, static_cast<std::size_t>(n));
            continue;
        }
        if (n == 0) {
            break;
        }
        const int err = last_client_errno();
        if (err == EINTR || err == EAGAIN || err == EWOULDBLOCK) {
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
                const std::string k =
                    lower_ascii(trim_ascii_copy(line.substr(0, colon)));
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

std::string build_http_request(
    uint16_t port,
    std::string_view method,
    std::string_view target,
    std::string_view body,
    const std::vector<std::pair<std::string, std::string>>& extra_headers,
    bool include_default_host = true) {
    bool has_host = false;
    bool has_ct = false;
    for (const auto& [k, v] : extra_headers) {
        (void)v;
        const std::string lk = lower_ascii(k);
        if (lk == "host") has_host = true;
        if (lk == "content-type") has_ct = true;
    }
    std::string req;
    req.append(method);
    req.push_back(' ');
    req.append(target);
    req.append(" HTTP/1.1\r\n");
    if (include_default_host && !has_host) {
        req.append("Host: 127.0.0.1:");
        req.append(std::to_string(port));
        req.append("\r\n");
    }
    req.append("Connection: close\r\n");
    for (const auto& [k, v] : extra_headers) {
        req.append(k);
        req.append(": ");
        req.append(v);
        req.append("\r\n");
    }
    if (!body.empty() || (!has_ct && (method == "POST" || method == "PATCH"))) {
        if (!has_ct) {
            req.append("Content-Type: application/json\r\n");
        }
        req.append("Content-Length: ");
        req.append(std::to_string(body.size()));
        req.append("\r\n");
    }
    req.append("\r\n");
    req.append(body);
    return req;
}

HttpClientResponse http_call_ex(
    uint16_t port,
    std::string_view method,
    std::string_view target,
    std::string_view body = {},
    const std::vector<std::pair<std::string, std::string>>& extra_headers = {},
    bool include_default_host = true) {
    return send_raw_http_request(
        port, build_http_request(port, method, target, body, extra_headers,
                                 include_default_host));
}

std::string extract_cookie_pair(std::string_view set_cookie) {
    const std::size_t semi = set_cookie.find(';');
    const std::string_view pair =
        (semi == std::string_view::npos) ? set_cookie
                                         : set_cookie.substr(0u, semi);
    return trim_ascii_copy(pair);
}

ClientSocket connect_tcp_v6_loopback(uint16_t port) {
    const ClientSocket s = ::socket(AF_INET6, SOCK_STREAM, IPPROTO_TCP);
    if (s == kInvalidClientSocket) {
        return kInvalidClientSocket;
    }
#if defined(__APPLE__)
    int one = 1;
    (void)::setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
    sockaddr_in6 addr{};
    addr.sin6_family = AF_INET6;
    addr.sin6_port = htons(port);
    if (::inet_pton(AF_INET6, "::1", &addr.sin6_addr) != 1) {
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

ClientSocket connect_tcp_bound_v4(const std::string& src_ip, uint16_t port) {
    const ClientSocket s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == kInvalidClientSocket) {
        return kInvalidClientSocket;
    }
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = 0;
    if (::inet_pton(AF_INET, src_ip.c_str(), &local.sin_addr) != 1) {
        close_client_socket(s);
        return kInvalidClientSocket;
    }
    if (::bind(s, reinterpret_cast<const sockaddr*>(&local), sizeof(local)) !=
        0) {
        close_client_socket(s);
        return kInvalidClientSocket;
    }
    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(port);
    ::inet_pton(AF_INET, "127.0.0.1", &dst.sin_addr);
    if (::connect(s, reinterpret_cast<const sockaddr*>(&dst), sizeof(dst)) !=
        0) {
        close_client_socket(s);
        return kInvalidClientSocket;
    }
    return s;
}

TEST(UiTest, AuthFailClosedTokensCookiesAndLogout) {
    WsaClientGuard wsa;
    ASSERT_TRUE(wsa.ok);

    TestHarness h;

    // 1. Non-loopback bind (0.0.0.0) with auth_enabled=false and empty credentials
    //    MUST fail closed (generates ephemeral token in memory).
    {
        UiDependencies deps{};
        deps.config_mgr = h.cfg_mgr;
        deps.stats = h.stats.get();
        UiServerOptions opts{};
        opts.bind = "0.0.0.0";
        opts.port = 0;
        opts.auth_enabled = false;

        UiServer srv(deps, opts);
        ASSERT_TRUE(srv.start().has_value());
        const uint16_t port = srv.actual_port();

        const auto st_public =
            http_call_ex(port, "GET", "/api/v1/auth/status");
        ASSERT_TRUE(st_public.ok);
        EXPECT_EQ(st_public.status_code, 200);
        EXPECT_EQ(st_public.header("x-content-type-options"), "nosniff");
        EXPECT_EQ(st_public.header("x-frame-options"), "DENY");
        EXPECT_EQ(st_public.header("referrer-policy"), "no-referrer");
        EXPECT_EQ(st_public.header("cache-control"), "no-store");
        EXPECT_NE(st_public.header("content-security-policy").find("default-src 'self'"),
                  std::string::npos);

        const auto j_auth = parse_json(st_public.body);
        ASSERT_TRUE(j_auth.has_value());
        EXPECT_EQ(j_auth.value().find("auth_required")->as_bool(),
                  std::optional<bool>(true));
        EXPECT_EQ(j_auth.value().find("authenticated")->as_bool(),
                  std::optional<bool>(false));
        EXPECT_EQ(j_auth.value().find("has_token")->as_bool(),
                  std::optional<bool>(true));
        EXPECT_EQ(j_auth.value().find("has_password")->as_bool(),
                  std::optional<bool>(false));
        ASSERT_NE(j_auth.value().find("csrf_token"), nullptr);
        EXPECT_FALSE(j_auth.value().find("csrf_token")->as_string()->empty());

        // Static SPA shell remains public.
        const auto root_r = http_call_ex(port, "GET", "/");
        ASSERT_TRUE(root_r.ok);
        EXPECT_EQ(root_r.status_code, 200);

        // Protected routes fail closed with 401 + error_code = "auth_required".
        for (const auto& [m, p, b] :
             std::vector<std::tuple<std::string, std::string, std::string>>{
                 {"GET", "/api/v1/status", ""},
                 {"GET", "/api/v1/config", ""},
                 {"POST", "/api/v1/settings", R"({"enable_upnp":true})"},
             }) {
            const auto r = http_call_ex(port, m, p, b);
            ASSERT_TRUE(r.ok);
            EXPECT_EQ(r.status_code, 401) << m << " " << p;
            const auto jr = parse_json(r.body);
            ASSERT_TRUE(jr.has_value());
            EXPECT_EQ(*jr.value().find("error_code")->as_string(),
                      "auth_required");
            EXPECT_FALSE(jr.value().find("error")->as_string()->empty());
            EXPECT_FALSE(jr.value().find("error_hint")->as_string()->empty());
        }

        // Unauthenticated WS upgrade fails closed with 401 before 101.
        const auto ws_401 = send_raw_http_request(
            port,
            "GET /api/v1/ws HTTP/1.1\r\n"
            "Host: 127.0.0.1:" +
                std::to_string(port) +
                "\r\n"
                "Upgrade: websocket\r\n"
                "Connection: Upgrade\r\n"
                "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                "Sec-WebSocket-Version: 13\r\n\r\n");
        ASSERT_TRUE(ws_401.ok);
        EXPECT_EQ(ws_401.status_code, 401);

        srv.stop();
    }

    // 2. Explicit token + PBKDF2 password + local_ipc_token + cookie + logout
    {
        const std::string api_tok = "tok-super-secret-0123456789abcdef";
        const std::string local_tok = "local-ipc-secret-9876543210fedcba";
        const std::string pw_hash =
            common::crypto::hash_password("hunter2pass!", 10000u);
        ASSERT_TRUE(common::crypto::is_valid_password_hash(pw_hash));

        {
            config::JumpUpConfig cfg = h.cfg_mgr->snapshot();
            cfg.ui.auth_enabled = true;
            cfg.ui.auth_token = api_tok;
            cfg.ui.auth_username = "alice";
            cfg.ui.auth_password_hash = pw_hash;
            ASSERT_TRUE(h.cfg_mgr->replace_config(cfg).has_value());
        }

        UiDependencies deps{};
        deps.config_mgr = h.cfg_mgr;
        deps.stats = h.stats.get();
        UiServerOptions opts{};
        opts.bind = "127.0.0.1";
        opts.port = 0;
        opts.auth_enabled = true;
        opts.auth_token = api_tok;
        opts.auth_username = "alice";
        opts.auth_password_hash = pw_hash;
        opts.local_ipc_token = local_tok;

        UiServer srv(deps, opts);
        ASSERT_TRUE(srv.start().has_value());
        const uint16_t port = srv.actual_port();

        // Bearer token, X-JumpUp-Token, and loopback X-JumpUp-Local-Token
        {
            const auto r_bearer = http_call_ex(
                port, "GET", "/api/v1/config", "",
                {{"Authorization", "Bearer " + api_tok}});
            ASSERT_TRUE(r_bearer.ok);
            EXPECT_EQ(r_bearer.status_code, 200);
            // Secret redaction check
            EXPECT_EQ(r_bearer.body.find(api_tok), std::string::npos);
            EXPECT_EQ(r_bearer.body.find(pw_hash), std::string::npos);
            const auto jc = parse_json(r_bearer.body);
            ASSERT_TRUE(jc.has_value());
            const auto* uio = jc.value().find("ui");
            ASSERT_NE(uio, nullptr);
            EXPECT_EQ(uio->find("auth_required")->as_bool(),
                      std::optional<bool>(true));
            EXPECT_EQ(uio->find("has_token")->as_bool(),
                      std::optional<bool>(true));
            EXPECT_EQ(uio->find("has_password")->as_bool(),
                      std::optional<bool>(true));
            EXPECT_EQ(uio->find("auth_token"), nullptr);
            EXPECT_EQ(uio->find("auth_password_hash"), nullptr);

            EXPECT_EQ(http_call_ex(port, "GET", "/api/v1/status", "",
                                   {{"X-JumpUp-Token", api_tok}})
                          .status_code,
                      200);
            EXPECT_EQ(http_call_ex(port, "GET", "/api/v1/status", "",
                                   {{"X-JumpUp-Token", "wrong-token"}})
                          .status_code,
                      401);
            EXPECT_EQ(http_call_ex(port, "GET", "/api/v1/status", "",
                                   {{"X-JumpUp-Local-Token", local_tok}})
                          .status_code,
                      200);
        }

        // Login with password -> HttpOnly; SameSite=Strict cookie + csrf_token
        std::string cookie_pair;
        std::string csrf_tok;
        {
            const auto bad_pw = http_call_ex(
                port, "POST", "/api/v1/auth/login",
                R"({"username":"alice","password":"wrong"})");
            ASSERT_TRUE(bad_pw.ok);
            EXPECT_EQ(bad_pw.status_code, 401);
            const auto jb = parse_json(bad_pw.body);
            ASSERT_TRUE(jb.has_value());
            EXPECT_EQ(*jb.value().find("error_code")->as_string(),
                      "invalid_credentials");

            const auto good_pw = http_call_ex(
                port, "POST", "/api/v1/auth/login",
                R"({"username":"alice","password":"hunter2pass!"})");
            ASSERT_TRUE(good_pw.ok);
            EXPECT_EQ(good_pw.status_code, 200);
            const std::string sc = good_pw.header("set-cookie");
            EXPECT_NE(sc.find("jumpup_session="), std::string::npos);
            EXPECT_NE(sc.find("HttpOnly"), std::string::npos);
            EXPECT_NE(sc.find("SameSite=Strict"), std::string::npos);
            cookie_pair = extract_cookie_pair(sc);
            const auto jg = parse_json(good_pw.body);
            ASSERT_TRUE(jg.has_value());
            EXPECT_EQ(jg.value().find("authenticated")->as_bool(),
                      std::optional<bool>(true));
            csrf_tok = *jg.value().find("csrf_token")->as_string();
            EXPECT_FALSE(csrf_tok.empty());
        }

        // Cookie authenticates status, auth/status, and WS upgrade
        {
            const auto r_st = http_call_ex(port, "GET", "/api/v1/auth/status",
                                           "", {{"Cookie", cookie_pair}});
            ASSERT_TRUE(r_st.ok);
            EXPECT_EQ(r_st.status_code, 200);
            const auto js = parse_json(r_st.body);
            ASSERT_TRUE(js.has_value());
            EXPECT_EQ(js.value().find("authenticated")->as_bool(),
                      std::optional<bool>(true));
            EXPECT_EQ(*js.value().find("csrf_token")->as_string(), csrf_tok);

            // Tampered cookie fails
            std::string bad_cookie = cookie_pair;
            bad_cookie.back() = (bad_cookie.back() == 'a') ? 'b' : 'a';
            EXPECT_EQ(http_call_ex(port, "GET", "/api/v1/status", "",
                                   {{"Cookie", bad_cookie}})
                          .status_code,
                      401);

            // Browser WS upgrade with Cookie + same-origin Origin succeeds
            ScopedSocket ws(connect_tcp_127(port));
            ASSERT_TRUE(ws.valid());
            const std::string ws_req =
                "GET /api/v1/ws HTTP/1.1\r\n"
                "Host: 127.0.0.1:" +
                std::to_string(port) +
                "\r\n"
                "Origin: http://127.0.0.1:" +
                std::to_string(port) +
                "\r\n"
                "Cookie: " +
                cookie_pair +
                "\r\n"
                "Upgrade: websocket\r\n"
                "Connection: Upgrade\r\n"
                "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                "Sec-WebSocket-Version: 13\r\n\r\n";
            ASSERT_TRUE(send_all_sock(ws.get(), ws_req.data(), ws_req.size()));
            std::string leftover, hdrs;
            ASSERT_TRUE(recv_http_upgrade_headers(ws.get(), leftover, hdrs));
            EXPECT_NE(hdrs.find("101 Switching Protocols"), std::string::npos);
            WsFrameDecoder dec(1024u * 1024u, false);
            const auto f0 = read_ws_frame_from_sock(
                ws.get(), leftover, dec, std::chrono::milliseconds(1500));
            ASSERT_TRUE(f0.has_value());
            EXPECT_EQ(f0->opcode, WsOpcode::Text);
        }

        // Unauthenticated POST /api/v1/auth/logout must fail with 401 and MUST NOT
        // bump session_epoch to invalidate active authenticated sessions.
        {
            const auto unauth_out = http_call_ex(
                port, "POST", "/api/v1/auth/logout", "", {});
            ASSERT_TRUE(unauth_out.ok);
            EXPECT_EQ(unauth_out.status_code, 401);

            EXPECT_EQ(http_call_ex(port, "GET", "/api/v1/status", "",
                                   {{"Cookie", cookie_pair}})
                          .status_code,
                      200);
        }

        // Logout invalidates issued cookie via epoch bump
        {
            const auto r_out = http_call_ex(
                port, "POST", "/api/v1/auth/logout", "",
                {{"Cookie", cookie_pair}, {"X-CSRF-Token", csrf_tok}});
            ASSERT_TRUE(r_out.ok);
            EXPECT_EQ(r_out.status_code, 200);
            EXPECT_NE(r_out.header("set-cookie").find("Max-Age=0"),
                      std::string::npos);

            EXPECT_EQ(http_call_ex(port, "GET", "/api/v1/status", "",
                                   {{"Cookie", cookie_pair}})
                          .status_code,
                      401);
        }

        srv.stop();
    }
}

TEST(UiTest, DualStackLoopbackLocalTokenAndWildcardBind) {
    WsaClientGuard wsa;
    ASSERT_TRUE(wsa.ok);

    TestHarness h;
    UiDependencies deps{};
    deps.config_mgr = h.cfg_mgr;
    deps.stats = h.stats.get();
    UiServerOptions opts{};
    opts.bind = "::";
    opts.port = 0;
    opts.local_ipc_token = "dual-stack-local-token-1234567890";

    UiServer srv(deps, opts);
    const auto start_res = srv.start();
    if (!start_res.has_value()) {
        GTEST_SKIP() << "IPv6 wildcard bind '::' unavailable: "
                     << start_res.error().message;
    }
    const uint16_t port = srv.actual_port();

    // IPv4 client connecting to '::' produces ::ffff:127.0.0.1 peer on dual-stack socket
    {
        const auto r_no_tok = http_call_ex(port, "GET", "/api/v1/status");
        ASSERT_TRUE(r_no_tok.ok);
        EXPECT_EQ(r_no_tok.status_code, 401);

        const auto r_local = http_call_ex(
            port, "GET", "/api/v1/status", "",
            {{"X-JumpUp-Local-Token", opts.local_ipc_token}});
        ASSERT_TRUE(r_local.ok);
        EXPECT_EQ(r_local.status_code, 200);
    }

    // Native IPv6 ::1 loopback client also works with X-JumpUp-Local-Token
    {
        ScopedSocket s6(connect_tcp_v6_loopback(port));
        if (s6.valid()) {
            const std::string req = build_http_request(
                port, "GET", "/api/v1/status", "",
                {{"Host", "[::1]:" + std::to_string(port)},
                 {"X-JumpUp-Local-Token", opts.local_ipc_token}});
            const auto r6 = send_raw_on_connected_socket(s6.get(), req);
            ASSERT_TRUE(r6.ok);
            EXPECT_EQ(r6.status_code, 200);
        }
    }

    srv.stop();
}

TEST(UiTest, LoginRateLimiterCooldownResetAndBoundedMap) {
    WsaClientGuard wsa;
    ASSERT_TRUE(wsa.ok);

    TestHarness h;
    UiDependencies deps{};
    deps.config_mgr = h.cfg_mgr;
    deps.stats = h.stats.get();
    UiServerOptions opts{};
    opts.bind = "127.0.0.1";
    opts.port = 0;
    opts.auth_enabled = true;
    opts.auth_token = "valid-rate-limit-token-0123456789";

    UiServer srv(deps, opts);
    ASSERT_TRUE(srv.start().has_value());
    const uint16_t port = srv.actual_port();

    // 4 consecutive failures followed by success resets the failure counter
    for (int i = 0; i < 4; ++i) {
        const auto r = http_call_ex(port, "POST", "/api/v1/auth/login",
                                    R"({"token":"wrong"})");
        ASSERT_TRUE(r.ok);
        EXPECT_EQ(r.status_code, 401);
    }
    {
        const auto r_ok = http_call_ex(
            port, "POST", "/api/v1/auth/login",
            std::string(R"({"token":")") + opts.auth_token + "\"}");
        ASSERT_TRUE(r_ok.ok);
        EXPECT_EQ(r_ok.status_code, 200);
    }

    // 5 consecutive failures trigger 429 cooldown on subsequent attempts
    for (int i = 0; i < 5; ++i) {
        const auto r = http_call_ex(port, "POST", "/api/v1/auth/login",
                                    R"({"token":"wrong"})");
        ASSERT_TRUE(r.ok);
        EXPECT_EQ(r.status_code, 401);
    }
    {
        const auto r_429 = http_call_ex(
            port, "POST", "/api/v1/auth/login",
            std::string(R"({"token":")") + opts.auth_token + "\"}");
        ASSERT_TRUE(r_429.ok);
        EXPECT_EQ(r_429.status_code, 429);
        EXPECT_FALSE(r_429.header("retry-after").empty());
        const auto j429 = parse_json(r_429.body);
        ASSERT_TRUE(j429.has_value());
        EXPECT_EQ(*j429.value().find("error_code")->as_string(),
                  "rate_limited");
    }

    // Exercise >1024 distinct loopback IPs (127.0.x.y) if kernel permits binding them
    {
        ScopedSocket probe(connect_tcp_bound_v4("127.0.1.1", port));
        if (probe.valid()) {
            probe.close_now();
            for (int idx = 1; idx <= 1030; ++idx) {
                const int b2 = (idx >> 8) + 1;
                const int b3 = (idx & 0xFF);
                if (b3 == 0 || b3 == 255) {
                    continue;
                }
                const std::string ip =
                    "127.0." + std::to_string(b2) + "." + std::to_string(b3);
                ScopedSocket s(connect_tcp_bound_v4(ip, port));
                if (!s.valid()) {
                    continue;
                }
                const std::string req = build_http_request(
                    port, "POST", "/api/v1/auth/login",
                    R"({"token":"wrong"})", {});
                const auto r = send_raw_on_connected_socket(s.get(), req);
                ASSERT_TRUE(r.ok);
                EXPECT_EQ(r.status_code, 401);
            }
            // Verify 127.0.1.1 was evicted when exceeding 1024 entries (fresh 401, not 429)
            ScopedSocket s_first(connect_tcp_bound_v4("127.0.1.1", port));
            ASSERT_TRUE(s_first.valid());
            const auto r_evicted = send_raw_on_connected_socket(
                s_first.get(),
                build_http_request(port, "POST", "/api/v1/auth/login",
                                   R"({"token":"wrong"})", {}));
            ASSERT_TRUE(r_evicted.ok);
            EXPECT_EQ(r_evicted.status_code, 401);
        }
    }

    srv.stop();
}

TEST(UiTest, SecurityHostOriginContentTypeAndCsrfDefense) {
    WsaClientGuard wsa;
    ASSERT_TRUE(wsa.ok);

    TestHarness h;
    UiDependencies deps{};
    deps.config_mgr = h.cfg_mgr;
    deps.stats = h.stats.get();
    UiServerOptions opts{};
    opts.bind = "127.0.0.1";
    opts.port = 0;
    opts.auth_enabled = false;
    opts.allowed_origins = {"https://jumpup.lan:8443"};

    UiServer srv(deps, opts);
    ASSERT_TRUE(srv.start().has_value());
    const uint16_t port = srv.actual_port();

    // 1. Host header validation (DNS rebinding defense across HTTP & WS)
    for (const std::string& bad_host :
         {std::string("evil.example:8080"), std::string("192.168.1.50:8080"),
          std::string("127.0.0.1:99999"), std::string("")}) {
        const auto r_get = http_call_ex(
            port, "GET", "/api/v1/status", "",
            bad_host.empty()
                ? std::vector<std::pair<std::string, std::string>>{}
                : std::vector<std::pair<std::string, std::string>>{
                      {"Host", bad_host}},
            false);
        ASSERT_TRUE(r_get.ok);
        EXPECT_EQ(r_get.status_code, 403) << "host=" << bad_host;
        const auto j = parse_json(r_get.body);
        ASSERT_TRUE(j.has_value());
        EXPECT_EQ(*j.value().find("error_code")->as_string(), "invalid_host");
    }

    // Bad Host on POST and WS upgrade
    {
        const auto r_post = http_call_ex(
            port, "POST", "/api/v1/settings", R"({"enable_upnp":true})",
            {{"Host", "evil.example:8080"}}, false);
        ASSERT_TRUE(r_post.ok);
        EXPECT_EQ(r_post.status_code, 403);

        const auto r_ws = send_raw_http_request(
            port,
            "GET /api/v1/ws HTTP/1.1\r\n"
            "Host: evil.example:8080\r\n"
            "Upgrade: websocket\r\n"
            "Connection: Upgrade\r\n"
            "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
            "Sec-WebSocket-Version: 13\r\n\r\n");
        ASSERT_TRUE(r_ws.ok);
        EXPECT_EQ(r_ws.status_code, 403);
    }

    // Allowed origin host works
    {
        const auto r_ao = http_call_ex(
            port, "GET", "/api/v1/status", "",
            {{"Host", "jumpup.lan:8443"}}, false);
        ASSERT_TRUE(r_ao.ok);
        EXPECT_EQ(r_ao.status_code, 200);
    }

    // 2. Origin & Sec-Fetch-Site validation on mutating HTTP & WS upgrade
    for (const auto& hdrs :
         std::vector<std::vector<std::pair<std::string, std::string>>>{
             {{"Origin", "https://evil.example"}},
             {{"Origin", "null"}},
             {{"Origin", "http://127.0.0.1:9999"}},
             {{"Sec-Fetch-Site", "cross-site"}},
         }) {
        const auto r = http_call_ex(port, "POST", "/api/v1/settings",
                                    R"({"enable_upnp":true})", hdrs);
        ASSERT_TRUE(r.ok);
        EXPECT_EQ(r.status_code, 403);
        const auto j = parse_json(r.body);
        ASSERT_TRUE(j.has_value());
        EXPECT_EQ(*j.value().find("error_code")->as_string(), "invalid_origin");
    }

    {
        const auto r_ws_origin = send_raw_http_request(
            port,
            "GET /api/v1/ws HTTP/1.1\r\n"
            "Host: 127.0.0.1:" +
                std::to_string(port) +
                "\r\n"
                "Origin: https://evil.example\r\n"
                "Upgrade: websocket\r\n"
                "Connection: Upgrade\r\n"
                "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                "Sec-WebSocket-Version: 13\r\n\r\n");
        ASSERT_TRUE(r_ws_origin.ok);
        EXPECT_EQ(r_ws_origin.status_code, 403);

        const auto r_ws_sfs = send_raw_http_request(
            port,
            "GET /api/v1/ws HTTP/1.1\r\n"
            "Host: 127.0.0.1:" +
                std::to_string(port) +
                "\r\n"
                "Sec-Fetch-Site: cross-site\r\n"
                "Upgrade: websocket\r\n"
                "Connection: Upgrade\r\n"
                "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                "Sec-WebSocket-Version: 13\r\n\r\n");
        ASSERT_TRUE(r_ws_sfs.ok);
        EXPECT_EQ(r_ws_sfs.status_code, 403);
    }

    // 3. Content-Type guard (415 on form / multipart / text/plain)
    for (const std::string& ct :
         {std::string("application/x-www-form-urlencoded"),
          std::string("multipart/form-data; boundary=abc"),
          std::string("text/plain;charset=UTF-8")}) {
        const auto r = http_call_ex(port, "POST", "/api/v1/settings",
                                    "enable_upnp=true", {{"Content-Type", ct}});
        ASSERT_TRUE(r.ok);
        EXPECT_EQ(r.status_code, 415) << ct;
        const auto j = parse_json(r.body);
        ASSERT_TRUE(j.has_value());
        EXPECT_EQ(*j.value().find("error_code")->as_string(),
                  "unsupported_media_type");
    }

    // 4. CSRF token check for browser requests (Origin/Sec-Fetch/Cookie)
    {
        const auto auth_st = http_call_ex(port, "GET", "/api/v1/auth/status");
        ASSERT_TRUE(auth_st.ok);
        const auto ja = parse_json(auth_st.body);
        ASSERT_TRUE(ja.has_value());
        const std::string csrf = *ja.value().find("csrf_token")->as_string();
        EXPECT_FALSE(csrf.empty());

        const std::string same_origin = "http://127.0.0.1:" + std::to_string(port);
        // Browser request without X-CSRF-Token -> 403 csrf_invalid
        const auto r_no_csrf = http_call_ex(
            port, "POST", "/api/v1/settings", R"({"enable_upnp":true})",
            {{"Origin", same_origin}, {"Sec-Fetch-Site", "same-origin"}});
        ASSERT_TRUE(r_no_csrf.ok);
        EXPECT_EQ(r_no_csrf.status_code, 403);
        const auto j_no_csrf = parse_json(r_no_csrf.body);
        ASSERT_TRUE(j_no_csrf.has_value());
        EXPECT_EQ(*j_no_csrf.value().find("error_code")->as_string(),
                  "csrf_invalid");

        // Browser request with X-CSRF-Token -> 200
        const auto r_with_csrf = http_call_ex(
            port, "POST", "/api/v1/settings", R"({"enable_upnp":true})",
            {{"Origin", same_origin},
             {"Sec-Fetch-Site", "same-origin"},
             {"X-CSRF-Token", csrf}});
        ASSERT_TRUE(r_with_csrf.ok);
        EXPECT_EQ(r_with_csrf.status_code, 200);

        // Allowed origin entry works with CSRF
        const auto r_ao_post = http_call_ex(
            port, "PATCH", "/api/v1/settings", R"({"enable_natpmp":true})",
            {{"Origin", "https://jumpup.lan:8443"}, {"X-CSRF-Token", csrf}});
        ASSERT_TRUE(r_ao_post.ok);
        EXPECT_EQ(r_ao_post.status_code, 200);
    }

    srv.stop();
}

TEST(UiTest, StatusDiskUiSettingsPatchOnboardingAndShutdown) {
    WsaClientGuard wsa;
    ASSERT_TRUE(wsa.ok);

    TestHarness h;
    std::atomic<int> policy_changed_count{0};
    std::atomic<int> shutdown_count{0};

    UiDependencies deps{};
    deps.config_mgr = h.cfg_mgr;
    deps.stats = h.stats.get();
    deps.torrent_ctrl = &h.torrent_ctrl;
    deps.on_policy_changed = [&]() {
        policy_changed_count.fetch_add(1, std::memory_order_relaxed);
    };
    deps.on_shutdown_requested = [&]() {
        shutdown_count.fetch_add(1, std::memory_order_relaxed);
    };

    UiServerOptions opts{};
    opts.bind = "127.0.0.1";
    opts.port = 0;

    // 1. When get_disk_status is null -> disk.status == "unknown"
    {
        UiServer srv_nodisk(deps, opts);
        ASSERT_TRUE(srv_nodisk.start().has_value());
        const auto r =
            http_call_ex(srv_nodisk.actual_port(), "GET", "/api/v1/status");
        ASSERT_TRUE(r.ok);
        EXPECT_EQ(r.status_code, 200);
        const auto j = parse_json(r.body);
        ASSERT_TRUE(j.has_value());
        ASSERT_NE(j.value().find("disk"), nullptr);
        EXPECT_EQ(*j.value().find("disk")->find("status")->as_string(),
                  "unknown");
        ASSERT_NE(j.value().find("ui"), nullptr);
        EXPECT_EQ(j.value().find("ui")->find("auth_required")->as_bool(),
                  std::optional<bool>(false));
        EXPECT_EQ(j.value().find("ui")->find("onboarding_completed")->as_bool(),
                  std::optional<bool>(false));
        srv_nodisk.stop();
    }

    // 2. Populated get_disk_status, PATCH /api/v1/settings, onboarding, shutdown
    deps.get_disk_status = []() {
        DiskStatusSnapshot d{};
        d.path = "/downloads";
        d.available_bytes = 500ULL * 1024ULL * 1024ULL;
        d.total_bytes = 100ULL * 1024ULL * 1024ULL * 1024ULL;
        d.warn_threshold_bytes = 1024ULL * 1024ULL * 1024ULL;
        d.status = "low";
        return d;
    };

    UiServer srv(deps, opts);
    ASSERT_TRUE(srv.start().has_value());
    const uint16_t port = srv.actual_port();

    // GET /api/v1/status includes disk + ui
    {
        const auto r = http_call_ex(port, "GET", "/api/v1/status");
        ASSERT_TRUE(r.ok);
        EXPECT_EQ(r.status_code, 200);
        const auto j = parse_json(r.body);
        ASSERT_TRUE(j.has_value());
        EXPECT_EQ(*j.value().find("disk")->find("status")->as_string(), "low");
        EXPECT_EQ(j.value().find("disk")->find("available_bytes")->as_uint64(),
                  std::optional<uint64_t>(500ULL * 1024ULL * 1024ULL));
        EXPECT_EQ(j.value().find("ui")->find("onboarding_completed")->as_bool(),
                  std::optional<bool>(false));
    }

    // GET, POST, PATCH /api/v1/settings with new fields + enable_tray
    {
        const auto r_get = http_call_ex(port, "GET", "/api/v1/settings");
        ASSERT_TRUE(r_get.ok);
        EXPECT_EQ(r_get.status_code, 200);
        const auto jg = parse_json(r_get.body);
        ASSERT_TRUE(jg.has_value());
        ASSERT_NE(jg.value().find("ui"), nullptr);
        EXPECT_EQ(jg.value().find("ui")->find("enable_tray")->as_bool(),
                  std::optional<bool>(true));

        const auto r_patch = http_call_ex(
            port, "PATCH", "/api/v1/settings",
            R"({"enable_upnp":true,"enable_natpmp":true,"enable_notifications":false,"disk_warn_free_bytes":2147483648,"pause_on_disk_full":false,"enable_tray":false})");
        ASSERT_TRUE(r_patch.ok);
        EXPECT_EQ(r_patch.status_code, 200);
        const auto jp = parse_json(r_patch.body);
        ASSERT_TRUE(jp.has_value());
        EXPECT_EQ(jp.value().find("enable_upnp")->as_bool(),
                  std::optional<bool>(true));
        EXPECT_EQ(jp.value().find("enable_natpmp")->as_bool(),
                  std::optional<bool>(true));
        EXPECT_EQ(jp.value().find("enable_notifications")->as_bool(),
                  std::optional<bool>(false));
        EXPECT_EQ(jp.value().find("disk_warn_free_bytes")->as_uint64(),
                  std::optional<uint64_t>(2147483648ULL));
        EXPECT_EQ(jp.value().find("pause_on_disk_full")->as_bool(),
                  std::optional<bool>(false));
        EXPECT_EQ(jp.value().find("ui")->find("enable_tray")->as_bool(),
                  std::optional<bool>(false));

        const auto r_del = http_call_ex(port, "DELETE", "/api/v1/settings");
        ASSERT_TRUE(r_del.ok);
        EXPECT_EQ(r_del.status_code, 405);
        EXPECT_NE(r_del.header("allow").find("PATCH"), std::string::npos);
    }

    // POST /api/v1/onboarding/complete validation & persistence
    {
        const auto r_bad_rel = http_call_ex(
            port, "POST", "/api/v1/onboarding/complete",
            R"({"save_dir":"relative/path"})");
        ASSERT_TRUE(r_bad_rel.ok);
        EXPECT_EQ(r_bad_rel.status_code, 400);

        const std::filesystem::path tmp_dir =
            std::filesystem::temp_directory_path() /
            "jumpup_ui_onboarding_test_dir";
        std::error_code ec;
        std::filesystem::remove_all(tmp_dir, ec);

        const std::string body =
            std::string(R"({"save_dir":")") + tmp_dir.generic_string() +
            R"(","enable_upnp":false,"enable_natpmp":true,"enable_notifications":true})";
        const auto r_onb =
            http_call_ex(port, "POST", "/api/v1/onboarding/complete", body);
        ASSERT_TRUE(r_onb.ok);
        EXPECT_EQ(r_onb.status_code, 200);
        const auto jo = parse_json(r_onb.body);
        ASSERT_TRUE(jo.has_value());
        EXPECT_EQ(jo.value().find("ok")->as_bool(), std::optional<bool>(true));
        EXPECT_EQ(jo.value().find("onboarding_completed")->as_bool(),
                  std::optional<bool>(true));
        EXPECT_TRUE(std::filesystem::is_directory(tmp_dir, ec));
        std::filesystem::remove_all(tmp_dir, ec);

        const auto r_st = http_call_ex(port, "GET", "/api/v1/status");
        ASSERT_TRUE(r_st.ok);
        const auto j_st = parse_json(r_st.body);
        ASSERT_TRUE(j_st.has_value());
        EXPECT_EQ(j_st.value()
                      .find("ui")
                      ->find("onboarding_completed")
                      ->as_bool(),
                  std::optional<bool>(true));
    }

    // Friendly error fields on invalid_torrent
    {
        const auto r_inv = http_call_ex(port, "POST", "/api/v1/torrents",
                                        R"({"magnet":"not-a-magnet"})");
        ASSERT_TRUE(r_inv.ok);
        EXPECT_EQ(r_inv.status_code, 400);
        const auto ji = parse_json(r_inv.body);
        ASSERT_TRUE(ji.has_value());
        EXPECT_EQ(*ji.value().find("error_code")->as_string(),
                  "invalid_torrent");
        EXPECT_FALSE(ji.value().find("error")->as_string()->empty());
        EXPECT_FALSE(ji.value().find("error_hint")->as_string()->empty());
    }

    // POST /api/v1/system/shutdown -> 202 Accepted and invokes callback
    {
        const auto r_shut =
            http_call_ex(port, "POST", "/api/v1/system/shutdown");
        ASSERT_TRUE(r_shut.ok);
        EXPECT_EQ(r_shut.status_code, 202);
        const auto jsh = parse_json(r_shut.body);
        ASSERT_TRUE(jsh.has_value());
        EXPECT_EQ(jsh.value().find("ok")->as_bool(),
                  std::optional<bool>(true));
        EXPECT_EQ(jsh.value().find("shutting_down")->as_bool(),
                  std::optional<bool>(true));
        EXPECT_TRUE(wait_until(
            [&]() { return shutdown_count.load() == 1; },
            std::chrono::milliseconds(1000)));
    }

    srv.stop();
}

TEST(UiTest, ScrubsRawErrnoErrorsAndHardensOriginAndOnboarding) {
    WsaClientGuard wsa;
    ASSERT_TRUE(wsa.ok);

    class RawErrnoTorrentControl final : public ITorrentControl {
    public:
        common::Result<UiTorrentAddResult> add_torrent_base64(
            std::string_view,
            std::string_view) override {
            return common::Result<UiTorrentAddResult>::err(
                EIO, "EIO: failed to decode torrent");
        }
        common::Result<UiTorrentAddResult> add_magnet(
            std::string_view,
            std::string_view) override {
            return common::Result<UiTorrentAddResult>::err(
                EIO, "EIO: failed to add magnet");
        }
        common::Result<void> pause_torrent(std::string_view id) override {
            return error_for_id(id);
        }
        common::Result<void> resume_torrent(std::string_view id) override {
            return error_for_id(id);
        }
        common::Result<void> remove_torrent(std::string_view id, bool) override {
            return error_for_id(id);
        }
        common::Result<void> set_file_priority(std::string_view id,
                                               int32_t,
                                               int32_t) override {
            return error_for_id(id);
        }

    private:
        static common::Result<void> error_for_id(std::string_view id) {
            if (id == "missing") {
                return common::Result<void>::err(ENOENT,
                                                 "ENOENT: no such torrent");
            }
            if (id == "bad-id") {
                return common::Result<void>::err(EINVAL,
                                                 "EINVAL: malformed id");
            }
            if (id == "unsupported") {
                return common::Result<void>::err(
                    ENOTSUP, "ENOTSUP: operation not supported");
            }
            if (id == "fail-ebusy") {
                return common::Result<void>::err(EBUSY, "(EBUSY) resource busy");
            }
            return common::Result<void>::err(EIO, "EIO: read failure");
        }
    };

    auto assert_no_raw_errno = [](std::string_view text,
                                  std::string_view ctx) {
        EXPECT_FALSE(text.empty()) << ctx;
        for (const std::string_view tok :
             {"EIO", "EBUSY", "ENOENT", "EINVAL", "ENOTSUP", "errno",
              "strerror"}) {
            EXPECT_EQ(text.find(tok), std::string::npos)
                << ctx << " leaked '" << tok << "' in: " << text;
        }
    };

    TestHarness h;
    RawErrnoTorrentControl raw_ctrl;
    UiDependencies deps{};
    deps.config_mgr = h.cfg_mgr;
    deps.stats = h.stats.get();
    deps.torrent_ctrl = &raw_ctrl;

    UiServerOptions opts{};
    opts.bind = "127.0.0.1";
    opts.port = 0;
    opts.auth_enabled = false;
    opts.allowed_origins = {"https://jumpup.lan:8443"};

    UiServer srv(deps, opts);
    ASSERT_TRUE(srv.start().has_value());
    const uint16_t port = srv.actual_port();

    // 1. Torrent action endpoints scrub raw errno messages and preserve HTTP statuses
    struct StatusCase {
        std::string_view id;
        int expected_status;
    };
    const std::vector<StatusCase> cases = {
        {"missing", 404},
        {"bad-id", 400},
        {"unsupported", 501},
        {"fail-eio", 500},
        {"fail-ebusy", 500},
    };

    for (const auto& c : cases) {
        for (const std::string_view action : {"pause", "resume", "remove"}) {
            const std::string path = "/api/v1/torrents/" + std::string(c.id) +
                                     "/" + std::string(action);
            const auto r = http_call_ex(port, "POST", path, "{}");
            ASSERT_TRUE(r.ok) << path;
            EXPECT_EQ(r.status_code, c.expected_status) << path;
            const auto j = parse_json(r.body);
            ASSERT_TRUE(j.has_value()) << path << ": " << r.body;
            const auto* err_str = j.value().find("error")->as_string();
            const auto* code_str = j.value().find("error_code")->as_string();
            const auto* hint_str = j.value().find("error_hint")->as_string();
            ASSERT_NE(err_str, nullptr) << path;
            ASSERT_NE(code_str, nullptr) << path;
            ASSERT_NE(hint_str, nullptr) << path;
            EXPECT_FALSE(code_str->empty()) << path;
            EXPECT_FALSE(hint_str->empty()) << path;
            assert_no_raw_errno(*err_str, path);
        }

        const std::string files_path =
            "/api/v1/torrents/" + std::string(c.id) + "/files";
        const auto rf = http_call_ex(port, "POST", files_path,
                                     R"({"index":0,"priority":1})");
        ASSERT_TRUE(rf.ok) << files_path;
        EXPECT_EQ(rf.status_code, c.expected_status) << files_path;
        const auto jf = parse_json(rf.body);
        ASSERT_TRUE(jf.has_value()) << files_path << ": " << rf.body;
        const auto* err_str = jf.value().find("error")->as_string();
        const auto* code_str = jf.value().find("error_code")->as_string();
        const auto* hint_str = jf.value().find("error_hint")->as_string();
        ASSERT_NE(err_str, nullptr) << files_path;
        ASSERT_NE(code_str, nullptr) << files_path;
        ASSERT_NE(hint_str, nullptr) << files_path;
        EXPECT_FALSE(code_str->empty()) << files_path;
        EXPECT_FALSE(hint_str->empty()) << files_path;
        assert_no_raw_errno(*err_str, files_path);
    }

    // 2. /api/v1/torrents/bulk scrubs per-item raw errno errors
    {
        const auto rb = http_call_ex(
            port, "POST", "/api/v1/torrents/bulk",
            R"({"action":"pause","ids":["missing","bad-id","unsupported","fail-eio","fail-ebusy"]})");
        ASSERT_TRUE(rb.ok);
        EXPECT_EQ(rb.status_code, 200);
        const auto jb = parse_json(rb.body);
        ASSERT_TRUE(jb.has_value()) << rb.body;
        EXPECT_EQ(jb.value().find("ok")->as_bool(), std::optional<bool>(false));
        EXPECT_EQ(jb.value().find("affected")->as_uint64(),
                  std::optional<uint64_t>(0u));
        const auto* errs = jb.value().find("errors")->as_array();
        ASSERT_NE(errs, nullptr);
        ASSERT_EQ(errs->size(), 5u);
        for (const auto& entry : *errs) {
            const auto* id_s = entry.find("id")->as_string();
            const auto* err_s = entry.find("error")->as_string();
            const auto* code_s = entry.find("error_code")->as_string();
            const auto* hint_s = entry.find("error_hint")->as_string();
            ASSERT_NE(id_s, nullptr);
            ASSERT_NE(err_s, nullptr);
            ASSERT_NE(code_s, nullptr);
            ASSERT_NE(hint_s, nullptr);
            EXPECT_FALSE(code_s->empty());
            EXPECT_FALSE(hint_s->empty());
            assert_no_raw_errno(*err_s, "bulk:" + *id_s);
        }
    }

    // 3. json_error endpoints returning 400 without explicit error_code emit structured friendly error
    {
        const auto r_settings = http_call_ex(port, "POST", "/api/v1/settings",
                                             R"({"log_level":"bogus"})");
        ASSERT_TRUE(r_settings.ok);
        EXPECT_EQ(r_settings.status_code, 400);
        const auto js = parse_json(r_settings.body);
        ASSERT_TRUE(js.has_value());
        EXPECT_EQ(*js.value().find("error_code")->as_string(), "bad_request");
        assert_no_raw_errno(*js.value().find("error")->as_string(),
                            "settings_bad_log_level");
    }

    // 4. Plain-HTTP server rejects https://127.0.0.1:<port> Origin when not in allowed_origins
    {
        const std::string https_origin =
            "https://127.0.0.1:" + std::to_string(port);
        const auto r_http = http_call_ex(
            port, "POST", "/api/v1/settings", R"({"enable_upnp":true})",
            {{"Origin", https_origin}});
        ASSERT_TRUE(r_http.ok);
        EXPECT_EQ(r_http.status_code, 403);
        const auto jh = parse_json(r_http.body);
        ASSERT_TRUE(jh.has_value());
        EXPECT_EQ(*jh.value().find("error_code")->as_string(),
                  "invalid_origin");

        const auto r_ws = send_raw_http_request(
            port,
            "GET /api/v1/ws HTTP/1.1\r\n"
            "Host: 127.0.0.1:" +
                std::to_string(port) +
                "\r\n"
                "Origin: " +
                https_origin +
                "\r\n"
                "Upgrade: websocket\r\n"
                "Connection: Upgrade\r\n"
                "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                "Sec-WebSocket-Version: 13\r\n\r\n");
        ASSERT_TRUE(r_ws.ok);
        EXPECT_EQ(r_ws.status_code, 403);
    }

    // 5. Onboarding with relative save_dir returns 400 and does NOT create directory on disk
    {
        const std::filesystem::path rel_root("jumpup_rel_onboarding_probe");
        const std::filesystem::path rel_sub = rel_root / "sub";
        struct RelCleanup {
            std::filesystem::path p;
            ~RelCleanup() {
                std::error_code ec;
                std::filesystem::remove_all(p, ec);
            }
        } cleanup{rel_root};
        std::error_code ec;
        std::filesystem::remove_all(rel_root, ec);
        ASSERT_FALSE(std::filesystem::exists(rel_root, ec));

        const auto r_rel = http_call_ex(
            port, "POST", "/api/v1/onboarding/complete",
            std::string(R"({"save_dir":")") + rel_sub.generic_string() + "\"}");
        ASSERT_TRUE(r_rel.ok);
        EXPECT_EQ(r_rel.status_code, 400);
        EXPECT_FALSE(std::filesystem::exists(rel_root, ec))
            << "Relative save_dir created directory on disk before validation";
    }

    srv.stop();
}

TEST(UiTest, FolderBrowserAndSaveDirValidation) {
    TestHarness h;
    FakeTorrentControl ctrl;
    UiDependencies deps{};
    deps.config_mgr = h.cfg_mgr;
    deps.stats = h.stats.get();
    deps.torrent_ctrl = &ctrl;
    UiServerOptions opts{};
    opts.bind = "127.0.0.1";
    opts.port = 0;
    opts.auth_enabled = false;
    UiServer srv(deps, opts);
    ASSERT_TRUE(srv.start().has_value());
    const uint16_t port = srv.actual_port();

    const std::filesystem::path root =
        std::filesystem::temp_directory_path() /
        ("jumpup_fs_browse_test_" + std::to_string(::getpid()));
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    ASSERT_TRUE(std::filesystem::create_directories(root / "alpha", ec));
    ASSERT_TRUE(std::filesystem::create_directories(root / ".hidden_dir", ec));
    struct Cleanup {
        std::filesystem::path p;
        ~Cleanup() {
            std::error_code e;
            std::filesystem::remove_all(p, e);
        }
    } cleanup{root};

    const auto url_encode = [](std::string_view sv) {
        std::string out;
        static constexpr char kHex[] = "0123456789ABCDEF";
        for (const unsigned char c : sv) {
            if (std::isalnum(c) || c == '-' || c == '_' || c == '.' ||
                c == '~') {
                out.push_back(static_cast<char>(c));
            } else {
                out.push_back('%');
                out.push_back(kHex[(c >> 4) & 0xF]);
                out.push_back(kHex[c & 0xF]);
            }
        }
        return out;
    };

    // 1. Browse explicit directory (hidden omitted by default)
    {
        const auto r = http_call(
            port, "GET",
            "/api/v1/fs/browse?path=" + url_encode(root.string()));
        ASSERT_TRUE(r.ok);
        EXPECT_EQ(r.status_code, 200);
        const auto j = parse_json(r.body);
        ASSERT_TRUE(j.has_value());
        EXPECT_EQ(*j.value().find("current_path")->as_string(),
                  std::filesystem::weakly_canonical(root, ec).string());
        EXPECT_EQ(j.value().find("writable")->as_bool(),
                  std::optional<bool>(true));
        const auto* dirs = j.value().find("directories")->as_array();
        ASSERT_NE(dirs, nullptr);
        ASSERT_EQ(dirs->size(), 1u);
        EXPECT_EQ(*(*dirs)[0].find("name")->as_string(), "alpha");
    }

    // 2. Browse with show_hidden=1 reveals dot-directory
    {
        const auto r = http_call(
            port, "GET",
            "/api/v1/fs/browse?path=" + url_encode(root.string()) +
                "&show_hidden=1");
        ASSERT_TRUE(r.ok);
        EXPECT_EQ(r.status_code, 200);
        const auto j = parse_json(r.body);
        ASSERT_TRUE(j.has_value());
        const auto* dirs = j.value().find("directories")->as_array();
        ASSERT_NE(dirs, nullptr);
        EXPECT_EQ(dirs->size(), 2u);
    }

    // 3. Relative and missing browse paths rejected cleanly
    {
        const auto r_rel =
            http_call(port, "GET", "/api/v1/fs/browse?path=relative%2Fdir");
        ASSERT_TRUE(r_rel.ok);
        EXPECT_EQ(r_rel.status_code, 400);

        const auto r_miss = http_call(
            port, "GET",
            "/api/v1/fs/browse?path=" +
                url_encode((root / "does_not_exist").string()));
        ASSERT_TRUE(r_miss.ok);
        EXPECT_EQ(r_miss.status_code, 404);
    }

    // 4. mkdir creates subfolder and rejects traversal/slash names
    {
        const auto r_bad = http_call(
            port, "POST", "/api/v1/fs/mkdir",
            std::string(R"({"parent_path":")") + root.generic_string() +
                R"(","name":"../escape"})");
        ASSERT_TRUE(r_bad.ok);
        EXPECT_EQ(r_bad.status_code, 400);

        const auto r_ok = http_call(
            port, "POST", "/api/v1/fs/mkdir",
            std::string(R"({"parent_path":")") + root.generic_string() +
                R"(","name":"Movies"})");
        ASSERT_TRUE(r_ok.ok);
        EXPECT_EQ(r_ok.status_code, 200);
        EXPECT_TRUE(std::filesystem::is_directory(root / "Movies", ec));
    }

    // 5. Settings & Add Torrent reject relative save_dir and normalize valid paths
    {
        const auto r_set_rel = http_call(
            port, "POST", "/api/v1/settings", R"({"save_dir":"rel/dl"})");
        ASSERT_TRUE(r_set_rel.ok);
        EXPECT_EQ(r_set_rel.status_code, 400);

        const auto r_tor_rel = http_call(
            port, "POST", "/api/v1/torrents",
            R"({"torrent_base64":"dGVzdA==","save_dir":"rel/dl"})");
        ASSERT_TRUE(r_tor_rel.ok);
        EXPECT_EQ(r_tor_rel.status_code, 400);

        const auto target_sub = root / "Movies";
        const auto r_set_ok = http_call(
            port, "POST", "/api/v1/settings",
            std::string(R"({"save_dir":")") + target_sub.generic_string() +
                R"("})");
        ASSERT_TRUE(r_set_ok.ok);
        EXPECT_EQ(r_set_ok.status_code, 200);
        const auto js = parse_json(r_set_ok.body);
        ASSERT_TRUE(js.has_value());
        ASSERT_NE(js.value().find("save_dir"), nullptr);
        ASSERT_NE(js.value().find("save_dir")->as_string(), nullptr);
        EXPECT_EQ(*js.value().find("save_dir")->as_string(),
                  target_sub.lexically_normal().string());
    }

    // 6. GET on pick-dir returns 405
    {
        const auto r_get = http_call(port, "GET", "/api/v1/fs/pick-dir");
        ASSERT_TRUE(r_get.ok);
        EXPECT_EQ(r_get.status_code, 405);
    }

    srv.stop();
}

TEST(UiTest, JumpupLocalhostHostOriginCsrfAndWsValidation) {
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
    opts.auth_enabled = false;
    opts.ws_push_interval = std::chrono::milliseconds(100);

    UiServer srv(deps, opts);
    ASSERT_TRUE(srv.start().has_value());
    const uint16_t port = srv.actual_port();
    const std::string port_s = std::to_string(port);

    // 1. Accepted RFC 6761 *.localhost Hosts on HTTP GET
    for (const std::string& good_host :
         {"jumpup.localhost:" + port_s, "JUMPUP.LOCALHOST:" + port_s,
          "app.jumpup.localhost:" + port_s, std::string("jumpup.localhost")}) {
        for (const std::string_view path :
             {"/", "/favicon.svg", "/manifest.webmanifest",
              "/api/v1/auth/status", "/api/v1/status"}) {
            const auto r = http_call_ex(port, "GET", path, "",
                                        {{"Host", good_host}}, false);
            ASSERT_TRUE(r.ok) << good_host << " " << path;
            EXPECT_EQ(r.status_code, 200) << good_host << " " << path;
        }
    }

    // 2. Rejected remote / spoofed Hosts (HTTP & WS)
    for (const std::string& bad_host :
         {std::string("evil.example:") + port_s,
          std::string("jumpup.localhost.evil.com:") + port_s,
          std::string("localhost.evil.com:") + port_s,
          std::string(".localhost:") + port_s}) {
        const auto r = http_call_ex(port, "GET", "/api/v1/status", "",
                                    {{"Host", bad_host}}, false);
        ASSERT_TRUE(r.ok) << bad_host;
        EXPECT_EQ(r.status_code, 403) << bad_host;
        const auto j = parse_json(r.body);
        ASSERT_TRUE(j.has_value()) << bad_host;
        EXPECT_EQ(*j.value().find("error_code")->as_string(), "invalid_host");

        const auto r_ws = send_raw_http_request(
            port,
            "GET /api/v1/ws HTTP/1.1\r\n"
            "Host: " +
                bad_host +
                "\r\n"
                "Upgrade: websocket\r\n"
                "Connection: Upgrade\r\n"
                "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                "Sec-WebSocket-Version: 13\r\n\r\n");
        ASSERT_TRUE(r_ws.ok) << bad_host;
        EXPECT_EQ(r_ws.status_code, 403) << bad_host;
    }

    // 3. Valid WebSocket upgrade with Host: jumpup.localhost:<port> + Origin
    {
        const std::string jhost = "jumpup.localhost:" + port_s;
        const std::string jorig = "http://jumpup.localhost:" + port_s;

        ScopedSocket ws(connect_tcp_127(port));
        ASSERT_TRUE(ws.valid());
        const std::string ws_req =
            "GET /api/v1/ws HTTP/1.1\r\n"
            "Host: " +
            jhost +
            "\r\n"
            "Origin: " +
            jorig +
            "\r\n"
            "Sec-Fetch-Site: same-origin\r\n"
            "Upgrade: websocket\r\n"
            "Connection: Upgrade\r\n"
            "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
            "Sec-WebSocket-Version: 13\r\n\r\n";
        ASSERT_TRUE(send_all_sock(ws.get(), ws_req.data(), ws_req.size()));
        std::string leftover, hdrs;
        ASSERT_TRUE(recv_http_upgrade_headers(ws.get(), leftover, hdrs));
        EXPECT_NE(hdrs.find("101 Switching Protocols"), std::string::npos);

        WsFrameDecoder dec(1024u * 1024u, false);
        const auto f0 = read_ws_frame_from_sock(
            ws.get(), leftover, dec, std::chrono::milliseconds(1500));
        ASSERT_TRUE(f0.has_value());
        EXPECT_EQ(f0->opcode, WsOpcode::Text);
    }

    // Subdomain *.localhost:<port> WS upgrade with matching Origin also succeeds
    {
        const std::string shost = "sub.localhost:" + port_s;
        const std::string sorig = "http://sub.localhost:" + port_s;
        ScopedSocket ws(connect_tcp_127(port));
        ASSERT_TRUE(ws.valid());
        const std::string ws_req =
            "GET /api/v1/ws HTTP/1.1\r\n"
            "Host: " +
            shost +
            "\r\n"
            "Origin: " +
            sorig +
            "\r\n"
            "Upgrade: websocket\r\n"
            "Connection: Upgrade\r\n"
            "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
            "Sec-WebSocket-Version: 13\r\n\r\n";
        ASSERT_TRUE(send_all_sock(ws.get(), ws_req.data(), ws_req.size()));
        std::string leftover, hdrs;
        ASSERT_TRUE(recv_http_upgrade_headers(ws.get(), leftover, hdrs));
        EXPECT_NE(hdrs.find("101 Switching Protocols"), std::string::npos);
    }

    // 4. Mismatched Origin / Sec-Fetch-Site rejected on jumpup.localhost (HTTP & WS)
    const std::string jhost = "jumpup.localhost:" + port_s;
    const std::string jorig = "http://jumpup.localhost:" + port_s;
    const auto auth_st = http_call_ex(port, "GET", "/api/v1/auth/status", "",
                                      {{"Host", jhost}}, false);
    ASSERT_TRUE(auth_st.ok);
    const auto ja = parse_json(auth_st.body);
    ASSERT_TRUE(ja.has_value());
    const std::string csrf = *ja.value().find("csrf_token")->as_string();
    ASSERT_FALSE(csrf.empty());

    for (const auto& hdrs :
         std::vector<std::vector<std::pair<std::string, std::string>>>{
             {{"Host", jhost},
              {"Origin", "https://jumpup.localhost:" + port_s},
              {"X-CSRF-Token", csrf}},
             {{"Host", jhost},
              {"Origin", "http://127.0.0.1:" + port_s},
              {"X-CSRF-Token", csrf}},
             {{"Host", jhost},
              {"Origin", "http://jumpup.localhost:9999"},
              {"X-CSRF-Token", csrf}},
             {{"Host", jhost},
              {"Origin", "https://evil.example"},
              {"X-CSRF-Token", csrf}},
             {{"Host", jhost},
              {"Origin", jorig},
              {"Sec-Fetch-Site", "cross-site"},
              {"X-CSRF-Token", csrf}},
         }) {
        const auto r = http_call_ex(port, "POST", "/api/v1/settings",
                                    R"({"enable_upnp":true})", hdrs, false);
        ASSERT_TRUE(r.ok);
        EXPECT_EQ(r.status_code, 403);
        const auto j = parse_json(r.body);
        ASSERT_TRUE(j.has_value());
        EXPECT_EQ(*j.value().find("error_code")->as_string(), "invalid_origin");
    }

    for (const std::string& bad_ws_hdr :
         {std::string("Origin: https://jumpup.localhost:" + port_s),
          std::string("Origin: http://127.0.0.1:" + port_s),
          std::string("Origin: http://jumpup.localhost:9999"),
          std::string("Sec-Fetch-Site: cross-site")}) {
        const auto r_ws = send_raw_http_request(
            port,
            "GET /api/v1/ws HTTP/1.1\r\n"
            "Host: " +
                jhost + "\r\n" + bad_ws_hdr +
                "\r\n"
                "Upgrade: websocket\r\n"
                "Connection: Upgrade\r\n"
                "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                "Sec-WebSocket-Version: 13\r\n\r\n");
        ASSERT_TRUE(r_ws.ok) << bad_ws_hdr;
        EXPECT_EQ(r_ws.status_code, 403) << bad_ws_hdr;
    }

    // 5. Mutating REST endpoints enforce CSRF when browser headers are present on jumpup.localhost
    {
        const auto r_no_csrf = http_call_ex(
            port, "POST", "/api/v1/settings", R"({"enable_upnp":true})",
            {{"Host", jhost},
             {"Origin", jorig},
             {"Sec-Fetch-Site", "same-origin"}},
            false);
        ASSERT_TRUE(r_no_csrf.ok);
        EXPECT_EQ(r_no_csrf.status_code, 403);
        const auto jnc = parse_json(r_no_csrf.body);
        ASSERT_TRUE(jnc.has_value());
        EXPECT_EQ(*jnc.value().find("error_code")->as_string(), "csrf_invalid");

        const auto r_bad_csrf = http_call_ex(
            port, "POST", "/api/v1/settings", R"({"enable_upnp":true})",
            {{"Host", jhost},
             {"Origin", jorig},
             {"Sec-Fetch-Site", "same-origin"},
             {"X-CSRF-Token", "0000badcsrf"}},
            false);
        ASSERT_TRUE(r_bad_csrf.ok);
        EXPECT_EQ(r_bad_csrf.status_code, 403);
        const auto jbc = parse_json(r_bad_csrf.body);
        ASSERT_TRUE(jbc.has_value());
        EXPECT_EQ(*jbc.value().find("error_code")->as_string(), "csrf_invalid");

        const auto r_ok = http_call_ex(
            port, "POST", "/api/v1/settings", R"({"enable_upnp":true})",
            {{"Host", jhost},
             {"Origin", jorig},
             {"Sec-Fetch-Site", "same-origin"},
             {"X-CSRF-Token", csrf}},
            false);
        ASSERT_TRUE(r_ok.ok);
        EXPECT_EQ(r_ok.status_code, 200);

        const auto r_patch_ok = http_call_ex(
            port, "PATCH", "/api/v1/settings", R"({"enable_natpmp":true})",
            {{"Host", jhost},
             {"Origin", jorig},
             {"X-CSRF-Token", csrf}},
            false);
        ASSERT_TRUE(r_patch_ok.ok);
        EXPECT_EQ(r_patch_ok.status_code, 200);
    }

    srv.stop();
}

TEST(UiTest, ResolveInterfaceKeyNativeIdPreferenceAndPercentDecodedGuid) {
    WsaClientGuard wsa;
    ASSERT_TRUE(wsa.ok);

    config::JumpUpConfig cfg{};
    cfg.interfaces["eth0"].enabled = true;
    cfg.interfaces["eth0"].cost_weight = 1.0;

    auto cfg_res = config::ConfigManager::create_validated(cfg);
    ASSERT_TRUE(cfg_res.has_value());
    std::shared_ptr<config::ConfigManager> cfg_mgr = std::move(cfg_res.value());

    diag::AlertRingBuffer alerts(64);
    auto nd_ptr = std::make_unique<FakeNetDiscovery>();

    platform::PlatformInterfaceInfo mac_usb{};
    mac_usb.name = "USB 10/100/1000 LAN";
    mac_usb.native_id = "en7";
    mac_usb.ifindex = 7;
    mac_usb.type = platform::PlatformInterfaceType::Ethernet;
    mac_usb.admin_up = true;
    mac_usb.carrier_up = true;
    mac_usb.ipv4_addrs.push_back({"10.7.0.2", 24});
    mac_usb.gateway_v4 = "10.7.0.1";

    platform::PlatformInterfaceInfo win_eth{};
    win_eth.name = "Ethernet 2";
    win_eth.native_id = "{12345678-1234-1234-1234-1234567890AB}";
    win_eth.ifindex = 12;
    win_eth.type = platform::PlatformInterfaceType::Ethernet;
    win_eth.admin_up = true;
    win_eth.carrier_up = true;
    win_eth.ipv4_addrs.push_back({"10.12.0.2", 24});
    win_eth.gateway_v4 = "10.12.0.1";

    platform::PlatformInterfaceInfo win_existing{};
    win_existing.name = "eth0";
    win_existing.native_id = "{AAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEE}";
    win_existing.ifindex = 13;
    win_existing.type = platform::PlatformInterfaceType::Ethernet;
    win_existing.admin_up = true;
    win_existing.carrier_up = true;
    win_existing.ipv4_addrs.push_back({"10.13.0.2", 24});
    win_existing.gateway_v4 = "10.13.0.1";

    nd_ptr->set_interfaces({mac_usb, win_eth, win_existing});

    net_discover::NetDiscover discover(std::move(nd_ptr), cfg_mgr, nullptr,
                                       &alerts);
    ASSERT_TRUE(discover.refresh().has_value());

    StubHealthMonitor health;
    StubBwMeter bw;
    FakeRouteController route_ctrl;
    FakeAntiLeakController antileak_ctrl;
    auto runner = std::make_shared<MockCommandRunner>();
    diag::DiagnosticCollector collector(&alerts, &route_ctrl, &antileak_ctrl,
                                        runner);

    StatsDependencies sdeps{};
    sdeps.config_mgr = cfg_mgr;
    sdeps.net_discover = &discover;
    sdeps.health_mon = &health;
    sdeps.bw_meter = &bw;
    sdeps.alerts = &alerts;
    sdeps.diag_collector = &collector;
    StatsAggregator stats(sdeps);
    stats.tick();

    UiDependencies deps{};
    deps.config_mgr = cfg_mgr;
    deps.stats = &stats;
    UiServerOptions opts{};
    opts.bind = "127.0.0.1";
    opts.port = 0;
    opts.auth_enabled = false;

    UiServer srv(deps, opts);
    ASSERT_TRUE(srv.start().has_value());
    const uint16_t port = srv.actual_port();

    // 1. Percent-decoded {GUID} matches native_id on GET
    {
        const auto r = http_call(
            port, "GET",
            "/api/v1/interfaces/%7B12345678-1234-1234-1234-1234567890AB%7D");
        ASSERT_TRUE(r.ok);
        EXPECT_EQ(r.status_code, 200);
        const auto j = parse_json(r.body);
        ASSERT_TRUE(j.has_value());
        EXPECT_EQ(*j.value().find("ifname")->as_string(), "Ethernet 2");
        EXPECT_EQ(*j.value().find("native_id")->as_string(),
                  "{12345678-1234-1234-1234-1234567890AB}");
    }

    // 2. Creating a new policy via ifname prefers valid native_id ({GUID})
    {
        const auto r = http_call(
            port, "POST", "/api/v1/interfaces/Ethernet%202/disable", "{}");
        ASSERT_TRUE(r.ok);
        EXPECT_EQ(r.status_code, 200);
        const auto j = parse_json(r.body);
        ASSERT_TRUE(j.has_value());
        EXPECT_EQ(j.value().find("enabled")->as_bool(),
                  std::optional<bool>(false));
        EXPECT_TRUE(
            cfg_mgr->interface_policy("{12345678-1234-1234-1234-1234567890AB}")
                .has_value());
        EXPECT_FALSE(cfg_mgr->interface_policy("Ethernet 2").has_value());
    }

    // 3. Percent-decoded {GUID} works on /enable and /config
    {
        const auto r_en = http_call(
            port, "POST",
            "/api/v1/interfaces/%7B12345678-1234-1234-1234-1234567890AB%7D/enable",
            "{}");
        ASSERT_TRUE(r_en.ok);
        EXPECT_EQ(r_en.status_code, 200);
        const auto j_en = parse_json(r_en.body);
        ASSERT_TRUE(j_en.has_value());
        EXPECT_EQ(j_en.value().find("enabled")->as_bool(),
                  std::optional<bool>(true));

        const auto r_cfg = http_call(
            port, "POST",
            "/api/v1/interfaces/%7B12345678-1234-1234-1234-1234567890AB%7D/config",
            R"({"cost_weight": 3.5})");
        ASSERT_TRUE(r_cfg.ok);
        EXPECT_EQ(r_cfg.status_code, 200);
        const auto j_cfg = parse_json(r_cfg.body);
        ASSERT_TRUE(j_cfg.has_value());
        EXPECT_DOUBLE_EQ(
            j_cfg.value().find("cost_weight")->as_double().value_or(0.0), 3.5);
    }

    // 4. macOS adapter with '/' in FriendlyName routes via native_id 'en7', while %2F stays rejected
    {
        const auto r_bad = http_call(
            port, "POST",
            "/api/v1/interfaces/USB%2010%2F100%2F1000%20LAN/disable", "{}");
        ASSERT_TRUE(r_bad.ok);
        EXPECT_EQ(r_bad.status_code, 400);

        const auto r_en7 =
            http_call(port, "POST", "/api/v1/interfaces/en7/disable", "{}");
        ASSERT_TRUE(r_en7.ok);
        EXPECT_EQ(r_en7.status_code, 200);
        EXPECT_TRUE(cfg_mgr->interface_policy("en7").has_value());
        EXPECT_FALSE(
            cfg_mgr->interface_policy("USB 10/100/1000 LAN").has_value());
    }

    // 5. Existing policy keyed by ifname ('eth0') is reused when addressed via native_id ({GUID})
    {
        const auto r_ex = http_call(
            port, "POST",
            "/api/v1/interfaces/%7BAAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEE%7D/disable",
            "{}");
        ASSERT_TRUE(r_ex.ok);
        EXPECT_EQ(r_ex.status_code, 200);
        const auto pol_eth0 = cfg_mgr->interface_policy("eth0");
        ASSERT_TRUE(pol_eth0.has_value());
        EXPECT_FALSE(pol_eth0->enabled);
        EXPECT_FALSE(
            cfg_mgr->interface_policy("{AAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEE}")
                .has_value());
    }

    // 6. __drives__ virtual path & frontend asset route/drives markers
    {
        const auto r_drv =
            http_call(port, "GET", "/api/v1/fs/browse?path=__drives__");
        ASSERT_TRUE(r_drv.ok);
#if defined(_WIN32)
        EXPECT_EQ(r_drv.status_code, 200);
        const auto jd = parse_json(r_drv.body);
        ASSERT_TRUE(jd.has_value());
        EXPECT_EQ(*jd.value().find("current_path")->as_string(), "__drives__");
        EXPECT_EQ(*jd.value().find("parent_path")->as_string(), "");
        EXPECT_EQ(jd.value().find("writable")->as_bool(),
                  std::optional<bool>(false));
#else
        EXPECT_EQ(r_drv.status_code, 400);
#endif

        const auto r_html = http_call(port, "GET", "/");
        ASSERT_TRUE(r_html.ok);
        EXPECT_EQ(r_html.status_code, 200);
        EXPECT_NE(r_html.body.find("iface.native_id || iface.ifname || iface.name"),
                  std::string::npos);
        EXPECT_NE(r_html.body.find("__drives__"), std::string::npos);
    }

    srv.stop();
}

}  // namespace
