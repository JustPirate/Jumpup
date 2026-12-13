#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winhttp.h>
#include <shellapi.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace {

bool g_no_browser = false;
bool g_launch_app = true;

std::string wide_to_utf8(std::wstring_view w) {
    if (w.empty()) {
        return {};
    }
    const int needed = WideCharToMultiByte(
        CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) {
        return {};
    }
    std::string out(static_cast<std::size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()),
                        out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring utf8_to_wide(std::string_view s) {
    if (s.empty()) {
        return {};
    }
    const int needed = MultiByteToWideChar(
        CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring out(static_cast<std::size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                        out.data(), needed);
    return out;
}

std::optional<std::string> get_env_utf8(const wchar_t* name) {
    const DWORD len = GetEnvironmentVariableW(name, nullptr, 0);
    if (len == 0) {
        return std::nullopt;
    }
    std::wstring buf(static_cast<std::size_t>(len), L'\0');
    const DWORD got = GetEnvironmentVariableW(name, buf.data(), len);
    if (got == 0 || got >= len) {
        return std::nullopt;
    }
    buf.resize(static_cast<std::size_t>(got));
    if (buf.empty()) {
        return std::nullopt;
    }
    return wide_to_utf8(buf);
}

std::string to_lower_ascii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (const char ch : sv) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

std::string trim_ascii(std::string_view sv) {
    std::size_t start = 0;
    while (start < sv.size() &&
           std::isspace(static_cast<unsigned char>(sv[start])) != 0) {
        ++start;
    }
    std::size_t end = sv.size();
    while (end > start &&
           std::isspace(static_cast<unsigned char>(sv[end - 1])) != 0) {
        --end;
    }
    return std::string(sv.substr(start, end - start));
}

void write_stderr_utf8(std::string_view msg) {
    if (AttachConsole(ATTACH_PARENT_PROCESS) != FALSE) {
        FILE* err_fp = nullptr;
        if (freopen_s(&err_fp, "CONOUT$", "w", stderr) == 0) {
            std::fwrite(msg.data(), 1, msg.size(), stderr);
            std::fflush(stderr);
        }
    }
}

[[noreturn]] void fail_msg(std::string_view msg, int exit_code = 1) {
    const std::string line = "jumpup-launch: error: " + std::string(msg) + "\n";
    write_stderr_utf8(line);
    if (!g_no_browser) {
        const std::wstring wmsg = utf8_to_wide(msg);
        MessageBoxW(nullptr, wmsg.c_str(), L"JumpUp Error", MB_OK | MB_ICONERROR);
    }
    ExitProcess(static_cast<UINT>(exit_code));
}

void show_usage() {
    const wchar_t* usage =
        L"Usage: jumpup-launch [OPTIONS] [MAGNET_URI | TORRENT_FILE | FILE_URI ...]\n\n"
        L"Options:\n"
        L"  --no-browser       Do not open the Web UI in a browser (or set JUMPUP_LAUNCH_NO_BROWSER=1)\n"
        L"  --no-app           Open in a standard browser tab instead of standalone app window (or set JUMPUP_LAUNCH_APP=0)\n"
        L"  --config <path>    Use a specific JumpUp TOML configuration file\n"
        L"  -h, --help         Show this help message and exit\n";
    write_stderr_utf8(wide_to_utf8(usage));
    if (!g_no_browser) {
        MessageBoxW(nullptr, usage, L"JumpUp Launcher", MB_OK | MB_ICONINFORMATION);
    }
}

int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

std::optional<std::string> percent_decode(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (std::size_t i = 0; i < sv.size(); ++i) {
        if (sv[i] == '%') {
            if (i + 2 >= sv.size()) {
                return std::nullopt;
            }
            const int hi = hex_val(sv[i + 1]);
            const int lo = hex_val(sv[i + 2]);
            if (hi < 0 || lo < 0) {
                return std::nullopt;
            }
            const char ch = static_cast<char>((hi << 4) | lo);
            if (ch == '\0') {
                return std::nullopt;
            }
            out.push_back(ch);
            i += 2;
        } else {
            out.push_back(sv[i]);
        }
    }
    return out;
}

std::optional<fs::path> decode_file_uri(std::string_view uri) {
    const std::string lower = to_lower_ascii(uri);
    std::string_view rest;
    if (lower.rfind("file://localhost/", 0) == 0) {
        rest = uri.substr(17);
    } else if (lower.rfind("file:///", 0) == 0) {
        rest = uri.substr(8);
    } else if (lower.rfind("file:/", 0) == 0 && lower.rfind("file://", 0) != 0) {
        rest = uri.substr(6);
    } else {
        return std::nullopt;
    }

    const auto decoded = percent_decode(rest);
    if (!decoded.has_value() || decoded->empty()) {
        return std::nullopt;
    }
    std::string p = *decoded;
    // Strip leading '/' before drive letter (e.g. /C:/foo -> C:/foo).
    if (p.size() >= 3 && p[0] == '/' &&
        std::isalpha(static_cast<unsigned char>(p[1])) != 0 && p[2] == ':') {
        p.erase(p.begin());
    }
    std::replace(p.begin(), p.end(), '/', '\\');
    return fs::path(utf8_to_wide(p));
}

void check_torrent_file(const fs::path& p) {
    std::error_code ec;
    if (!fs::exists(p, ec) || ec) {
        fail_msg("Torrent file not found: " + wide_to_utf8(p.wstring()));
    }
    if (!fs::is_regular_file(p, ec) || ec) {
        fail_msg("Torrent file is not a regular file: " + wide_to_utf8(p.wstring()));
    }
    const auto sz = fs::file_size(p, ec);
    if (ec || sz == 0) {
        fail_msg("Torrent file is empty: " + wide_to_utf8(p.wstring()));
    }
}

struct UiConfig {
    std::string bind = "127.0.0.1";
    uint16_t port = 8080;
    std::string auth_token;
};

std::string extract_toml_string(std::string_view raw) {
    const std::string t = trim_ascii(raw);
    if (t.empty()) {
        return {};
    }
    if (t.front() == '"') {
        std::string out;
        bool esc = false;
        for (std::size_t i = 1; i < t.size(); ++i) {
            const char c = t[i];
            if (esc) {
                switch (c) {
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case '\\': out.push_back('\\'); break;
                    case '"': out.push_back('"'); break;
                    default: out.push_back(c); break;
                }
                esc = false;
            } else if (c == '\\') {
                esc = true;
            } else if (c == '"') {
                return out;
            } else {
                out.push_back(c);
            }
        }
        return {};
    }
    if (t.front() == '\'') {
        const std::size_t end = t.find('\'', 1);
        if (end != std::string::npos) {
            return t.substr(1, end - 1);
        }
    }
    return {};
}

UiConfig parse_ui_config(const fs::path& cfg_path) {
    UiConfig cfg{};
    std::ifstream ifs(cfg_path, std::ios::binary);
    if (!ifs.is_open()) {
        return cfg;
    }
    bool in_ui = false;
    std::string line;
    while (std::getline(ifs, line)) {
        const std::string t = trim_ascii(line);
        if (t.empty() || t.front() == '#') {
            continue;
        }
        if (t.front() == '[') {
            in_ui = (t.rfind("[ui]", 0) == 0) &&
                    (t.size() == 4 ||
                     std::isspace(static_cast<unsigned char>(t[4])) != 0 ||
                     t[4] == '#');
            continue;
        }
        if (!in_ui) {
            continue;
        }
        const std::size_t eq = t.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        const std::string key = trim_ascii(std::string_view(t).substr(0, eq));
        const std::string val_raw = trim_ascii(std::string_view(t).substr(eq + 1));
        if (key == "bind") {
            const std::string v = extract_toml_string(val_raw);
            if (!v.empty()) {
                cfg.bind = v;
            }
        } else if (key == "port") {
            std::string num_str = val_raw;
            const std::size_t hash = num_str.find('#');
            if (hash != std::string::npos) {
                num_str.resize(hash);
            }
            num_str = trim_ascii(num_str);
            if (!num_str.empty() &&
                std::all_of(num_str.begin(), num_str.end(), [](unsigned char ch) {
                    return std::isdigit(ch) != 0;
                })) {
                try {
                    const unsigned long p = std::stoul(num_str);
                    if (p >= 1 && p <= 65535) {
                        cfg.port = static_cast<uint16_t>(p);
                    }
                } catch (...) {
                }
            }
        } else if (key == "auth_token") {
            cfg.auth_token = extract_toml_string(val_raw);
        }
    }
    return cfg;
}

struct NormalizedHosts {
    std::string connect_host;  // without [] for WinHttpConnect
    std::string url_host;      // with [] if IPv6
    std::string browser_url;
    std::string origin_header;
};

NormalizedHosts normalize_ui_hosts(std::string_view raw_bind, uint16_t port) {
    NormalizedHosts h{};
    const std::string lower = to_lower_ascii(raw_bind);
    const bool is_local_domain =
        (lower == "localhost") ||
        (lower.size() > 10 && lower.rfind(".localhost") == lower.size() - 10);

    if (raw_bind.empty() || raw_bind == "0.0.0.0" || is_local_domain) {
        h.connect_host = "127.0.0.1";
        h.url_host = "127.0.0.1";
        h.browser_url = "http://jumpup.localhost:" + std::to_string(port) + "/";
    } else if (raw_bind == "::" || raw_bind == "[::]") {
        h.connect_host = "::1";
        h.url_host = "[::1]";
        h.browser_url = "http://jumpup.localhost:" + std::to_string(port) + "/";
    } else if (raw_bind.size() >= 2 && raw_bind.front() == '[' &&
               raw_bind.back() == ']') {
        h.connect_host = std::string(raw_bind.substr(1, raw_bind.size() - 2));
        h.url_host = std::string(raw_bind);
        h.browser_url = (h.connect_host == "::1")
                            ? ("http://jumpup.localhost:" + std::to_string(port) + "/")
                            : ("http://" + h.url_host + ":" + std::to_string(port) + "/");
    } else if (raw_bind.find(':') != std::string_view::npos) {
        h.connect_host = std::string(raw_bind);
        h.url_host = "[" + h.connect_host + "]";
        h.browser_url = (h.connect_host == "::1")
                            ? ("http://jumpup.localhost:" + std::to_string(port) + "/")
                            : ("http://" + h.url_host + ":" + std::to_string(port) + "/");
    } else {
        h.connect_host = std::string(raw_bind);
        h.url_host = h.connect_host;
        h.browser_url = (h.connect_host == "127.0.0.1")
                            ? ("http://jumpup.localhost:" + std::to_string(port) + "/")
                            : ("http://" + h.url_host + ":" + std::to_string(port) + "/");
    }

    h.origin_header = "http://" + h.url_host + ":" + std::to_string(port);
    return h;
}

class WinHttpHandle {
public:
    explicit WinHttpHandle(HINTERNET h = nullptr) noexcept : h_(h) {}
    ~WinHttpHandle() {
        if (h_ != nullptr) {
            WinHttpCloseHandle(h_);
        }
    }
    WinHttpHandle(const WinHttpHandle&) = delete;
    WinHttpHandle& operator=(const WinHttpHandle&) = delete;
    HINTERNET get() const noexcept { return h_; }
    explicit operator bool() const noexcept { return h_ != nullptr; }

private:
    HINTERNET h_ = nullptr;
};

bool probe_ui_ready(const NormalizedHosts& hosts, uint16_t port) {
    WinHttpHandle session(WinHttpOpen(L"JumpUpLauncher/0.1",
                                      WINHTTP_ACCESS_TYPE_NO_PROXY,
                                      WINHTTP_NO_PROXY_NAME,
                                      WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session) {
        return false;
    }
    WinHttpSetTimeouts(session.get(), 1000, 1000, 1000, 1000);

    const std::wstring whost = utf8_to_wide(hosts.connect_host);
    WinHttpHandle conn(WinHttpConnect(session.get(), whost.c_str(),
                                      static_cast<INTERNET_PORT>(port), 0));
    if (!conn) {
        return false;
    }
    WinHttpHandle req(WinHttpOpenRequest(conn.get(), L"GET",
                                         L"/api/v1/auth/status", nullptr,
                                         WINHTTP_NO_REFERER,
                                         WINHTTP_DEFAULT_ACCEPT_TYPES, 0));
    if (!req) {
        return false;
    }
    if (!WinHttpSendRequest(req.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
        return false;
    }
    if (!WinHttpReceiveResponse(req.get(), nullptr)) {
        return false;
    }
    DWORD status_code = 0;
    DWORD sz = sizeof(status_code);
    if (!WinHttpQueryHeaders(req.get(),
                             WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status_code, &sz,
                             WINHTTP_NO_HEADER_INDEX)) {
        return false;
    }
    return status_code >= 200 && status_code < 400;
}

std::string read_token_file(const fs::path& p) {
    std::error_code ec;
    if (p.empty() || !fs::is_regular_file(p, ec) || ec) {
        return {};
    }
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs.is_open()) {
        return {};
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return trim_ascii(oss.str());
}

std::string json_escape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (const unsigned char ch : s) {
        switch (ch) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (ch < 0x20) {
                    char buf[7];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", ch);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(ch));
                }
                break;
        }
    }
    return out;
}

std::string base64_encode_file(const fs::path& p) {
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs.is_open()) {
        fail_msg("Failed to open torrent file: " + wide_to_utf8(p.wstring()));
    }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(ifs)),
                               std::istreambuf_iterator<char>());
    if (bytes.empty()) {
        fail_msg("Torrent file is empty: " + wide_to_utf8(p.wstring()));
    }

    static constexpr char kTbl[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((bytes.size() + 2) / 3) * 4);
    for (std::size_t i = 0; i < bytes.size(); i += 3) {
        const uint32_t b0 = bytes[i];
        const bool has1 = (i + 1) < bytes.size();
        const bool has2 = (i + 2) < bytes.size();
        const uint32_t b1 = has1 ? bytes[i + 1] : 0;
        const uint32_t b2 = has2 ? bytes[i + 2] : 0;
        const uint32_t triple = (b0 << 16) | (b1 << 8) | b2;
        out.push_back(kTbl[(triple >> 18) & 0x3F]);
        out.push_back(kTbl[(triple >> 12) & 0x3F]);
        out.push_back(has1 ? kTbl[(triple >> 6) & 0x3F] : '=');
        out.push_back(has2 ? kTbl[triple & 0x3F] : '=');
    }
    return out;
}

bool post_json_torrent(const NormalizedHosts& hosts,
                       uint16_t port,
                       const std::string& local_token,
                       const std::string& bearer_token,
                       const std::string& body,
                       std::string& out_error) {
    WinHttpHandle session(WinHttpOpen(L"JumpUpLauncher/0.1",
                                      WINHTTP_ACCESS_TYPE_NO_PROXY,
                                      WINHTTP_NO_PROXY_NAME,
                                      WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session) {
        out_error = "WinHttpOpen failed (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    WinHttpSetTimeouts(session.get(), 3000, 3000, 15000, 15000);

    const std::wstring whost = utf8_to_wide(hosts.connect_host);
    WinHttpHandle conn(WinHttpConnect(session.get(), whost.c_str(),
                                      static_cast<INTERNET_PORT>(port), 0));
    if (!conn) {
        out_error = "WinHttpConnect failed (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    WinHttpHandle req(WinHttpOpenRequest(conn.get(), L"POST",
                                         L"/api/v1/torrents", nullptr,
                                         WINHTTP_NO_REFERER,
                                         WINHTTP_DEFAULT_ACCEPT_TYPES, 0));
    if (!req) {
        out_error = "WinHttpOpenRequest failed (" + std::to_string(GetLastError()) + ")";
        return false;
    }

    std::string headers = "Content-Type: application/json\r\n";
    if (!local_token.empty()) {
        headers += "X-JumpUp-Local-Token: " + local_token + "\r\n";
    }
    if (!bearer_token.empty()) {
        headers += "Authorization: Bearer " + bearer_token + "\r\n";
    }
    const std::wstring wheaders = utf8_to_wide(headers);

    if (!WinHttpSendRequest(req.get(), wheaders.c_str(),
                            static_cast<DWORD>(wheaders.size()),
                            const_cast<char*>(body.data()),
                            static_cast<DWORD>(body.size()),
                            static_cast<DWORD>(body.size()), 0)) {
        out_error = "WinHttpSendRequest failed (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    if (!WinHttpReceiveResponse(req.get(), nullptr)) {
        out_error = "WinHttpReceiveResponse failed (" + std::to_string(GetLastError()) + ")";
        return false;
    }

    DWORD status_code = 0;
    DWORD sz = sizeof(status_code);
    if (!WinHttpQueryHeaders(req.get(),
                             WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status_code, &sz,
                             WINHTTP_NO_HEADER_INDEX)) {
        out_error = "WinHttpQueryHeaders failed";
        return false;
    }

    std::string resp_body;
    DWORD avail = 0;
    while (WinHttpQueryDataAvailable(req.get(), &avail) && avail > 0) {
        std::string chunk(avail, '\0');
        DWORD read_bytes = 0;
        if (WinHttpReadData(req.get(), chunk.data(), avail, &read_bytes) && read_bytes > 0) {
            chunk.resize(read_bytes);
            resp_body += chunk;
        } else {
            break;
        }
    }

    if (status_code < 200 || status_code >= 300) {
        out_error = "HTTP " + std::to_string(status_code) +
                    (resp_body.empty() ? "" : (": " + resp_body));
        return false;
    }
    return true;
}

fs::path get_self_exe_dir() {
    std::wstring buf(32768, L'\0');
    const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    if (len == 0 || len >= buf.size()) {
        return {};
    }
    buf.resize(len);
    return fs::path(buf).parent_path();
}

std::optional<fs::path> find_daemon_exe() {
    const fs::path self_dir = get_self_exe_dir();
    if (!self_dir.empty()) {
        const fs::path sibling = self_dir / L"jumpup.exe";
        std::error_code ec;
        if (fs::is_regular_file(sibling, ec) && !ec) {
            return sibling;
        }
    }
    std::wstring found(32768, L'\0');
    const DWORD n = SearchPathW(nullptr, L"jumpup.exe", nullptr,
                                static_cast<DWORD>(found.size()), found.data(), nullptr);
    if (n > 0 && n < found.size()) {
        found.resize(n);
        return fs::path(found);
    }
    return std::nullopt;
}

std::wstring quote_win_arg(std::wstring_view arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring_view::npos) {
        return std::wstring(arg);
    }
    std::wstring out = L"\"";
    for (auto it = arg.begin();; ++it) {
        std::size_t backslashes = 0;
        while (it != arg.end() && *it == L'\\') {
            ++it;
            ++backslashes;
        }
        if (it == arg.end()) {
            out.append(backslashes * 2, L'\\');
            break;
        } else if (*it == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
        } else {
            out.append(backslashes, L'\\');
            out.push_back(*it);
        }
    }
    out.push_back(L'"');
    return out;
}

void start_daemon_and_wait(const NormalizedHosts& hosts,
                           uint16_t port,
                           const std::optional<fs::path>& config_file) {
    const auto daemon_exe = find_daemon_exe();
    if (!daemon_exe.has_value()) {
        fail_msg("Could not locate jumpup.exe next to jumpup-launch.exe or in PATH.");
    }

    std::wstring cmdline = quote_win_arg(daemon_exe->wstring()) + L" --non-interactive";
    if (config_file.has_value() && !config_file->empty()) {
        cmdline += L" --config " + quote_win_arg(config_file->wstring());
    }

    fs::path log_path;
    if (const auto local_app = get_env_utf8(L"LOCALAPPDATA"); local_app.has_value()) {
        const fs::path state_dir = fs::path(utf8_to_wide(*local_app)) / L"jumpup";
        std::error_code ec;
        fs::create_directories(state_dir, ec);
        log_path = state_dir / L"launcher.log";
    }

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE log_handle = INVALID_HANDLE_VALUE;
    if (!log_path.empty()) {
        log_handle = CreateFileW(log_path.c_str(), GENERIC_WRITE,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                                 CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    }
    if (log_handle == INVALID_HANDLE_VALUE) {
        log_handle = CreateFileW(L"NUL", GENERIC_WRITE,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                                 OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    }
    HANDLE nul_in = CreateFileW(L"NUL", GENERIC_READ,
                                FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = nul_in;
    si.hStdOutput = log_handle;
    si.hStdError = log_handle;

    PROCESS_INFORMATION pi{};
    std::wstring mutable_cmd = cmdline;
    const BOOL ok = CreateProcessW(
        daemon_exe->c_str(), mutable_cmd.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW | DETACHED_PROCESS, nullptr,
        daemon_exe->parent_path().c_str(), &si, &pi);

    if (nul_in != INVALID_HANDLE_VALUE) CloseHandle(nul_in);
    if (log_handle != INVALID_HANDLE_VALUE) CloseHandle(log_handle);

    if (!ok) {
        fail_msg("Failed to launch jumpup.exe (Win32 error " +
                 std::to_string(GetLastError()) + ").");
    }

    int timeout_sec = 15;
    if (const auto env_t = get_env_utf8(L"JUMPUP_LAUNCH_TIMEOUT_SEC"); env_t.has_value()) {
        try {
            const int v = std::stoi(*env_t);
            if (v >= 1 && v <= 120) {
                timeout_sec = v;
            }
        } catch (...) {
        }
    }

    const int max_polls = timeout_sec * 10;
    bool ready = false;
    DWORD exit_code = 0;
    bool exited_early = false;

    for (int i = 0; i < max_polls; ++i) {
        if (probe_ui_ready(hosts, port)) {
            ready = true;
            break;
        }
        if (WaitForSingleObject(pi.hProcess, 0) == WAIT_OBJECT_0) {
            GetExitCodeProcess(pi.hProcess, &exit_code);
            exited_early = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    if (!ready) {
        const std::string log_note =
            log_path.empty() ? "" : (" (log: " + wide_to_utf8(log_path.wstring()) + ")");
        if (exited_early) {
            fail_msg("JumpUp daemon exited early with code " +
                     std::to_string(exit_code) + log_note + ".",
                     static_cast<int>(exit_code == 0 ? 1 : exit_code));
        }
        fail_msg("JumpUp daemon did not become ready within " +
                 std::to_string(timeout_sec) + "s" + log_note + ".");
    }
}

std::optional<fs::path> query_app_paths_reg(HKEY root, const wchar_t* exe_name) {
    const std::wstring subkey =
        std::wstring(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\") +
        exe_name;
    DWORD type = 0;
    wchar_t buf[32768]{};
    DWORD cb = sizeof(buf);
    if (RegGetValueW(root, subkey.c_str(), nullptr, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ,
                     &type, buf, &cb) == ERROR_SUCCESS) {
        fs::path p(buf);
        std::error_code ec;
        if (fs::is_regular_file(p, ec) && !ec) {
            return p;
        }
    }
    return std::nullopt;
}

std::optional<fs::path> find_chromium_browser() {
    struct BrowserCand {
        const wchar_t* exe;
        const wchar_t* rel1;
        const wchar_t* rel2;
    };
    const BrowserCand cands[] = {
        {L"msedge.exe", L"Microsoft\\Edge\\Application\\msedge.exe", nullptr},
        {L"chrome.exe", L"Google\\Chrome\\Application\\chrome.exe", nullptr},
        {L"brave.exe", L"BraveSoftware\\Brave-Browser\\Application\\brave.exe", nullptr},
    };

    const auto pf = get_env_utf8(L"ProgramFiles");
    const auto pf86 = get_env_utf8(L"ProgramFiles(x86)");
    const auto local_app = get_env_utf8(L"LOCALAPPDATA");

    for (const auto& c : cands) {
        if (const auto reg_cu = query_app_paths_reg(HKEY_CURRENT_USER, c.exe); reg_cu) {
            return reg_cu;
        }
        if (const auto reg_lm = query_app_paths_reg(HKEY_LOCAL_MACHINE, c.exe); reg_lm) {
            return reg_lm;
        }
        for (const auto& base_opt : {pf, pf86, local_app}) {
            if (!base_opt.has_value()) {
                continue;
            }
            const fs::path cand = fs::path(utf8_to_wide(*base_opt)) / c.rel1;
            std::error_code ec;
            if (fs::is_regular_file(cand, ec) && !ec) {
                return cand;
            }
        }
    }
    return std::nullopt;
}

void open_browser_ui(const std::string& browser_url) {
    if (g_no_browser) {
        return;
    }
    const std::wstring wurl = utf8_to_wide(browser_url);
    if (g_launch_app) {
        if (const auto browser = find_chromium_browser(); browser.has_value()) {
            std::wstring cmd =
                quote_win_arg(browser->wstring()) + L" --app=" + quote_win_arg(wurl);
            STARTUPINFOW si{};
            si.cb = sizeof(si);
            PROCESS_INFORMATION pi{};
            if (CreateProcessW(browser->c_str(), cmd.data(), nullptr, nullptr, FALSE,
                               DETACHED_PROCESS, nullptr, nullptr, &si, &pi)) {
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
                return;
            }
        }
    }
    ShellExecuteW(nullptr, L"open", wurl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

struct PendingItem {
    bool is_magnet = false;
    std::string magnet_uri;
    fs::path torrent_path;
};

}  // namespace

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    if (const auto env_nb = get_env_utf8(L"JUMPUP_LAUNCH_NO_BROWSER");
        env_nb.has_value() && *env_nb == "1") {
        g_no_browser = true;
    }
    if (const auto env_app = get_env_utf8(L"JUMPUP_LAUNCH_APP");
        env_app.has_value() && *env_app == "0") {
        g_launch_app = false;
    }

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv == nullptr) {
        fail_msg("Failed to parse command line arguments.");
    }

    std::optional<fs::path> cli_config_file;
    std::vector<PendingItem> items;
    bool end_of_opts = false;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = wide_to_utf8(argv[i]);
        if (!end_of_opts) {
            if (arg == "-h" || arg == "--help") {
                LocalFree(argv);
                show_usage();
                return 0;
            }
            if (arg == "--no-browser") {
                g_no_browser = true;
                continue;
            }
            if (arg == "--no-app") {
                g_launch_app = false;
                continue;
            }
            if (arg == "--config") {
                if (i + 1 >= argc) {
                    LocalFree(argv);
                    fail_msg("Option '--config' requires a file path.");
                }
                const std::wstring wval(argv[++i]);
                if (wval.empty()) {
                    LocalFree(argv);
                    fail_msg("Option '--config' requires a non-empty file path.");
                }
                cli_config_file = fs::path(wval);
                continue;
            }
            if (arg.rfind("--config=", 0) == 0) {
                const std::string val = arg.substr(9);
                if (val.empty()) {
                    LocalFree(argv);
                    fail_msg("Option '--config=' requires a non-empty file path.");
                }
                cli_config_file = fs::path(utf8_to_wide(val));
                continue;
            }
            if (arg == "--") {
                end_of_opts = true;
                continue;
            }
            if (!arg.empty() && arg[0] == '-') {
                LocalFree(argv);
                fail_msg("Unknown option: " + arg);
            }
        }

        if (arg.empty()) {
            LocalFree(argv);
            fail_msg("Empty torrent argument.");
        }

        const std::string lower = to_lower_ascii(arg);
        if (lower.rfind("magnet:", 0) == 0) {
            items.push_back(PendingItem{true, arg, {}});
        } else if (lower.rfind("file:", 0) == 0) {
            const auto decoded = decode_file_uri(arg);
            if (!decoded.has_value()) {
                LocalFree(argv);
                fail_msg("Invalid or unsupported file:// URI: " + arg);
            }
            check_torrent_file(*decoded);
            items.push_back(PendingItem{false, {}, *decoded});
        } else if (arg.find("://") != std::string::npos) {
            LocalFree(argv);
            fail_msg("Unsupported URI scheme: " + arg);
        } else {
            const fs::path p(argv[i]);
            check_torrent_file(p);
            items.push_back(PendingItem{false, {}, p});
        }
    }
    LocalFree(argv);

    std::optional<fs::path> config_file;
    std::error_code ec;
    if (cli_config_file.has_value()) {
        if (!fs::is_regular_file(*cli_config_file, ec) || ec) {
            fail_msg("Configuration file not found: " +
                     wide_to_utf8(cli_config_file->wstring()));
        }
        config_file = cli_config_file;
    } else if (const auto env_cfg = get_env_utf8(L"JUMPUP_CONFIG"); env_cfg.has_value()) {
        const fs::path p(utf8_to_wide(*env_cfg));
        if (!fs::is_regular_file(p, ec) || ec) {
            fail_msg("Configuration file not found (%JUMPUP_CONFIG%): " + *env_cfg);
        }
        config_file = p;
    } else {
        if (const auto appdata = get_env_utf8(L"APPDATA"); appdata.has_value()) {
            const fs::path cand = fs::path(utf8_to_wide(*appdata)) / L"jumpup" / L"config.toml";
            if (fs::is_regular_file(cand, ec) && !ec) {
                config_file = cand;
            }
        }
        if (!config_file.has_value()) {
            if (const auto progdata = get_env_utf8(L"ProgramData"); progdata.has_value()) {
                const fs::path cand =
                    fs::path(utf8_to_wide(*progdata)) / L"jumpup" / L"config.toml";
                if (fs::is_regular_file(cand, ec) && !ec) {
                    config_file = cand;
                }
            }
        }
    }

    const UiConfig ui_cfg =
        config_file.has_value() ? parse_ui_config(*config_file) : UiConfig{};
    const NormalizedHosts hosts = normalize_ui_hosts(ui_cfg.bind, ui_cfg.port);

    if (!probe_ui_ready(hosts, ui_cfg.port)) {
        start_daemon_and_wait(hosts, ui_cfg.port, config_file);
    }

    std::vector<fs::path> token_dirs;
    if (config_file.has_value() && !config_file->parent_path().empty()) {
        token_dirs.push_back(config_file->parent_path());
    }
    if (const auto appdata = get_env_utf8(L"APPDATA"); appdata.has_value()) {
        token_dirs.push_back(fs::path(utf8_to_wide(*appdata)) / L"jumpup");
    }
    if (const auto local_app = get_env_utf8(L"LOCALAPPDATA"); local_app.has_value()) {
        token_dirs.push_back(fs::path(utf8_to_wide(*local_app)) / L"jumpup");
    }

    std::string local_token;
    for (const auto& dir : token_dirs) {
        local_token = read_token_file(dir / L"local.token");
        if (!local_token.empty()) {
            break;
        }
    }

    std::string bearer_token = ui_cfg.auth_token;
    if (bearer_token.empty()) {
        for (const auto& dir : token_dirs) {
            bearer_token = read_token_file(dir / L"ui.token");
            if (!bearer_token.empty()) {
                break;
            }
        }
    }
    if (bearer_token.empty() && !local_token.empty()) {
        bearer_token = local_token;
    }

    for (const auto& item : items) {
        std::string payload;
        if (item.is_magnet) {
            payload = "{\"magnet_uri\":\"" + json_escape(item.magnet_uri) + "\"}";
        } else {
            payload = "{\"torrent_base64\":\"" + base64_encode_file(item.torrent_path) + "\"}";
        }
        std::string err;
        if (!post_json_torrent(hosts, ui_cfg.port, local_token, bearer_token, payload, err)) {
            fail_msg("Failed to submit torrent to " + hosts.origin_header + ": " + err);
        }
    }

    open_browser_ui(hosts.browser_url);
    return 0;
}
