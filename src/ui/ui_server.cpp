#include "jumpup/ui/ui_server.hpp"

#include "dashboard_assets.hpp"
#include "jumpup/common/crypto.hpp"
#include "jumpup/common/types.hpp"
#include "jumpup/config/config.hpp"
#include "jumpup/diag/error_formatter.hpp"
#include "jumpup/platform/types.hpp"
#include "jumpup/stats/json.hpp"
#include "jumpup/stats/websocket.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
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
#include <objbase.h>
#include <shobjidl.h>
#include <io.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#if defined(__linux__) || defined(__APPLE__)
#include <signal.h>
#include <sys/wait.h>
#endif
#endif

namespace jumpup::ui {

namespace {

constexpr std::size_t kMaxHttpQueueSize = 256u;
constexpr std::size_t kMaxWsClientQueueFrames = 16u;
constexpr std::size_t kMaxWsClientQueueBytes = 512u * 1024u;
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

int send_no_sigpipe(SocketHandle s, const char* data, std::size_t len) noexcept {
    const int chunk = static_cast<int>(std::min<std::size_t>(len, 65536u));
    return ::send(s, data, chunk, 0);
}

int poll_single_socket(SocketHandle s, bool want_write, int timeout_ms) noexcept {
    WSAPOLLFD pfd{};
    pfd.fd = s;
    pfd.events = want_write ? POLLWRNORM : POLLRDNORM;
    const int rc = ::WSAPoll(&pfd, 1, timeout_ms);
    if (rc <= 0) {
        return rc;
    }
    if (pfd.revents & (POLLERR | POLLNVAL)) {
        return -1;
    }
    if ((pfd.revents & POLLHUP) && !(pfd.revents & (POLLRDNORM | POLLWRNORM))) {
        return -1;
    }
    return 1;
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

ssize_t send_no_sigpipe(SocketHandle fd,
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

int poll_single_socket(SocketHandle fd, bool want_write, int timeout_ms) noexcept {
    pollfd pfd{};
    pfd.fd = fd;
    pfd.events = want_write ? POLLOUT : POLLIN;
    while (true) {
        const int rc = ::poll(&pfd, 1, timeout_ms);
        if (rc < 0 && errno == EINTR) {
            continue;
        }
        if (rc <= 0) {
            return rc;
        }
        if (pfd.revents & (POLLERR | POLLNVAL)) {
            return -1;
        }
        if ((pfd.revents & POLLHUP) && !(pfd.revents & (POLLIN | POLLOUT))) {
            return -1;
        }
        return 1;
    }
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
    bool is_ipv6 = false;
    std::string normalized_ip{};
    sockaddr_storage storage{};
#if defined(_WIN32)
    int addrlen = 0;
#else
    socklen_t addrlen = 0;
#endif
};

common::Result<ParsedBindAddr> parse_numeric_bind_addr(std::string_view bind_ip,
                                                       uint16_t port) {
    auto eq_ci_localhost = [](std::string_view s) noexcept {
        constexpr std::string_view kLocalhost = "localhost";
        if (s.size() != kLocalhost.size()) {
            return false;
        }
        for (std::size_t i = 0; i < s.size(); ++i) {
            const char c = (s[i] >= 'A' && s[i] <= 'Z')
                               ? static_cast<char>(s[i] + ('a' - 'A'))
                               : s[i];
            if (c != kLocalhost[i]) {
                return false;
            }
        }
        return true;
    };

    bool bracketed_v6 = false;
    std::string effective;
    if (eq_ci_localhost(bind_ip)) {
        effective = "127.0.0.1";
    } else if (bind_ip.size() >= 2u && bind_ip.front() == '[' &&
               bind_ip.back() == ']') {
        bracketed_v6 = true;
        effective = std::string(bind_ip.substr(1u, bind_ip.size() - 2u));
    } else {
        effective = std::string(bind_ip);
    }
    if (effective.empty()) {
        return common::Result<ParsedBindAddr>::err(
            EINVAL, "bind address must not be empty");
    }

    ParsedBindAddr out{};
    sockaddr_in sin4{};
    if (!bracketed_v6 &&
        ::inet_pton(AF_INET, effective.c_str(), &sin4.sin_addr) == 1) {
        sin4.sin_family = AF_INET;
        sin4.sin_port = htons(port);
        std::memcpy(&out.storage, &sin4, sizeof(sin4));
        out.family = AF_INET;
        out.is_ipv6 = false;
        out.normalized_ip = effective;
        out.addrlen = sizeof(sin4);
        return common::Result<ParsedBindAddr>::ok(out);
    }

    sockaddr_in6 sin6{};
    if (::inet_pton(AF_INET6, effective.c_str(), &sin6.sin6_addr) == 1) {
        sin6.sin6_family = AF_INET6;
        sin6.sin6_port = htons(port);
        std::memcpy(&out.storage, &sin6, sizeof(sin6));
        out.family = AF_INET6;
        out.is_ipv6 = true;
        out.normalized_ip = effective;
        out.addrlen = sizeof(sin6);
        return common::Result<ParsedBindAddr>::ok(out);
    }

    return common::Result<ParsedBindAddr>::err(
        EINVAL, "bind address must be a numeric IPv4/IPv6 literal or 'localhost'");
}

int hex_val(char ch) noexcept {
    if (ch >= '0' && ch <= '9') {
        return ch - '0';
    }
    if (ch >= 'a' && ch <= 'f') {
        return 10 + (ch - 'a');
    }
    if (ch >= 'A' && ch <= 'F') {
        return 10 + (ch - 'A');
    }
    return -1;
}

std::optional<std::string> percent_decode(std::string_view raw,
                                          bool allow_slash) {
    std::string out;
    out.reserve(raw.size());
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '%') {
            if (i + 2u >= raw.size()) {
                return std::nullopt;
            }
            const int hi = hex_val(raw[i + 1u]);
            const int lo = hex_val(raw[i + 2u]);
            if (hi < 0 || lo < 0) {
                return std::nullopt;
            }
            const char ch = static_cast<char>((hi << 4) | lo);
            if (ch == '\0' || (!allow_slash && ch == '/')) {
                return std::nullopt;
            }
            out.push_back(ch);
            i += 2u;
        } else {
            out.push_back(raw[i]);
        }
    }
    return out;
}

std::optional<std::string> percent_decode_segment(std::string_view raw) {
    return percent_decode(raw, false);
}

std::optional<std::vector<std::string>> split_and_decode_path(
    std::string_view raw_path) {
    std::vector<std::string> segments;
    if (raw_path.empty() || raw_path.front() != '/') {
        return std::nullopt;
    }
    std::size_t pos = 1u;
    while (pos < raw_path.size()) {
        const std::size_t slash = raw_path.find('/', pos);
        const std::string_view seg =
            (slash == std::string_view::npos)
                ? raw_path.substr(pos)
                : raw_path.substr(pos, slash - pos);
        auto dec = percent_decode_segment(seg);
        if (!dec.has_value()) {
            return std::nullopt;
        }
        segments.push_back(std::move(*dec));
        if (slash == std::string_view::npos) {
            break;
        }
        pos = slash + 1u;
        if (pos == raw_path.size()) {
            // Trailing slash on non-root path: represent empty trailing segment
            // so routes don't silently collide.
            segments.emplace_back();
        }
    }
    return segments;
}

std::optional<uint64_t> parse_strict_u64(std::string_view sv) noexcept {
    if (sv.empty()) {
        return std::nullopt;
    }
    for (const char ch : sv) {
        if (ch < '0' || ch > '9') {
            return std::nullopt;
        }
    }
    uint64_t v = 0;
    const auto [ptr, ec] =
        std::from_chars(sv.data(), sv.data() + sv.size(), v, 10);
    if (ec != std::errc{} || ptr != sv.data() + sv.size()) {
        return std::nullopt;
    }
    return v;
}

std::optional<std::map<std::string, std::string>> parse_query_params(
    std::string_view query) {
    std::map<std::string, std::string> out;
    if (query.empty()) {
        return out;
    }
    std::size_t pos = 0;
    while (pos <= query.size()) {
        const std::size_t amp = query.find('&', pos);
        const std::string_view pair =
            (amp == std::string_view::npos) ? query.substr(pos)
                                            : query.substr(pos, amp - pos);
        if (!pair.empty()) {
            const std::size_t eq = pair.find('=');
            const std::string_view k_raw =
                (eq == std::string_view::npos) ? pair : pair.substr(0, eq);
            const std::string_view v_raw =
                (eq == std::string_view::npos) ? std::string_view{}
                                               : pair.substr(eq + 1u);
            auto k = percent_decode(k_raw, true);
            auto v = percent_decode(v_raw, true);
            if (!k.has_value() || !v.has_value()) {
                return std::nullopt;
            }
            out[std::move(*k)] = std::move(*v);
        }
        if (amp == std::string_view::npos) {
            break;
        }
        pos = amp + 1u;
    }
    return out;
}

struct HttpResponse {
    int status_code = 200;
    std::string status_text = "OK";
    std::string content_type = "application/json; charset=utf-8";
    std::vector<std::pair<std::string, std::string>> extra_headers{};
    std::string body{};
    bool omit_content_type = false;
    bool trigger_shutdown = false;

    static HttpResponse json(int code,
                             std::string text,
                             std::string body_str,
                             std::vector<std::pair<std::string, std::string>> extra = {}) {
        HttpResponse r{};
        r.status_code = code;
        r.status_text = std::move(text);
        r.content_type = "application/json; charset=utf-8";
        r.extra_headers = std::move(extra);
        r.body = std::move(body_str);
        return r;
    }

    static HttpResponse json_error(int code,
                                   std::string text,
                                   std::string_view err_msg,
                                   std::vector<std::pair<std::string, std::string>> extra = {},
                                   std::string_view error_code = {}) {
        const std::string fallback_code = [&]() -> std::string {
            if (!error_code.empty()) {
                return std::string(error_code);
            }
            switch (code) {
                case 400:
                    return "bad_request";
                case 401:
                    return "auth_required";
                case 403:
                    return "forbidden";
                case 404:
                    return "not_found";
                case 405:
                    return "method_not_allowed";
                case 408:
                    return "request_timeout";
                case 413:
                    return "payload_too_large";
                case 415:
                    return "unsupported_media_type";
                case 426:
                    return "upgrade_required";
                case 429:
                    return "rate_limited";
                case 431:
                    return "header_too_large";
                case 501:
                    return "not_implemented";
                case 503:
                    return "service_unavailable";
                default:
                    return "internal_error";
            }
        }();
        const diag::FriendlyError fe =
            diag::translate_ui_error(fallback_code, err_msg);
        stats::JsonObject obj;
        obj.emplace("error", fe.summary);
        obj.emplace("error_code", fe.code);
        obj.emplace("error_hint", fe.hint);
        return json(code, std::move(text),
                    stats::dump_json(stats::JsonValue(std::move(obj))),
                    std::move(extra));
    }

    static HttpResponse friendly_errno_error(
        int code,
        std::string text,
        int err_no,
        std::string_view raw_msg,
        std::string_view context = {},
        std::vector<std::pair<std::string, std::string>> extra = {}) {
        const diag::FriendlyError fe =
            diag::translate_error(err_no, raw_msg, context);
        stats::JsonObject obj;
        obj.emplace("error", fe.summary);
        obj.emplace("error_code", fe.code);
        obj.emplace("error_hint", fe.hint);
        return json(code, std::move(text),
                    stats::dump_json(stats::JsonValue(std::move(obj))),
                    std::move(extra));
    }

    static HttpResponse method_not_allowed(std::string allow_methods) {
        return json_error(405, "Method Not Allowed", "Method not allowed",
                          {{"Allow", std::move(allow_methods)}},
                          "method_not_allowed");
    }
};

#if defined(_WIN32)
std::wstring utf8_to_wide(std::string_view utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int len = ::MultiByteToWideChar(
        CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
        static_cast<int>(utf8.size()), nullptr, 0);
    if (len <= 0) {
        return {};
    }
    std::wstring out(static_cast<std::size_t>(len), L'\0');
    const int written = ::MultiByteToWideChar(
        CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(),
        static_cast<int>(utf8.size()), out.data(), len);
    if (written <= 0) {
        return {};
    }
    return out;
}

std::string wide_to_utf8(std::wstring_view wide) {
    if (wide.empty()) {
        return {};
    }
    const int len = ::WideCharToMultiByte(
        CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(),
        static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) {
        return {};
    }
    std::string out(static_cast<std::size_t>(len), '\0');
    const int written = ::WideCharToMultiByte(
        CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(),
        static_cast<int>(wide.size()), out.data(), len, nullptr, nullptr);
    if (written <= 0) {
        return {};
    }
    return out;
}
#endif

std::filesystem::path path_from_utf8(std::string_view utf8) {
#if defined(_WIN32)
    const std::wstring w = utf8_to_wide(utf8);
    return w.empty() ? std::filesystem::path(utf8) : std::filesystem::path(w);
#else
    return std::filesystem::path(utf8);
#endif
}

std::string path_to_utf8(const std::filesystem::path& p) {
#if defined(_WIN32)
    const std::string utf8 = wide_to_utf8(p.wstring());
    return utf8.empty() ? p.string() : utf8;
#else
    return p.string();
#endif
}

std::optional<HttpResponse> validate_and_prepare_save_dir(
    std::string_view raw,
    bool create_if_missing,
    std::string& out_normalized) {
    const auto check_res = config::validate_download_dir_path(raw, false);
    if (!check_res) {
        return HttpResponse::friendly_errno_error(
            400, "Bad Request", check_res.error().err_no,
            check_res.error().message);
    }
    if (!check_res.value().is_absolute()) {
        return HttpResponse::json_error(
            400, "Bad Request",
            "Download directory must be an absolute path");
    }
    if (create_if_missing) {
        const auto dir_res = config::validate_download_dir_path(raw, true);
        if (!dir_res) {
            return HttpResponse::friendly_errno_error(
                400, "Bad Request", dir_res.error().err_no,
                dir_res.error().message);
        }
        out_normalized = path_to_utf8(dir_res.value());
    } else {
        out_normalized = path_to_utf8(check_res.value());
    }
    return std::nullopt;
}

std::string getenv_nonempty_str(const char* name) {
    if (name == nullptr) {
        return {};
    }
    const char* val = std::getenv(name);
    if (val == nullptr || val[0] == '\0') {
        return {};
    }
    return std::string(val);
}

bool is_dir_writable(const std::filesystem::path& dir) noexcept {
#if defined(_WIN32)
    return ::_waccess(dir.c_str(), 2) == 0;
#else
    return ::access(dir.c_str(), W_OK | X_OK) == 0;
#endif
}

std::optional<std::filesystem::path> expand_browse_path(std::string_view raw) {
    if (raw.empty()) {
        return std::nullopt;
    }
    std::string home = getenv_nonempty_str("HOME");
#if defined(_WIN32)
    if (home.empty()) {
        home = getenv_nonempty_str("USERPROFILE");
    }
#endif
    if (raw == "~") {
        if (home.empty()) {
            return std::nullopt;
        }
        return path_from_utf8(home);
    }
    if (raw.rfind("~/", 0) == 0
#if defined(_WIN32)
        || raw.rfind("~\\", 0) == 0
#endif
    ) {
        if (home.empty()) {
            return std::nullopt;
        }
        std::string sub(raw.substr(2));
        while (!sub.empty() && (sub.front() == '/'
#if defined(_WIN32)
                                || sub.front() == '\\'
#endif
                                )) {
            sub.erase(sub.begin());
        }
        return sub.empty() ? path_from_utf8(home)
                           : (path_from_utf8(home) / path_from_utf8(sub));
    }
    return path_from_utf8(raw);
}

struct BrowseShortcut {
    std::string label;
    std::string path;
};

struct NativePickerResult {
    bool ok = false;
    bool cancelled = false;
    int err_no = 0;
    std::string error{};
    std::string path{};
};

#if defined(_WIN32)
std::vector<std::string> collect_windows_drive_roots() {
    std::vector<std::string> roots;
    const DWORD needed = ::GetLogicalDriveStringsW(0, nullptr);
    if (needed == 0u) {
        return roots;
    }
    std::vector<wchar_t> buf(static_cast<std::size_t>(needed) + 1u, L'\0');
    const DWORD got = ::GetLogicalDriveStringsW(needed, buf.data());
    if (got == 0u) {
        return roots;
    }

    DWORD prev_err_mode = 0;
    const BOOL restored_ok =
        ::SetThreadErrorMode(SEM_FAILCRITICALERRORS, &prev_err_mode);

    const wchar_t* cur = buf.data();
    const wchar_t* const end = buf.data() + std::min<std::size_t>(got, buf.size());
    while (cur < end && *cur != L'\0') {
        const std::size_t len = std::wcslen(cur);
        const UINT dtype = ::GetDriveTypeW(cur);
        if (dtype != DRIVE_UNKNOWN && dtype != DRIVE_NO_ROOT_DIR) {
            const DWORD attrs = ::GetFileAttributesW(cur);
            if (attrs != INVALID_FILE_ATTRIBUTES &&
                (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0u) {
                std::string utf8 = wide_to_utf8(std::wstring_view(cur, len));
                if (!utf8.empty()) {
                    roots.push_back(std::move(utf8));
                }
            }
        }
        cur += len + 1u;
    }

    if (restored_ok) {
        (void)::SetThreadErrorMode(prev_err_mode, nullptr);
    }
    return roots;
}

NativePickerResult run_windows_dir_picker(const std::string& initial_path) {
    NativePickerResult out{};
    std::thread picker_thread([&]() {
        const HRESULT hr_init = ::CoInitializeEx(
            nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        const bool should_uninit = SUCCEEDED(hr_init);
        if (FAILED(hr_init) && hr_init != RPC_E_CHANGED_MODE) {
            out.err_no = EIO;
            out.error = "CoInitializeEx failed";
            return;
        }

        IFileOpenDialog* dlg = nullptr;
        HRESULT hr = ::CoCreateInstance(
            CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(&dlg));
        if (FAILED(hr) || dlg == nullptr) {
            if (should_uninit) {
                ::CoUninitialize();
            }
            out.err_no = EIO;
            out.error = "Failed to create Windows folder picker dialog";
            return;
        }

        DWORD options = 0;
        if (SUCCEEDED(dlg->GetOptions(&options))) {
            (void)dlg->SetOptions(options | FOS_PICKFOLDERS |
                                  FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        } else {
            (void)dlg->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM |
                                  FOS_PATHMUSTEXIST);
        }
        (void)dlg->SetTitle(L"Select JumpUp Download Folder");

        if (!initial_path.empty()) {
            const std::wstring winit = utf8_to_wide(initial_path);
            if (!winit.empty()) {
                IShellItem* init_item = nullptr;
                if (SUCCEEDED(::SHCreateItemFromParsingName(
                        winit.c_str(), nullptr, IID_PPV_ARGS(&init_item))) &&
                    init_item != nullptr) {
                    (void)dlg->SetFolder(init_item);
                    init_item->Release();
                }
            }
        }

        hr = dlg->Show(nullptr);
        if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
            out.ok = true;
            out.cancelled = true;
        } else if (FAILED(hr)) {
            out.err_no = EIO;
            out.error = "Windows folder picker dialog failed";
        } else {
            IShellItem* item = nullptr;
            hr = dlg->GetResult(&item);
            if (SUCCEEDED(hr) && item != nullptr) {
                PWSTR psz_path = nullptr;
                hr = item->GetDisplayName(SIGDN_FILESYSPATH, &psz_path);
                if (SUCCEEDED(hr) && psz_path != nullptr) {
                    std::string utf8 = wide_to_utf8(psz_path);
                    ::CoTaskMemFree(psz_path);
                    if (utf8.empty()) {
                        out.err_no = EIO;
                        out.error =
                            "Selected folder path could not be converted to UTF-8";
                    } else {
                        out.ok = true;
                        out.cancelled = false;
                        out.path = std::move(utf8);
                    }
                } else {
                    out.err_no = EIO;
                    out.error = "Failed to read selected folder path";
                }
                item->Release();
            } else {
                out.err_no = EIO;
                out.error = "Failed to retrieve selected folder";
            }
        }

        dlg->Release();
        if (should_uninit) {
            ::CoUninitialize();
        }
    });
    picker_thread.join();
    return out;
}
#endif

std::vector<BrowseShortcut> collect_browse_shortcuts() {
    std::vector<BrowseShortcut> out;
    std::set<std::string> seen;
    auto try_add = [&](std::string label, const std::filesystem::path& p) {
        if (p.empty()) {
            return;
        }
        std::error_code ec;
        if (!std::filesystem::exists(p, ec) || ec ||
            !std::filesystem::is_directory(p, ec) || ec) {
            return;
        }
        auto norm = std::filesystem::weakly_canonical(p, ec);
        if (ec || norm.empty()) {
            norm = p.lexically_normal();
        }
        const std::string s = path_to_utf8(norm);
        if (seen.insert(s).second) {
            out.push_back(BrowseShortcut{std::move(label), s});
        }
    };

    std::string home_str = getenv_nonempty_str("HOME");
#if defined(_WIN32)
    if (home_str.empty()) {
        home_str = getenv_nonempty_str("USERPROFILE");
    }
#endif
    if (!home_str.empty()) {
        const std::filesystem::path home = path_from_utf8(home_str);
        try_add("Home", home);
        const std::string xdg_dl = getenv_nonempty_str("XDG_DOWNLOAD_DIR");
        if (!xdg_dl.empty()) {
            try_add("Downloads", path_from_utf8(xdg_dl));
        }
        try_add("Downloads", home / "Downloads");
        try_add("Desktop", home / "Desktop");
        try_add("Documents", home / "Documents");
        try_add("Videos", home / "Videos");
    }

#if defined(_WIN32)
    for (const auto& drive : collect_windows_drive_roots()) {
        try_add(drive, path_from_utf8(drive));
    }
#else
    std::vector<std::filesystem::path> mount_roots = {
        std::filesystem::path("/media"),
        std::filesystem::path("/mnt"),
    };
    const std::string user_str = getenv_nonempty_str("USER");
    if (!user_str.empty()) {
        mount_roots.push_back(std::filesystem::path("/media") / user_str);
        mount_roots.push_back(std::filesystem::path("/run/media") / user_str);
    }
    for (const auto& mroot : mount_roots) {
        std::error_code ec;
        if (!std::filesystem::is_directory(mroot, ec) || ec) {
            continue;
        }
        for (std::filesystem::directory_iterator it(
                 mroot,
                 std::filesystem::directory_options::skip_permission_denied,
                 ec);
             !ec && it != std::filesystem::directory_iterator();
             it.increment(ec)) {
            std::error_code dec;
            if (it->is_directory(dec) && !dec) {
                const std::string name = it->path().filename().string();
                if (!name.empty() && name != user_str) {
                    try_add(name, it->path());
                }
            }
        }
    }
    try_add("Root (/)", std::filesystem::path("/"));
#endif
    return out;
}

#if defined(__linux__) || defined(__APPLE__)
NativePickerResult run_posix_picker_command(
    std::vector<std::string> args,
    const std::atomic<bool>& stop_requested,
    std::chrono::seconds timeout = std::chrono::seconds(90)) {
    NativePickerResult out{};
    if (args.empty()) {
        out.err_no = EINVAL;
        out.error = "empty picker command";
        return out;
    }

    int pipefds[2]{-1, -1};
#if defined(__linux__)
    if (::pipe2(pipefds, O_CLOEXEC) != 0) {
        out.err_no = errno;
        out.error = "failed to create native picker pipe";
        return out;
    }
#else
    if (::pipe(pipefds) != 0) {
        out.err_no = errno;
        out.error = "failed to create native picker pipe";
        return out;
    }
    (void)set_cloexec(pipefds[0]);
    (void)set_cloexec(pipefds[1]);
#endif

    std::vector<char*> c_args;
    c_args.reserve(args.size() + 1u);
    for (auto& a : args) {
        c_args.push_back(a.data());
    }
    c_args.push_back(nullptr);

    const pid_t pid = ::fork();
    if (pid < 0) {
        out.err_no = errno;
        out.error = "failed to spawn native folder picker";
        ::close(pipefds[0]);
        ::close(pipefds[1]);
        return out;
    }

    if (pid == 0) {
        ::close(pipefds[0]);
        const int devnull = ::open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            (void)::dup2(devnull, STDIN_FILENO);
            (void)::dup2(devnull, STDERR_FILENO);
            if (devnull > STDERR_FILENO) {
                ::close(devnull);
            }
        }
        if (pipefds[1] != STDOUT_FILENO) {
            (void)::dup2(pipefds[1], STDOUT_FILENO);
            ::close(pipefds[1]);
        } else {
            (void)::fcntl(STDOUT_FILENO, F_SETFD, 0);
        }
        ::execv(c_args[0], c_args.data());
        ::_exit(127);
    }

    ::close(pipefds[1]);
    const int fl = ::fcntl(pipefds[0], F_GETFL, 0);
    if (fl >= 0) {
        (void)::fcntl(pipefds[0], F_SETFL, fl | O_NONBLOCK);
    }

    std::string stdout_buf;
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    bool child_done = false;
    int child_status = 0;

    while (true) {
        char buf[512];
        for (;;) {
            const ssize_t n = ::read(pipefds[0], buf, sizeof(buf));
            if (n > 0) {
                if (stdout_buf.size() < 16384u) {
                    stdout_buf.append(buf, static_cast<std::size_t>(n));
                }
                continue;
            }
            break;
        }

        const pid_t w = ::waitpid(pid, &child_status, WNOHANG);
        if (w == pid) {
            child_done = true;
            for (;;) {
                const ssize_t n = ::read(pipefds[0], buf, sizeof(buf));
                if (n > 0) {
                    if (stdout_buf.size() < 16384u) {
                        stdout_buf.append(buf, static_cast<std::size_t>(n));
                    }
                    continue;
                }
                break;
            }
            break;
        }
        if (w < 0 && errno != EINTR) {
            break;
        }

        if (stop_requested.load(std::memory_order_acquire)) {
            (void)::kill(pid, SIGTERM);
            (void)::waitpid(pid, &child_status, 0);
            ::close(pipefds[0]);
            out.ok = true;
            out.cancelled = true;
            return out;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            (void)::kill(pid, SIGTERM);
            (void)::waitpid(pid, &child_status, 0);
            ::close(pipefds[0]);
            out.err_no = ETIMEDOUT;
            out.error = "native folder picker timed out";
            return out;
        }

        struct pollfd pfd{pipefds[0], POLLIN, 0};
        (void)::poll(&pfd, 1, 100);
    }

    ::close(pipefds[0]);
    while (!stdout_buf.empty() &&
           (stdout_buf.back() == '\n' || stdout_buf.back() == '\r')) {
        stdout_buf.pop_back();
    }

    if (!child_done) {
        out.err_no = EIO;
        out.error = "native folder picker terminated unexpectedly";
        return out;
    }
    if (!WIFEXITED(child_status) || WEXITSTATUS(child_status) != 0) {
        if (WIFEXITED(child_status) && WEXITSTATUS(child_status) == 127) {
            out.err_no = ENOENT;
            out.error = "native folder picker executable failed to launch";
            return out;
        }
        out.ok = true;
        out.cancelled = true;
        return out;
    }
    if (stdout_buf.empty()) {
        out.ok = true;
        out.cancelled = true;
        return out;
    }
    out.ok = true;
    out.cancelled = false;
    out.path = std::move(stdout_buf);
    return out;
}
#endif

#if defined(__linux__)
struct NativePickerBinary {
    std::string tool;
    std::string path;
};

std::optional<NativePickerBinary> find_native_picker_binary() {
    if (getenv_nonempty_str("DISPLAY").empty() &&
        getenv_nonempty_str("WAYLAND_DISPLAY").empty()) {
        return std::nullopt;
    }
    const std::string path_env = getenv_nonempty_str("PATH");
    if (path_env.empty()) {
        return std::nullopt;
    }
    for (const char* tool : {"zenity", "kdialog"}) {
        std::size_t pos = 0;
        while (pos <= path_env.size()) {
            const std::size_t colon = path_env.find(':', pos);
            const std::size_t end =
                (colon == std::string::npos) ? path_env.size() : colon;
            const std::string_view dir(path_env.data() + pos, end - pos);
            if (!dir.empty()) {
                const std::filesystem::path cand =
                    std::filesystem::path(dir) / tool;
                std::error_code ec;
                if (std::filesystem::exists(cand, ec) && !ec &&
                    !std::filesystem::is_directory(cand, ec) && !ec &&
                    ::access(cand.c_str(), X_OK) == 0) {
                    return NativePickerBinary{tool, cand.string()};
                }
            }
            if (colon == std::string::npos) {
                break;
            }
            pos = colon + 1u;
        }
    }
    return std::nullopt;
}

NativePickerResult run_native_dir_picker(
    const NativePickerBinary& picker,
    const std::string& initial_path,
    const std::atomic<bool>& stop_requested) {
    std::vector<std::string> args;
    args.push_back(picker.path);
    if (picker.tool == "zenity") {
        args.emplace_back("--file-selection");
        args.emplace_back("--directory");
        args.emplace_back("--title=Select JumpUp Download Folder");
        if (!initial_path.empty()) {
            std::string fn = initial_path;
            if (fn.back() != '/') {
                fn.push_back('/');
            }
            args.emplace_back("--filename=" + fn);
        }
    } else {
        args.emplace_back("--getexistingdirectory");
        args.emplace_back(initial_path.empty() ? "/" : initial_path);
        args.emplace_back("--title");
        args.emplace_back("Select JumpUp Download Folder");
    }
    return run_posix_picker_command(std::move(args), stop_requested);
}
#elif defined(__APPLE__)
bool is_macos_gui_session_available() {
    if (::access("/usr/bin/osascript", X_OK) != 0) {
        return false;
    }
    if (!getenv_nonempty_str("SSH_CONNECTION").empty() ||
        !getenv_nonempty_str("SSH_TTY").empty()) {
        return false;
    }
    const std::atomic<bool> never_stop{false};
    const NativePickerResult mgr = run_posix_picker_command(
        {"/bin/launchctl", "managername"}, never_stop,
        std::chrono::seconds(1));
    if (mgr.ok && !mgr.cancelled) {
        std::string trimmed = mgr.path;
        while (!trimmed.empty() &&
               (trimmed.back() == ' ' || trimmed.back() == '\t')) {
            trimmed.pop_back();
        }
        return trimmed == "Aqua";
    }
    return !getenv_nonempty_str("SECURITYSESSIONID").empty() ||
           !getenv_nonempty_str("__CFBundleIdentifier").empty() ||
           !getenv_nonempty_str("TERM_PROGRAM").empty();
}

std::optional<std::string> escape_applescript_string(std::string_view sv) {
    std::string out;
    out.reserve(sv.size() + 8u);
    for (const unsigned char ch : sv) {
        if (ch < 0x20u || ch == 0x7Fu) {
            return std::nullopt;
        }
        if (ch == '\\' || ch == '"') {
            out.push_back('\\');
        }
        out.push_back(static_cast<char>(ch));
    }
    return out;
}

NativePickerResult run_macos_dir_picker(
    const std::string& initial_path,
    const std::atomic<bool>& stop_requested) {
    std::string script;
    const auto escaped_init = initial_path.empty()
                                  ? std::nullopt
                                  : escape_applescript_string(initial_path);
    if (escaped_init.has_value()) {
        script =
            "try\n"
            "return POSIX path of (choose folder with prompt \"Select Download Folder\" "
            "default location (POSIX file \"" +
            *escaped_init +
            "\"))\n"
            "on error errMsg number errNum\n"
            "if errNum is -128 then error errMsg number errNum\n"
            "return POSIX path of (choose folder with prompt \"Select Download Folder\")\n"
            "end try";
    } else {
        script =
            "POSIX path of (choose folder with prompt \"Select Download Folder\")";
    }
    return run_posix_picker_command(
        {"/usr/bin/osascript", "-e", std::move(script)}, stop_requested);
}
#endif

std::string serialize_http_response(const HttpResponse& r) {
    std::string out;
    out.reserve(512u + r.body.size());
    out.append("HTTP/1.1 ");
    out.append(std::to_string(r.status_code));
    out.push_back(' ');
    out.append(r.status_text);
    out.append(
        "\r\nConnection: close\r\n"
        "Cache-Control: no-store\r\n"
        "X-Content-Type-Options: nosniff\r\n"
        "X-Frame-Options: DENY\r\n"
        "Referrer-Policy: no-referrer\r\n"
        "Content-Security-Policy: default-src 'self'; "
        "script-src 'self' 'unsafe-inline'; "
        "style-src 'self' 'unsafe-inline'; "
        "connect-src 'self' ws: wss:; "
        "img-src 'self' data:\r\n");
    if (!r.omit_content_type && !r.content_type.empty()) {
        out.append("Content-Type: ");
        out.append(r.content_type);
        out.append("\r\n");
    }
    for (const auto& [k, v] : r.extra_headers) {
        out.append(k);
        out.append(": ");
        out.append(v);
        out.append("\r\n");
    }
    if (r.status_code != 204) {
        out.append("Content-Length: ");
        out.append(std::to_string(r.body.size()));
        out.append("\r\n");
    }
    out.append("\r\n");
    if (r.status_code != 204 && !r.body.empty()) {
        out.append(r.body);
    }
    return out;
}

bool send_all_with_timeout(SocketHandle sock,
                           std::string_view data,
                           std::chrono::milliseconds timeout,
                           const std::atomic<bool>& stop_requested) {
    std::size_t sent_total = 0;
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (sent_total < data.size()) {
        if (stop_requested.load(std::memory_order_acquire)) {
            return false;
        }
        const auto n = send_no_sigpipe(
            sock, data.data() + sent_total, data.size() - sent_total);
        if (n > 0) {
            sent_total += static_cast<std::size_t>(n);
            continue;
        }
        if (n == 0) {
            return false;
        }
        const int err = last_socket_errno();
        if (err == EINTR) {
            continue;
        }
        if (!is_would_block(err)) {
            return false;
        }
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            return false;
        }
        const auto rem_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                deadline - now)
                                .count();
        const int slice = static_cast<int>(std::min<long long>(rem_ms, 50));
        const int prc = poll_single_socket(sock, true, std::max(1, slice));
        if (prc < 0) {
            return false;
        }
    }
    return true;
}

struct OutboundChunk {
    std::string data{};
    std::size_t offset = 0;
};

struct WsClient {
    SocketHandle sock = kInvalidSocket;
    bool closing_after_flush = false;
    bool evict = false;
    stats::WsFrameDecoder decoder{kMaxWsControlFrameBytes, true};
    std::deque<OutboundChunk> send_queue{};
    std::size_t queued_bytes = 0;
    std::chrono::steady_clock::time_point last_periodic_push_at{};

    bool enqueue_bytes(std::string bytes) {
        if (evict || closing_after_flush) {
            return false;
        }
        if (send_queue.size() >= kMaxWsClientQueueFrames ||
            queued_bytes + bytes.size() > kMaxWsClientQueueBytes) {
            evict = true;
            return false;
        }
        queued_bytes += bytes.size();
        send_queue.push_back(OutboundChunk{std::move(bytes), 0u});
        return true;
    }

    bool enqueue_ws_frame(stats::WsOpcode opcode, std::string_view payload) {
        const auto encoded = stats::encode_ws_frame(opcode, payload, true);
        std::string s(reinterpret_cast<const char*>(encoded.data()),
                      encoded.size());
        return enqueue_bytes(std::move(s));
    }

    bool enqueue_ws_close(uint16_t code, std::string_view reason = {}) {
        const auto encoded = stats::encode_ws_close_frame(code, reason);
        std::string s(reinterpret_cast<const char*>(encoded.data()),
                      encoded.size());
        const bool ok = enqueue_bytes(std::move(s));
        closing_after_flush = true;
        return ok;
    }
};

struct PendingWsUpgrade {
    SocketHandle sock = kInvalidSocket;
    std::string ws_key{};
    std::string leftover{};
};

struct PendingBroadcast {
    std::string payload{};
    bool is_forced = false;
};

std::optional<uint64_t> extract_json_u64(const stats::JsonValue& v) noexcept {
    if (v.is_uint64()) {
        return v.as_uint64();
    }
    if (v.is_int64()) {
        const auto iv = *v.as_int64();
        if (iv >= 0) {
            return static_cast<uint64_t>(iv);
        }
    }
    return std::nullopt;
}

std::optional<uint32_t> extract_json_u32(const stats::JsonValue& v) noexcept {
    const auto u = extract_json_u64(v);
    if (!u.has_value() || *u > std::numeric_limits<uint32_t>::max()) {
        return std::nullopt;
    }
    return static_cast<uint32_t>(*u);
}

std::optional<uint16_t> extract_json_u16(const stats::JsonValue& v) noexcept {
    const auto u = extract_json_u64(v);
    if (!u.has_value() || *u > std::numeric_limits<uint16_t>::max()) {
        return std::nullopt;
    }
    return static_cast<uint16_t>(*u);
}

std::optional<double> extract_json_double(const stats::JsonValue& v) noexcept {
    if (!v.is_number()) {
        return std::nullopt;
    }
    const auto d = v.as_double();
    if (!d.has_value() || !std::isfinite(*d)) {
        return std::nullopt;
    }
    return d;
}

std::optional<int64_t> extract_json_i64(const stats::JsonValue& v) noexcept {
    if (v.is_int64()) {
        return v.as_int64();
    }
    if (v.is_uint64()) {
        const auto uv = *v.as_uint64();
        if (uv <= static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
            return static_cast<int64_t>(uv);
        }
    }
    return std::nullopt;
}

std::optional<int32_t> extract_json_i32(const stats::JsonValue& v) noexcept {
    const auto iv = extract_json_i64(v);
    if (!iv.has_value() ||
        *iv < static_cast<int64_t>(std::numeric_limits<int32_t>::min()) ||
        *iv > static_cast<int64_t>(std::numeric_limits<int32_t>::max())) {
        return std::nullopt;
    }
    return static_cast<int32_t>(*iv);
}

stats::InterfaceTelemetrySnapshot synthesize_interface_from_policy(
    std::string_view key,
    const config::InterfacePolicyConfig& pol) {
    stats::InterfaceTelemetrySnapshot s{};
    s.ifname = std::string(key);
    s.native_id = std::string(key);
    s.enabled = pol.enabled;
    s.state = pol.enabled ? common::WanState::DOWN
                          : common::WanState::DISABLED_BY_USER;
    s.metered = pol.is_metered;
    s.metered_limit_bytes = pol.metered_limit_bytes;
    s.metered_cap_mb = pol.metered_cap_mb();
    s.cost_weight = pol.cost_weight;
    s.max_peers = pol.max_peers;
    s.target_peers = pol.target_peers;
    s.outbound_only = pol.outbound_only;
    s.fwmark = pol.fwmark.value_or(0u);
    s.table_id = pol.table_id.value_or(0u);
    return s;
}

bool is_loopback_peer(const sockaddr_storage& addr) noexcept {
    if (addr.ss_family == AF_INET) {
        const auto* sin = reinterpret_cast<const sockaddr_in*>(&addr);
        const uint32_t ip_host = ntohl(sin->sin_addr.s_addr);
        return (ip_host & 0xFF000000u) == 0x7F000000u;
    }
    if (addr.ss_family == AF_INET6) {
        const auto* sin6 = reinterpret_cast<const sockaddr_in6*>(&addr);
        const uint8_t* b = sin6->sin6_addr.s6_addr;
        bool is_v6_loopback = true;
        for (int i = 0; i < 15; ++i) {
            if (b[i] != 0u) {
                is_v6_loopback = false;
                break;
            }
        }
        if (is_v6_loopback && b[15] == 1u) {
            return true;
        }
        bool is_v4_mapped = true;
        for (int i = 0; i < 10; ++i) {
            if (b[i] != 0u) {
                is_v4_mapped = false;
                break;
            }
        }
        if (is_v4_mapped && b[10] == 0xFFu && b[11] == 0xFFu) {
            return b[12] == 127u;
        }
        return false;
    }
    return false;
}

std::string remote_ip_string(const sockaddr_storage& addr) {
    char buf[INET6_ADDRSTRLEN]{};
    if (addr.ss_family == AF_INET) {
        const auto* sin = reinterpret_cast<const sockaddr_in*>(&addr);
        if (::inet_ntop(AF_INET, &sin->sin_addr, buf, sizeof(buf)) != nullptr) {
            return std::string(buf);
        }
    } else if (addr.ss_family == AF_INET6) {
        const auto* sin6 = reinterpret_cast<const sockaddr_in6*>(&addr);
        const uint8_t* b = sin6->sin6_addr.s6_addr;
        bool is_v4_mapped = true;
        for (int i = 0; i < 10; ++i) {
            if (b[i] != 0u) {
                is_v4_mapped = false;
                break;
            }
        }
        if (is_v4_mapped && b[10] == 0xFFu && b[11] == 0xFFu) {
            in_addr v4{};
            std::memcpy(&v4, b + 12, sizeof(v4));
            if (::inet_ntop(AF_INET, &v4, buf, sizeof(buf)) != nullptr) {
                return std::string(buf);
            }
        }
        if (::inet_ntop(AF_INET6, &sin6->sin6_addr, buf, sizeof(buf)) != nullptr) {
            return std::string(buf);
        }
    }
    return "unknown";
}

bool has_bad_uri_or_ctl_chars(std::string_view sv) noexcept {
    for (const char raw_ch : sv) {
        const unsigned char ch = static_cast<unsigned char>(raw_ch);
        if (ch < 0x20u || ch >= 0x7Fu || std::isspace(ch) != 0 ||
            raw_ch == '@' || raw_ch == '/' || raw_ch == '\\' ||
            raw_ch == '?' || raw_ch == '#' || raw_ch == ',') {
            return true;
        }
    }
    return false;
}

bool parse_port_1_65535(std::string_view port_sv, uint16_t& out) noexcept {
    if (port_sv.empty() || (port_sv.size() > 1u && port_sv.front() == '0')) {
        return false;
    }
    for (const char ch : port_sv) {
        if (ch < '0' || ch > '9') {
            return false;
        }
    }
    uint32_t v = 0;
    const auto [ptr, ec] =
        std::from_chars(port_sv.data(), port_sv.data() + port_sv.size(), v, 10);
    if (ec != std::errc{} || ptr != port_sv.data() + port_sv.size() ||
        v < 1u || v > 65535u) {
        return false;
    }
    out = static_cast<uint16_t>(v);
    return true;
}

bool is_valid_ipv4_literal_sv(std::string_view ip) noexcept {
    if (ip.empty()) {
        return false;
    }
    uint32_t octets = 0;
    std::size_t pos = 0;
    while (pos <= ip.size()) {
        const std::size_t dot = ip.find('.', pos);
        const std::string_view part =
            (dot == std::string_view::npos) ? ip.substr(pos)
                                            : ip.substr(pos, dot - pos);
        if (part.empty() || part.size() > 3u ||
            (part.size() > 1u && part.front() == '0')) {
            return false;
        }
        uint32_t val = 0;
        for (const char ch : part) {
            if (ch < '0' || ch > '9') {
                return false;
            }
            val = val * 10u + static_cast<uint32_t>(ch - '0');
        }
        if (val > 255u) {
            return false;
        }
        ++octets;
        if (dot == std::string_view::npos) {
            break;
        }
        pos = dot + 1u;
        if (pos == ip.size()) {
            return false;
        }
    }
    return octets == 4u;
}

bool is_valid_hostname_sv(std::string_view host) noexcept {
    if (host.empty() || host.size() > 253u) {
        return false;
    }
    std::size_t pos = 0;
    std::string_view last_label{};
    while (pos <= host.size()) {
        const std::size_t dot = host.find('.', pos);
        const bool is_last = (dot == std::string_view::npos);
        const std::string_view label =
            is_last ? host.substr(pos) : host.substr(pos, dot - pos);
        if (label.empty() || label.size() > 63u || label.front() == '-' ||
            label.back() == '-') {
            return false;
        }
        for (const char ch : label) {
            const bool is_alpha =
                (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
            const bool is_digit = (ch >= '0' && ch <= '9');
            if (!is_alpha && !is_digit && ch != '-') {
                return false;
            }
        }
        last_label = label;
        if (is_last) {
            break;
        }
        pos = dot + 1u;
        if (pos == host.size()) {
            return false;
        }
    }
    for (const char ch : last_label) {
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')) {
            return true;
        }
    }
    return false;
}

struct ParsedAuthority {
    std::string host_lower{};
    bool is_ipv6 = false;
    std::optional<uint16_t> port{};
};

std::optional<ParsedAuthority> parse_authority(std::string_view raw) {
    const std::string_view s = trim_ascii(raw);
    if (s.empty() || has_bad_uri_or_ctl_chars(s)) {
        return std::nullopt;
    }
    ParsedAuthority out{};
    if (s.front() == '[') {
        const std::size_t close = s.find(']');
        if (close == std::string_view::npos || close <= 1u) {
            return std::nullopt;
        }
        const std::string inner(s.substr(1u, close - 1u));
        in6_addr in6{};
        if (::inet_pton(AF_INET6, inner.c_str(), &in6) != 1) {
            return std::nullopt;
        }
        char norm_buf[INET6_ADDRSTRLEN]{};
        if (::inet_ntop(AF_INET6, &in6, norm_buf, sizeof(norm_buf)) == nullptr) {
            return std::nullopt;
        }
        out.host_lower = ascii_lower(norm_buf);
        out.is_ipv6 = true;
        if (close + 1u < s.size()) {
            if (s[close + 1u] != ':') {
                return std::nullopt;
            }
            uint16_t p = 0;
            if (!parse_port_1_65535(s.substr(close + 2u), p)) {
                return std::nullopt;
            }
            out.port = p;
        }
        return out;
    }
    if (s.find('[') != std::string_view::npos ||
        s.find(']') != std::string_view::npos) {
        return std::nullopt;
    }
    const std::size_t colon = s.find(':');
    std::string_view host_sv = s;
    if (colon != std::string_view::npos) {
        if (colon == 0u || s.find(':', colon + 1u) != std::string_view::npos) {
            return std::nullopt;
        }
        host_sv = s.substr(0u, colon);
        uint16_t p = 0;
        if (!parse_port_1_65535(s.substr(colon + 1u), p)) {
            return std::nullopt;
        }
        out.port = p;
    }
    if (!is_valid_ipv4_literal_sv(host_sv) && !is_valid_hostname_sv(host_sv)) {
        return std::nullopt;
    }
    out.host_lower = ascii_lower(host_sv);
    return out;
}

struct ParsedOrigin {
    std::string scheme_lower{};
    std::string host_lower{};
    bool is_ipv6 = false;
    std::optional<uint16_t> port{};

    [[nodiscard]] uint16_t effective_port() const noexcept {
        if (port.has_value()) {
            return *port;
        }
        return scheme_lower == "https" ? 443u : 80u;
    }
};

std::optional<ParsedOrigin> parse_origin(std::string_view raw) {
    const std::string_view s = trim_ascii(raw);
    if (s.empty()) {
        return std::nullopt;
    }
    const std::string lower_prefix = ascii_lower(s.substr(0u, 8u));
    std::string_view rest;
    std::string scheme;
    if (lower_prefix.rfind("http://", 0) == 0) {
        scheme = "http";
        rest = s.substr(7u);
    } else if (lower_prefix == "https://") {
        scheme = "https";
        rest = s.substr(8u);
    } else {
        return std::nullopt;
    }
    const auto auth = parse_authority(rest);
    if (!auth.has_value()) {
        return std::nullopt;
    }
    return ParsedOrigin{std::move(scheme), auth->host_lower, auth->is_ipv6,
                        auth->port};
}

bool is_loopback_host_lower(std::string_view host_lower) noexcept {
    if (host_lower == "localhost" || host_lower == "::1" ||
        host_lower == "jumpup.localhost") {
        return true;
    }
    if (host_lower.size() > 10u && host_lower.ends_with(".localhost")) {
        return true;
    }
    return is_valid_ipv4_literal_sv(host_lower) &&
           host_lower.rfind("127.", 0) == 0;
}

bool is_wildcard_ip(std::string_view ip_lower) noexcept {
    return ip_lower == "0.0.0.0" || ip_lower == "::" ||
           ip_lower == "0:0:0:0:0:0:0:0";
}

std::optional<std::string> extract_bearer_token(std::string_view auth_hdr) {
    const std::string_view s = trim_ascii(auth_hdr);
    if (s.size() < 7u) {
        return std::nullopt;
    }
    if (ascii_lower(s.substr(0u, 6u)) != "bearer") {
        return std::nullopt;
    }
    if (s[6] != ' ' && s[6] != '\t') {
        return std::nullopt;
    }
    const std::string_view tok = trim_ascii(s.substr(7u));
    if (tok.empty()) {
        return std::nullopt;
    }
    return std::string(tok);
}

std::optional<std::string> extract_cookie_value(std::string_view cookie_hdr,
                                                std::string_view target_name) {
    std::size_t pos = 0;
    while (pos <= cookie_hdr.size()) {
        const std::size_t semi = cookie_hdr.find(';', pos);
        const std::string_view part =
            (semi == std::string_view::npos)
                ? cookie_hdr.substr(pos)
                : cookie_hdr.substr(pos, semi - pos);
        const std::size_t eq = part.find('=');
        if (eq != std::string_view::npos) {
            const std::string_view k = trim_ascii(part.substr(0u, eq));
            if (k == target_name) {
                std::string_view v = trim_ascii(part.substr(eq + 1u));
                if (v.size() >= 2u && v.front() == '"' && v.back() == '"') {
                    v = v.substr(1u, v.size() - 2u);
                }
                return std::string(v);
            }
        }
        if (semi == std::string_view::npos) {
            break;
        }
        pos = semi + 1u;
    }
    return std::nullopt;
}

std::string extract_media_type(std::string_view content_type) {
    const std::size_t semi = content_type.find(';');
    const std::string_view base =
        (semi == std::string_view::npos) ? content_type
                                         : content_type.substr(0u, semi);
    return ascii_lower(trim_ascii(base));
}

struct PendingHttpConn {
    SocketHandle sock = kInvalidSocket;
    sockaddr_storage peer{};
};

struct ParsedHttpHeaders {
    bool has_content_length = false;
    uint64_t content_length = 0;
    std::size_t host_count = 0;
    std::string host{};
    std::string origin{};
    std::string referer{};
    std::string authorization{};
    std::string cookie{};
    std::string content_type{};
    std::string x_jumpup_token{};
    std::string x_jumpup_local_token{};
    std::string x_csrf_token{};
    std::string sec_fetch_site{};
    std::string sec_fetch_mode{};
    bool has_sec_fetch = false;
    std::string upgrade{};
    std::string connection{};
    std::string ws_key{};
    std::string ws_ver{};
};

struct AuthContext {
    bool authenticated = false;
    bool has_explicit_token = false;
    bool has_cookie_auth = false;
    bool is_loopback = false;
    std::string peer_ip{};
    std::string session_payload{};
};

class LoginRateLimiter {
public:
    static constexpr std::size_t kMaxEntries = 1024u;
    static constexpr uint32_t kMaxFailures = 5u;
    static constexpr std::chrono::seconds kCooldown{30};
    static constexpr std::chrono::minutes kStaleTtl{10};

    bool is_blocked(const std::string& ip,
                    std::chrono::steady_clock::time_point now,
                    uint64_t* retry_after_sec = nullptr) {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = entries_.find(ip);
        if (it == entries_.end()) {
            return false;
        }
        if (it->second.failures >= kMaxFailures) {
            if (now < it->second.blocked_until) {
                if (retry_after_sec != nullptr) {
                    const auto rem =
                        std::chrono::duration_cast<std::chrono::seconds>(
                            it->second.blocked_until - now)
                            .count();
                    *retry_after_sec =
                        static_cast<uint64_t>(std::max<long long>(1, rem));
                }
                return true;
            }
            entries_.erase(it);
        }
        return false;
    }

    void record_failure(const std::string& ip,
                        std::chrono::steady_clock::time_point now) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = entries_.find(ip);
        if (it == entries_.end()) {
            if (entries_.size() >= kMaxEntries) {
                prune_expired_locked(now);
            }
            if (entries_.size() >= kMaxEntries) {
                evict_oldest_locked();
            }
            Entry e{};
            e.failures = 1u;
            e.last_attempt = now;
            entries_.emplace(ip, e);
            return;
        }
        if (it->second.failures >= kMaxFailures &&
            now >= it->second.blocked_until) {
            it->second.failures = 0u;
        }
        ++it->second.failures;
        it->second.last_attempt = now;
        if (it->second.failures >= kMaxFailures) {
            it->second.blocked_until = now + kCooldown;
        }
    }

    void reset(const std::string& ip) {
        std::lock_guard<std::mutex> lock(mutex_);
        entries_.erase(ip);
    }

private:
    struct Entry {
        uint32_t failures = 0;
        std::chrono::steady_clock::time_point last_attempt{};
        std::chrono::steady_clock::time_point blocked_until{};
    };

    void prune_expired_locked(std::chrono::steady_clock::time_point now) {
        for (auto it = entries_.begin(); it != entries_.end();) {
            const bool cooldown_expired =
                it->second.failures >= kMaxFailures &&
                now >= it->second.blocked_until;
            const bool stale =
                it->second.failures < kMaxFailures &&
                (now - it->second.last_attempt) >= kStaleTtl;
            if (cooldown_expired || stale) {
                it = entries_.erase(it);
            } else {
                ++it;
            }
        }
    }

    void evict_oldest_locked() {
        if (entries_.empty()) {
            return;
        }
        auto oldest = entries_.begin();
        for (auto it = entries_.begin(); it != entries_.end(); ++it) {
            if (it->second.last_attempt < oldest->second.last_attempt) {
                oldest = it;
            }
        }
        entries_.erase(oldest);
    }

    std::mutex mutex_{};
    std::unordered_map<std::string, Entry> entries_{};
};

}  // namespace

struct UiServer::Impl {
    Impl(UiDependencies d, UiServerOptions opts)
        : deps(std::move(d)), options(std::move(opts)) {
        if (!deps.config_mgr) {
            deps.config_mgr = std::make_shared<config::ConfigManager>();
        }
        if (options.ws_push_interval.count() < 10) {
            options.ws_push_interval = std::chrono::milliseconds(10);
        }
        if (options.request_timeout.count() < 100) {
            options.request_timeout = std::chrono::milliseconds(100);
        }
        if (options.max_header_bytes < 1024u) {
            options.max_header_bytes = 1024u;
        }
        if (options.max_ws_clients == 0u) {
            options.max_ws_clients = 64u;
        }
        if (options.worker_threads == 0u) {
            options.worker_threads = 4u;
        }

        auth_required = options.auth_enabled ||
                        !config::is_loopback_bind(options.bind) ||
                        !options.auth_token.empty() ||
                        !options.auth_password_hash.empty();
        effective_auth_token = options.auth_token;

        if (auto r = common::crypto::generate_random_hex_token(32u); r) {
            csrf_secret = std::move(r.value());
        } else {
            crypto_init_error = r.error();
        }

        if (auto r = common::crypto::generate_random_hex_token(32u); r) {
            session_hmac_key = std::move(r.value());
        } else if (!crypto_init_error.has_value()) {
            crypto_init_error = r.error();
        }

        if (auth_required && effective_auth_token.empty() &&
            options.auth_password_hash.empty()) {
            if (auto r = common::crypto::generate_random_hex_token(32u); r) {
                effective_auth_token = std::move(r.value());
            } else if (!crypto_init_error.has_value()) {
                crypto_init_error = r.error();
            }
        }

        for (const auto& orig_str : options.allowed_origins) {
            if (auto parsed = parse_origin(orig_str); parsed.has_value()) {
                allowed_origin_hosts.push_back(parsed->host_lower);
                parsed_allowed_origins.push_back(std::move(*parsed));
            }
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
        if (crypto_init_error.has_value()) {
            return common::Result<void>::err(*crypto_init_error);
        }
        if (deps.stats == nullptr) {
            return common::Result<void>::err(
                EINVAL, "UiDependencies::stats must not be null");
        }

        auto parsed_bind = parse_numeric_bind_addr(options.bind, options.port);
        if (!parsed_bind) {
            return common::Result<void>::err(parsed_bind.error());
        }

#if defined(_WIN32)
        auto wsa_res = wsa_guard.acquire();
        if (!wsa_res) {
            return wsa_res;
        }
#endif

        auto fail_cleanup = [this]() {
            if (active_stream != nullptr && sub_id != 0u) {
                active_stream->unsubscribe(sub_id);
                sub_id = 0u;
            }
            active_stream = nullptr;
            if (internal_stream) {
                internal_stream->stop();
                internal_stream.reset();
            }
            close_listen_and_wakeup();
#if defined(_WIN32)
            wsa_guard.release();
#endif
        };

        auto wake_res = create_wakeup_channel();
        if (!wake_res) {
            fail_cleanup();
            return wake_res;
        }

        const auto& addr = parsed_bind.value();
        bound_ip = addr.normalized_ip;
        bound_ip_lower = ascii_lower(bound_ip);
        bound_is_ipv6 = addr.is_ipv6;

        listen_sock = ::socket(addr.family, SOCK_STREAM, IPPROTO_TCP);
        if (listen_sock == kInvalidSocket) {
            const int err = last_socket_errno();
            fail_cleanup();
            return common::Result<void>::err(
                err, "failed to create HTTP listen socket");
        }

        (void)set_listen_socket_options(listen_sock);
        if (addr.is_ipv6 && is_wildcard_ip(bound_ip_lower)) {
            int v6only = 0;
#if defined(_WIN32)
            (void)::setsockopt(listen_sock, IPPROTO_IPV6, IPV6_V6ONLY,
                               reinterpret_cast<const char*>(&v6only),
                               sizeof(v6only));
#else
            (void)::setsockopt(listen_sock, IPPROTO_IPV6, IPV6_V6ONLY,
                               &v6only, sizeof(v6only));
#endif
        }
        (void)set_nonblocking(listen_sock);
#if !defined(_WIN32)
        (void)set_cloexec(listen_sock);
#endif

        if (::bind(listen_sock,
                   reinterpret_cast<const sockaddr*>(&addr.storage),
                   addr.addrlen) != 0) {
            const int err = last_socket_errno();
            fail_cleanup();
            return common::Result<void>::err(
                err, "failed to bind UI server on " + options.bind + ":" +
                         std::to_string(options.port));
        }

        if (::listen(listen_sock, 128) != 0) {
            const int err = last_socket_errno();
            fail_cleanup();
            return common::Result<void>::err(
                err, "listen() failed on UI server socket");
        }

        sockaddr_storage bound{};
#if defined(_WIN32)
        int blen = sizeof(bound);
#else
        socklen_t blen = sizeof(bound);
#endif
        if (::getsockname(listen_sock, reinterpret_cast<sockaddr*>(&bound),
                          &blen) == 0) {
            if (bound.ss_family == AF_INET) {
                bound_port.store(
                    ntohs(reinterpret_cast<const sockaddr_in*>(&bound)->sin_port),
                    std::memory_order_release);
            } else if (bound.ss_family == AF_INET6) {
                bound_port.store(
                    ntohs(reinterpret_cast<const sockaddr_in6*>(&bound)->sin6_port),
                    std::memory_order_release);
            }
        } else {
            bound_port.store(options.port, std::memory_order_release);
        }

        // Seed initial snapshot and set up TelemetryStream subscription.
        deps.stats->tick();
        if (deps.telemetry_stream != nullptr) {
            active_stream = deps.telemetry_stream;
        } else {
            stats::TelemetryStreamOptions stream_opts{};
            stream_opts.push_interval = options.ws_push_interval;
            stream_opts.tick_aggregator = true;
            stream_opts.enable_ws_server = false;
            stream_opts.enable_ipc_server = false;
            internal_stream = std::make_unique<stats::TelemetryStream>(
                *deps.stats, stream_opts);
            auto sres = internal_stream->start();
            if (!sres) {
                fail_cleanup();
                return sres;
            }
            active_stream = internal_stream.get();
        }

        stop_requested.store(false, std::memory_order_release);
        force_push_pending.store(false, std::memory_order_release);
        sub_id = active_stream->subscribe(
            [this](uint64_t seq, const std::string& payload) {
                (void)seq;
                on_telemetry_frame(payload);
            });

        running.store(true, std::memory_order_release);

        try {
            workers.reserve(options.worker_threads);
            for (std::size_t i = 0; i < options.worker_threads; ++i) {
                workers.emplace_back([this]() { worker_loop(); });
            }
            poll_thread = std::thread([this]() { poll_loop(); });
        } catch (...) {
            stop_requested.store(true, std::memory_order_release);
            http_cv.notify_all();
            signal_wakeup(true);
            if (poll_thread.joinable()) {
                poll_thread.join();
            }
            for (auto& w : workers) {
                if (w.joinable()) {
                    w.join();
                }
            }
            workers.clear();
            running.store(false, std::memory_order_release);
            bound_port.store(0, std::memory_order_release);
            fail_cleanup();
            return common::Result<void>::err(
                ENOMEM, "failed to launch UiServer threads");
        }

        if (deps.logger != nullptr) {
            deps.logger->info("ui", "UiServer listening",
                              {{"url", format_base_url_locked()}});
        }
        return common::Result<void>::ok();
    }

    void stop() {
        std::unique_lock<std::mutex> lock(lifecycle_mutex);
        while (stopping) {
            lifecycle_cv.wait(lock);
        }
        if (!running.load(std::memory_order_acquire) && !poll_thread.joinable() &&
            workers.empty()) {
            return;
        }
        stopping = true;

        // Strict teardown order (SPEC_M33 §4.2.2):
        // (1) Unsubscribe from TelemetryStream FIRST so no callback fires during teardown.
        if (active_stream != nullptr && sub_id != 0u) {
            active_stream->unsubscribe(sub_id);
            sub_id = 0u;
        }

        // (2) Stop internal TelemetryStream if owned, keeping active_stream &
        //     internal_stream alive until poll_thread and workers have joined.
        if (internal_stream) {
            internal_stream->stop();
        }

        // (3) Signal poll loop & worker pool to stop, join all threads before
        //     clearing active_stream, internal_stream, and sockets.
        stop_requested.store(true, std::memory_order_release);
        signal_wakeup(true);
        http_cv.notify_all();

        std::thread poll_to_join = std::move(poll_thread);
        std::vector<std::thread> workers_to_join = std::move(workers);
        workers.clear();
        lock.unlock();

        if (poll_to_join.joinable()) {
            poll_to_join.join();
        }
        for (auto& w : workers_to_join) {
            if (w.joinable()) {
                w.join();
            }
        }

        lock.lock();
        running.store(false, std::memory_order_release);
        bound_port.store(0, std::memory_order_release);
        active_stream = nullptr;
        internal_stream.reset();

        // Drain any remaining queued sockets or pending upgrades/broadcasts.
        {
            std::lock_guard<std::mutex> qlock(http_mutex);
            while (!http_queue.empty()) {
                close_socket(http_queue.front().sock);
                http_queue.pop_front();
            }
        }
        {
            std::lock_guard<std::mutex> ulock(ws_pending_mutex);
            for (auto& u : pending_ws_upgrades) {
                close_socket(u.sock);
            }
            pending_ws_upgrades.clear();
            pending_broadcasts.clear();
        }
        for (auto& c : ws_clients) {
            close_socket(c->sock);
            c->sock = kInvalidSocket;
        }
        ws_clients.clear();
        ws_client_count.store(0, std::memory_order_release);

        close_listen_and_wakeup();
#if defined(_WIN32)
        wsa_guard.release();
#endif
        stopping = false;
        lifecycle_cv.notify_all();
    }

    std::string format_base_url_locked() const {
        const uint16_t p = bound_port.load(std::memory_order_acquire);
        if (p == 0u || bound_ip.empty()) {
            return {};
        }
        if (bound_is_ipv6) {
            return "http://[" + bound_ip + "]:" + std::to_string(p);
        }
        return "http://" + bound_ip + ":" + std::to_string(p);
    }

    std::string base_url() const {
        std::lock_guard<std::mutex> lock(lifecycle_mutex);
        return format_base_url_locked();
    }

    UiDependencies deps;
    UiServerOptions options;

    mutable std::mutex lifecycle_mutex{};
    std::condition_variable lifecycle_cv{};
    bool stopping = false;
    mutable std::mutex wake_mutex{};
    std::atomic<bool> running{false};
    std::atomic<bool> stop_requested{false};
    std::atomic<bool> force_push_pending{false};
    std::atomic<uint16_t> bound_port{0};
    std::atomic<std::size_t> ws_client_count{0};
    std::string bound_ip{};
    std::string bound_ip_lower{};
    bool bound_is_ipv6 = false;
    bool auth_required = false;
    std::string effective_auth_token{};
    std::string csrf_secret{};
    std::string session_hmac_key{};
    std::atomic<uint64_t> session_epoch{1};
    std::atomic<bool> native_picker_active{false};
    std::optional<common::Error> crypto_init_error{};
    std::vector<ParsedOrigin> parsed_allowed_origins{};
    std::vector<std::string> allowed_origin_hosts{};
    LoginRateLimiter rate_limiter{};

    std::unique_ptr<stats::TelemetryStream> internal_stream{};
    stats::TelemetryStream* active_stream = nullptr;
    uint64_t sub_id = 0;

    SocketHandle listen_sock = kInvalidSocket;
#if defined(_WIN32)
    WsaSessionGuard wsa_guard{};
    SocketHandle wake_recv = kInvalidSocket;
    SocketHandle wake_send = kInvalidSocket;
#else
    int wake_pipe[2]{-1, -1};
#endif

    std::thread poll_thread{};
    std::vector<std::thread> workers{};

    std::mutex http_mutex{};
    std::condition_variable http_cv{};
    std::deque<PendingHttpConn> http_queue{};

    std::mutex ws_pending_mutex{};
    std::vector<PendingWsUpgrade> pending_ws_upgrades{};
    std::vector<PendingBroadcast> pending_broadcasts{};

    std::vector<std::unique_ptr<WsClient>> ws_clients{};

private:
    common::Result<void> create_wakeup_channel() {
#if defined(_WIN32)
        wake_recv = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (wake_recv == kInvalidSocket) {
            return common::Result<void>::err(
                last_socket_errno(), "failed to create UI wakeup recv socket");
        }
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = 0;
        ::inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
        if (::bind(wake_recv, reinterpret_cast<const sockaddr*>(&addr),
                   sizeof(addr)) != 0) {
            return common::Result<void>::err(
                last_socket_errno(), "failed to bind UI wakeup recv socket");
        }
        int namelen = sizeof(addr);
        if (::getsockname(wake_recv, reinterpret_cast<sockaddr*>(&addr),
                          &namelen) != 0) {
            return common::Result<void>::err(
                last_socket_errno(), "getsockname failed on UI wakeup socket");
        }
        (void)set_nonblocking(wake_recv);

        wake_send = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (wake_send == kInvalidSocket) {
            return common::Result<void>::err(
                last_socket_errno(), "failed to create UI wakeup send socket");
        }
        if (::connect(wake_send, reinterpret_cast<const sockaddr*>(&addr),
                      sizeof(addr)) != 0) {
            return common::Result<void>::err(
                last_socket_errno(), "failed to connect UI wakeup send socket");
        }
        (void)set_nonblocking(wake_send);
        return common::Result<void>::ok();
#else
#if defined(__linux__)
        if (::pipe2(wake_pipe, O_NONBLOCK | O_CLOEXEC) != 0) {
            return common::Result<void>::err(
                common::Error::from_errno(errno, "pipe2(ui wakeup)"));
        }
#else
        if (::pipe(wake_pipe) != 0) {
            return common::Result<void>::err(
                common::Error::from_errno(errno, "pipe(ui wakeup)"));
        }
        for (int i = 0; i < 2; ++i) {
            if (!set_cloexec(wake_pipe[i]) || !set_nonblocking(wake_pipe[i])) {
                return common::Result<void>::err(
                    common::Error::from_errno(errno, "fcntl(ui wakeup)"));
            }
        }
#endif
        return common::Result<void>::ok();
#endif
    }

    void signal_wakeup(bool for_stop = false) noexcept {
        std::lock_guard<std::mutex> wlock(wake_mutex);
        if (!for_stop && stop_requested.load(std::memory_order_acquire)) {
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

    void close_listen_and_wakeup() noexcept {
        close_socket(listen_sock);
        listen_sock = kInvalidSocket;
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

    void notify_telemetry_now() {
        if (active_stream != nullptr) {
            force_push_pending.store(true, std::memory_order_release);
            active_stream->notify_now();
        }
    }

    void on_telemetry_frame(const std::string& payload) {
        if (stop_requested.load(std::memory_order_acquire)) {
            return;
        }
        const bool is_forced =
            force_push_pending.exchange(false, std::memory_order_acq_rel);
        {
            std::lock_guard<std::mutex> lock(ws_pending_mutex);
            if (pending_broadcasts.size() > 16u) {
                pending_broadcasts.erase(pending_broadcasts.begin());
            }
            pending_broadcasts.push_back(PendingBroadcast{payload, is_forced});
        }
        signal_wakeup();
    }

    std::string current_snapshot_json() const {
        if (active_stream != nullptr) {
            std::string json = active_stream->latest_snapshot_json();
            if (!json.empty()) {
                return json;
            }
        }
        const auto snap = deps.stats->snapshot();
        return stats::dump_json(stats::to_json(snap));
    }

    std::optional<std::string> resolve_interface_key(
        std::string_view name) const {
        const auto snap = deps.stats->interface_snapshot(name);
        if (snap.has_value()) {
            if (deps.config_mgr->interface_policy(name).has_value()) {
                return std::string(name);
            }
            if (!snap->ifname.empty() &&
                deps.config_mgr->interface_policy(snap->ifname).has_value()) {
                return snap->ifname;
            }
            if (!snap->native_id.empty() &&
                deps.config_mgr->interface_policy(snap->native_id).has_value()) {
                return snap->native_id;
            }
            if (!snap->native_id.empty() &&
                platform::is_valid_native_id(snap->native_id)) {
                return snap->native_id;
            }
            if (!snap->ifname.empty()) {
                return snap->ifname;
            }
            if (!snap->native_id.empty()) {
                return snap->native_id;
            }
            return std::nullopt;
        }
        if (deps.config_mgr->interface_policy(name).has_value()) {
            return std::string(name);
        }
        return std::nullopt;
    }

    stats::JsonValue build_interface_json(
        std::string_view key,
        const config::InterfacePolicyConfig& fallback_policy) const {
        if (const auto updated_snap = deps.stats->interface_snapshot(key)) {
            return stats::to_json(*updated_snap);
        }
        return stats::to_json(
            synthesize_interface_from_policy(key, fallback_policy));
    }

    stats::JsonValue build_settings_json(const config::JumpUpConfig& cfg) const {
        auto j = stats::to_json(cfg.general);
        if (auto* obj = j.as_object()) {
            stats::JsonObject ui_obj;
            ui_obj.emplace("enable_tray", cfg.ui.enable_tray);
            ui_obj.emplace("auth_enabled", cfg.ui.auth_enabled);
            ui_obj.emplace("auth_required", auth_required);
            obj->emplace("ui", std::move(ui_obj));
        }
        return j;
    }

    std::string make_csrf_token(std::string_view scope) const {
        const auto mac = common::crypto::hmac_sha256(csrf_secret, scope);
        return common::crypto::to_hex_lower(mac.data(), mac.size());
    }

    std::string current_anon_csrf_token() const {
        return make_csrf_token(
            "anon:" +
            std::to_string(session_epoch.load(std::memory_order_acquire)));
    }

    std::string current_csrf_token_for_auth(const AuthContext& auth) const {
        if (auth.has_cookie_auth && !auth.session_payload.empty()) {
            return make_csrf_token("session:" + auth.session_payload);
        }
        return current_anon_csrf_token();
    }

    std::optional<std::string> create_session_cookie_value(
        std::string& out_session_payload) const {
        auto nonce_res = common::crypto::generate_random_hex_token(16u);
        if (!nonce_res) {
            return std::nullopt;
        }
        const int64_t now_sec =
            std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch())
                .count();
        const int64_t exp_sec = now_sec + 86400;
        const uint64_t epoch = session_epoch.load(std::memory_order_acquire);
        out_session_payload = std::to_string(epoch) + "_" +
                              std::to_string(exp_sec) + "_" +
                              nonce_res.value();
        const auto mac =
            common::crypto::hmac_sha256(session_hmac_key, out_session_payload);
        return out_session_payload + "." +
               common::crypto::to_hex_lower(mac.data(), mac.size());
    }

    bool verify_session_cookie(std::string_view cookie_val,
                               std::string& out_session_payload) const {
        const std::size_t dot = cookie_val.find('.');
        if (dot == std::string_view::npos || dot == 0u ||
            cookie_val.find('.', dot + 1u) != std::string_view::npos) {
            return false;
        }
        const std::string_view payload = cookie_val.substr(0u, dot);
        const std::string_view sig_hex = cookie_val.substr(dot + 1u);
        if (sig_hex.size() != 64u) {
            return false;
        }
        const auto mac = common::crypto::hmac_sha256(session_hmac_key, payload);
        const std::string expected_hex =
            common::crypto::to_hex_lower(mac.data(), mac.size());
        if (!common::crypto::constant_time_equals(sig_hex, expected_hex)) {
            return false;
        }

        const std::size_t u1 = payload.find('_');
        if (u1 == std::string_view::npos) {
            return false;
        }
        const std::size_t u2 = payload.find('_', u1 + 1u);
        if (u2 == std::string_view::npos ||
            payload.find('_', u2 + 1u) != std::string_view::npos) {
            return false;
        }
        const auto epoch_opt = parse_strict_u64(payload.substr(0u, u1));
        const auto exp_opt =
            parse_strict_u64(payload.substr(u1 + 1u, u2 - u1 - 1u));
        const std::string_view nonce = payload.substr(u2 + 1u);
        if (!epoch_opt.has_value() || !exp_opt.has_value() ||
            nonce.size() != 32u) {
            return false;
        }
        if (*epoch_opt != session_epoch.load(std::memory_order_acquire)) {
            return false;
        }
        const int64_t now_sec =
            std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch())
                .count();
        if (now_sec < 0 || static_cast<uint64_t>(now_sec) > *exp_opt) {
            return false;
        }
        if (*exp_opt - static_cast<uint64_t>(now_sec) > 86460ULL) {
            return false;
        }
        out_session_payload = std::string(payload);
        return true;
    }

    bool validate_host_header(const ParsedHttpHeaders& hdrs,
                              std::optional<ParsedAuthority>& parsed_out) const {
        if (hdrs.host_count != 1u || hdrs.host.empty()) {
            return false;
        }
        parsed_out = parse_authority(hdrs.host);
        if (!parsed_out.has_value()) {
            return false;
        }
        const std::string& h = parsed_out->host_lower;
        for (const auto& ah : allowed_origin_hosts) {
            if (h == ah) {
                return true;
            }
        }
        if (config::is_loopback_bind(options.bind)) {
            return is_loopback_host_lower(h) || h == bound_ip_lower;
        }
        if (is_wildcard_ip(bound_ip_lower)) {
            if (!parsed_allowed_origins.empty()) {
                return is_loopback_host_lower(h);
            }
            return true;
        }
        return h == bound_ip_lower || is_loopback_host_lower(h);
    }

    bool validate_origin_and_fetch_site(
        const ParsedHttpHeaders& hdrs,
        const std::optional<ParsedAuthority>& req_host) const {
        if (!hdrs.sec_fetch_site.empty()) {
            if (ascii_lower(trim_ascii(hdrs.sec_fetch_site)) == "cross-site") {
                return false;
            }
        }
        if (hdrs.origin.empty()) {
            return true;
        }
        const auto orig = parse_origin(hdrs.origin);
        if (!orig.has_value()) {
            return false;
        }
        for (const auto& ao : parsed_allowed_origins) {
            if (ao.scheme_lower == orig->scheme_lower &&
                ao.host_lower == orig->host_lower &&
                ao.effective_port() == orig->effective_port()) {
                return true;
            }
        }
        if (orig->scheme_lower != "http" ||
            !req_host.has_value() ||
            orig->host_lower != req_host->host_lower) {
            return false;
        }
        const uint16_t req_eff_port = req_host->port.value_or(80u);
        return orig->effective_port() == req_eff_port;
    }

    AuthContext evaluate_auth(const ParsedHttpHeaders& hdrs,
                              const sockaddr_storage& peer) const {
        AuthContext ctx{};
        ctx.is_loopback = is_loopback_peer(peer);
        ctx.peer_ip = remote_ip_string(peer);

        if (!effective_auth_token.empty()) {
            if (!hdrs.authorization.empty()) {
                if (const auto bearer = extract_bearer_token(hdrs.authorization);
                    bearer.has_value() &&
                    common::crypto::constant_time_equals(
                        *bearer, effective_auth_token)) {
                    ctx.has_explicit_token = true;
                    ctx.authenticated = true;
                }
            }
            if (!ctx.has_explicit_token && !hdrs.x_jumpup_token.empty() &&
                common::crypto::constant_time_equals(
                    hdrs.x_jumpup_token, effective_auth_token)) {
                ctx.has_explicit_token = true;
                ctx.authenticated = true;
            }
        }

        if (!ctx.has_explicit_token && ctx.is_loopback &&
            !options.local_ipc_token.empty() &&
            !hdrs.x_jumpup_local_token.empty() &&
            common::crypto::constant_time_equals(
                hdrs.x_jumpup_local_token, options.local_ipc_token)) {
            ctx.has_explicit_token = true;
            ctx.authenticated = true;
        }

        if (!hdrs.cookie.empty()) {
            if (const auto sess_val =
                    extract_cookie_value(hdrs.cookie, "jumpup_session");
                sess_val.has_value()) {
                if (verify_session_cookie(*sess_val, ctx.session_payload)) {
                    ctx.has_cookie_auth = true;
                    ctx.authenticated = true;
                }
            }
        }

        if (!auth_required) {
            ctx.authenticated = true;
        }
        return ctx;
    }

    static bool has_browser_ambient_headers(
        const ParsedHttpHeaders& hdrs) noexcept {
        return !hdrs.origin.empty() || !hdrs.referer.empty() ||
               !hdrs.cookie.empty() || hdrs.has_sec_fetch;
    }

    static bool is_mutating_method(std::string_view method) noexcept {
        return method == "POST" || method == "PUT" || method == "PATCH" ||
               method == "DELETE";
    }

    static bool is_disallowed_content_type(std::string_view media_type,
                                           std::string_view body) noexcept {
        if (media_type == "application/x-www-form-urlencoded" ||
            media_type == "multipart/form-data" ||
            media_type == "text/plain") {
            return true;
        }
        if (media_type.empty()) {
            return !trim_ascii(body).empty();
        }
        return media_type != "application/json";
    }

    HttpResponse handle_rest_request(
        std::string_view method,
        std::string_view raw_target,
        std::string_view body,
        const ParsedHttpHeaders& hdrs,
        const std::optional<ParsedAuthority>& req_host,
        const AuthContext& auth_ctx) {
        std::string_view raw_path = raw_target;
        std::string_view raw_query{};
        const std::size_t qpos = raw_target.find('?');
        if (qpos != std::string_view::npos) {
            raw_path = raw_target.substr(0, qpos);
            raw_query = raw_target.substr(qpos + 1u);
        }

        if (raw_path == "/" || raw_path == "/index.html") {
            if (method != "GET") {
                return HttpResponse::method_not_allowed("GET");
            }
            HttpResponse r{};
            r.status_code = 200;
            r.status_text = "OK";
            r.content_type = "text/html; charset=utf-8";
            r.body = std::string(dashboard_html());
            return r;
        }

        if (raw_path == "/favicon.ico") {
            if (method != "GET") {
                return HttpResponse::method_not_allowed("GET");
            }
            HttpResponse r{};
            r.status_code = 204;
            r.status_text = "No Content";
            r.omit_content_type = true;
            return r;
        }

        if (raw_path == "/favicon.svg") {
            if (method != "GET") {
                return HttpResponse::method_not_allowed("GET");
            }
            HttpResponse r{};
            r.status_code = 200;
            r.status_text = "OK";
            r.content_type = "image/svg+xml; charset=utf-8";
            r.body = std::string(favicon_svg());
            return r;
        }

        if (raw_path == "/manifest.webmanifest") {
            if (method != "GET") {
                return HttpResponse::method_not_allowed("GET");
            }
            HttpResponse r{};
            r.status_code = 200;
            r.status_text = "OK";
            r.content_type = "application/manifest+json; charset=utf-8";
            r.body = std::string(manifest_webmanifest());
            return r;
        }

        if (raw_path == "/icon-192.png" || raw_path == "/icon-512.png") {
            if (method != "GET") {
                return HttpResponse::method_not_allowed("GET");
            }
            HttpResponse r{};
            r.status_code = 200;
            r.status_text = "OK";
            r.content_type = "image/png";
            r.body = std::string(raw_path == "/icon-192.png" ? icon_192_png()
                                                             : icon_512_png());
            return r;
        }

        const auto segs_opt = split_and_decode_path(raw_path);
        if (!segs_opt.has_value()) {
            return HttpResponse::json_error(400, "Bad Request",
                                            "Malformed URL path");
        }
        const auto& segs = *segs_opt;

        if (segs.size() < 3u || segs[0] != "api" || segs[1] != "v1") {
            return HttpResponse::json_error(404, "Not Found", "Not found");
        }

        const std::string& resource = segs[2];
        const bool is_mutating = is_mutating_method(method);

        if (is_mutating) {
            if (!validate_origin_and_fetch_site(hdrs, req_host)) {
                return HttpResponse::json_error(
                    403, "Forbidden", "Origin check failed", {},
                    "invalid_origin");
            }
            const std::string media_type =
                extract_media_type(hdrs.content_type);
            if (is_disallowed_content_type(media_type, body)) {
                return HttpResponse::json_error(
                    415, "Unsupported Media Type",
                    "Unsupported Content-Type; use application/json", {},
                    "unsupported_media_type");
            }
        }

        const bool is_login_route =
            (segs.size() == 4u && resource == "auth" && segs[3] == "login" &&
             method == "POST");
        const bool is_public_api =
            (segs.size() == 4u && resource == "auth" &&
             ((segs[3] == "status" && method == "GET") || is_login_route));

        if (auth_required && !is_public_api && !auth_ctx.authenticated) {
            return HttpResponse::json_error(401, "Unauthorized",
                                            "Authentication required", {},
                                            "auth_required");
        }

        if (is_mutating && !is_login_route) {
            const bool csrf_required =
                auth_ctx.has_cookie_auth ||
                (has_browser_ambient_headers(hdrs) &&
                 !auth_ctx.has_explicit_token);
            if (csrf_required) {
                const std::string expected_csrf =
                    current_csrf_token_for_auth(auth_ctx);
                if (hdrs.x_csrf_token.empty() ||
                    !common::crypto::constant_time_equals(hdrs.x_csrf_token,
                                                          expected_csrf)) {
                    return HttpResponse::json_error(
                        403, "Forbidden", "CSRF verification failed", {},
                        "csrf_invalid");
                }
            }
        }

        // /api/v1/auth/...
        if (resource == "auth" && segs.size() == 4u) {
            const std::string& action = segs[3];
            if (action == "status") {
                if (method != "GET") {
                    return HttpResponse::method_not_allowed("GET");
                }
                stats::JsonObject obj;
                obj.emplace("auth_required", auth_required);
                obj.emplace("authenticated", auth_ctx.authenticated);
                obj.emplace("username", options.auth_username);
                obj.emplace("has_password", !options.auth_password_hash.empty());
                obj.emplace("has_token", !effective_auth_token.empty());
                obj.emplace("csrf_token", current_csrf_token_for_auth(auth_ctx));
                return HttpResponse::json(
                    200, "OK",
                    stats::dump_json(stats::JsonValue(std::move(obj))));
            }
            if (action == "login") {
                if (method != "POST") {
                    return HttpResponse::method_not_allowed("POST");
                }
                const auto now = std::chrono::steady_clock::now();
                uint64_t retry_after = 0;
                if (rate_limiter.is_blocked(auth_ctx.peer_ip, now,
                                            &retry_after)) {
                    return HttpResponse::json_error(
                        429, "Too Many Requests", "Rate limited",
                        {{"Retry-After", std::to_string(retry_after)}},
                        "rate_limited");
                }
                if (trim_ascii(body).empty()) {
                    return HttpResponse::json_error(
                        400, "Bad Request",
                        "Request body must be a JSON object");
                }
                auto parsed = stats::parse_json(body);
                if (!parsed || !parsed.value().is_object()) {
                    return HttpResponse::json_error(
                        400, "Bad Request", "Invalid JSON object for login");
                }
                const auto& obj = *parsed.value().as_object();

                bool credentials_ok = false;
                if (const auto it_tok = obj.find("token");
                    it_tok != obj.end()) {
                    const auto* tok_s = it_tok->second.as_string();
                    if (tok_s == nullptr) {
                        return HttpResponse::json_error(
                            400, "Bad Request", "'token' must be a string");
                    }
                    if (!effective_auth_token.empty() && !tok_s->empty() &&
                        common::crypto::constant_time_equals(
                            *tok_s, effective_auth_token)) {
                        credentials_ok = true;
                    }
                } else {
                    const auto it_user = obj.find("username");
                    const auto it_pass = obj.find("password");
                    if (it_user != obj.end() || it_pass != obj.end()) {
                        if (it_user == obj.end() || it_pass == obj.end() ||
                            it_user->second.as_string() == nullptr ||
                            it_pass->second.as_string() == nullptr) {
                            return HttpResponse::json_error(
                                400, "Bad Request",
                                "'username' and 'password' must be strings");
                        }
                        const auto& u = *it_user->second.as_string();
                        const auto& p = *it_pass->second.as_string();
                        if (!options.auth_password_hash.empty() &&
                            common::crypto::constant_time_equals(
                                u, options.auth_username) &&
                            common::crypto::verify_password(
                                p, options.auth_password_hash)) {
                            credentials_ok = true;
                        }
                    }
                }

                if (!credentials_ok) {
                    rate_limiter.record_failure(auth_ctx.peer_ip, now);
                    return HttpResponse::json_error(
                        401, "Unauthorized", "Invalid credentials", {},
                        "invalid_credentials");
                }

                rate_limiter.reset(auth_ctx.peer_ip);
                std::string sess_payload;
                const auto cookie_val =
                    create_session_cookie_value(sess_payload);
                if (!cookie_val.has_value()) {
                    return HttpResponse::json_error(
                        500, "Internal Server Error",
                        "Failed to issue session token");
                }
                const std::string session_csrf =
                    make_csrf_token("session:" + sess_payload);
                stats::JsonObject res_obj;
                res_obj.emplace("authenticated", true);
                res_obj.emplace("csrf_token", session_csrf);
                return HttpResponse::json(
                    200, "OK",
                    stats::dump_json(stats::JsonValue(std::move(res_obj))),
                    {{"Set-Cookie", "jumpup_session=" + *cookie_val +
                                        "; HttpOnly; SameSite=Strict; Path=/; "
                                        "Max-Age=86400"}});
            }
            if (action == "logout") {
                if (method != "POST") {
                    return HttpResponse::method_not_allowed("POST");
                }
                session_epoch.fetch_add(1u, std::memory_order_acq_rel);
                stats::JsonObject res_obj;
                res_obj.emplace("ok", true);
                res_obj.emplace("authenticated", false);
                return HttpResponse::json(
                    200, "OK",
                    stats::dump_json(stats::JsonValue(std::move(res_obj))),
                    {{"Set-Cookie",
                      "jumpup_session=; HttpOnly; SameSite=Strict; Path=/; "
                      "Max-Age=0"}});
            }
            return HttpResponse::json_error(404, "Not Found", "Not found");
        }

        // /api/v1/ws (non-upgrade requests land here)
        if (resource == "ws" && segs.size() == 3u) {
            if (method != "GET") {
                return HttpResponse::method_not_allowed("GET");
            }
            return HttpResponse::json_error(
                426, "Upgrade Required", "WebSocket upgrade required",
                {{"Upgrade", "websocket"}, {"Sec-WebSocket-Version", "13"}});
        }

        // /api/v1/status
        if (resource == "status" && segs.size() == 3u) {
            if (method != "GET") {
                return HttpResponse::method_not_allowed("GET");
            }
            const auto snap = deps.stats->snapshot();
            const auto cfg_snap = deps.config_mgr->snapshot();
            auto st_json = stats::to_json(snap.status, snap.sequence);
            if (auto* st_obj = st_json.as_object()) {
                st_obj->emplace("general", stats::to_json(cfg_snap.general));

                DiskStatusSnapshot disk{};
                if (deps.get_disk_status) {
                    disk = deps.get_disk_status();
                } else {
                    disk.status = "unknown";
                }
                stats::JsonObject disk_obj;
                disk_obj.emplace("path", disk.path);
                disk_obj.emplace("available_bytes", disk.available_bytes);
                disk_obj.emplace("total_bytes", disk.total_bytes);
                disk_obj.emplace("warn_threshold_bytes",
                                 disk.warn_threshold_bytes);
                disk_obj.emplace("status", disk.status.empty()
                                               ? std::string("unknown")
                                               : disk.status);
                disk_obj.emplace("error", disk.error);
                st_obj->emplace("disk", std::move(disk_obj));

                stats::JsonObject ui_obj;
                ui_obj.emplace("auth_required", auth_required);
                ui_obj.emplace("onboarding_completed",
                               cfg_snap.general.onboarding_completed);
                st_obj->emplace("ui", std::move(ui_obj));
            }
            return HttpResponse::json(200, "OK", stats::dump_json(st_json));
        }

        // /api/v1/interfaces...
        if (resource == "interfaces") {
            if (segs.size() == 3u) {
                if (method != "GET") {
                    return HttpResponse::method_not_allowed("GET");
                }
                const auto ifaces = deps.stats->interfaces_snapshot();
                stats::JsonArray arr;
                arr.reserve(ifaces.size());
                for (const auto& iface : ifaces) {
                    arr.push_back(stats::to_json(iface));
                }
                stats::JsonObject root;
                root.emplace("interfaces", std::move(arr));
                return HttpResponse::json(
                    200, "OK",
                    stats::dump_json(stats::JsonValue(std::move(root))));
            }
            if (segs.size() == 4u) {
                if (method != "GET") {
                    return HttpResponse::method_not_allowed("GET");
                }
                const auto iface = deps.stats->interface_snapshot(segs[3]);
                if (!iface.has_value()) {
                    return HttpResponse::json_error(404, "Not Found",
                                                    "Interface not found");
                }
                return HttpResponse::json(
                    200, "OK", stats::dump_json(stats::to_json(*iface)));
            }
            if (segs.size() == 5u) {
                const std::string& iface_name = segs[3];
                const std::string& action = segs[4];
                if (action == "enable" || action == "disable") {
                    if (method != "POST") {
                        return HttpResponse::method_not_allowed("POST");
                    }
                    const auto key_opt = resolve_interface_key(iface_name);
                    if (!key_opt.has_value()) {
                        return HttpResponse::json_error(404, "Not Found",
                                                        "Interface not found");
                    }
                    config::InterfacePolicyPatch patch{};
                    patch.enabled = (action == "enable");
                    const auto upd = deps.config_mgr->update_interface_policy(
                        *key_opt, patch);
                    if (!upd) {
                        return HttpResponse::json_error(400, "Bad Request",
                                                        upd.error().message);
                    }
                    if (deps.on_policy_changed) {
                        deps.on_policy_changed();
                    }
                    deps.stats->tick();
                    notify_telemetry_now();
                    return HttpResponse::json(
                        200, "OK",
                        stats::dump_json(
                            build_interface_json(*key_opt, upd.value())));
                }
                if (action == "config") {
                    if (method != "POST") {
                        return HttpResponse::method_not_allowed("POST");
                    }
                    const auto key_opt = resolve_interface_key(iface_name);
                    if (!key_opt.has_value()) {
                        return HttpResponse::json_error(404, "Not Found",
                                                        "Interface not found");
                    }
                    if (trim_ascii(body).empty()) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "Request body must be a JSON object");
                    }
                    auto parsed = stats::parse_json(body);
                    if (!parsed || !parsed.value().is_object()) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "Invalid JSON object for interface config");
                    }
                    const auto& obj = *parsed.value().as_object();
                    config::InterfacePolicyPatch patch{};

                    if (const auto it = obj.find("enabled"); it != obj.end()) {
                        const auto b = it->second.as_bool();
                        if (!b.has_value()) {
                            return HttpResponse::json_error(
                                400, "Bad Request",
                                "'enabled' must be a boolean");
                        }
                        patch.enabled = *b;
                    }

                    std::optional<bool> metered_val;
                    std::optional<bool> is_metered_val;
                    if (const auto it = obj.find("metered"); it != obj.end()) {
                        const auto b = it->second.as_bool();
                        if (!b.has_value()) {
                            return HttpResponse::json_error(
                                400, "Bad Request",
                                "'metered' must be a boolean");
                        }
                        metered_val = *b;
                    }
                    if (const auto it = obj.find("is_metered");
                        it != obj.end()) {
                        const auto b = it->second.as_bool();
                        if (!b.has_value()) {
                            return HttpResponse::json_error(
                                400, "Bad Request",
                                "'is_metered' must be a boolean");
                        }
                        is_metered_val = *b;
                    }
                    if (metered_val.has_value() && is_metered_val.has_value() &&
                        *metered_val != *is_metered_val) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "Conflicting 'metered' and 'is_metered' values");
                    }
                    if (metered_val.has_value()) {
                        patch.is_metered = *metered_val;
                    } else if (is_metered_val.has_value()) {
                        patch.is_metered = *is_metered_val;
                    }

                    std::optional<uint64_t> limit_from_mb;
                    std::optional<uint64_t> limit_from_bytes;
                    if (const auto it = obj.find("metered_cap_mb");
                        it != obj.end()) {
                        const auto mb = extract_json_u64(it->second);
                        if (!mb.has_value() ||
                            *mb > std::numeric_limits<uint64_t>::max() /
                                      1048576ULL) {
                            return HttpResponse::json_error(
                                400, "Bad Request",
                                "'metered_cap_mb' must be a non-negative integer within uint64 byte bounds");
                        }
                        limit_from_mb = (*mb) * 1048576ULL;
                    }
                    if (const auto it = obj.find("metered_limit_bytes");
                        it != obj.end()) {
                        const auto bytes = extract_json_u64(it->second);
                        if (!bytes.has_value()) {
                            return HttpResponse::json_error(
                                400, "Bad Request",
                                "'metered_limit_bytes' must be a non-negative integer");
                        }
                        limit_from_bytes = *bytes;
                    }
                    if (limit_from_mb.has_value() &&
                        limit_from_bytes.has_value() &&
                        *limit_from_mb != *limit_from_bytes) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "Conflicting 'metered_cap_mb' and 'metered_limit_bytes' values");
                    }
                    if (limit_from_bytes.has_value()) {
                        patch.metered_limit_bytes = *limit_from_bytes;
                    } else if (limit_from_mb.has_value()) {
                        patch.metered_limit_bytes = *limit_from_mb;
                    }

                    if (const auto it = obj.find("cost_weight");
                        it != obj.end()) {
                        const auto d = extract_json_double(it->second);
                        if (!d.has_value() || *d < 1.0) {
                            return HttpResponse::json_error(
                                400, "Bad Request",
                                "'cost_weight' must be a finite number >= 1.0");
                        }
                        patch.cost_weight = *d;
                    }
                    if (const auto it = obj.find("max_peers");
                        it != obj.end()) {
                        const auto u = extract_json_u32(it->second);
                        if (!u.has_value()) {
                            return HttpResponse::json_error(
                                400, "Bad Request",
                                "'max_peers' must be an integer in [0, UINT32_MAX]");
                        }
                        patch.max_peers = *u;
                    }
                    if (const auto it = obj.find("target_peers");
                        it != obj.end()) {
                        const auto u = extract_json_u32(it->second);
                        if (!u.has_value()) {
                            return HttpResponse::json_error(
                                400, "Bad Request",
                                "'target_peers' must be an integer in [0, UINT32_MAX]");
                        }
                        patch.target_peers = *u;
                    }
                    if (const auto it = obj.find("outbound_only");
                        it != obj.end()) {
                        const auto b = it->second.as_bool();
                        if (!b.has_value()) {
                            return HttpResponse::json_error(
                                400, "Bad Request",
                                "'outbound_only' must be a boolean");
                        }
                        patch.outbound_only = *b;
                    }
                    if (const auto it = obj.find("fwmark"); it != obj.end()) {
                        if (it->second.is_null()) {
                            patch.fwmark = 0u;
                        } else {
                            const auto u = extract_json_u32(it->second);
                            if (!u.has_value()) {
                                return HttpResponse::json_error(
                                    400, "Bad Request",
                                    "'fwmark' must be an integer in [0, UINT32_MAX]");
                            }
                            patch.fwmark = *u;
                        }
                    }
                    if (const auto it = obj.find("table_id");
                        it != obj.end()) {
                        if (it->second.is_null()) {
                            patch.table_id = 0u;
                        } else {
                            const auto u = extract_json_u32(it->second);
                            if (!u.has_value()) {
                                return HttpResponse::json_error(
                                    400, "Bad Request",
                                    "'table_id' must be an integer in [0, UINT32_MAX]");
                            }
                            patch.table_id = *u;
                        }
                    }

                    const auto upd = deps.config_mgr->update_interface_policy(
                        *key_opt, patch);
                    if (!upd) {
                        return HttpResponse::json_error(400, "Bad Request",
                                                        upd.error().message);
                    }
                    if (deps.on_policy_changed) {
                        deps.on_policy_changed();
                    }
                    deps.stats->tick();
                    notify_telemetry_now();
                    return HttpResponse::json(
                        200, "OK",
                        stats::dump_json(
                            build_interface_json(*key_opt, upd.value())));
                }
            }
            return HttpResponse::json_error(404, "Not Found", "Not found");
        }

        // /api/v1/torrents...
        if (resource == "torrents") {
            if (segs.size() == 3u) {
                if (method == "GET") {
                    const auto tors = deps.stats->torrents_snapshot();
                    stats::JsonArray arr;
                    arr.reserve(tors.size());
                    for (const auto& t : tors) {
                        arr.push_back(stats::to_json(t));
                    }
                    stats::JsonObject root;
                    root.emplace("torrents", std::move(arr));
                    return HttpResponse::json(
                        200, "OK",
                        stats::dump_json(stats::JsonValue(std::move(root))));
                }
                if (method == "POST") {
                    if (trim_ascii(body).empty()) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "Request body must be a JSON object");
                    }
                    auto parsed = stats::parse_json(body);
                    if (!parsed || !parsed.value().is_object()) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "Invalid JSON object for torrent add");
                    }
                    const auto& obj = *parsed.value().as_object();

                    std::string b64;
                    if (const auto it = obj.find("torrent_base64");
                        it != obj.end()) {
                        const auto* s = it->second.as_string();
                        if (s == nullptr) {
                            return HttpResponse::json_error(
                                400, "Bad Request",
                                "'torrent_base64' must be a string");
                        }
                        b64 = *s;
                    }

                    std::string magnet;
                    bool has_magnet_key = false;
                    if (const auto it = obj.find("magnet"); it != obj.end()) {
                        const auto* s = it->second.as_string();
                        if (s == nullptr) {
                            return HttpResponse::json_error(
                                400, "Bad Request",
                                "'magnet' must be a string");
                        }
                        magnet = *s;
                        has_magnet_key = true;
                    }
                    if (const auto it = obj.find("magnet_uri");
                        it != obj.end()) {
                        const auto* s = it->second.as_string();
                        if (s == nullptr) {
                            return HttpResponse::json_error(
                                400, "Bad Request",
                                "'magnet_uri' must be a string");
                        }
                        if (has_magnet_key && !magnet.empty() && !s->empty() &&
                            magnet != *s) {
                            return HttpResponse::json_error(
                                400, "Bad Request",
                                "Conflicting 'magnet' and 'magnet_uri'");
                        }
                        if (magnet.empty()) {
                            magnet = *s;
                        }
                    }

                    std::string save_dir;
                    if (const auto it = obj.find("save_dir");
                        it != obj.end()) {
                        const auto* s = it->second.as_string();
                        if (s == nullptr) {
                            return HttpResponse::json_error(
                                400, "Bad Request",
                                "'save_dir' must be a string");
                        }
                        if (!s->empty()) {
                            if (auto err_resp = validate_and_prepare_save_dir(
                                    *s, false, save_dir);
                                err_resp.has_value()) {
                                return *err_resp;
                            }
                        }
                    }

                    const bool has_b64 = !b64.empty();
                    const bool has_mag = !magnet.empty();
                    if (has_b64 == has_mag) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "Provide exactly one of 'torrent_base64' or 'magnet'");
                    }

                    if (deps.torrent_ctrl == nullptr) {
                        return HttpResponse::json_error(
                            503, "Service Unavailable",
                            "Torrent engine control unavailable");
                    }

                    common::Result<UiTorrentAddResult> add_res =
                        has_b64
                            ? deps.torrent_ctrl->add_torrent_base64(b64,
                                                                    save_dir)
                            : deps.torrent_ctrl->add_magnet(magnet, save_dir);
                    if (!add_res) {
                        const int eno = add_res.error().err_no;
                        if (eno == ENOSPC
#ifdef EDQUOT
                            || eno == EDQUOT
#endif
                        ) {
                            return HttpResponse::friendly_errno_error(
                                507, "Insufficient Storage", eno,
                                add_res.error().message, "disk_full");
                        }
                        if (eno == EACCES || eno == EPERM || eno == EROFS) {
                            return HttpResponse::friendly_errno_error(
                                403, "Forbidden", eno,
                                add_res.error().message);
                        }
                        if (eno == EINVAL) {
                            return HttpResponse::json_error(
                                400, "Bad Request", add_res.error().message, {},
                                "invalid_torrent");
                        }
                        if (eno == ENOENT) {
                            return HttpResponse::friendly_errno_error(
                                404, "Not Found", ENOENT,
                                add_res.error().message);
                        }
                        return HttpResponse::friendly_errno_error(
                            500, "Internal Server Error", eno,
                            add_res.error().message);
                    }

                    deps.stats->tick();
                    notify_telemetry_now();

                    const auto& ar = add_res.value();
                    stats::JsonObject res_obj;
                    res_obj.emplace("id", ar.id);
                    res_obj.emplace("infohash", ar.infohash);
                    res_obj.emplace("name", ar.name);
                    res_obj.emplace("save_dir", ar.save_dir);
                    res_obj.emplace("already_existed", ar.already_existed);
                    return HttpResponse::json(
                        200, "OK",
                        stats::dump_json(stats::JsonValue(std::move(res_obj))));
                }
                return HttpResponse::method_not_allowed("GET, POST");
            }
            if (segs.size() == 4u && segs[3] == "bulk") {
                if (method != "POST") {
                    return HttpResponse::method_not_allowed("POST");
                }
                if (trim_ascii(body).empty()) {
                    return HttpResponse::json_error(
                        400, "Bad Request",
                        "Request body must be a JSON object");
                }
                auto parsed = stats::parse_json(body);
                if (!parsed || !parsed.value().is_object()) {
                    return HttpResponse::json_error(
                        400, "Bad Request",
                        "Invalid JSON object for bulk torrent operation");
                }
                const auto& obj = *parsed.value().as_object();

                std::string action;
                if (const auto it = obj.find("action"); it != obj.end()) {
                    const auto* s = it->second.as_string();
                    if (s == nullptr) {
                        return HttpResponse::json_error(
                            400, "Bad Request", "'action' must be a string");
                    }
                    action = *s;
                }
                if (action != "pause" && action != "resume" &&
                    action != "remove") {
                    return HttpResponse::json_error(
                        400, "Bad Request",
                        "'action' must be 'pause', 'resume', or 'remove'");
                }

                bool apply_all = false;
                if (const auto it = obj.find("all"); it != obj.end()) {
                    const auto b = it->second.as_bool();
                    if (!b.has_value()) {
                        return HttpResponse::json_error(
                            400, "Bad Request", "'all' must be a boolean");
                    }
                    apply_all = *b;
                }

                bool delete_files = false;
                if (const auto it = obj.find("delete_files");
                    it != obj.end()) {
                    const auto b = it->second.as_bool();
                    if (!b.has_value()) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'delete_files' must be a boolean");
                    }
                    delete_files = *b;
                }

                std::vector<std::string> ids;
                bool has_ids = false;
                if (const auto it = obj.find("ids"); it != obj.end()) {
                    has_ids = true;
                    const auto* arr = it->second.as_array();
                    if (arr == nullptr) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'ids' must be an array of strings");
                    }
                    ids.reserve(arr->size());
                    for (const auto& elem : *arr) {
                        const auto* s = elem.as_string();
                        if (s == nullptr || s->empty()) {
                            return HttpResponse::json_error(
                                400, "Bad Request",
                                "'ids' elements must be non-empty strings");
                        }
                        ids.push_back(*s);
                    }
                }

                if (!apply_all && !has_ids) {
                    return HttpResponse::json_error(
                        400, "Bad Request",
                        "Provide 'ids' array or 'all': true");
                }

                if (deps.torrent_ctrl == nullptr) {
                    return HttpResponse::json_error(
                        503, "Service Unavailable",
                        "Torrent engine control unavailable");
                }

                if (apply_all) {
                    ids.clear();
                    const auto all_torrents = deps.stats->torrents_snapshot();
                    ids.reserve(all_torrents.size());
                    for (const auto& t : all_torrents) {
                        if (!t.id.empty()) {
                            ids.push_back(t.id);
                        } else if (!t.infohash.empty()) {
                            ids.push_back(t.infohash);
                        }
                    }
                }

                uint64_t affected = 0;
                stats::JsonArray errors;
                for (const auto& tid : ids) {
                    common::Result<void> op_res = common::Result<void>::ok();
                    if (action == "pause") {
                        op_res = deps.torrent_ctrl->pause_torrent(tid);
                    } else if (action == "resume") {
                        op_res = deps.torrent_ctrl->resume_torrent(tid);
                    } else {
                        op_res =
                            deps.torrent_ctrl->remove_torrent(tid, delete_files);
                    }
                    if (op_res) {
                        ++affected;
                    } else {
                        const diag::FriendlyError fe = diag::translate_error(
                            op_res.error().err_no, op_res.error().message,
                            "torrent");
                        stats::JsonObject err_obj;
                        err_obj.emplace("id", tid);
                        err_obj.emplace("error", fe.summary);
                        err_obj.emplace("error_code", fe.code);
                        err_obj.emplace("error_hint", fe.hint);
                        errors.emplace_back(std::move(err_obj));
                    }
                }

                if (affected > 0u) {
                    deps.stats->tick();
                    notify_telemetry_now();
                }

                stats::JsonObject res_obj;
                res_obj.emplace("ok", errors.empty());
                res_obj.emplace("affected", affected);
                res_obj.emplace("errors", std::move(errors));
                return HttpResponse::json(
                    200, "OK",
                    stats::dump_json(stats::JsonValue(std::move(res_obj))));
            }
            if (segs.size() == 4u) {
                if (method != "GET") {
                    return HttpResponse::method_not_allowed("GET");
                }
                const auto t = deps.stats->torrent_snapshot(segs[3]);
                if (!t.has_value()) {
                    return HttpResponse::json_error(404, "Not Found",
                                                    "Torrent not found");
                }
                return HttpResponse::json(
                    200, "OK", stats::dump_json(stats::to_json(*t)));
            }
            if (segs.size() == 5u) {
                const std::string& tid = segs[3];
                const std::string& action = segs[4];
                if (action == "details") {
                    if (method != "GET") {
                        return HttpResponse::method_not_allowed("GET");
                    }
                    const auto det = deps.stats->torrent_details(tid);
                    if (!det.has_value()) {
                        return HttpResponse::json_error(404, "Not Found",
                                                        "Torrent not found");
                    }
                    return HttpResponse::json(
                        200, "OK", stats::dump_json(stats::to_json(*det)));
                }
                if (action == "files") {
                    if (method != "POST") {
                        return HttpResponse::method_not_allowed("POST");
                    }
                    if (trim_ascii(body).empty()) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "Request body must be a JSON object");
                    }
                    auto parsed = stats::parse_json(body);
                    if (!parsed || !parsed.value().is_object()) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "Invalid JSON object for torrent file priority");
                    }
                    const auto& obj = *parsed.value().as_object();

                    struct FilePrioReq {
                        int32_t index = 0;
                        int32_t priority = 1;
                    };
                    std::vector<FilePrioReq> updates;
                    auto parse_item = [](const stats::JsonObject& item)
                        -> std::optional<FilePrioReq> {
                        const auto it_idx = item.find("index");
                        const auto it_prio = item.find("priority");
                        if (it_idx == item.end() || it_prio == item.end()) {
                            return std::nullopt;
                        }
                        const auto idx = extract_json_i32(it_idx->second);
                        const auto prio = extract_json_i32(it_prio->second);
                        if (!idx.has_value() || *idx < 0 || !prio.has_value() ||
                            *prio < 0 || *prio > 7) {
                            return std::nullopt;
                        }
                        return FilePrioReq{*idx, *prio};
                    };

                    if (const auto it = obj.find("priorities");
                        it != obj.end()) {
                        const auto* arr = it->second.as_array();
                        if (arr == nullptr || arr->empty()) {
                            return HttpResponse::json_error(
                                400, "Bad Request",
                                "'priorities' must be a non-empty array");
                        }
                        updates.reserve(arr->size());
                        for (const auto& elem : *arr) {
                            const auto* item_obj = elem.as_object();
                            if (item_obj == nullptr) {
                                return HttpResponse::json_error(
                                    400, "Bad Request",
                                    "Each 'priorities' entry must be an object");
                            }
                            const auto parsed_item = parse_item(*item_obj);
                            if (!parsed_item.has_value()) {
                                return HttpResponse::json_error(
                                    400, "Bad Request",
                                    "Invalid 'index' (>=0) or 'priority' (0..7)");
                            }
                            updates.push_back(*parsed_item);
                        }
                    } else {
                        const auto parsed_item = parse_item(obj);
                        if (!parsed_item.has_value()) {
                            return HttpResponse::json_error(
                                400, "Bad Request",
                                "Provide 'priorities' array or valid 'index' (>=0) and 'priority' (0..7)");
                        }
                        updates.push_back(*parsed_item);
                    }

                    if (deps.torrent_ctrl == nullptr) {
                        return HttpResponse::json_error(
                            503, "Service Unavailable",
                            "Torrent engine control unavailable");
                    }

                    for (const auto& u : updates) {
                        const auto op_res =
                            deps.torrent_ctrl->set_file_priority(tid, u.index,
                                                                 u.priority);
                        if (!op_res) {
                            const int eno = op_res.error().err_no;
                            if (eno == ENOENT) {
                                return HttpResponse::friendly_errno_error(
                                    404, "Not Found", eno,
                                    op_res.error().message, "torrent");
                            }
                            if (eno == EINVAL) {
                                return HttpResponse::friendly_errno_error(
                                    400, "Bad Request", eno,
                                    op_res.error().message, "torrent");
                            }
                            if (eno == ENOTSUP) {
                                return HttpResponse::friendly_errno_error(
                                    501, "Not Implemented", eno,
                                    op_res.error().message, "torrent");
                            }
                            return HttpResponse::friendly_errno_error(
                                500, "Internal Server Error", eno,
                                op_res.error().message, "torrent");
                        }
                    }

                    deps.stats->tick();
                    notify_telemetry_now();

                    stats::JsonObject ok_obj;
                    ok_obj.emplace("ok", true);
                    ok_obj.emplace("id", tid);
                    ok_obj.emplace("updated",
                                   static_cast<uint64_t>(updates.size()));
                    return HttpResponse::json(
                        200, "OK",
                        stats::dump_json(stats::JsonValue(std::move(ok_obj))));
                }
                if (action != "pause" && action != "resume" &&
                    action != "remove") {
                    return HttpResponse::json_error(404, "Not Found",
                                                    "Not found");
                }
                if (method != "POST") {
                    return HttpResponse::method_not_allowed("POST");
                }

                bool delete_files = false;
                if (action == "remove" && !trim_ascii(body).empty()) {
                    auto parsed = stats::parse_json(body);
                    if (!parsed || !parsed.value().is_object()) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "Invalid JSON object for torrent remove");
                    }
                    const auto& obj = *parsed.value().as_object();
                    if (const auto it = obj.find("delete_files");
                        it != obj.end()) {
                        const auto b = it->second.as_bool();
                        if (!b.has_value()) {
                            return HttpResponse::json_error(
                                400, "Bad Request",
                                "'delete_files' must be a boolean");
                        }
                        delete_files = *b;
                    }
                }

                if (deps.torrent_ctrl == nullptr) {
                    return HttpResponse::json_error(
                        503, "Service Unavailable",
                        "Torrent engine control unavailable");
                }

                common::Result<void> op_res = common::Result<void>::ok();
                if (action == "pause") {
                    op_res = deps.torrent_ctrl->pause_torrent(tid);
                } else if (action == "resume") {
                    op_res = deps.torrent_ctrl->resume_torrent(tid);
                } else {
                    op_res =
                        deps.torrent_ctrl->remove_torrent(tid, delete_files);
                }

                if (!op_res) {
                    const int eno = op_res.error().err_no;
                    if (eno == ENOENT) {
                        return HttpResponse::friendly_errno_error(
                            404, "Not Found", eno, op_res.error().message,
                            "torrent");
                    }
                    if (eno == EINVAL) {
                        return HttpResponse::friendly_errno_error(
                            400, "Bad Request", eno, op_res.error().message,
                            "torrent");
                    }
                    if (eno == ENOTSUP) {
                        return HttpResponse::friendly_errno_error(
                            501, "Not Implemented", eno, op_res.error().message,
                            "torrent");
                    }
                    return HttpResponse::friendly_errno_error(
                        500, "Internal Server Error", eno,
                        op_res.error().message, "torrent");
                }

                deps.stats->tick();
                notify_telemetry_now();

                stats::JsonObject ok_obj;
                ok_obj.emplace("ok", true);
                ok_obj.emplace("id", tid);
                return HttpResponse::json(
                    200, "OK",
                    stats::dump_json(stats::JsonValue(std::move(ok_obj))));
            }
            return HttpResponse::json_error(404, "Not Found", "Not found");
        }

        // /api/v1/alerts
        if (resource == "alerts" && segs.size() == 3u) {
            if (method != "GET") {
                return HttpResponse::method_not_allowed("GET");
            }
            auto qparams = parse_query_params(raw_query);
            if (!qparams.has_value()) {
                return HttpResponse::json_error(400, "Bad Request",
                                                "Malformed query string");
            }
            std::optional<std::size_t> limit;
            std::optional<uint64_t> after_id;
            if (const auto it = qparams->find("limit"); it != qparams->end()) {
                const auto v = parse_strict_u64(it->second);
                if (!v.has_value()) {
                    return HttpResponse::json_error(
                        400, "Bad Request",
                        "Query parameter 'limit' must be a non-negative integer");
                }
                limit = static_cast<std::size_t>(
                    std::min<uint64_t>(*v, std::numeric_limits<std::size_t>::max()));
            }
            if (const auto it = qparams->find("after_id");
                it != qparams->end()) {
                const auto v = parse_strict_u64(it->second);
                if (!v.has_value()) {
                    return HttpResponse::json_error(
                        400, "Bad Request",
                        "Query parameter 'after_id' must be a non-negative integer");
                }
                after_id = *v;
            }

            std::vector<diag::AlertEntry> alerts;
            if (after_id.has_value()) {
                auto all = deps.stats->alerts_snapshot(0);
                for (auto& a : all) {
                    if (a.id > *after_id) {
                        alerts.push_back(std::move(a));
                    }
                }
                if (limit.has_value() && *limit > 0u &&
                    alerts.size() > *limit) {
                    alerts.resize(*limit);
                }
            } else {
                alerts = deps.stats->alerts_snapshot(limit.value_or(0u));
            }

            stats::JsonArray arr;
            arr.reserve(alerts.size());
            for (const auto& a : alerts) {
                arr.push_back(stats::to_json(a));
            }
            stats::JsonObject root;
            root.emplace("alerts", std::move(arr));
            return HttpResponse::json(
                200, "OK", stats::dump_json(stats::JsonValue(std::move(root))));
        }

        // /api/v1/diagnostics
        if (resource == "diagnostics" && segs.size() == 3u) {
            if (method != "GET") {
                return HttpResponse::method_not_allowed("GET");
            }
            const auto diag_snap = deps.stats->diagnostics_snapshot();
            return HttpResponse::json(
                200, "OK", stats::dump_json(stats::to_json(diag_snap)));
        }

        // /api/v1/mptcp
        if (resource == "mptcp" && segs.size() == 3u) {
            if (method == "GET") {
                return HttpResponse::json(
                    200, "OK",
                    stats::dump_json(
                        stats::to_json(deps.stats->mptcp_snapshot())));
            }
            if (method == "POST") {
                if (trim_ascii(body).empty()) {
                    return HttpResponse::json_error(
                        400, "Bad Request",
                        "Request body must be a JSON object");
                }
                auto parsed = stats::parse_json(body);
                if (!parsed || !parsed.value().is_object()) {
                    return HttpResponse::json_error(
                        400, "Bad Request",
                        "Invalid JSON object for MPTCP config");
                }
                const auto& obj = *parsed.value().as_object();
                config::MptcpPolicyPatch patch{};

                if (const auto it = obj.find("enabled"); it != obj.end()) {
                    const auto b = it->second.as_bool();
                    if (!b.has_value()) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'enabled' must be a boolean");
                    }
                    patch.enabled = *b;
                }
                if (const auto it = obj.find("vps_host"); it != obj.end()) {
                    const auto* s = it->second.as_string();
                    if (s == nullptr) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'vps_host' must be a string");
                    }
                    patch.vps_host = *s;
                }
                if (const auto it = obj.find("vps_port"); it != obj.end()) {
                    const auto p = extract_json_u16(it->second);
                    if (!p.has_value()) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'vps_port' must be an integer in [0, 65535]");
                    }
                    patch.vps_port = *p;
                }
                if (const auto it = obj.find("path_manager");
                    it != obj.end()) {
                    const auto* s = it->second.as_string();
                    if (s == nullptr) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'path_manager' must be a string");
                    }
                    patch.path_manager = *s;
                }
                if (const auto it = obj.find("fwmark"); it != obj.end()) {
                    const auto u = extract_json_u32(it->second);
                    if (!u.has_value() || *u == 0u) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'fwmark' must be a positive uint32 integer");
                    }
                    patch.fwmark = *u;
                }

                const auto upd = deps.config_mgr->update_mptcp_config(patch);
                if (!upd) {
                    return HttpResponse::json_error(400, "Bad Request",
                                                    upd.error().message);
                }
                if (deps.on_mptcp_changed) {
                    deps.on_mptcp_changed(upd.value());
                }
                deps.stats->tick();
                notify_telemetry_now();
                return HttpResponse::json(
                    200, "OK",
                    stats::dump_json(
                        stats::to_json(deps.stats->mptcp_snapshot())));
            }
            return HttpResponse::method_not_allowed("GET, POST");
        }

        // /api/v1/settings
        if (resource == "settings" && segs.size() == 3u) {
            if (method == "GET") {
                return HttpResponse::json(
                    200, "OK",
                    stats::dump_json(
                        build_settings_json(deps.config_mgr->snapshot())));
            }
            if (method == "POST" || method == "PATCH") {
                if (trim_ascii(body).empty()) {
                    return HttpResponse::json_error(
                        400, "Bad Request",
                        "Request body must be a JSON object");
                }
                auto parsed = stats::parse_json(body);
                if (!parsed || !parsed.value().is_object()) {
                    return HttpResponse::json_error(
                        400, "Bad Request",
                        "Invalid JSON object for general settings");
                }
                const auto& obj = *parsed.value().as_object();
                config::GeneralPolicyPatch patch{};
                config::UiPolicyPatch ui_patch{};
                bool has_general_patch = false;
                bool has_ui_patch = false;

                if (const auto it = obj.find("save_dir"); it != obj.end()) {
                    const auto* s = it->second.as_string();
                    if (s == nullptr) {
                        return HttpResponse::json_error(
                            400, "Bad Request", "'save_dir' must be a string");
                    }
                    std::string normalized_dir;
                    if (auto err_resp = validate_and_prepare_save_dir(
                            *s, true, normalized_dir);
                        err_resp.has_value()) {
                        return *err_resp;
                    }
                    patch.save_dir = std::move(normalized_dir);
                    has_general_patch = true;
                }
                if (const auto it = obj.find("log_level"); it != obj.end()) {
                    const auto* s = it->second.as_string();
                    if (s == nullptr) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'log_level' must be a string");
                    }
                    patch.log_level = *s;
                    has_general_patch = true;
                }
                if (const auto it = obj.find("log_dir"); it != obj.end()) {
                    const auto* s = it->second.as_string();
                    if (s == nullptr) {
                        return HttpResponse::json_error(
                            400, "Bad Request", "'log_dir' must be a string");
                    }
                    patch.log_dir = *s;
                    has_general_patch = true;
                }
                if (const auto it = obj.find("listen_port");
                    it != obj.end()) {
                    const auto p = extract_json_u16(it->second);
                    if (!p.has_value()) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'listen_port' must be an integer in [0, 65535]");
                    }
                    patch.listen_port = *p;
                    has_general_patch = true;
                }
                if (const auto it = obj.find("enable_tcp"); it != obj.end()) {
                    const auto b = it->second.as_bool();
                    if (!b.has_value()) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'enable_tcp' must be a boolean");
                    }
                    patch.enable_tcp = *b;
                    has_general_patch = true;
                }
                if (const auto it = obj.find("enable_utp"); it != obj.end()) {
                    const auto b = it->second.as_bool();
                    if (!b.has_value()) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'enable_utp' must be a boolean");
                    }
                    patch.enable_utp = *b;
                    has_general_patch = true;
                }
                if (const auto it = obj.find("enable_dht"); it != obj.end()) {
                    const auto b = it->second.as_bool();
                    if (!b.has_value()) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'enable_dht' must be a boolean");
                    }
                    patch.enable_dht = *b;
                    has_general_patch = true;
                }
                if (const auto it = obj.find("strict_unmarked");
                    it != obj.end()) {
                    const auto b = it->second.as_bool();
                    if (!b.has_value()) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'strict_unmarked' must be a boolean");
                    }
                    patch.strict_unmarked = *b;
                    has_general_patch = true;
                }
                if (const auto it = obj.find("block_dns_leaks");
                    it != obj.end()) {
                    const auto b = it->second.as_bool();
                    if (!b.has_value()) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'block_dns_leaks' must be a boolean");
                    }
                    patch.block_dns_leaks = *b;
                    has_general_patch = true;
                }
                if (const auto it = obj.find("max_download_rate_bps");
                    it != obj.end()) {
                    const auto v = extract_json_i64(it->second);
                    if (!v.has_value() || *v < 0) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'max_download_rate_bps' must be a non-negative integer");
                    }
                    patch.max_download_rate_bps = *v;
                    has_general_patch = true;
                }
                if (const auto it = obj.find("max_upload_rate_bps");
                    it != obj.end()) {
                    const auto v = extract_json_i64(it->second);
                    if (!v.has_value() || *v < 0) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'max_upload_rate_bps' must be a non-negative integer");
                    }
                    patch.max_upload_rate_bps = *v;
                    has_general_patch = true;
                }
                if (const auto it = obj.find("max_connections");
                    it != obj.end()) {
                    const auto v = extract_json_i32(it->second);
                    if (!v.has_value() || *v < 0) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'max_connections' must be a non-negative int32 integer");
                    }
                    patch.max_connections = *v;
                    has_general_patch = true;
                }
                if (const auto it = obj.find("max_connections_per_torrent");
                    it != obj.end()) {
                    const auto v = extract_json_i32(it->second);
                    if (!v.has_value() || *v < 0) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'max_connections_per_torrent' must be a non-negative int32 integer");
                    }
                    patch.max_connections_per_torrent = *v;
                    has_general_patch = true;
                }
                if (const auto it = obj.find("enable_pex"); it != obj.end()) {
                    const auto b = it->second.as_bool();
                    if (!b.has_value()) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'enable_pex' must be a boolean");
                    }
                    patch.enable_pex = *b;
                    has_general_patch = true;
                }
                if (const auto it = obj.find("enable_lsd"); it != obj.end()) {
                    const auto b = it->second.as_bool();
                    if (!b.has_value()) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'enable_lsd' must be a boolean");
                    }
                    patch.enable_lsd = *b;
                    has_general_patch = true;
                }
                if (const auto it = obj.find("enable_upnp"); it != obj.end()) {
                    const auto b = it->second.as_bool();
                    if (!b.has_value()) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'enable_upnp' must be a boolean");
                    }
                    patch.enable_upnp = *b;
                    has_general_patch = true;
                }
                if (const auto it = obj.find("enable_natpmp");
                    it != obj.end()) {
                    const auto b = it->second.as_bool();
                    if (!b.has_value()) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'enable_natpmp' must be a boolean");
                    }
                    patch.enable_natpmp = *b;
                    has_general_patch = true;
                }
                if (const auto it = obj.find("onboarding_completed");
                    it != obj.end()) {
                    const auto b = it->second.as_bool();
                    if (!b.has_value()) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'onboarding_completed' must be a boolean");
                    }
                    patch.onboarding_completed = *b;
                    has_general_patch = true;
                }
                if (const auto it = obj.find("enable_notifications");
                    it != obj.end()) {
                    const auto b = it->second.as_bool();
                    if (!b.has_value()) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'enable_notifications' must be a boolean");
                    }
                    patch.enable_notifications = *b;
                    has_general_patch = true;
                }
                if (const auto it = obj.find("disk_warn_free_bytes");
                    it != obj.end()) {
                    const auto u = extract_json_u64(it->second);
                    if (!u.has_value() ||
                        *u > static_cast<uint64_t>(
                                 std::numeric_limits<int64_t>::max())) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'disk_warn_free_bytes' must be a non-negative integer within int64 range");
                    }
                    patch.disk_warn_free_bytes = *u;
                    has_general_patch = true;
                }
                if (const auto it = obj.find("pause_on_disk_full");
                    it != obj.end()) {
                    const auto b = it->second.as_bool();
                    if (!b.has_value()) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'pause_on_disk_full' must be a boolean");
                    }
                    patch.pause_on_disk_full = *b;
                    has_general_patch = true;
                }
                if (const auto it = obj.find("enable_tray"); it != obj.end()) {
                    const auto b = it->second.as_bool();
                    if (!b.has_value()) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'enable_tray' must be a boolean");
                    }
                    ui_patch.enable_tray = *b;
                    has_ui_patch = true;
                }

                if (has_general_patch || !has_ui_patch) {
                    const auto upd =
                        deps.config_mgr->update_general_config(patch);
                    if (!upd) {
                        return HttpResponse::json_error(400, "Bad Request",
                                                        upd.error().message);
                    }
                }
                if (has_ui_patch) {
                    const auto uupd =
                        deps.config_mgr->update_ui_config(ui_patch);
                    if (!uupd) {
                        return HttpResponse::json_error(400, "Bad Request",
                                                        uupd.error().message);
                    }
                }
                if (deps.on_policy_changed) {
                    deps.on_policy_changed();
                }
                deps.stats->tick();
                notify_telemetry_now();
                return HttpResponse::json(
                    200, "OK",
                    stats::dump_json(
                        build_settings_json(deps.config_mgr->snapshot())));
            }
            return HttpResponse::method_not_allowed("GET, POST, PATCH");
        }

        // /api/v1/onboarding/complete
        if (resource == "onboarding" && segs.size() == 4u &&
            segs[3] == "complete") {
            if (method != "POST") {
                return HttpResponse::method_not_allowed("POST");
            }
            config::GeneralPolicyPatch patch{};
            patch.onboarding_completed = true;

            if (!trim_ascii(body).empty()) {
                auto parsed = stats::parse_json(body);
                if (!parsed || !parsed.value().is_object()) {
                    return HttpResponse::json_error(
                        400, "Bad Request",
                        "Invalid JSON object for onboarding completion");
                }
                const auto& obj = *parsed.value().as_object();
                if (const auto it = obj.find("save_dir"); it != obj.end()) {
                    const auto* s = it->second.as_string();
                    if (s == nullptr) {
                        return HttpResponse::json_error(
                            400, "Bad Request", "'save_dir' must be a string");
                    }
                    std::string normalized_dir;
                    if (auto err_resp = validate_and_prepare_save_dir(
                            *s, true, normalized_dir);
                        err_resp.has_value()) {
                        return *err_resp;
                    }
                    patch.save_dir = std::move(normalized_dir);
                }
                if (const auto it = obj.find("enable_upnp"); it != obj.end()) {
                    const auto b = it->second.as_bool();
                    if (!b.has_value()) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'enable_upnp' must be a boolean");
                    }
                    patch.enable_upnp = *b;
                }
                if (const auto it = obj.find("enable_natpmp");
                    it != obj.end()) {
                    const auto b = it->second.as_bool();
                    if (!b.has_value()) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'enable_natpmp' must be a boolean");
                    }
                    patch.enable_natpmp = *b;
                }
                if (const auto it = obj.find("enable_notifications");
                    it != obj.end()) {
                    const auto b = it->second.as_bool();
                    if (!b.has_value()) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'enable_notifications' must be a boolean");
                    }
                    patch.enable_notifications = *b;
                }
                if (const auto it = obj.find("skipped"); it != obj.end()) {
                    if (!it->second.as_bool().has_value()) {
                        return HttpResponse::json_error(
                            400, "Bad Request", "'skipped' must be a boolean");
                    }
                }
            }

            const auto upd = deps.config_mgr->update_general_config(patch);
            if (!upd) {
                return HttpResponse::json_error(400, "Bad Request",
                                                upd.error().message);
            }
            if (deps.on_policy_changed) {
                deps.on_policy_changed();
            }
            deps.stats->tick();
            notify_telemetry_now();

            stats::JsonObject res_obj;
            res_obj.emplace("ok", true);
            res_obj.emplace("onboarding_completed",
                            upd.value().onboarding_completed);
            return HttpResponse::json(
                200, "OK", stats::dump_json(stats::JsonValue(std::move(res_obj))));
        }

        // /api/v1/fs/browse, /api/v1/fs/mkdir, /api/v1/fs/pick-dir
        if (resource == "fs" && segs.size() == 4u) {
            const std::string& fs_op = segs[3];
            if (fs_op == "browse") {
                if (method != "GET") {
                    return HttpResponse::method_not_allowed("GET");
                }
                auto qparams = parse_query_params(raw_query);
                if (!qparams.has_value()) {
                    return HttpResponse::json_error(
                        400, "Bad Request", "Malformed query parameters");
                }

                bool show_hidden = false;
                if (const auto it = qparams->find("show_hidden");
                    it != qparams->end()) {
                    show_hidden = (it->second == "1" || it->second == "true");
                }

                bool native_picker_avail = false;
#if defined(__linux__)
                if (auth_ctx.is_loopback &&
                    find_native_picker_binary().has_value()) {
                    native_picker_avail = true;
                }
#elif defined(__APPLE__)
                if (auth_ctx.is_loopback &&
                    is_macos_gui_session_available()) {
                    native_picker_avail = true;
                }
#elif defined(_WIN32)
                if (auth_ctx.is_loopback) {
                    native_picker_avail = true;
                }
#endif

                std::string requested_path;
                if (const auto it = qparams->find("path");
                    it != qparams->end()) {
                    requested_path = trim_ascii(it->second);
                }

#if defined(_WIN32)
                if (requested_path == "__drives__") {
                    stats::JsonArray shortcuts_arr;
                    for (const auto& sc : collect_browse_shortcuts()) {
                        stats::JsonObject o;
                        o.emplace("label", sc.label);
                        o.emplace("path", sc.path);
                        shortcuts_arr.emplace_back(std::move(o));
                    }

                    stats::JsonArray dirs_arr;
                    for (const auto& drive : collect_windows_drive_roots()) {
                        const std::wstring wdrive = utf8_to_wide(drive);
                        const std::filesystem::path dp =
                            wdrive.empty() ? std::filesystem::path(drive)
                                           : std::filesystem::path(wdrive);
                        stats::JsonObject o;
                        o.emplace("name", drive);
                        o.emplace("path", drive);
                        o.emplace("writable", is_dir_writable(dp));
                        dirs_arr.emplace_back(std::move(o));
                    }

                    stats::JsonObject res_obj;
                    res_obj.emplace("current_path", "__drives__");
                    res_obj.emplace("parent_path", "");
                    res_obj.emplace("writable", false);
                    res_obj.emplace("available_bytes", uint64_t{0});
                    res_obj.emplace("total_bytes", uint64_t{0});
                    res_obj.emplace("native_picker_available",
                                    native_picker_avail);
                    res_obj.emplace("shortcuts", std::move(shortcuts_arr));
                    res_obj.emplace("directories", std::move(dirs_arr));
                    return HttpResponse::json(
                        200, "OK",
                        stats::dump_json(stats::JsonValue(std::move(res_obj))));
                }
#endif

                std::filesystem::path target_dir;
                if (!requested_path.empty()) {
                    auto exp = expand_browse_path(requested_path);
                    if (!exp.has_value()) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "Cannot expand '~' because HOME is not set");
                    }
                    if (!exp->is_absolute()) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "Browse path must be an absolute path");
                    }
                    std::error_code ec;
                    if (!std::filesystem::exists(*exp, ec) || ec) {
                        return HttpResponse::friendly_errno_error(
                            404, "Not Found", ENOENT,
                            "Requested folder does not exist");
                    }
                    if (!std::filesystem::is_directory(*exp, ec) || ec) {
                        return HttpResponse::friendly_errno_error(
                            400, "Bad Request", ENOTDIR,
                            "Requested path is not a folder");
                    }
                    auto canon = std::filesystem::weakly_canonical(*exp, ec);
                    target_dir = (!ec && !canon.empty())
                                     ? std::move(canon)
                                     : exp->lexically_normal();
                } else {
                    const auto cfg_snap = deps.config_mgr->snapshot();
                    std::vector<std::filesystem::path> candidates;
                    if (!cfg_snap.general.save_dir.empty()) {
                        std::filesystem::path p =
                            path_from_utf8(cfg_snap.general.save_dir);
                        while (!p.empty()) {
                            candidates.push_back(p);
                            const auto parent = p.parent_path();
                            if (parent == p) {
                                break;
                            }
                            p = parent;
                        }
                    }
                    const std::string def_dl = config::default_save_dir();
                    if (!def_dl.empty()) {
                        candidates.push_back(path_from_utf8(def_dl));
                    }
                    if (const std::string home = getenv_nonempty_str("HOME");
                        !home.empty()) {
                        candidates.push_back(path_from_utf8(home));
                    }
#if defined(_WIN32)
                    if (const std::string prof =
                            getenv_nonempty_str("USERPROFILE");
                        !prof.empty()) {
                        candidates.push_back(path_from_utf8(prof));
                    }
                    for (const auto& drive : collect_windows_drive_roots()) {
                        candidates.push_back(path_from_utf8(drive));
                    }
                    candidates.emplace_back("C:\\");
#else
                    candidates.emplace_back("/");
#endif
                    for (const auto& c : candidates) {
                        std::error_code ec;
                        if (std::filesystem::exists(c, ec) && !ec &&
                            std::filesystem::is_directory(c, ec) && !ec) {
                            auto canon = std::filesystem::weakly_canonical(c, ec);
                            target_dir = (!ec && !canon.empty())
                                             ? std::move(canon)
                                             : c.lexically_normal();
                            break;
                        }
                    }
                }

                struct DirItem {
                    std::string name;
                    std::string path;
                    bool writable = false;
                };
                std::vector<DirItem> dirs;
                {
                    std::error_code ec;
                    constexpr std::size_t kMaxBrowseEntries = 1000u;
                    for (std::filesystem::directory_iterator it(
                             target_dir,
                             std::filesystem::directory_options::
                                 skip_permission_denied,
                             ec);
                         !ec && it != std::filesystem::directory_iterator();
                         it.increment(ec)) {
                        std::error_code dec;
                        if (!it->is_directory(dec) || dec) {
                            continue;
                        }
                        const std::string name =
                            path_to_utf8(it->path().filename());
                        if (name.empty()) {
                            continue;
                        }
                        if (!show_hidden && name.front() == '.') {
                            continue;
                        }
                        dirs.push_back(DirItem{
                            name, path_to_utf8(it->path()),
                            is_dir_writable(it->path())});
                        if (dirs.size() >= kMaxBrowseEntries) {
                            break;
                        }
                    }
                    std::sort(dirs.begin(), dirs.end(),
                              [](const DirItem& a, const DirItem& b) {
                                  const std::string la = ascii_lower(a.name);
                                  const std::string lb = ascii_lower(b.name);
                                  if (la != lb) {
                                      return la < lb;
                                  }
                                  return a.name < b.name;
                              });
                }

                std::string parent_str;
                const auto parent = target_dir.parent_path();
                if (!parent.empty() && parent != target_dir) {
                    parent_str = path_to_utf8(parent);
                }
#if defined(_WIN32)
                else if (target_dir == target_dir.root_path()) {
                    parent_str = "__drives__";
                }
#endif

                uint64_t avail_bytes = 0;
                uint64_t total_bytes = 0;
                {
                    std::error_code sec;
                    const auto si = std::filesystem::space(target_dir, sec);
                    if (!sec) {
                        avail_bytes = si.available;
                        total_bytes = si.capacity;
                    }
                }

                stats::JsonArray shortcuts_arr;
                for (const auto& sc : collect_browse_shortcuts()) {
                    stats::JsonObject o;
                    o.emplace("label", sc.label);
                    o.emplace("path", sc.path);
                    shortcuts_arr.emplace_back(std::move(o));
                }

                stats::JsonArray dirs_arr;
                dirs_arr.reserve(dirs.size());
                for (auto& d : dirs) {
                    stats::JsonObject o;
                    o.emplace("name", std::move(d.name));
                    o.emplace("path", std::move(d.path));
                    o.emplace("writable", d.writable);
                    dirs_arr.emplace_back(std::move(o));
                }

                stats::JsonObject res_obj;
                res_obj.emplace("current_path", path_to_utf8(target_dir));
                res_obj.emplace("parent_path", std::move(parent_str));
                res_obj.emplace("writable", is_dir_writable(target_dir));
                res_obj.emplace("available_bytes", avail_bytes);
                res_obj.emplace("total_bytes", total_bytes);
                res_obj.emplace("native_picker_available", native_picker_avail);
                res_obj.emplace("shortcuts", std::move(shortcuts_arr));
                res_obj.emplace("directories", std::move(dirs_arr));
                return HttpResponse::json(
                    200, "OK",
                    stats::dump_json(stats::JsonValue(std::move(res_obj))));
            }

            if (fs_op == "mkdir") {
                if (method != "POST") {
                    return HttpResponse::method_not_allowed("POST");
                }
                auto parsed = stats::parse_json(body);
                if (!parsed || !parsed.value().is_object()) {
                    return HttpResponse::json_error(
                        400, "Bad Request",
                        "Invalid JSON object for folder creation");
                }
                const auto& obj = *parsed.value().as_object();
                std::string parent_raw;
                std::string name_raw;
                if (const auto it = obj.find("parent_path"); it != obj.end()) {
                    const auto* s = it->second.as_string();
                    if (s == nullptr) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "'parent_path' must be a string");
                    }
                    parent_raw = trim_ascii(*s);
                }
                if (const auto it = obj.find("name"); it != obj.end()) {
                    const auto* s = it->second.as_string();
                    if (s == nullptr) {
                        return HttpResponse::json_error(
                            400, "Bad Request", "'name' must be a string");
                    }
                    name_raw = trim_ascii(*s);
                }
                if (parent_raw.empty() || name_raw.empty()) {
                    return HttpResponse::json_error(
                        400, "Bad Request",
                        "Both 'parent_path' and 'name' are required");
                }
                if (name_raw == "." || name_raw == ".." ||
                    name_raw.find('/') != std::string::npos ||
                    name_raw.find('\\') != std::string::npos) {
                    return HttpResponse::json_error(
                        400, "Bad Request",
                        "Folder name cannot contain slashes or '.' / '..'");
                }
                for (const unsigned char ch : name_raw) {
                    if (ch < 0x20u || ch == 0x7fu) {
                        return HttpResponse::json_error(
                            400, "Bad Request",
                            "Folder name contains invalid control characters");
                    }
                }

                std::string parent_norm;
                if (auto err_resp = validate_and_prepare_save_dir(
                        parent_raw, false, parent_norm);
                    err_resp.has_value()) {
                    return *err_resp;
                }
                std::error_code ec;
                const std::filesystem::path parent_path =
                    path_from_utf8(parent_norm);
                if (!std::filesystem::is_directory(parent_path, ec) || ec) {
                    return HttpResponse::friendly_errno_error(
                        404, "Not Found", ENOENT,
                        "Parent directory does not exist");
                }
                const std::filesystem::path target =
                    parent_path / path_from_utf8(name_raw);
                std::string created_norm;
                if (auto err_resp = validate_and_prepare_save_dir(
                        path_to_utf8(target), true, created_norm);
                    err_resp.has_value()) {
                    return *err_resp;
                }

                stats::JsonObject res_obj;
                res_obj.emplace("ok", true);
                res_obj.emplace("path", std::move(created_norm));
                return HttpResponse::json(
                    200, "OK",
                    stats::dump_json(stats::JsonValue(std::move(res_obj))));
            }

            if (fs_op == "pick-dir") {
                if (method != "POST") {
                    return HttpResponse::method_not_allowed("POST");
                }
                if (!auth_ctx.is_loopback) {
                    return HttpResponse::json_error(
                        403, "Forbidden",
                        "System folder picker is only available from local loopback");
                }
#if defined(__linux__) || defined(__APPLE__) || defined(_WIN32)
#if defined(__linux__)
                const auto picker = find_native_picker_binary();
                if (!picker.has_value()) {
                    return HttpResponse::json_error(
                        501, "Not Implemented",
                        "No desktop folder dialog tool (zenity/kdialog) is available");
                }
#elif defined(__APPLE__)
                if (!is_macos_gui_session_available()) {
                    return HttpResponse::json_error(
                        501, "Not Implemented",
                        "No macOS desktop GUI session is available for the folder dialog");
                }
#endif

                std::string initial_path =
                    deps.config_mgr->snapshot().general.save_dir;
                if (!trim_ascii(body).empty()) {
                    auto parsed = stats::parse_json(body);
                    if (parsed && parsed.value().is_object()) {
                        if (const auto it =
                                parsed.value().as_object()->find("initial_path");
                            it != parsed.value().as_object()->end()) {
                            if (const auto* s = it->second.as_string();
                                s != nullptr && !s->empty() &&
                                *s != "__drives__") {
                                if (auto exp = expand_browse_path(*s);
                                    exp.has_value() && exp->is_absolute()) {
                                    std::error_code ec;
                                    if (std::filesystem::is_directory(*exp, ec) &&
                                        !ec) {
                                        initial_path = path_to_utf8(*exp);
                                    }
                                }
                            }
                        }
                    }
                }
                {
                    std::error_code ec;
                    if (initial_path.empty() ||
                        !std::filesystem::is_directory(
                            path_from_utf8(initial_path), ec) ||
                        ec) {
                        initial_path = getenv_nonempty_str("HOME");
#if defined(_WIN32)
                        if (initial_path.empty()) {
                            initial_path = getenv_nonempty_str("USERPROFILE");
                        }
#endif
                    }
                }

                bool expected = false;
                if (!native_picker_active.compare_exchange_strong(
                        expected, true, std::memory_order_acq_rel)) {
                    return HttpResponse::json_error(
                        409, "Conflict",
                        "A folder selection dialog is already open");
                }
                struct PickerGuard {
                    std::atomic<bool>& flag;
                    ~PickerGuard() {
                        flag.store(false, std::memory_order_release);
                    }
                } guard{native_picker_active};

#if defined(__linux__)
                const auto res = run_native_dir_picker(
                    *picker, initial_path, stop_requested);
#elif defined(__APPLE__)
                const auto res =
                    run_macos_dir_picker(initial_path, stop_requested);
#elif defined(_WIN32)
                const auto res = run_windows_dir_picker(initial_path);
#endif
                if (!res.ok) {
                    return HttpResponse::friendly_errno_error(
                        500, "Internal Server Error", res.err_no, res.error);
                }
                if (res.cancelled) {
                    stats::JsonObject res_obj;
                    res_obj.emplace("ok", true);
                    res_obj.emplace("cancelled", true);
                    res_obj.emplace("path", "");
                    return HttpResponse::json(
                        200, "OK",
                        stats::dump_json(stats::JsonValue(std::move(res_obj))));
                }
                std::string picked_norm;
                if (auto err_resp = validate_and_prepare_save_dir(
                        res.path, false, picked_norm);
                    err_resp.has_value()) {
                    return *err_resp;
                }
                stats::JsonObject res_obj;
                res_obj.emplace("ok", true);
                res_obj.emplace("cancelled", false);
                res_obj.emplace("path", std::move(picked_norm));
                return HttpResponse::json(
                    200, "OK",
                    stats::dump_json(stats::JsonValue(std::move(res_obj))));
#else
                return HttpResponse::json_error(
                    501, "Not Implemented",
                    "System folder dialog is not supported on this platform");
#endif
            }
            return HttpResponse::json_error(404, "Not Found", "Not found");
        }

        // /api/v1/system/shutdown
        if (resource == "system" && segs.size() == 4u &&
            segs[3] == "shutdown") {
            if (method != "POST") {
                return HttpResponse::method_not_allowed("POST");
            }
            stats::JsonObject res_obj;
            res_obj.emplace("ok", true);
            res_obj.emplace("shutting_down", true);
            HttpResponse resp = HttpResponse::json(
                202, "Accepted",
                stats::dump_json(stats::JsonValue(std::move(res_obj))));
            resp.trigger_shutdown = true;
            return resp;
        }

        // /api/v1/config
        if (resource == "config" && segs.size() == 3u) {
            if (method != "GET") {
                return HttpResponse::method_not_allowed("GET");
            }
            return HttpResponse::json(
                200, "OK",
                stats::dump_json(stats::to_json(deps.config_mgr->snapshot())));
        }

        return HttpResponse::json_error(404, "Not Found", "Not found");
    }

    void handle_http_connection(PendingHttpConn conn) {
        const SocketHandle sock = conn.sock;
        const auto deadline =
            std::chrono::steady_clock::now() + options.request_timeout;

        std::string raw_req;
        raw_req.reserve(1024u);
        std::size_t hdr_end = std::string::npos;

        char buf[8192]{};
        while (hdr_end == std::string::npos) {
            if (stop_requested.load(std::memory_order_acquire)) {
                close_socket(sock);
                return;
            }
            const auto n = ::recv(sock, buf, static_cast<int>(sizeof(buf)), 0);
            if (n > 0) {
                raw_req.append(buf, static_cast<std::size_t>(n));
                hdr_end = raw_req.find("\r\n\r\n");
                if (hdr_end == std::string::npos &&
                    raw_req.size() > options.max_header_bytes) {
                    const auto resp = serialize_http_response(
                        HttpResponse::json_error(
                            431, "Request Header Fields Too Large",
                            "HTTP headers exceed max_header_bytes"));
                    (void)send_all_with_timeout(sock, resp,
                                                options.request_timeout,
                                                stop_requested);
                    close_socket(sock);
                    return;
                }
                if (hdr_end != std::string::npos &&
                    hdr_end > options.max_header_bytes) {
                    const auto resp = serialize_http_response(
                        HttpResponse::json_error(
                            431, "Request Header Fields Too Large",
                            "HTTP headers exceed max_header_bytes"));
                    (void)send_all_with_timeout(sock, resp,
                                                options.request_timeout,
                                                stop_requested);
                    close_socket(sock);
                    return;
                }
                continue;
            }
            if (n == 0) {
                close_socket(sock);
                return;
            }
            const int err = last_socket_errno();
            if (err == EINTR) {
                continue;
            }
            if (!is_would_block(err)) {
                close_socket(sock);
                return;
            }
            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline) {
                const auto resp = serialize_http_response(
                    HttpResponse::json_error(408, "Request Timeout",
                                             "Timed out waiting for HTTP headers"));
                (void)send_all_with_timeout(
                    sock, resp, std::chrono::milliseconds(1000), stop_requested);
                close_socket(sock);
                return;
            }
            const auto rem_ms =
                std::chrono::duration_cast<std::chrono::milliseconds>(deadline -
                                                                      now)
                    .count();
            const int slice = static_cast<int>(std::min<long long>(rem_ms, 50));
            const int prc = poll_single_socket(sock, false, std::max(1, slice));
            if (prc < 0) {
                close_socket(sock);
                return;
            }
        }

        const std::string_view hdr_block(raw_req.data(), hdr_end);
        std::string leftover = raw_req.substr(hdr_end + 4u);

        const std::size_t first_crlf = hdr_block.find("\r\n");
        const std::string_view req_line =
            (first_crlf == std::string_view::npos)
                ? hdr_block
                : hdr_block.substr(0, first_crlf);

        const std::size_t sp1 = req_line.find(' ');
        const std::size_t sp2 =
            (sp1 == std::string_view::npos) ? std::string_view::npos
                                            : req_line.find(' ', sp1 + 1u);
        if (sp1 == std::string_view::npos || sp2 == std::string_view::npos ||
            req_line.find(' ', sp2 + 1u) != std::string_view::npos) {
            const auto resp = serialize_http_response(
                HttpResponse::json_error(400, "Bad Request",
                                         "Malformed HTTP request line"));
            (void)send_all_with_timeout(sock, resp, options.request_timeout,
                                        stop_requested);
            close_socket(sock);
            return;
        }

        const std::string_view method = req_line.substr(0, sp1);
        const std::string_view target =
            req_line.substr(sp1 + 1u, sp2 - sp1 - 1u);
        const std::string_view version = req_line.substr(sp2 + 1u);
        if (method.empty() || target.empty() ||
            version.rfind("HTTP/1.", 0) != 0) {
            const auto resp = serialize_http_response(
                HttpResponse::json_error(400, "Bad Request",
                                         "Unsupported HTTP request line"));
            (void)send_all_with_timeout(sock, resp, options.request_timeout,
                                        stop_requested);
            close_socket(sock);
            return;
        }

        ParsedHttpHeaders hdrs{};

        if (first_crlf != std::string_view::npos) {
            std::size_t line_pos = first_crlf + 2u;
            while (line_pos < hdr_block.size()) {
                const std::size_t next_crlf = hdr_block.find("\r\n", line_pos);
                const std::size_t line_end =
                    (next_crlf == std::string_view::npos) ? hdr_block.size()
                                                          : next_crlf;
                const std::string_view line =
                    hdr_block.substr(line_pos, line_end - line_pos);
                const std::size_t colon = line.find(':');
                if (colon == std::string_view::npos || colon == 0u) {
                    const auto resp = serialize_http_response(
                        HttpResponse::json_error(400, "Bad Request",
                                                 "Malformed HTTP header"));
                    (void)send_all_with_timeout(
                        sock, resp, options.request_timeout, stop_requested);
                    close_socket(sock);
                    return;
                }
                const std::string name =
                    ascii_lower(trim_ascii(line.substr(0, colon)));
                const std::string_view val =
                    trim_ascii(line.substr(colon + 1u));

                if (name == "transfer-encoding") {
                    if (ascii_lower(val) != "identity") {
                        const auto resp = serialize_http_response(
                            HttpResponse::json_error(
                                400, "Bad Request",
                                "Unsupported Transfer-Encoding"));
                        (void)send_all_with_timeout(
                            sock, resp, options.request_timeout,
                            stop_requested);
                        close_socket(sock);
                        return;
                    }
                } else if (name == "content-length") {
                    const auto parsed_cl = parse_strict_u64(val);
                    if (!parsed_cl.has_value()) {
                        const auto resp = serialize_http_response(
                            HttpResponse::json_error(
                                400, "Bad Request",
                                "Invalid Content-Length header"));
                        (void)send_all_with_timeout(
                            sock, resp, options.request_timeout,
                            stop_requested);
                        close_socket(sock);
                        return;
                    }
                    if (hdrs.has_content_length &&
                        *parsed_cl != hdrs.content_length) {
                        const auto resp = serialize_http_response(
                            HttpResponse::json_error(
                                400, "Bad Request",
                                "Conflicting duplicate Content-Length headers"));
                        (void)send_all_with_timeout(
                            sock, resp, options.request_timeout,
                            stop_requested);
                        close_socket(sock);
                        return;
                    }
                    hdrs.has_content_length = true;
                    hdrs.content_length = *parsed_cl;
                } else if (name == "host") {
                    ++hdrs.host_count;
                    hdrs.host = std::string(val);
                } else if (name == "origin") {
                    hdrs.origin = std::string(val);
                } else if (name == "referer") {
                    hdrs.referer = std::string(val);
                } else if (name == "authorization") {
                    hdrs.authorization = std::string(val);
                } else if (name == "cookie") {
                    if (!hdrs.cookie.empty()) {
                        hdrs.cookie.append("; ");
                    }
                    hdrs.cookie.append(val);
                } else if (name == "content-type") {
                    hdrs.content_type = std::string(val);
                } else if (name == "x-jumpup-token") {
                    hdrs.x_jumpup_token = std::string(val);
                } else if (name == "x-jumpup-local-token") {
                    hdrs.x_jumpup_local_token = std::string(val);
                } else if (name == "x-csrf-token") {
                    hdrs.x_csrf_token = std::string(val);
                } else if (name == "sec-fetch-site") {
                    hdrs.sec_fetch_site = std::string(val);
                    hdrs.has_sec_fetch = true;
                } else if (name == "sec-fetch-mode") {
                    hdrs.sec_fetch_mode = std::string(val);
                    hdrs.has_sec_fetch = true;
                } else if (name.rfind("sec-fetch-", 0) == 0) {
                    hdrs.has_sec_fetch = true;
                } else if (name == "upgrade") {
                    hdrs.upgrade = ascii_lower(val);
                } else if (name == "connection") {
                    if (!hdrs.connection.empty()) {
                        hdrs.connection.push_back(',');
                    }
                    hdrs.connection.append(val);
                } else if (name == "sec-websocket-key") {
                    hdrs.ws_key = std::string(val);
                } else if (name == "sec-websocket-version") {
                    hdrs.ws_ver = std::string(val);
                }

                if (next_crlf == std::string_view::npos) {
                    break;
                }
                line_pos = next_crlf + 2u;
            }
        }

        // Strict Host header validation (DNS-rebinding defense across ALL HTTP & WS requests)
        std::optional<ParsedAuthority> req_host;
        if (!validate_host_header(hdrs, req_host)) {
            const auto resp = serialize_http_response(
                HttpResponse::json_error(403, "Forbidden",
                                         "Invalid Host header", {},
                                         "invalid_host"));
            (void)send_all_with_timeout(sock, resp, options.request_timeout,
                                        stop_requested);
            close_socket(sock);
            return;
        }

        // Validate Content-Length against max_body_bytes BEFORE allocating body buffer.
        if (hdrs.has_content_length &&
            hdrs.content_length >
                static_cast<uint64_t>(options.max_body_bytes)) {
            const auto resp = serialize_http_response(
                HttpResponse::json_error(413, "Payload Too Large",
                                         "Request body exceeds max_body_bytes"));
            (void)send_all_with_timeout(sock, resp, options.request_timeout,
                                        stop_requested);
            close_socket(sock);
            return;
        }

        const AuthContext auth_ctx = evaluate_auth(hdrs, conn.peer);

        // Check WebSocket upgrade on /api/v1/ws
        std::string_view path_only = target;
        const std::size_t qpos = target.find('?');
        if (qpos != std::string_view::npos) {
            path_only = target.substr(0, qpos);
        }
        if (path_only == "/api/v1/ws" && method == "GET" &&
            hdrs.upgrade == "websocket" &&
            header_has_token(hdrs.connection, "upgrade") &&
            !hdrs.ws_key.empty() && hdrs.ws_ver == "13") {
            if (!validate_origin_and_fetch_site(hdrs, req_host)) {
                const auto resp = serialize_http_response(
                    HttpResponse::json_error(
                        403, "Forbidden", "WebSocket origin check failed", {},
                        "invalid_origin"));
                (void)send_all_with_timeout(sock, resp, options.request_timeout,
                                            stop_requested);
                close_socket(sock);
                return;
            }
            if (auth_required && !auth_ctx.authenticated) {
                const auto resp = serialize_http_response(
                    HttpResponse::json_error(
                        401, "Unauthorized", "Authentication required", {},
                        "auth_required"));
                (void)send_all_with_timeout(sock, resp, options.request_timeout,
                                            stop_requested);
                close_socket(sock);
                return;
            }
            if (hdrs.has_content_length && hdrs.content_length > 0u) {
                const auto resp = serialize_http_response(
                    HttpResponse::json_error(
                        400, "Bad Request",
                        "WebSocket upgrade must not carry a request body"));
                (void)send_all_with_timeout(sock, resp, options.request_timeout,
                                            stop_requested);
                close_socket(sock);
                return;
            }
            if (ws_client_count.load(std::memory_order_acquire) >=
                options.max_ws_clients) {
                const auto resp = serialize_http_response(
                    HttpResponse::json_error(
                        503, "Service Unavailable",
                        "Maximum WebSocket client limit reached"));
                (void)send_all_with_timeout(sock, resp, options.request_timeout,
                                            stop_requested);
                close_socket(sock);
                return;
            }
            {
                std::lock_guard<std::mutex> lock(ws_pending_mutex);
                pending_ws_upgrades.push_back(PendingWsUpgrade{
                    sock, std::move(hdrs.ws_key), std::move(leftover)});
            }
            signal_wakeup();
            return;
        }

        // Read exact Content-Length body if present.
        std::string body;
        if (hdrs.has_content_length && hdrs.content_length > 0u) {
            const std::size_t cl_sz =
                static_cast<std::size_t>(hdrs.content_length);
            body.reserve(cl_sz);
            if (!leftover.empty()) {
                const std::size_t take = std::min(leftover.size(), cl_sz);
                body.append(leftover.data(), take);
            }
            while (body.size() < cl_sz) {
                if (stop_requested.load(std::memory_order_acquire)) {
                    close_socket(sock);
                    return;
                }
                const std::size_t rem = cl_sz - body.size();
                const std::size_t chunk = std::min(rem, sizeof(buf));
                const auto n = ::recv(sock, buf, static_cast<int>(chunk), 0);
                if (n > 0) {
                    body.append(buf, static_cast<std::size_t>(n));
                    continue;
                }
                if (n == 0) {
                    const auto resp = serialize_http_response(
                        HttpResponse::json_error(400, "Bad Request",
                                                 "Incomplete HTTP request body"));
                    (void)send_all_with_timeout(
                        sock, resp, options.request_timeout, stop_requested);
                    close_socket(sock);
                    return;
                }
                const int err = last_socket_errno();
                if (err == EINTR) {
                    continue;
                }
                if (!is_would_block(err)) {
                    close_socket(sock);
                    return;
                }
                const auto now = std::chrono::steady_clock::now();
                if (now >= deadline) {
                    const auto resp = serialize_http_response(
                        HttpResponse::json_error(
                            408, "Request Timeout",
                            "Timed out reading HTTP request body"));
                    (void)send_all_with_timeout(
                        sock, resp, std::chrono::milliseconds(1000),
                        stop_requested);
                    close_socket(sock);
                    return;
                }
                const auto rem_ms =
                    std::chrono::duration_cast<std::chrono::milliseconds>(
                        deadline - now)
                        .count();
                const int slice =
                    static_cast<int>(std::min<long long>(rem_ms, 50));
                const int prc =
                    poll_single_socket(sock, false, std::max(1, slice));
                if (prc < 0) {
                    close_socket(sock);
                    return;
                }
            }
        }

        const HttpResponse resp_obj = handle_rest_request(
            method, target, body, hdrs, req_host, auth_ctx);
        const std::string wire = serialize_http_response(resp_obj);
        (void)send_all_with_timeout(sock, wire, options.request_timeout,
                                    stop_requested);
        close_socket(sock);
        if (resp_obj.trigger_shutdown && deps.on_shutdown_requested) {
            deps.on_shutdown_requested();
        }
    }

    void worker_loop() {
        while (true) {
            PendingHttpConn conn{};
            {
                std::unique_lock<std::mutex> lock(http_mutex);
                http_cv.wait(lock, [this]() {
                    return stop_requested.load(std::memory_order_acquire) ||
                           !http_queue.empty();
                });
                if (stop_requested.load(std::memory_order_acquire)) {
                    return;
                }
                conn = http_queue.front();
                http_queue.pop_front();
            }
            if (conn.sock != kInvalidSocket) {
                handle_http_connection(conn);
            }
        }
    }

    void accept_pending() {
        if (listen_sock == kInvalidSocket) {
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
                listen_sock, reinterpret_cast<sockaddr*>(&peer), &plen);
            if (conn == kInvalidSocket) {
                const int err = last_socket_errno();
                if (err == EINTR) {
                    continue;
                }
                break;
            }
            configure_accepted_socket(conn);
            bool queued = false;
            {
                std::lock_guard<std::mutex> lock(http_mutex);
                if (http_queue.size() < kMaxHttpQueueSize) {
                    http_queue.push_back(PendingHttpConn{conn, peer});
                    queued = true;
                }
            }
            if (queued) {
                http_cv.notify_one();
            } else {
                const auto resp = serialize_http_response(
                    HttpResponse::json_error(503, "Service Unavailable",
                                             "Server request queue full"));
                (void)send_all_with_timeout(
                    conn, resp, std::chrono::milliseconds(200), stop_requested);
                close_socket(conn);
            }
        }
    }

    void process_ws_frames(WsClient& c) {
        while (!c.evict && !c.closing_after_flush) {
            const stats::WsDecodeResult res = c.decoder.next_frame();
            if (res.status == stats::WsDecodeResult::Status::NeedMoreData) {
                break;
            }
            if (res.status == stats::WsDecodeResult::Status::Error) {
                c.enqueue_ws_close(res.close_code, res.error_message);
                break;
            }
            const stats::WsFrame& f = *res.frame;
            if (f.opcode == stats::WsOpcode::Ping) {
                c.enqueue_ws_frame(stats::WsOpcode::Pong, f.payload);
            } else if (f.opcode == stats::WsOpcode::Close) {
                c.enqueue_ws_close(1000);
                break;
            }
        }
    }

    void read_ws_client(WsClient& c) {
        char buf[8192]{};
        while (!c.evict && !c.closing_after_flush) {
            const auto n = ::recv(c.sock, buf, static_cast<int>(sizeof(buf)), 0);
            if (n > 0) {
                c.decoder.feed(reinterpret_cast<const uint8_t*>(buf),
                               static_cast<std::size_t>(n));
                process_ws_frames(c);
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

    void flush_ws_client(WsClient& c) {
        while (!c.evict && !c.send_queue.empty()) {
            auto& front = c.send_queue.front();
            const std::size_t rem = front.data.size() - front.offset;
            const auto n = send_no_sigpipe(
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

    void adopt_pending_ws_upgrades() {
        std::vector<PendingWsUpgrade> upgrades;
        {
            std::lock_guard<std::mutex> lock(ws_pending_mutex);
            if (pending_ws_upgrades.empty()) {
                return;
            }
            upgrades.swap(pending_ws_upgrades);
        }

        const std::string initial_json = current_snapshot_json();
        const auto now = std::chrono::steady_clock::now();

        for (auto& upg : upgrades) {
            if (ws_clients.size() >= options.max_ws_clients) {
                const auto resp = serialize_http_response(
                    HttpResponse::json_error(
                        503, "Service Unavailable",
                        "Maximum WebSocket client limit reached"));
                (void)send_all_with_timeout(upg.sock, resp,
                                            std::chrono::milliseconds(200),
                                            stop_requested);
                close_socket(upg.sock);
                continue;
            }

            const std::string accept =
                stats::compute_websocket_accept(upg.ws_key);
            std::string handshake_resp =
                "HTTP/1.1 101 Switching Protocols\r\n"
                "Upgrade: websocket\r\n"
                "Connection: Upgrade\r\n"
                "Sec-WebSocket-Accept: " +
                accept + "\r\n\r\n";

            auto client = std::make_unique<WsClient>();
            client->sock = upg.sock;
            client->last_periodic_push_at = now;
            client->enqueue_bytes(std::move(handshake_resp));
            client->enqueue_ws_frame(stats::WsOpcode::Text, initial_json);
            if (!upg.leftover.empty()) {
                client->decoder.feed(upg.leftover);
                process_ws_frames(*client);
            }
            flush_ws_client(*client);
            if (!client->evict) {
                ws_clients.push_back(std::move(client));
            } else {
                close_socket(client->sock);
                client->sock = kInvalidSocket;
            }
        }
        ws_client_count.store(ws_clients.size(), std::memory_order_release);
    }

    void dispatch_pending_broadcasts() {
        std::vector<PendingBroadcast> items;
        {
            std::lock_guard<std::mutex> lock(ws_pending_mutex);
            if (pending_broadcasts.empty()) {
                return;
            }
            items.swap(pending_broadcasts);
        }
        if (ws_clients.empty()) {
            return;
        }

        const auto min_periodic_spacing = (options.ws_push_interval * 85) / 100;
        const auto now = std::chrono::steady_clock::now();

        for (const auto& item : items) {
            std::optional<std::string> encoded_frame;
            auto get_frame = [&]() -> const std::string& {
                if (!encoded_frame.has_value()) {
                    const auto f = stats::encode_ws_frame(
                        stats::WsOpcode::Text, item.payload, true);
                    encoded_frame.emplace(
                        reinterpret_cast<const char*>(f.data()), f.size());
                }
                return *encoded_frame;
            };

            for (auto& c : ws_clients) {
                if (c->evict || c->closing_after_flush) {
                    continue;
                }
                if (!item.is_forced &&
                    (now - c->last_periodic_push_at) < min_periodic_spacing) {
                    continue;
                }
                if (c->enqueue_bytes(get_frame()) && !item.is_forced) {
                    c->last_periodic_push_at = now;
                }
            }
        }
    }

    void evict_dead_ws_clients() {
        bool removed = false;
        for (auto it = ws_clients.begin(); it != ws_clients.end();) {
            if ((*it)->evict) {
                close_socket((*it)->sock);
                (*it)->sock = kInvalidSocket;
                it = ws_clients.erase(it);
                removed = true;
            } else {
                ++it;
            }
        }
        if (removed) {
            ws_client_count.store(ws_clients.size(), std::memory_order_release);
        }
    }

    void poll_loop() {
        while (!stop_requested.load(std::memory_order_acquire)) {
            constexpr int kPollTimeoutMs = 500;

#if defined(_WIN32)
            std::vector<WSAPOLLFD> pfds;
            pfds.reserve(2u + ws_clients.size());
            if (wake_recv != kInvalidSocket) {
                pfds.push_back(WSAPOLLFD{wake_recv, POLLRDNORM, 0});
            }
            if (listen_sock != kInvalidSocket) {
                pfds.push_back(WSAPOLLFD{listen_sock, POLLRDNORM, 0});
            }
            const std::size_t ws_start = pfds.size();
            for (const auto& c : ws_clients) {
                SHORT ev = POLLRDNORM;
                if (!c->send_queue.empty()) {
                    ev |= POLLWRNORM;
                }
                pfds.push_back(WSAPOLLFD{c->sock, ev, 0});
            }
            if (!pfds.empty()) {
                const int rc = ::WSAPoll(
                    pfds.data(), static_cast<ULONG>(pfds.size()),
                    kPollTimeoutMs);
                (void)rc;
            }
#else
            std::vector<pollfd> pfds;
            pfds.reserve(2u + ws_clients.size());
            if (wake_pipe[0] >= 0) {
                pfds.push_back(pollfd{wake_pipe[0], POLLIN, 0});
            }
            if (listen_sock >= 0) {
                pfds.push_back(pollfd{listen_sock, POLLIN, 0});
            }
            const std::size_t ws_start = pfds.size();
            for (const auto& c : ws_clients) {
                short ev = POLLIN;
                if (!c->send_queue.empty()) {
                    ev |= POLLOUT;
                }
                pfds.push_back(pollfd{c->sock, ev, 0});
            }
            const int rc = ::poll(
                pfds.data(), static_cast<nfds_t>(pfds.size()), kPollTimeoutMs);
            (void)rc;
#endif

            if (stop_requested.load(std::memory_order_acquire)) {
                break;
            }

            drain_wakeup();
            accept_pending();

            for (std::size_t i = 0;
                 i < ws_clients.size() && (ws_start + i) < pfds.size(); ++i) {
                auto& c = *ws_clients[i];
                const auto rev = pfds[ws_start + i].revents;
#if defined(_WIN32)
                if (rev & (POLLERR | POLLNVAL)) {
                    c.evict = true;
                    continue;
                }
                if (rev & POLLRDNORM) {
                    read_ws_client(c);
                }
                if (!c.evict && (rev & POLLHUP) && c.send_queue.empty()) {
                    c.evict = true;
                    continue;
                }
                if (!c.evict && ((rev & POLLWRNORM) || !c.send_queue.empty())) {
                    flush_ws_client(c);
                }
#else
                if (rev & (POLLERR | POLLNVAL)) {
                    c.evict = true;
                    continue;
                }
                if (rev & POLLIN) {
                    read_ws_client(c);
                }
                if (!c.evict && (rev & POLLHUP) && c.send_queue.empty()) {
                    c.evict = true;
                    continue;
                }
                if (!c.evict && ((rev & POLLOUT) || !c.send_queue.empty())) {
                    flush_ws_client(c);
                }
#endif
            }
            evict_dead_ws_clients();

            adopt_pending_ws_upgrades();
            dispatch_pending_broadcasts();

            for (auto& c : ws_clients) {
                if (!c->evict && !c->send_queue.empty()) {
                    flush_ws_client(*c);
                }
            }
            evict_dead_ws_clients();
        }
    }
};

UiServer::UiServer(UiDependencies deps, UiServerOptions options)
    : impl_(std::make_unique<Impl>(std::move(deps), std::move(options))) {}

UiServer::~UiServer() {
    stop();
}

common::Result<void> UiServer::start() {
    return impl_->start();
}

void UiServer::stop() {
    impl_->stop();
}

bool UiServer::is_running() const noexcept {
    return impl_->running.load(std::memory_order_acquire);
}

uint16_t UiServer::actual_port() const noexcept {
    return impl_->bound_port.load(std::memory_order_acquire);
}

std::string UiServer::base_url() const {
    return impl_->base_url();
}

std::size_t UiServer::active_ws_clients() const noexcept {
    return impl_->ws_client_count.load(std::memory_order_acquire);
}

}  // namespace jumpup::ui
