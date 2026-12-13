#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>

#include <errno.h>
#include <fcntl.h>
#include <mach-o/dyld.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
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

std::optional<std::string> get_env_nonempty(const char* name) {
    const char* v = std::getenv(name);
    if (v == nullptr || v[0] == '\0') {
        return std::nullopt;
    }
    return std::string(v);
}

[[noreturn]] void fail_msg(std::string_view msg, int exit_code = 1) {
    std::fprintf(stderr, "jumpup-launch: error: %s\n", std::string(msg).c_str());
    if (!g_no_browser && NSApp != nil) {
        @autoreleasepool {
            NSAlert* alert = [[NSAlert alloc] init];
            alert.alertStyle = NSAlertStyleCritical;
            alert.messageText = @"JumpUp Error";
            alert.informativeText =
                [NSString stringWithUTF8String:std::string(msg).c_str()];
            [alert runModal];
        }
    }
    std::exit(exit_code);
}

void print_usage() {
    std::printf(
        "Usage: jumpup-launch [OPTIONS] [MAGNET_URI | TORRENT_FILE | FILE_URI ...]\n"
        "\n"
        "Options:\n"
        "  --no-browser       Do not open the Web UI in a browser (or set JUMPUP_LAUNCH_NO_BROWSER=1)\n"
        "  --no-app           Open in a standard browser tab instead of standalone app window (or set JUMPUP_LAUNCH_APP=0)\n"
        "  --config <path>    Use a specific JumpUp TOML configuration file\n"
        "  -h, --help         Show this help message and exit\n");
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
        rest = uri.substr(16);  // keep leading '/'
    } else if (lower.rfind("file:///", 0) == 0) {
        rest = uri.substr(7);   // keep leading '/'
    } else if (lower.rfind("file:/", 0) == 0 && lower.rfind("file://", 0) != 0) {
        rest = uri.substr(5);
    } else {
        return std::nullopt;
    }

    const auto decoded = percent_decode(rest);
    if (!decoded.has_value() || decoded->empty()) {
        return std::nullopt;
    }
    return fs::path(*decoded);
}

void check_torrent_file(const fs::path& p) {
    std::error_code ec;
    if (!fs::exists(p, ec) || ec) {
        fail_msg("Torrent file not found: " + p.string());
    }
    if (!fs::is_regular_file(p, ec) || ec || ::access(p.c_str(), R_OK) != 0) {
        fail_msg("Torrent file is not readable: " + p.string());
    }
    const auto sz = fs::file_size(p, ec);
    if (ec || sz == 0) {
        fail_msg("Torrent file is empty: " + p.string());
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

struct NormalizedUrls {
    std::string ui_url;
    std::string browser_url;
};

NormalizedUrls normalize_ui_urls(std::string_view raw_bind, uint16_t port) {
    NormalizedUrls u{};
    const std::string lower = to_lower_ascii(raw_bind);
    const bool is_local_domain =
        (lower == "localhost") ||
        (lower.size() > 10 && lower.rfind(".localhost") == lower.size() - 10);

    std::string url_host;
    bool use_jumpup_localhost = false;
    if (raw_bind.empty() || raw_bind == "0.0.0.0" || is_local_domain) {
        url_host = "127.0.0.1";
        use_jumpup_localhost = true;
    } else if (raw_bind == "::" || raw_bind == "[::]") {
        url_host = "[::1]";
        use_jumpup_localhost = true;
    } else if (raw_bind.size() >= 2 && raw_bind.front() == '[' &&
               raw_bind.back() == ']') {
        url_host = std::string(raw_bind);
        use_jumpup_localhost = (url_host == "[::1]");
    } else if (raw_bind.find(':') != std::string_view::npos) {
        url_host = "[" + std::string(raw_bind) + "]";
        use_jumpup_localhost = (raw_bind == "::1");
    } else {
        url_host = std::string(raw_bind);
        use_jumpup_localhost = (url_host == "127.0.0.1");
    }

    u.ui_url = "http://" + url_host + ":" + std::to_string(port);
    u.browser_url = use_jumpup_localhost
                        ? ("http://jumpup.localhost:" + std::to_string(port) + "/")
                        : (u.ui_url + "/");
    return u;
}

bool probe_ui_ready(const std::string& ui_url) {
    @autoreleasepool {
        NSString* urlStr = [NSString
            stringWithUTF8String:(ui_url + "/api/v1/auth/status").c_str()];
        NSURL* url = [NSURL URLWithString:urlStr];
        if (url == nil) {
            return false;
        }
        NSMutableURLRequest* req =
            [NSMutableURLRequest requestWithURL:url
                                    cachePolicy:NSURLRequestReloadIgnoringLocalCacheData
                                timeoutInterval:1.0];
        req.HTTPMethod = @"GET";

        dispatch_semaphore_t sem = dispatch_semaphore_create(0);
        __block BOOL ready = NO;
        NSURLSessionConfiguration* cfg =
            [NSURLSessionConfiguration ephemeralSessionConfiguration];
        cfg.timeoutIntervalForRequest = 1.0;
        cfg.timeoutIntervalForResource = 1.0;
        NSURLSession* session = [NSURLSession sessionWithConfiguration:cfg];
        NSURLSessionDataTask* task = [session
            dataTaskWithRequest:req
              completionHandler:^(NSData*, NSURLResponse* response, NSError* error) {
                  if (error == nil &&
                      [response isKindOfClass:[NSHTTPURLResponse class]]) {
                      NSInteger code = [(NSHTTPURLResponse*)response statusCode];
                      if (code >= 200 && code < 400) {
                          ready = YES;
                      }
                  }
                  dispatch_semaphore_signal(sem);
              }];
        [task resume];
        dispatch_semaphore_wait(
            sem, dispatch_time(DISPATCH_TIME_NOW, (int64_t)(1500 * NSEC_PER_MSEC)));
        [session invalidateAndCancel];
        return ready == YES;
    }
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
        fail_msg("Failed to open torrent file: " + p.string());
    }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(ifs)),
                               std::istreambuf_iterator<char>());
    if (bytes.empty()) {
        fail_msg("Torrent file is empty: " + p.string());
    }
    @autoreleasepool {
        NSData* data = [NSData dataWithBytes:bytes.data() length:bytes.size()];
        NSString* b64 = [data base64EncodedStringWithOptions:0];
        return std::string([b64 UTF8String]);
    }
}

bool post_json_torrent(const std::string& ui_url,
                       const std::string& local_token,
                       const std::string& bearer_token,
                       const std::string& body,
                       std::string& out_error) {
    @autoreleasepool {
        NSString* urlStr =
            [NSString stringWithUTF8String:(ui_url + "/api/v1/torrents").c_str()];
        NSURL* url = [NSURL URLWithString:urlStr];
        if (url == nil) {
            out_error = "Invalid URL";
            return false;
        }
        NSMutableURLRequest* req =
            [NSMutableURLRequest requestWithURL:url
                                    cachePolicy:NSURLRequestReloadIgnoringLocalCacheData
                                timeoutInterval:15.0];
        req.HTTPMethod = @"POST";
        [req setValue:@"application/json" forHTTPHeaderField:@"Content-Type"];
        if (!local_token.empty()) {
            [req setValue:[NSString stringWithUTF8String:local_token.c_str()]
                forHTTPHeaderField:@"X-JumpUp-Local-Token"];
        }
        if (!bearer_token.empty()) {
            const std::string auth = "Bearer " + bearer_token;
            [req setValue:[NSString stringWithUTF8String:auth.c_str()]
                forHTTPHeaderField:@"Authorization"];
        }
        req.HTTPBody = [NSData dataWithBytes:body.data() length:body.size()];

        dispatch_semaphore_t sem = dispatch_semaphore_create(0);
        __block BOOL ok = NO;
        __block std::string err_copy;
        NSURLSessionConfiguration* cfg =
            [NSURLSessionConfiguration ephemeralSessionConfiguration];
        cfg.timeoutIntervalForRequest = 15.0;
        cfg.timeoutIntervalForResource = 15.0;
        NSURLSession* session = [NSURLSession sessionWithConfiguration:cfg];
        NSURLSessionDataTask* task = [session
            dataTaskWithRequest:req
              completionHandler:^(NSData* data, NSURLResponse* response, NSError* error) {
                  if (error != nil) {
                      err_copy = [[error localizedDescription] UTF8String];
                  } else if ([response isKindOfClass:[NSHTTPURLResponse class]]) {
                      NSInteger code = [(NSHTTPURLResponse*)response statusCode];
                      if (code >= 200 && code < 300) {
                          ok = YES;
                      } else {
                          std::string body_str;
                          if (data != nil && data.length > 0) {
                              body_str.assign(
                                  static_cast<const char*>(data.bytes), data.length);
                          }
                          err_copy = "HTTP " + std::to_string(code) +
                                     (body_str.empty() ? "" : (": " + body_str));
                      }
                  } else {
                      err_copy = "Unexpected HTTP response";
                  }
                  dispatch_semaphore_signal(sem);
              }];
        [task resume];
        dispatch_semaphore_wait(
            sem, dispatch_time(DISPATCH_TIME_NOW, (int64_t)(16 * NSEC_PER_SEC)));
        [session invalidateAndCancel];
        if (!ok) {
            out_error = err_copy.empty() ? "Request timed out" : err_copy;
            return false;
        }
        return true;
    }
}

fs::path get_self_exe_dir() {
    uint32_t size = 0;
    (void)_NSGetExecutablePath(nullptr, &size);
    if (size == 0) {
        return {};
    }
    std::string buf(size, '\0');
    if (_NSGetExecutablePath(buf.data(), &size) != 0) {
        return {};
    }
    std::error_code ec;
    const fs::path canon = fs::weakly_canonical(fs::path(buf.c_str()), ec);
    return (!ec && !canon.empty()) ? canon.parent_path()
                                   : fs::path(buf.c_str()).parent_path();
}

std::optional<fs::path> find_daemon_binary() {
    const fs::path self_dir = get_self_exe_dir();
    if (!self_dir.empty()) {
        const fs::path sibling = self_dir / "jumpup";
        if (::access(sibling.c_str(), X_OK) == 0 && !fs::is_directory(sibling)) {
            return sibling;
        }
    }
#ifdef JUMPUP_INSTALL_BINDIR
    {
        const fs::path inst = fs::path(JUMPUP_INSTALL_BINDIR) / "jumpup";
        if (::access(inst.c_str(), X_OK) == 0 && !fs::is_directory(inst)) {
            return inst;
        }
    }
#endif
    if (const auto path_env = get_env_nonempty("PATH"); path_env.has_value()) {
        std::stringstream ss(*path_env);
        std::string dir;
        while (std::getline(ss, dir, ':')) {
            if (dir.empty()) continue;
            const fs::path cand = fs::path(dir) / "jumpup";
            if (::access(cand.c_str(), X_OK) == 0 && !fs::is_directory(cand)) {
                return cand;
            }
        }
    }
    return std::nullopt;
}

bool try_launchctl_start() {
    const std::string domain = "gui/" + std::to_string(static_cast<unsigned long>(::getuid()));
    const std::string target = domain + "/org.jumpup.daemon";

    // Check whether org.jumpup.daemon LaunchAgent is loaded.
    const pid_t check_pid = ::fork();
    if (check_pid == 0) {
        const int devnull = ::open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            (void)::dup2(devnull, STDOUT_FILENO);
            (void)::dup2(devnull, STDERR_FILENO);
            if (devnull > STDERR_FILENO) ::close(devnull);
        }
        const char* argv[] = {"/bin/launchctl", "print", target.c_str(), nullptr};
        ::execv("/bin/launchctl", const_cast<char* const*>(argv));
        ::_exit(127);
    }
    int st = 0;
    if (check_pid > 0 && ::waitpid(check_pid, &st, 0) > 0 &&
        WIFEXITED(st) && WEXITSTATUS(st) == 0) {
        const pid_t kick_pid = ::fork();
        if (kick_pid == 0) {
            const int devnull = ::open("/dev/null", O_RDWR);
            if (devnull >= 0) {
                (void)::dup2(devnull, STDOUT_FILENO);
                (void)::dup2(devnull, STDERR_FILENO);
                if (devnull > STDERR_FILENO) ::close(devnull);
            }
            const char* argv[] = {"/bin/launchctl", "kickstart", target.c_str(), nullptr};
            ::execv("/bin/launchctl", const_cast<char* const*>(argv));
            ::_exit(127);
        }
        if (kick_pid > 0 && ::waitpid(kick_pid, &st, 0) > 0 &&
            WIFEXITED(st) && WEXITSTATUS(st) == 0) {
            return true;
        }
    }
    return false;
}

void start_daemon_and_wait(const std::string& ui_url,
                           const std::optional<fs::path>& config_file,
                           bool explicit_config) {
    pid_t daemon_pid = -1;
    fs::path log_file;

    const bool started_via_launchd = !explicit_config && try_launchctl_start();
    if (!started_via_launchd) {
        const auto daemon_bin = find_daemon_binary();
        if (!daemon_bin.has_value()) {
            fail_msg("Could not locate jumpup daemon binary.");
        }

        if (const auto home = get_env_nonempty("HOME"); home.has_value()) {
            const fs::path log_dir = fs::path(*home) / "Library" / "Logs";
            std::error_code ec;
            fs::create_directories(log_dir, ec);
            log_file = log_dir / "jumpup-launcher.log";
        }

        daemon_pid = ::fork();
        if (daemon_pid < 0) {
            fail_msg("Failed to fork jumpup daemon process.");
        }
        if (daemon_pid == 0) {
            (void)::setsid();
            const int devnull = ::open("/dev/null", O_RDONLY);
            if (devnull >= 0) {
                (void)::dup2(devnull, STDIN_FILENO);
                if (devnull > STDERR_FILENO) ::close(devnull);
            }
            int log_fd = -1;
            if (!log_file.empty()) {
                log_fd = ::open(log_file.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
            }
            if (log_fd < 0) {
                log_fd = ::open("/dev/null", O_WRONLY);
            }
            if (log_fd >= 0) {
                (void)::dup2(log_fd, STDOUT_FILENO);
                (void)::dup2(log_fd, STDERR_FILENO);
                if (log_fd > STDERR_FILENO) ::close(log_fd);
            }

            std::vector<std::string> args = {daemon_bin->string(), "--non-interactive"};
            if (config_file.has_value() && fs::is_regular_file(*config_file)) {
                args.push_back("--config");
                args.push_back(config_file->string());
            }
            std::vector<char*> c_args;
            c_args.reserve(args.size() + 1);
            for (auto& a : args) {
                c_args.push_back(a.data());
            }
            c_args.push_back(nullptr);
            ::execv(daemon_bin->c_str(), c_args.data());
            ::_exit(127);
        }
    }

    int timeout_sec = 15;
    if (const auto env_t = get_env_nonempty("JUMPUP_LAUNCH_TIMEOUT_SEC"); env_t.has_value()) {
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
    int daemon_rc = 0;
    bool daemon_exited = false;

    for (int i = 0; i < max_polls; ++i) {
        if (probe_ui_ready(ui_url)) {
            ready = true;
            break;
        }
        if (daemon_pid > 0) {
            int st = 0;
            const pid_t r = ::waitpid(daemon_pid, &st, WNOHANG);
            if (r == daemon_pid) {
                daemon_exited = true;
                daemon_rc = WIFEXITED(st) ? WEXITSTATUS(st) : 1;
                break;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    if (!ready) {
        const std::string log_note =
            log_file.empty() ? "" : (" (log: " + log_file.string() + ")");
        if (daemon_exited) {
            fail_msg("JumpUp daemon exited early with code " +
                     std::to_string(daemon_rc) + log_note + ".",
                     daemon_rc == 0 ? 1 : daemon_rc);
        }
        fail_msg("JumpUp daemon failed to start at " + ui_url + " within " +
                 std::to_string(timeout_sec) + "s" + log_note + ".");
    }
}

std::optional<fs::path> find_chromium_browser() {
    std::vector<fs::path> candidates = {
        "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome",
        "/Applications/Brave Browser.app/Contents/MacOS/Brave Browser",
        "/Applications/Microsoft Edge.app/Contents/MacOS/Microsoft Edge",
        "/Applications/Chromium.app/Contents/MacOS/Chromium",
    };
    if (const auto home = get_env_nonempty("HOME"); home.has_value()) {
        const fs::path user_apps = fs::path(*home) / "Applications";
        candidates.push_back(user_apps / "Google Chrome.app/Contents/MacOS/Google Chrome");
        candidates.push_back(user_apps / "Brave Browser.app/Contents/MacOS/Brave Browser");
        candidates.push_back(user_apps / "Microsoft Edge.app/Contents/MacOS/Microsoft Edge");
        candidates.push_back(user_apps / "Chromium.app/Contents/MacOS/Chromium");
    }
    for (const auto& c : candidates) {
        if (::access(c.c_str(), X_OK) == 0 && !fs::is_directory(c)) {
            return c;
        }
    }
    return std::nullopt;
}

void open_browser_ui(const std::string& browser_url) {
    if (g_no_browser) {
        return;
    }
    if (g_launch_app) {
        if (const auto browser = find_chromium_browser(); browser.has_value()) {
            const std::string app_arg = "--app=" + browser_url;
            const pid_t pid = ::fork();
            if (pid == 0) {
                (void)::setsid();
                const int devnull = ::open("/dev/null", O_RDWR);
                if (devnull >= 0) {
                    (void)::dup2(devnull, STDIN_FILENO);
                    (void)::dup2(devnull, STDOUT_FILENO);
                    (void)::dup2(devnull, STDERR_FILENO);
                    if (devnull > STDERR_FILENO) ::close(devnull);
                }
                std::string exe = browser->string();
                std::string arg1 = app_arg;
                char* const argv[] = {exe.data(), arg1.data(), nullptr};
                ::execv(exe.c_str(), argv);
                ::_exit(127);
            }
            if (pid > 0) {
                return;
            }
        }
    }

    @autoreleasepool {
        NSURL* url = [NSURL URLWithString:[NSString stringWithUTF8String:browser_url.c_str()]];
        if (url != nil && [[NSWorkspace sharedWorkspace] openURL:url]) {
            return;
        }
    }

    const pid_t pid = ::fork();
    if (pid == 0) {
        std::string url = browser_url;
        char* const argv[] = {const_cast<char*>("/usr/bin/open"), url.data(), nullptr};
        ::execv("/usr/bin/open", argv);
        ::_exit(127);
    }
}

struct PendingItem {
    bool is_magnet = false;
    std::string magnet_uri;
    fs::path torrent_path;
};

struct LaunchContext {
    std::optional<fs::path> cli_config_file;
    std::mutex mu;
    std::vector<PendingItem> items;
    bool executed = false;

    void enqueue_raw_arg(const std::string& arg) {
        if (arg.empty()) {
            fail_msg("Empty torrent argument.");
        }
        const std::string lower = to_lower_ascii(arg);
        std::lock_guard<std::mutex> lk(mu);
        if (lower.rfind("magnet:", 0) == 0) {
            items.push_back(PendingItem{true, arg, {}});
        } else if (lower.rfind("file:", 0) == 0) {
            const auto decoded = decode_file_uri(arg);
            if (!decoded.has_value()) {
                fail_msg("Invalid or unsupported file:// URI: " + arg);
            }
            check_torrent_file(*decoded);
            items.push_back(PendingItem{false, {}, *decoded});
        } else if (arg.find("://") != std::string::npos) {
            fail_msg("Unsupported URI scheme: " + arg);
        } else {
            const fs::path p(arg);
            check_torrent_file(p);
            items.push_back(PendingItem{false, {}, p});
        }
    }
};

void execute_launch(LaunchContext& ctx) {
    std::vector<PendingItem> to_submit;
    {
        std::lock_guard<std::mutex> lk(ctx.mu);
        to_submit.swap(ctx.items);
        ctx.executed = true;
    }

    std::optional<fs::path> config_file;
    bool explicit_config = false;
    std::error_code ec;

    if (ctx.cli_config_file.has_value()) {
        if (!fs::is_regular_file(*ctx.cli_config_file, ec) || ec) {
            fail_msg("Configuration file not found: " + ctx.cli_config_file->string());
        }
        config_file = ctx.cli_config_file;
        explicit_config = true;
    } else if (const auto env_cfg = get_env_nonempty("JUMPUP_CONFIG"); env_cfg.has_value()) {
        const fs::path p(*env_cfg);
        if (!fs::is_regular_file(p, ec) || ec) {
            fail_msg("Configuration file not found ($JUMPUP_CONFIG): " + *env_cfg);
        }
        config_file = p;
        explicit_config = true;
    } else {
        std::vector<fs::path> cfg_cands;
        if (const auto xdg = get_env_nonempty("XDG_CONFIG_HOME"); xdg.has_value()) {
            cfg_cands.push_back(fs::path(*xdg) / "jumpup" / "config.toml");
        }
        if (const auto home = get_env_nonempty("HOME"); home.has_value()) {
            cfg_cands.push_back(fs::path(*home) / ".config" / "jumpup" / "config.toml");
            cfg_cands.push_back(fs::path(*home) / "Library" / "Application Support" /
                                "jumpup" / "config.toml");
        }
        cfg_cands.push_back("/etc/jumpup/config.toml");
        for (const auto& cand : cfg_cands) {
            if (fs::is_regular_file(cand, ec) && !ec) {
                config_file = cand;
                break;
            }
        }
    }

    const UiConfig ui_cfg =
        config_file.has_value() ? parse_ui_config(*config_file) : UiConfig{};
    const NormalizedUrls urls = normalize_ui_urls(ui_cfg.bind, ui_cfg.port);

    if (!probe_ui_ready(urls.ui_url)) {
        start_daemon_and_wait(urls.ui_url, config_file, explicit_config);
    }

    std::vector<fs::path> token_dirs;
    if (const auto xdg_rt = get_env_nonempty("XDG_RUNTIME_DIR"); xdg_rt.has_value()) {
        token_dirs.push_back(fs::path(*xdg_rt) / "jumpup");
    }
    if (config_file.has_value() && !config_file->parent_path().empty()) {
        token_dirs.push_back(config_file->parent_path());
    }
    if (const auto xdg = get_env_nonempty("XDG_CONFIG_HOME"); xdg.has_value()) {
        token_dirs.push_back(fs::path(*xdg) / "jumpup");
    }
    if (const auto home = get_env_nonempty("HOME"); home.has_value()) {
        token_dirs.push_back(fs::path(*home) / ".config" / "jumpup");
        token_dirs.push_back(fs::path(*home) / "Library" / "Application Support" /
                             "jumpup");
    }
    if (const auto tmpdir = get_env_nonempty("TMPDIR"); tmpdir.has_value()) {
        token_dirs.push_back(fs::path(*tmpdir) / "jumpup");
    }

    std::string local_token;
    for (const auto& dir : token_dirs) {
        local_token = read_token_file(dir / "local.token");
        if (!local_token.empty()) {
            break;
        }
    }

    std::string bearer_token = ui_cfg.auth_token;
    if (bearer_token.empty()) {
        for (const auto& dir : token_dirs) {
            bearer_token = read_token_file(dir / "ui.token");
            if (!bearer_token.empty()) {
                break;
            }
        }
    }
    if (bearer_token.empty() && !local_token.empty()) {
        bearer_token = local_token;
    }

    for (const auto& item : to_submit) {
        std::string payload;
        if (item.is_magnet) {
            payload = "{\"magnet_uri\":\"" + json_escape(item.magnet_uri) + "\"}";
        } else {
            payload = "{\"torrent_base64\":\"" + base64_encode_file(item.torrent_path) + "\"}";
        }
        std::string err;
        if (!post_json_torrent(urls.ui_url, local_token, bearer_token, payload, err)) {
            fail_msg("Failed to submit torrent to " + urls.ui_url + ": " + err);
        }
    }

    open_browser_ui(urls.browser_url);
}

}  // namespace

@interface JumpUpLaunchDelegate : NSObject <NSApplicationDelegate>
@property(nonatomic, assign) LaunchContext* ctx;
@end

@implementation JumpUpLaunchDelegate

- (void)application:(NSApplication*)application openURLs:(NSArray<NSURL*>*)urls {
    (void)application;
    if (self.ctx == nullptr) return;
    for (NSURL* url in urls) {
        NSString* abs = url.isFileURL ? url.path : url.absoluteString;
        if (abs != nil && abs.length > 0) {
            self.ctx->enqueue_raw_arg(std::string([abs UTF8String]));
        }
    }
}

- (BOOL)application:(NSApplication*)sender openFile:(NSString*)filename {
    (void)sender;
    if (self.ctx != nullptr && filename != nil && filename.length > 0) {
        self.ctx->enqueue_raw_arg(std::string([filename UTF8String]));
        return YES;
    }
    return NO;
}

- (void)application:(NSApplication*)sender openFiles:(NSArray<NSString*>*)filenames {
    if (self.ctx != nullptr) {
        for (NSString* fn in filenames) {
            if (fn != nil && fn.length > 0) {
                self.ctx->enqueue_raw_arg(std::string([fn UTF8String]));
            }
        }
    }
    [sender replyToOpenOrPrint:NSApplicationDelegateReplySuccess];
}

- (void)applicationDidFinishLaunching:(NSNotification*)notification {
    (void)notification;
    dispatch_after(
        dispatch_time(DISPATCH_TIME_NOW, (int64_t)(250 * NSEC_PER_MSEC)),
        dispatch_get_main_queue(), ^{
            if (self.ctx != nullptr) {
                execute_launch(*self.ctx);
            }
            [NSApp terminate:nil];
        });
}

@end

int main(int argc, char* argv[]) {
    if (const auto env_nb = get_env_nonempty("JUMPUP_LAUNCH_NO_BROWSER");
        env_nb.has_value() && *env_nb == "1") {
        g_no_browser = true;
    }
    if (const auto env_app = get_env_nonempty("JUMPUP_LAUNCH_APP");
        env_app.has_value() && *env_app == "0") {
        g_launch_app = false;
    }

    LaunchContext ctx;
    bool end_of_opts = false;
    bool has_cli_args = false;

    for (int i = 1; i < argc; ++i) {
        if (argv[i] == nullptr) continue;
        const std::string arg(argv[i]);
        // LaunchServices passes -psn_0_... when opening an .app bundle.
        if (arg.rfind("-psn_", 0) == 0) {
            continue;
        }
        has_cli_args = true;
        if (!end_of_opts) {
            if (arg == "-h" || arg == "--help") {
                print_usage();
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
                if (i + 1 >= argc || argv[i + 1] == nullptr || argv[i + 1][0] == '\0') {
                    fail_msg("Option '--config' requires a non-empty file path.");
                }
                ctx.cli_config_file = fs::path(argv[++i]);
                continue;
            }
            if (arg.rfind("--config=", 0) == 0) {
                const std::string val = arg.substr(9);
                if (val.empty()) {
                    fail_msg("Option '--config=' requires a non-empty file path.");
                }
                ctx.cli_config_file = fs::path(val);
                continue;
            }
            if (arg == "--") {
                end_of_opts = true;
                continue;
            }
            if (!arg.empty() && arg[0] == '-') {
                fail_msg("Unknown option: " + arg);
            }
        }
        ctx.enqueue_raw_arg(arg);
    }

    // If invoked directly from CLI with explicit options or items, run synchronously
    // so headless/SSH invocations do not depend on WindowServer/NSApplication.
    if (has_cli_args) {
        execute_launch(ctx);
        return 0;
    }

    @autoreleasepool {
        NSApplication* app = [NSApplication sharedApplication];
        [app setActivationPolicy:NSApplicationActivationPolicyAccessory];
        JumpUpLaunchDelegate* delegate = [[JumpUpLaunchDelegate alloc] init];
        delegate.ctx = &ctx;
        app.delegate = delegate;
        [app run];
    }
    return 0;
}
