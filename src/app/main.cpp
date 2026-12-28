#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#endif

#include "jumpup/bw_meter/bw_meter.hpp"
#include "jumpup/common/crypto.hpp"
#include "jumpup/common/types.hpp"
#include "jumpup/config/config.hpp"
#include "jumpup/config/config_manager.hpp"
#include "jumpup/diag/alerts.hpp"
#include "jumpup/diag/diagnostics.hpp"
#include "jumpup/diag/error_formatter.hpp"
#include "jumpup/diag/logger.hpp"
#include "jumpup/health_mon/health_mon.hpp"
#include "jumpup/mptcp/mptcp.hpp"
#include "jumpup/net_discover/net_discover.hpp"
#include "jumpup/peer_sched/peer_sched.hpp"
#include "jumpup/piece_sched/piece_sched.hpp"
#include "jumpup/platform/notifications.hpp"
#include "jumpup/platform/platform.hpp"
#include "jumpup/platform/tray.hpp"
#include "jumpup/recovery_mgr/recovery_mgr.hpp"
#include "jumpup/stats/stats.hpp"
#include "jumpup/stats/telemetry_stream.hpp"
#include "jumpup/ui/ui_server.hpp"
#include "jumpup/verifier/verifier.hpp"

#if JUMPUP_HAS_ENGINE
#include "jumpup/engine/engine.hpp"
#endif

#if defined(__linux__)
#include "jumpup/nethelper/client.hpp"
#include "jumpup/nethelper/protocol.hpp"
#include "jumpup/steer/steer_policy_bridge.hpp"
#endif

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include <io.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <shellapi.h>
#else
#include <arpa/inet.h>
#include <csignal>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#if defined(__APPLE__)
namespace jumpup::platform::detail {
bool pump_macos_tray_events(int timeout_ms) noexcept;
}
#endif

namespace jumpup::app {

struct CliOptions {
    std::optional<std::filesystem::path> config_path{};
    std::optional<std::string> ui_bind{};
    std::optional<uint16_t> ui_port{};
    bool non_interactive = false;
    std::optional<std::filesystem::path> nethelper_socket_path{};
    bool no_pkexec = false;
    std::optional<uint32_t> pf_uid{};
};

struct CliParseResult {
    bool exit_early = false;
    int exit_code = 0;
    std::string stdout_text{};
    CliOptions options{};
};

struct DaemonRuntimeOptions {
    std::string executable_path{};
    bool enable_platform_route_antileak = true;
    std::chrono::milliseconds loop_interval{500};
    std::chrono::milliseconds ui_ws_push_interval{1000};
    std::optional<std::filesystem::path> config_save_path{};
    // When CLI --ui-bind or --ui-port overrides the config file at runtime,
    // preserve the persisted config file's ui.bind / ui.port values on auto-save
    // so ephemeral CLI flags do not clobber config.toml.
    std::optional<std::string> persisted_ui_bind_override{};
    std::optional<uint16_t> persisted_ui_port_override{};
    std::optional<std::filesystem::path> state_dir{};
    bool enable_state_persistence = false;
    bool enable_nethelper = true;
    std::optional<std::filesystem::path> nethelper_socket_path{};
    bool allow_pkexec_fallback = true;
    std::optional<std::string> xdg_runtime_dir_override{};
    std::optional<std::string> win_appdata_override{};
    std::optional<std::string> win_local_appdata_override{};
    std::optional<uint32_t> pf_uid{};
};

inline constexpr uint64_t kDiskCriticalFreeBytes = 64ULL * 1024ULL * 1024ULL;

[[nodiscard]] inline ui::DiskStatusSnapshot query_disk_status_portable(
    const std::filesystem::path& target_dir,
    uint64_t warn_threshold_bytes) {
    ui::DiskStatusSnapshot out{};
    out.path = target_dir.string();
    out.warn_threshold_bytes = warn_threshold_bytes;
    out.status = "unknown";

    if (target_dir.empty()) {
        out.error = "save_dir is empty";
        return out;
    }

    std::filesystem::path probe = target_dir.lexically_normal();
    if (probe.is_relative()) {
        std::error_code abs_ec;
        const auto abs_p = std::filesystem::absolute(probe, abs_ec);
        if (!abs_ec && !abs_p.empty()) {
            probe = abs_p.lexically_normal();
        }
    }

    std::filesystem::path existing_dir;
    for (int depth = 0; depth < 256 && !probe.empty(); ++depth) {
        std::error_code ex_ec;
        if (std::filesystem::exists(probe, ex_ec) && !ex_ec) {
            std::error_code dir_ec;
            if (std::filesystem::is_directory(probe, dir_ec) && !dir_ec) {
                existing_dir = probe;
                break;
            }
        }
        const auto parent = probe.parent_path();
        if (parent.empty() || parent == probe) {
            break;
        }
        probe = parent;
    }

    if (existing_dir.empty()) {
        out.error = "No existing ancestor directory found";
        return out;
    }

    std::error_code sp_ec;
    const auto sp = std::filesystem::space(existing_dir, sp_ec);
    if (sp_ec || sp.capacity == static_cast<std::uintmax_t>(-1) ||
        sp.available == static_cast<std::uintmax_t>(-1)) {
        out.error = sp_ec ? sp_ec.message() : "filesystem space unavailable";
        return out;
    }

    out.available_bytes = static_cast<uint64_t>(sp.available);
    out.total_bytes = static_cast<uint64_t>(sp.capacity);
    if (out.available_bytes < kDiskCriticalFreeBytes) {
        out.status = "full";
    } else if (warn_threshold_bytes > 0u &&
               out.available_bytes < warn_threshold_bytes) {
        out.status = "low";
    } else {
        out.status = "ok";
    }
    return out;
}

inline common::Result<void> ensure_private_dir_0700(
    const std::filesystem::path& dir) {
    if (dir.empty()) {
        return common::Result<void>::err(EINVAL, "directory path is empty");
    }
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        return common::Result<void>::err(
            ec.value() != 0 ? ec.value() : EIO,
            "failed to create directory '" + dir.string() + "': " + ec.message());
    }
#if !defined(_WIN32)
    if (::chmod(dir.c_str(), 0700) != 0) {
        const int err = errno != 0 ? errno : EIO;
        return common::Result<void>::err(
            common::Error::from_errno(
                err, "chmod 0700 on '" + dir.string() + "'"));
    }
#else
    std::filesystem::permissions(
        dir, std::filesystem::perms::owner_all,
        std::filesystem::perm_options::replace, ec);
#endif
    return common::Result<void>::ok();
}

inline common::Result<void> write_token_file_0600(
    const std::filesystem::path& target,
    std::string_view token) {
    if (target.empty()) {
        return common::Result<void>::err(EINVAL, "token path is empty");
    }
#if defined(_WIN32)
    std::error_code ec;
    const auto parent = target.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, ec);
        if (ec) {
            return common::Result<void>::err(
                ec.value() != 0 ? ec.value() : EIO,
                "failed to create token directory '" + parent.string() + "'");
        }
    }
    const uint64_t stamp = static_cast<uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const std::filesystem::path tmp(
        target.string() + ".tmp." + std::to_string(stamp));
    {
        std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open()) {
            return common::Result<void>::err(
                EIO, "failed to open temp token file '" + tmp.string() + "'");
        }
        ofs.write(token.data(), static_cast<std::streamsize>(token.size()));
        ofs.put('\n');
        ofs.flush();
        if (ofs.fail() || ofs.bad()) {
            ofs.close();
            std::filesystem::remove(tmp, ec);
            return common::Result<void>::err(
                EIO, "failed to write temp token file '" + tmp.string() + "'");
        }
    }
    std::filesystem::permissions(
        tmp,
        std::filesystem::perms::owner_read | std::filesystem::perms::owner_write,
        std::filesystem::perm_options::replace, ec);
    std::filesystem::rename(tmp, target, ec);
    if (ec) {
        std::error_code rm_ec;
        std::filesystem::remove(tmp, rm_ec);
        return common::Result<void>::err(
            ec.value() != 0 ? ec.value() : EIO,
            "failed to rename token file '" + target.string() + "'");
    }
    return common::Result<void>::ok();
#else
    const uint64_t stamp = static_cast<uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const std::filesystem::path tmp(
        target.string() + ".tmp." + std::to_string(stamp) + "." +
        std::to_string(static_cast<unsigned long>(::getpid())));
    const int fd =
        ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_TRUNC, 0600);
    if (fd < 0) {
        const int err = errno != 0 ? errno : EIO;
        return common::Result<void>::err(
            common::Error::from_errno(
                err, "create token file '" + target.string() + "'"));
    }
    (void)::fchmod(fd, 0600);

    std::string payload(token);
    payload.push_back('\n');
    std::size_t written = 0;
    while (written < payload.size()) {
        const ssize_t n =
            ::write(fd, payload.data() + written, payload.size() - written);
        if (n > 0) {
            written += static_cast<std::size_t>(n);
            continue;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        const int err = errno != 0 ? errno : EIO;
        ::close(fd);
        std::error_code rm_ec;
        std::filesystem::remove(tmp, rm_ec);
        return common::Result<void>::err(
            common::Error::from_errno(
                err, "write token file '" + target.string() + "'"));
    }
    if (::close(fd) != 0) {
        const int err = errno != 0 ? errno : EIO;
        std::error_code rm_ec;
        std::filesystem::remove(tmp, rm_ec);
        return common::Result<void>::err(
            common::Error::from_errno(
                err, "close token file '" + target.string() + "'"));
    }

    std::error_code ren_ec;
    std::filesystem::rename(tmp, target, ren_ec);
    if (ren_ec) {
        std::error_code rm_ec;
        std::filesystem::remove(tmp, rm_ec);
        return common::Result<void>::err(
            ren_ec.value() != 0 ? ren_ec.value() : EIO,
            "rename token file '" + target.string() + "': " + ren_ec.message());
    }
    (void)::chmod(target.c_str(), 0600);
    return common::Result<void>::ok();
#endif
}

inline void open_url_in_browser(const std::string& url) noexcept {
    if (url.empty()) {
        return;
    }
#if defined(__linux__) || defined(__APPLE__)
    const pid_t pid = ::fork();
    if (pid < 0) {
        return;
    }
    if (pid == 0) {
        const pid_t grand = ::fork();
        if (grand == 0) {
            const int devnull = ::open("/dev/null", O_RDWR);
            if (devnull >= 0) {
                (void)::dup2(devnull, STDIN_FILENO);
                (void)::dup2(devnull, STDOUT_FILENO);
                (void)::dup2(devnull, STDERR_FILENO);
                if (devnull > STDERR_FILENO) {
                    ::close(devnull);
                }
            }
#if defined(__APPLE__)
            std::string cmd = "open";
#else
            std::string cmd = "xdg-open";
#endif
            std::string u = url;
            char* const argv[] = {cmd.data(), u.data(), nullptr};
            ::execvp(cmd.c_str(), argv);
            ::_exit(127);
        }
        ::_exit(0);
    }
    int status = 0;
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
#elif defined(_WIN32)
    const int needed = ::MultiByteToWideChar(
        CP_UTF8, 0, url.data(), static_cast<int>(url.size()), nullptr, 0);
    if (needed <= 0) {
        return;
    }
    std::wstring wurl(static_cast<std::size_t>(needed), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, url.data(), static_cast<int>(url.size()),
                          wurl.data(), needed);
    (void)::ShellExecuteW(nullptr, L"open", wurl.c_str(), nullptr, nullptr,
                          SW_SHOWNORMAL);
#else
    (void)url;
#endif
}

inline std::string format_browser_ui_url(const std::string& raw_url) {
    if (raw_url.empty()) {
        return {};
    }
    auto replace_host = [](std::string s,
                           std::string_view from,
                           std::string_view to) -> std::string {
        const std::size_t pos = s.find(from);
        if (pos != std::string::npos) {
            s.replace(pos, from.size(), to);
        }
        return s;
    };
    if (raw_url.find("://0.0.0.0:") != std::string::npos) {
        return replace_host(raw_url, "://0.0.0.0:", "://127.0.0.1:");
    }
    if (raw_url.find("://[::]:") != std::string::npos) {
        return replace_host(raw_url, "://[::]:", "://[::1]:");
    }
    return raw_url;
}

inline constexpr std::string_view kDaemonVersion = "jumpup 1.0.0";

std::string format_help_text(std::string_view prog) {
    std::ostringstream oss;
    oss << "Usage: " << prog << " [OPTIONS]\n"
        << "\n"
        << "Options:\n"
        << "  --config <path>          Load TOML configuration from <path>\n"
        << "  --ui-bind <ip>           Override UI HTTP/WebSocket bind IP address\n"
        << "  --ui-port <port>         Override UI HTTP/WebSocket listen port (1..65535)\n"
        << "  --non-interactive        Disable interactive first-run onboarding prompt\n"
        << "  --nethelper-sock <path>  Connect to jumpup-nethelper UNIX socket at <path>\n"
        << "  --no-pkexec              Disable interactive Polkit/pkexec helper fallback\n"
#if defined(__APPLE__)
        << "  --pf-uid <uid>           Non-root user ID for elevated macOS pf rules\n"
#endif
        << "  -v, --version            Print version and exit\n"
        << "  -h, --help               Print this help message and exit\n";
    return oss.str();
}

[[nodiscard]] inline common::Result<uint32_t> parse_strict_uid(
    std::string_view s) {
    if (s.empty()) {
        return common::Result<uint32_t>::err(EINVAL, "uid must not be empty");
    }
    for (const char ch : s) {
        if (ch < '0' || ch > '9') {
            return common::Result<uint32_t>::err(
                EINVAL, "invalid uid '" + std::string(s) + "'");
        }
    }
    if (s.size() > 1u && s.front() == '0') {
        return common::Result<uint32_t>::err(
            EINVAL, "invalid uid '" + std::string(s) + "'");
    }
    uint32_t value = 0;
    const char* begin = s.data();
    const char* end = s.data() + s.size();
    const auto [ptr, ec] = std::from_chars(begin, end, value, 10);
    if (ec != std::errc{} || ptr != end || value == 0u) {
        return common::Result<uint32_t>::err(
            EINVAL,
            "uid must be a non-zero unsigned integer: '" + std::string(s) +
                "'");
    }
    return common::Result<uint32_t>::ok(value);
}

[[nodiscard]] inline std::optional<uint32_t> resolve_pf_uid(
    std::optional<uint32_t> explicit_uid,
    std::optional<std::string_view> jumpup_pf_uid_env,
    std::optional<std::string_view> sudo_uid_env,
    uint32_t process_uid) {
    if (explicit_uid.has_value() && *explicit_uid > 0u) {
        return *explicit_uid;
    }
    if (jumpup_pf_uid_env.has_value()) {
        if (const auto parsed = parse_strict_uid(*jumpup_pf_uid_env);
            parsed.has_value()) {
            return parsed.value();
        }
    }
    if (sudo_uid_env.has_value()) {
        if (const auto parsed = parse_strict_uid(*sudo_uid_env);
            parsed.has_value()) {
            return parsed.value();
        }
    }
    if (process_uid > 0u) {
        return process_uid;
    }
    return std::nullopt;
}

[[nodiscard]] inline bool should_enable_platform_route_antileak(
    bool requested,
    platform::PlatformOs os,
    bool has_elevation,
    bool has_nethelper_client) noexcept {
    if (!requested) {
        return false;
    }
    if (os == platform::PlatformOs::Linux) {
        return !has_nethelper_client;
    }
    return has_elevation;
}

[[nodiscard]] inline std::string resolve_executable_path(
    const std::string& hint) {
#if defined(_WIN32)
    if (!hint.empty()) {
        const std::filesystem::path p(hint);
        if (p.is_absolute()) {
            return hint;
        }
    }
    std::wstring buf(32768u, L'\0');
    const DWORD len = ::GetModuleFileNameW(
        nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    if (len > 0 && len < buf.size()) {
        const int needed = ::WideCharToMultiByte(
            CP_UTF8, 0, buf.data(), static_cast<int>(len), nullptr, 0, nullptr,
            nullptr);
        if (needed > 0) {
            std::string out(static_cast<std::size_t>(needed), '\0');
            ::WideCharToMultiByte(
                CP_UTF8, 0, buf.data(), static_cast<int>(len), out.data(),
                needed, nullptr, nullptr);
            return out;
        }
    }
    return hint;
#else
    return hint;
#endif
}

[[nodiscard]] inline std::vector<std::filesystem::path>
resolve_token_dir_candidates(
    platform::PlatformOs os,
    const std::optional<std::filesystem::path>& config_save_path,
    const std::optional<std::string>& xdg_runtime_dir_override,
    const std::optional<std::string>& win_appdata_override = std::nullopt,
    const std::optional<std::string>& win_local_appdata_override =
        std::nullopt) {
    std::vector<std::filesystem::path> candidates;
    auto push_unique = [&candidates](const std::filesystem::path& p) {
        if (p.empty()) {
            return;
        }
        for (const auto& existing : candidates) {
            if (existing == p) {
                return;
            }
        }
        candidates.push_back(p);
    };

    std::string xdg_rt;
    if (xdg_runtime_dir_override.has_value()) {
        xdg_rt = *xdg_runtime_dir_override;
    } else if (const char* env_rt = std::getenv("XDG_RUNTIME_DIR");
               env_rt != nullptr) {
        xdg_rt = env_rt;
    }
    if (!xdg_rt.empty()) {
        push_unique(std::filesystem::path(xdg_rt) / "jumpup");
    }

    if (config_save_path.has_value() &&
        !config_save_path->parent_path().empty()) {
        push_unique(config_save_path->parent_path());
    } else if (os == platform::PlatformOs::Windows) {
        std::string appdata;
        if (win_appdata_override.has_value()) {
            appdata = *win_appdata_override;
        } else if (const char* env_ad = std::getenv("APPDATA");
                   env_ad != nullptr) {
            appdata = env_ad;
        }
        if (!appdata.empty()) {
            push_unique(std::filesystem::path(appdata) / "jumpup");
        }

        std::string local_appdata;
        if (win_local_appdata_override.has_value()) {
            local_appdata = *win_local_appdata_override;
        } else if (const char* env_lad = std::getenv("LOCALAPPDATA");
                   env_lad != nullptr) {
            local_appdata = env_lad;
        }
        if (!local_appdata.empty()) {
            push_unique(std::filesystem::path(local_appdata) / "jumpup");
        }
    }
    return candidates;
}

bool is_valid_bind_ip(std::string_view addr) {
    return config::is_valid_ui_bind(addr);
}

common::Result<uint16_t> parse_strict_port(std::string_view s) {
    if (s.empty()) {
        return common::Result<uint16_t>::err(
            EINVAL, "ui port must not be empty");
    }
    for (const char ch : s) {
        if (ch < '0' || ch > '9') {
            return common::Result<uint16_t>::err(
                EINVAL, "invalid ui port '" + std::string(s) + "'");
        }
    }
    if (s.size() > 1u && s.front() == '0') {
        return common::Result<uint16_t>::err(
            EINVAL, "invalid ui port '" + std::string(s) + "'");
    }
    uint32_t value = 0;
    const char* begin = s.data();
    const char* end = s.data() + s.size();
    const auto [ptr, ec] = std::from_chars(begin, end, value, 10);
    if (ec != std::errc{} || ptr != end || value < 1u || value > 65535u) {
        return common::Result<uint16_t>::err(
            EINVAL,
            "ui port must be in range [1, 65535]: '" + std::string(s) + "'");
    }
    return common::Result<uint16_t>::ok(static_cast<uint16_t>(value));
}

common::Result<CliParseResult> parse_cli_args(int argc, const char* const* argv) {
    CliParseResult out{};
    const std::string_view prog =
        (argc > 0 && argv != nullptr && argv[0] != nullptr && argv[0][0] != '\0')
            ? std::string_view(argv[0])
            : std::string_view("jumpup");

    for (int i = 1; i < argc; ++i) {
        if (argv[i] == nullptr) {
            return common::Result<CliParseResult>::err(
                EINVAL, "null command-line argument");
        }
        const std::string_view arg(argv[i]);
        if (arg == "-h" || arg == "--help") {
            out.exit_early = true;
            out.exit_code = 0;
            out.stdout_text = format_help_text(prog);
            return common::Result<CliParseResult>::ok(std::move(out));
        }
        if (arg == "-v" || arg == "--version") {
            out.exit_early = true;
            out.exit_code = 0;
            out.stdout_text = std::string(kDaemonVersion) + "\n";
            return common::Result<CliParseResult>::ok(std::move(out));
        }
        if (arg == "--non-interactive") {
            out.options.non_interactive = true;
            continue;
        }
        if (arg == "--no-pkexec") {
            out.options.no_pkexec = true;
            continue;
        }

        auto consume_value = [&](std::string_view flag,
                                 std::string_view inline_val,
                                 bool has_inline) -> common::Result<std::string> {
            if (has_inline) {
                return common::Result<std::string>::ok(std::string(inline_val));
            }
            if (i + 1 >= argc || argv[i + 1] == nullptr) {
                return common::Result<std::string>::err(
                    EINVAL,
                    "option '" + std::string(flag) + "' requires an argument");
            }
            ++i;
            return common::Result<std::string>::ok(std::string(argv[i]));
        };

        if (arg == "--config" || arg.rfind("--config=", 0) == 0) {
            const bool has_inline = arg.size() > 9u && arg[8] == '=';
            const auto val = consume_value(
                "--config",
                has_inline ? arg.substr(9u) : std::string_view{},
                has_inline || arg == "--config=");
            if (!val) {
                return common::Result<CliParseResult>::err(val.error());
            }
            if (val.value().empty()) {
                return common::Result<CliParseResult>::err(
                    EINVAL, "--config path must not be empty");
            }
            out.options.config_path = std::filesystem::path(val.value());
            continue;
        }

        if (arg == "--ui-bind" || arg.rfind("--ui-bind=", 0) == 0) {
            const bool has_inline = arg.size() > 10u && arg[9] == '=';
            const auto val = consume_value(
                "--ui-bind",
                has_inline ? arg.substr(10u) : std::string_view{},
                has_inline || arg == "--ui-bind=");
            if (!val) {
                return common::Result<CliParseResult>::err(val.error());
            }
            if (!is_valid_bind_ip(val.value())) {
                return common::Result<CliParseResult>::err(
                    EINVAL,
                    "invalid --ui-bind IP address '" + val.value() + "'");
            }
            out.options.ui_bind = val.value();
            continue;
        }

        if (arg == "--ui-port" || arg.rfind("--ui-port=", 0) == 0) {
            const bool has_inline = arg.size() > 10u && arg[9] == '=';
            const auto val = consume_value(
                "--ui-port",
                has_inline ? arg.substr(10u) : std::string_view{},
                has_inline || arg == "--ui-port=");
            if (!val) {
                return common::Result<CliParseResult>::err(val.error());
            }
            const auto port_res = parse_strict_port(val.value());
            if (!port_res) {
                return common::Result<CliParseResult>::err(port_res.error());
            }
            out.options.ui_port = port_res.value();
            continue;
        }

        if (arg == "--nethelper-sock" ||
            arg.rfind("--nethelper-sock=", 0) == 0) {
            const bool has_inline = arg.size() > 17u && arg[16] == '=';
            const auto val = consume_value(
                "--nethelper-sock",
                has_inline ? arg.substr(17u) : std::string_view{},
                has_inline || arg == "--nethelper-sock=");
            if (!val) {
                return common::Result<CliParseResult>::err(val.error());
            }
            if (val.value().empty()) {
                return common::Result<CliParseResult>::err(
                    EINVAL, "--nethelper-sock path must not be empty");
            }
            out.options.nethelper_socket_path =
                std::filesystem::path(val.value());
            continue;
        }

#if defined(__APPLE__)
        if (arg == "--pf-uid" || arg.rfind("--pf-uid=", 0) == 0) {
            const bool has_inline = arg.size() > 9u && arg[8] == '=';
            const auto val = consume_value(
                "--pf-uid",
                has_inline ? arg.substr(9u) : std::string_view{},
                has_inline || arg == "--pf-uid=");
            if (!val) {
                return common::Result<CliParseResult>::err(val.error());
            }
            const auto uid_res = parse_strict_uid(val.value());
            if (!uid_res) {
                return common::Result<CliParseResult>::err(uid_res.error());
            }
            out.options.pf_uid = uid_res.value();
            continue;
        }
#endif

        return common::Result<CliParseResult>::err(
            EINVAL, "unknown command-line argument '" + std::string(arg) + "'");
    }

    return common::Result<CliParseResult>::ok(std::move(out));
}

common::Result<config::JumpUpConfig> load_and_validate_daemon_config(
    const CliOptions& opts,
    std::vector<std::string>* warnings = nullptr) {
    config::JumpUpConfig cfg{};

    if (opts.config_path.has_value()) {
        std::error_code ec;
        if (!std::filesystem::exists(*opts.config_path, ec) || ec) {
            return common::Result<config::JumpUpConfig>::err(
                ENOENT,
                "config file not found: " + opts.config_path->string());
        }
        auto loaded = config::load_config(*opts.config_path, warnings);
        if (!loaded) {
            return loaded;
        }
        cfg = std::move(loaded.value());
    } else if (const auto found = config::find_existing_config_path();
               found.has_value()) {
        auto loaded = config::load_config(*found, warnings);
        if (!loaded) {
            return loaded;
        }
        cfg = std::move(loaded.value());
    }

    if (opts.ui_bind.has_value()) {
        cfg.ui.bind = *opts.ui_bind;
    }
    if (opts.ui_port.has_value()) {
        cfg.ui.port = *opts.ui_port;
    }

    if (!is_valid_bind_ip(cfg.ui.bind)) {
        return common::Result<config::JumpUpConfig>::err(
            EINVAL,
            "ui.bind must be a valid IPv4 or IPv6 address: '" +
                cfg.ui.bind + "'");
    }

    const auto val = config::validate_config(cfg);
    if (!val) {
        return common::Result<config::JumpUpConfig>::err(val.error());
    }

    const auto log_lvl = diag::parse_log_level(cfg.general.log_level);
    if (!log_lvl) {
        return common::Result<config::JumpUpConfig>::err(log_lvl.error());
    }

    return common::Result<config::JumpUpConfig>::ok(std::move(cfg));
}

inline config::ConfigPathEnv default_config_path_env() {
    auto env_nonempty = [](const char* name) -> std::optional<std::string> {
        const char* val = std::getenv(name);
        if (val == nullptr || val[0] == '\0') {
            return std::nullopt;
        }
        return std::string(val);
    };
    config::ConfigPathEnv env{};
    env.home = env_nonempty("HOME");
    env.xdg_config_home = env_nonempty("XDG_CONFIG_HOME");
    env.app_data = env_nonempty("APPDATA");
    env.program_data = env_nonempty("ProgramData");
    return env;
}

struct ResolvedDaemonConfig {
    config::JumpUpConfig config{};
    std::optional<std::filesystem::path> active_config_path{};
    bool needs_initial_save = false;
    bool created_default_config = false;
    std::optional<std::string> persisted_ui_bind{};
    std::optional<uint16_t> persisted_ui_port{};
};

inline void persist_initial_daemon_config(
    ResolvedDaemonConfig& resolved,
    std::vector<std::string>* warnings = nullptr) {
    if (!resolved.needs_initial_save || !resolved.active_config_path.has_value()) {
        return;
    }

    config::JumpUpConfig cfg_to_save = resolved.config;
    if (resolved.persisted_ui_bind.has_value()) {
        cfg_to_save.ui.bind = *resolved.persisted_ui_bind;
    }
    if (resolved.persisted_ui_port.has_value()) {
        cfg_to_save.ui.port = *resolved.persisted_ui_port;
    }

    const auto save_res =
        config::save_config(*resolved.active_config_path, cfg_to_save);
    if (save_res) {
        resolved.created_default_config = true;
        resolved.needs_initial_save = false;
        return;
    }

    if (warnings != nullptr) {
        warnings->push_back(
            "Failed to create default config file '" +
            resolved.active_config_path->string() +
            "': " + save_res.error().message +
            "; Web UI changes will not persist to disk");
    }
    resolved.active_config_path.reset();
    resolved.needs_initial_save = false;
}

inline common::Result<ResolvedDaemonConfig> load_or_create_daemon_config(
    const CliOptions& opts,
    std::vector<std::string>* warnings = nullptr,
    const config::ConfigPathEnv& env = default_config_path_env(),
    bool persist_missing = true) {
    if (warnings != nullptr) {
        warnings->clear();
    }

    ResolvedDaemonConfig resolved{};

    if (opts.config_path.has_value()) {
        std::error_code ec;
        if (!std::filesystem::exists(*opts.config_path, ec) || ec) {
            return common::Result<ResolvedDaemonConfig>::err(
                ENOENT,
                "config file not found: " + opts.config_path->string());
        }
        auto loaded = config::load_config(*opts.config_path, warnings);
        if (!loaded) {
            return common::Result<ResolvedDaemonConfig>::err(loaded.error());
        }
        resolved.config = std::move(loaded.value());
        if (config::is_config_path_writable(*opts.config_path)) {
            resolved.active_config_path = *opts.config_path;
        } else if (warnings != nullptr) {
            warnings->push_back(
                "Config file '" + opts.config_path->string() +
                "' is not writable; Web UI changes will not persist to disk");
        }
    } else if (const auto found = config::find_existing_config_path(env);
               found.has_value()) {
        auto loaded = config::load_config(*found, warnings);
        if (!loaded) {
            return common::Result<ResolvedDaemonConfig>::err(loaded.error());
        }
        resolved.config = std::move(loaded.value());
        if (config::is_config_path_writable(*found)) {
            resolved.active_config_path = *found;
        } else {
            const auto user_cfg = config::resolve_user_config_path(env);
            if (user_cfg.has_value() && config::is_config_path_writable(*user_cfg)) {
                resolved.active_config_path = *user_cfg;
                if (warnings != nullptr) {
                    warnings->push_back(
                        "Config file '" + found->string() +
                        "' is not writable; Web UI changes will save to '" +
                        user_cfg->string() + "'");
                }
            } else if (warnings != nullptr) {
                warnings->push_back(
                    "Config file '" + found->string() +
                    "' is not writable; Web UI changes will not persist to disk");
            }
        }
    } else {
        const auto user_cfg_path = config::resolve_user_config_path(env);
        if (user_cfg_path.has_value()) {
            resolved.active_config_path = *user_cfg_path;
            resolved.needs_initial_save = true;
        } else if (warnings != nullptr) {
            warnings->push_back(
                "No writable user config path available; Web UI changes will "
                "not persist to disk");
        }
    }

    if (opts.ui_bind.has_value()) {
        if (*opts.ui_bind != resolved.config.ui.bind) {
            resolved.persisted_ui_bind = resolved.config.ui.bind;
        }
        resolved.config.ui.bind = *opts.ui_bind;
    }
    if (opts.ui_port.has_value()) {
        if (*opts.ui_port != resolved.config.ui.port) {
            resolved.persisted_ui_port = resolved.config.ui.port;
        }
        resolved.config.ui.port = *opts.ui_port;
    }

    if (!is_valid_bind_ip(resolved.config.ui.bind)) {
        return common::Result<ResolvedDaemonConfig>::err(
            EINVAL,
            "ui.bind must be a valid IPv4 or IPv6 address: '" +
                resolved.config.ui.bind + "'");
    }

    const auto val = config::validate_config(resolved.config);
    if (!val) {
        return common::Result<ResolvedDaemonConfig>::err(val.error());
    }

    const auto log_lvl = diag::parse_log_level(resolved.config.general.log_level);
    if (!log_lvl) {
        return common::Result<ResolvedDaemonConfig>::err(log_lvl.error());
    }

    if (persist_missing && resolved.needs_initial_save) {
        persist_initial_daemon_config(resolved, warnings);
    }

    return common::Result<ResolvedDaemonConfig>::ok(std::move(resolved));
}

inline config::DownloadPathEnv default_download_path_env() {
    auto env_nonempty = [](const char* name) -> std::optional<std::string> {
        const char* val = std::getenv(name);
        if (val == nullptr || val[0] == '\0') {
            return std::nullopt;
        }
        return std::string(val);
    };
    config::DownloadPathEnv env{};
    env.home = env_nonempty("HOME");
    env.xdg_config_home = env_nonempty("XDG_CONFIG_HOME");
    env.xdg_download_dir = env_nonempty("XDG_DOWNLOAD_DIR");
    env.user_profile = env_nonempty("USERPROFILE");
    return env;
}

[[nodiscard]] inline bool is_stdin_interactive() noexcept {
#if defined(_WIN32)
    return ::_isatty(::_fileno(stdin)) != 0;
#else
    return ::isatty(STDIN_FILENO) != 0;
#endif
}

[[nodiscard]] inline common::Result<void> run_first_run_onboarding(
    config::JumpUpConfig& cfg,
    std::istream& in,
    std::ostream& out,
    bool interactive,
    const config::DownloadPathEnv& env = default_download_path_env()) {
    if (cfg.general.save_dir.empty()) {
        cfg.general.save_dir =
            config::resolve_default_download_dir(env).string();
    }

    if (!interactive) {
        const auto res = config::validate_download_dir_path(
            cfg.general.save_dir, env, /*create_if_missing=*/true);
        if (res) {
            cfg.general.save_dir = res.value().string();
        } else {
            out << "Warning: could not initialize default download directory '"
                << cfg.general.save_dir << "': " << res.error().message
                << "\n";
            out.flush();
        }
        return common::Result<void>::ok();
    }

    out << "JumpUp first-run setup\n"
        << "Default download directory: " << cfg.general.save_dir << "\n";

    while (true) {
        out << "Download directory [" << cfg.general.save_dir << "]: ";
        out.flush();

        std::string line;
        if (!std::getline(in, line)) {
            return common::Result<void>::err(
                EINVAL,
                "onboarding input closed before selecting a valid download "
                "directory");
        }

        std::size_t start = 0;
        while (start < line.size() &&
               std::isspace(static_cast<unsigned char>(line[start])) != 0) {
            ++start;
        }
        std::size_t end = line.size();
        while (end > start &&
               std::isspace(static_cast<unsigned char>(line[end - 1])) != 0) {
            --end;
        }
        const std::string trimmed = line.substr(start, end - start);
        const std::string candidate =
            trimmed.empty() ? cfg.general.save_dir : trimmed;

        const auto res = config::validate_download_dir_path(
            candidate, env, /*create_if_missing=*/true);
        if (res) {
            cfg.general.save_dir = res.value().string();
            cfg.general.onboarding_completed = true;
            out << "Using download directory: " << cfg.general.save_dir << "\n";
            out.flush();
            return common::Result<void>::ok();
        }

        out << "Invalid download directory: " << res.error().message << "\n";
        out.flush();
    }
}

class EngineDisabledTorrentControl final : public ui::ITorrentControl {
public:
    common::Result<ui::UiTorrentAddResult> add_torrent_base64(
        std::string_view,
        std::string_view) override {
        return common::Result<ui::UiTorrentAddResult>::err(
            ENOTSUP,
            "torrent engine disabled at build time (JUMPUP_ENABLE_ENGINE=OFF)");
    }

    common::Result<ui::UiTorrentAddResult> add_magnet(
        std::string_view,
        std::string_view) override {
        return common::Result<ui::UiTorrentAddResult>::err(
            ENOTSUP,
            "torrent engine disabled at build time (JUMPUP_ENABLE_ENGINE=OFF)");
    }

    common::Result<void> pause_torrent(std::string_view) override {
        return common::Result<void>::err(
            ENOTSUP,
            "torrent engine disabled at build time (JUMPUP_ENABLE_ENGINE=OFF)");
    }

    common::Result<void> resume_torrent(std::string_view) override {
        return common::Result<void>::err(
            ENOTSUP,
            "torrent engine disabled at build time (JUMPUP_ENABLE_ENGINE=OFF)");
    }

    common::Result<void> remove_torrent(std::string_view, bool) override {
        return common::Result<void>::err(
            ENOTSUP,
            "torrent engine disabled at build time (JUMPUP_ENABLE_ENGINE=OFF)");
    }

    common::Result<void> set_file_priority(
        std::string_view,
        int32_t,
        int32_t) override {
        return common::Result<void>::err(
            ENOTSUP,
            "torrent engine disabled at build time (JUMPUP_ENABLE_ENGINE=OFF)");
    }
};

#if JUMPUP_HAS_ENGINE
class EngineTorrentControlAdapter final : public ui::ITorrentControl {
public:
    explicit EngineTorrentControlAdapter(engine::TorrentEngine& engine) noexcept
        : engine_(engine) {}

    common::Result<ui::UiTorrentAddResult> add_torrent_base64(
        std::string_view base64_torrent,
        std::string_view save_dir) override {
        auto res = engine_.add_torrent_base64(base64_torrent, save_dir);
        if (!res) {
            return common::Result<ui::UiTorrentAddResult>::err(res.error());
        }
        return common::Result<ui::UiTorrentAddResult>::ok(to_ui(res.value()));
    }

    common::Result<ui::UiTorrentAddResult> add_magnet(
        std::string_view magnet_uri,
        std::string_view save_dir) override {
        auto res = engine_.add_magnet(magnet_uri, save_dir);
        if (!res) {
            return common::Result<ui::UiTorrentAddResult>::err(res.error());
        }
        return common::Result<ui::UiTorrentAddResult>::ok(to_ui(res.value()));
    }

    common::Result<void> pause_torrent(std::string_view id_or_infohash) override {
        return engine_.pause_torrent(id_or_infohash);
    }

    common::Result<void> resume_torrent(std::string_view id_or_infohash) override {
        return engine_.resume_torrent(id_or_infohash);
    }

    common::Result<void> remove_torrent(std::string_view id_or_infohash,
                                        bool delete_files) override {
        return engine_.remove_torrent(id_or_infohash, delete_files);
    }

    common::Result<void> set_file_priority(std::string_view id_or_infohash,
                                           int32_t file_index,
                                           int32_t priority) override {
        return engine_.set_file_priority(id_or_infohash, file_index, priority);
    }

private:
    static ui::UiTorrentAddResult to_ui(const engine::TorrentAddResult& r) {
        ui::UiTorrentAddResult out{};
        out.id = r.id;
        out.infohash = r.infohash;
        out.name = r.name;
        out.save_dir = r.save_dir;
        out.already_existed = r.already_existed;
        return out;
    }

    engine::TorrentEngine& engine_;
};
#endif

std::vector<platform::PlatformInterfaceInfo> extract_platform_infos(
    const std::vector<net_discover::DiscoveredInterface>& discovered) {
    std::vector<platform::PlatformInterfaceInfo> out;
    out.reserve(discovered.size());
    for (const auto& di : discovered) {
        out.push_back(di.platform_info);
    }
    return out;
}

#if defined(__linux__)
class NethelperMptcpOps final : public mptcp::IMptcpNetlinkOps {
public:
    NethelperMptcpOps(std::shared_ptr<nethelper::NethelperClient> client,
                      diag::Logger* logger,
                      bool allow_unpriv_fallback)
        : client_(std::move(client)),
          local_ops_(mptcp::create_default_mptcp_ops(
              logger, nullptr, allow_unpriv_fallback)) {}

    bool is_kernel_mptcp_enabled() const override {
        return local_ops_ ? local_ops_->is_kernel_mptcp_enabled() : false;
    }

    std::string read_path_manager() const override {
        return local_ops_ ? local_ops_->read_path_manager() : std::string{};
    }

    void set_primary_bind_context(std::string_view ifname,
                                  std::string_view ipv4,
                                  std::string_view ipv6) override {
        if (local_ops_) {
            local_ops_->set_primary_bind_context(ifname, ipv4, ipv6);
        }
    }

    common::Result<void> sync_fwmark_rule(uint32_t fwmark,
                                          uint32_t table_id,
                                          uint32_t priority,
                                          bool ipv4,
                                          bool ipv6) override {
        if (!client_) {
            return common::Result<void>::err(EINVAL, "NethelperClient is null");
        }
        return client_->sync_mptcp_fwmark_rule(fwmark, table_id, priority, ipv4,
                                               ipv6);
    }

    common::Result<void> remove_fwmark_rule(uint32_t fwmark,
                                            uint32_t priority) override {
        if (!client_) {
            return common::Result<void>::err(EINVAL, "NethelperClient is null");
        }
        return client_->remove_mptcp_fwmark_rule(fwmark, priority);
    }

    common::Result<void> sync_mptcp_endpoints(
        const std::vector<mptcp::MptcpEndpointSpec>& endpoints,
        uint8_t max_subflows) override {
        if (!client_) {
            return common::Result<void>::err(EINVAL, "NethelperClient is null");
        }
        std::vector<nethelper::MptcpEndpointItem> items;
        items.reserve(endpoints.size());
        for (const auto& ep : endpoints) {
            items.push_back(nethelper::MptcpEndpointItem{
                ep.ifname, ep.ip, ep.is_ipv6, ep.id, ep.table_id});
        }
        return client_->sync_mptcp_endpoints(items, max_subflows);
    }

    common::Result<void> flush_mptcp_endpoints() override {
        if (!client_) {
            return common::Result<void>::err(EINVAL, "NethelperClient is null");
        }
        return client_->flush_mptcp_endpoints();
    }

    mptcp::MptcpProbeResult probe_vps_mptcp(std::string_view host,
                                             uint16_t port,
                                             uint32_t fwmark,
                                             std::chrono::milliseconds timeout,
                                             bool check_socks5) override {
        if (!local_ops_) {
            mptcp::MptcpProbeResult res{};
            res.err_no = ENOTSUP;
            res.error = "local MPTCP ops unavailable";
            return res;
        }
        return local_ops_->probe_vps_mptcp(host, port, fwmark, timeout,
                                           check_socks5);
    }

private:
    std::shared_ptr<nethelper::NethelperClient> client_;
    std::unique_ptr<mptcp::IMptcpNetlinkOps> local_ops_;
};
#endif

class DaemonRunner {
public:
    explicit DaemonRunner(DaemonRuntimeOptions opts = {})
        : opts_(std::move(opts)) {}

    ~DaemonRunner() { stop(); }

    DaemonRunner(const DaemonRunner&) = delete;
    DaemonRunner& operator=(const DaemonRunner&) = delete;

    common::Result<void> start(
        const config::JumpUpConfig& initial_cfg,
        const std::vector<std::string>& config_warnings = {}) {
        stop();
        stop_requested_.store(false, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lk(tray_mutex_);
            tray_stopping_ = false;
        }
        last_notified_alert_id_ = 0;

        if (!is_valid_bind_ip(initial_cfg.ui.bind)) {
            return common::Result<void>::err(
                EINVAL,
                "ui.bind must be a valid IPv4 or IPv6 address");
        }
        auto cfg_mgr_res = config::ConfigManager::create_validated(initial_cfg);
        if (!cfg_mgr_res) {
            return common::Result<void>::err(cfg_mgr_res.error());
        }
        auto log_lvl = diag::parse_log_level(initial_cfg.general.log_level);
        if (!log_lvl) {
            return common::Result<void>::err(log_lvl.error());
        }

        cfg_mgr_ = std::move(cfg_mgr_res.value());
        logger_ = std::make_unique<diag::Logger>();
        logger_->set_level(log_lvl.value());
        logger_->add_sink(std::make_shared<diag::ConsoleLogSink>(std::cerr));

        if (!initial_cfg.general.log_dir.empty()) {
            const auto log_path =
                std::filesystem::path(initial_cfg.general.log_dir) /
                "jumpup.log";
            auto fsink = diag::RotatingFileLogSink::create(log_path);
            if (fsink) {
                logger_->add_sink(fsink.value());
            } else {
                const auto fe = diag::translate_error(
                    fsink.error().err_no, fsink.error().message);
                logger_->warn("daemon",
                              "Failed to open log file '" +
                                  log_path.string() +
                                  "': " + fe.summary + " (" + fe.hint + ")");
            }
        }
#if defined(__linux__)
        if (auto jsink = diag::create_journal_sink(); jsink) {
            logger_->add_sink(jsink.value());
        }
#endif

        for (const auto& w : config_warnings) {
            logger_->warn("config", w);
        }

        alerts_ = std::make_unique<diag::AlertRingBuffer>(256);

        notifier_sink_ = platform::create_desktop_notifier();
        notifier_ = std::make_unique<platform::NotificationDispatcher>(notifier_sink_);
        notifier_->set_enabled(initial_cfg.general.enable_notifications);

        if (opts_.config_save_path.has_value() &&
            !opts_.config_save_path->empty()) {
            auto* logger_ptr = logger_.get();
            auto* alerts_ptr = alerts_.get();
            const std::string target_str = opts_.config_save_path->string();
            config::ConfigAutoSaver::ErrorCallback err_cb =
                [logger_ptr, alerts_ptr, target_str](const common::Error& err) {
                    const auto fe = diag::translate_error(err.err_no, err.message);
                    const std::string log_msg =
                        "Failed to persist config changes to '" + target_str +
                        "': " + fe.summary + " (" + err.message + "). " + fe.hint;
                    const auto alert_fe =
                        diag::translate_error(err.err_no, "", "config");
                    const std::string alert_summary =
                        (alert_fe.code == "operation_failed")
                            ? std::string(
                                  "The configuration file could not be written "
                                  "to disk.")
                            : alert_fe.summary;
                    std::string alert_msg =
                        "Failed to persist config changes to '" + target_str +
                        "': " + alert_summary;
                    if (!alert_fe.hint.empty()) {
                        if (!alert_summary.empty() &&
                            alert_summary.back() != '.' &&
                            alert_summary.back() != '!' &&
                            alert_summary.back() != '?') {
                            alert_msg.push_back('.');
                        }
                        alert_msg.push_back(' ');
                        alert_msg += alert_fe.hint;
                    }
                    if (logger_ptr != nullptr) {
                        logger_ptr->warn("config", log_msg);
                    }
                    if (alerts_ptr != nullptr) {
                        alerts_ptr->push_alert(
                            diag::AlertSeverity::Warning,
                            "config",
                            "CONFIG_SAVE_FAILED",
                            alert_msg);
                    }
                };

            config::ConfigAutoSaver::BeforeSaveTransform before_save_cb;
            if (opts_.persisted_ui_bind_override.has_value() ||
                opts_.persisted_ui_port_override.has_value()) {
                const auto saved_bind = opts_.persisted_ui_bind_override;
                const auto saved_port = opts_.persisted_ui_port_override;
                before_save_cb =
                    [saved_bind, saved_port](config::JumpUpConfig cfg) {
                        if (saved_bind.has_value()) {
                            cfg.ui.bind = *saved_bind;
                        }
                        if (saved_port.has_value()) {
                            cfg.ui.port = *saved_port;
                        }
                        return cfg;
                    };
            }

            config_auto_saver_ = std::make_unique<config::ConfigAutoSaver>(
                cfg_mgr_,
                *opts_.config_save_path,
                std::move(err_cb),
                std::move(before_save_cb));
        }

        const auto caps = platform::platform_capabilities();
#if defined(__linux__)
        std::filesystem::path explicit_sock;
        if (opts_.nethelper_socket_path.has_value() &&
            !opts_.nethelper_socket_path->empty()) {
            explicit_sock = *opts_.nethelper_socket_path;
        } else if (const char* env_sock = std::getenv("JUMPUP_NETHELPER_SOCK");
                   env_sock != nullptr && env_sock[0] != '\0') {
            explicit_sock = std::filesystem::path(env_sock);
        }

        const bool want_nethelper =
            opts_.enable_platform_route_antileak && opts_.enable_nethelper;

        if (want_nethelper) {
            const std::filesystem::path sock_path =
                !explicit_sock.empty()
                    ? explicit_sock
                    : std::filesystem::path(nethelper::kDefaultSocketPath);

            std::shared_ptr<nethelper::NethelperClient> client;
            bool nethelper_perm_denied = false;
            auto conn_res = nethelper::NethelperClient::connect_unix(
                sock_path, nethelper::kDefaultRpcTimeout);
            if (conn_res) {
                auto ping_res =
                    conn_res.value()->ping(nethelper::kDefaultRpcTimeout);
                if (ping_res) {
                    client = std::move(conn_res.value());
                } else {
                    if (ping_res.error().err_no == EACCES ||
                        ping_res.error().err_no == EPERM) {
                        nethelper_perm_denied = true;
                    }
                    conn_res.value()->close();
                }
            } else if (conn_res.error().err_no == EACCES ||
                       conn_res.error().err_no == EPERM) {
                nethelper_perm_denied = true;
            }

            if (!client && explicit_sock.empty()) {
                if (caps.has_elevation) {
                    const auto nethelper_bin = nethelper::find_nethelper_binary(
                        opts_.executable_path, /*prefer_sibling=*/true);
                    if (nethelper_bin.has_value()) {
                        auto spawn_res = nethelper::NethelperClient::spawn_stdio(
                            {nethelper_bin->string(), "--stdio"},
                            nethelper::kDefaultRpcTimeout);
                        if (spawn_res) {
                            auto ping_res = spawn_res.value()->ping(
                                nethelper::kDefaultRpcTimeout);
                            if (ping_res) {
                                client = std::move(spawn_res.value());
                            } else {
                                spawn_res.value()->close();
                            }
                        }
                    }
                } else if (opts_.allow_pkexec_fallback &&
                           std::getenv("JUMPUP_NO_PKEXEC") == nullptr &&
                           (::isatty(STDIN_FILENO) != 0 ||
                            (std::getenv("DISPLAY") != nullptr &&
                             std::getenv("DISPLAY")[0] != '\0') ||
                            (std::getenv("WAYLAND_DISPLAY") != nullptr &&
                             std::getenv("WAYLAND_DISPLAY")[0] != '\0'))) {
                    const auto nethelper_bin = nethelper::find_nethelper_binary(
                        opts_.executable_path);
                    const auto pkexec_bin = nethelper::find_pkexec_binary();
                    if (nethelper_bin.has_value() && pkexec_bin.has_value()) {
                        auto spawn_res = nethelper::NethelperClient::spawn_stdio(
                            {pkexec_bin->string(), nethelper_bin->string(),
                             "--stdio"},
                            nethelper::kDefaultRpcTimeout);
                        if (spawn_res) {
                            auto ping_res = spawn_res.value()->ping(
                                nethelper::kPkexecPingTimeout);
                            if (ping_res) {
                                client = std::move(spawn_res.value());
                            } else {
                                spawn_res.value()->close();
                            }
                        }
                    }
                }
            }

            if (!client) {
                const int eno =
                    (!caps.has_elevation || nethelper_perm_denied)
                        ? EPERM
                        : ECONNREFUSED;
                const std::string msg =
                    nethelper_perm_denied
                        ? "Permission denied accessing "
                          "jumpup-nethelper.socket; add your user to the "
                          "'jumpup' group (sudo usermod -aG jumpup \"$USER\", "
                          "then log out and back in) or install Polkit policy"
                        : "CAP_NET_ADMIN or running jumpup-nethelper.socket is "
                          "required; run 'sudo systemctl enable --now "
                          "jumpup-nethelper.socket' or install Polkit policy";
                if (logger_) {
                    const auto fe = diag::translate_error(eno, msg, "nethelper");
                    logger_->error("daemon", fe.summary + " " + fe.hint);
                }
                stop();
                return common::Result<void>::err(eno, msg);
            }

            nethelper_client_ = std::move(client);
        } else if (opts_.enable_platform_route_antileak) {
            const std::string msg =
                "jumpup-nethelper is required for Linux route/anti-leak control";
            if (logger_) {
                const auto fe = diag::translate_error(EPERM, msg, "nethelper");
                logger_->error("daemon", fe.summary + " " + fe.hint);
            }
            stop();
            return common::Result<void>::err(EPERM, msg);
        }
#endif
#if defined(__linux__)
        {
            auto disc_res = platform::create_net_discovery();
            if (!disc_res) {
                const auto err = disc_res.error();
                stop();
                return common::Result<void>::err(err);
            }
            auto probe_res = platform::create_probe_transport();
            if (!probe_res) {
                const auto err = probe_res.error();
                stop();
                return common::Result<void>::err(err);
            }
            auto bw_res = platform::create_bw_counters();
            if (!bw_res) {
                const auto err = bw_res.error();
                stop();
                return common::Result<void>::err(err);
            }
            auto bind_res = platform::create_socket_binder();
            if (!bind_res) {
                const auto err = bind_res.error();
                stop();
                return common::Result<void>::err(err);
            }
            backend_.discovery = std::move(disc_res.value());
            backend_.probe_transport = std::move(probe_res.value());
            backend_.bw_counters = std::move(bw_res.value());
            backend_.socket_binder = std::move(bind_res.value());
        }
#else
        platform::PlatformOptions plat_opts{};
        const bool use_direct_route_antileak =
            should_enable_platform_route_antileak(
                opts_.enable_platform_route_antileak,
                caps.os,
                caps.has_elevation,
                false);
        if (opts_.enable_platform_route_antileak && !caps.has_elevation &&
            logger_) {
#if defined(_WIN32)
            logger_->info(
                "daemon",
                "Running in standard unprivileged consumer mode: per-socket "
                "WAN steering enabled (IP_UNICAST_IF/IPV6_UNICAST_IF); "
                "elevated WFP anti-leak and route mutation disabled.");
#elif defined(__APPLE__)
            logger_->info(
                "daemon",
                "Running in standard unprivileged consumer mode: per-socket "
                "WAN steering enabled (IP_BOUND_IF); elevated pf anti-leak "
                "and route-to rules disabled.");
#else
            logger_->info(
                "daemon",
                "Running in unprivileged consumer mode: per-socket steering "
                "enabled; elevated route and anti-leak controllers disabled.");
#endif
        }
        plat_opts.enable_route_controller = use_direct_route_antileak;
        plat_opts.enable_antileak_controller = use_direct_route_antileak;
        plat_opts.app_executable_path =
            resolve_executable_path(opts_.executable_path);

#if defined(__APPLE__)
        if (opts_.pf_uid.has_value() && *opts_.pf_uid > 0u) {
            const std::string uid_str = std::to_string(*opts_.pf_uid);
            (void)::setenv("JUMPUP_PF_UID", uid_str.c_str(), 1);
        }
#endif

        auto plat_res = platform::create_platform_backend(plat_opts);
        if (!plat_res) {
            const auto err = plat_res.error();
            stop();
            return common::Result<void>::err(err);
        }
        backend_ = std::move(plat_res.value());
#endif

#if defined(__linux__)
        if (opts_.enable_platform_route_antileak) {
            if (nethelper_client_) {
                auto nh_rc = nethelper::create_nethelper_route_controller(
                    nethelper_client_);
                if (!nh_rc) {
                    const auto err = nh_rc.error();
                    stop();
                    return common::Result<void>::err(err);
                }
                auto nh_ac = nethelper::create_nethelper_antileak_controller(
                    nethelper_client_);
                if (!nh_ac) {
                    const auto err = nh_ac.error();
                    stop();
                    return common::Result<void>::err(err);
                }
                backend_.route_controller = std::move(nh_rc.value());
                backend_.antileak_controller = std::move(nh_ac.value());
            }
            if (!backend_.route_controller || !backend_.antileak_controller) {
                if (logger_) {
                    logger_->error(
                        "daemon",
                        "Platform route or antileak controller unavailable "
                        "(CAP_NET_ADMIN required; Operation not permitted)");
                }
                stop();
                return common::Result<void>::err(
                    EPERM,
                    "Platform route/antileak controller unavailable "
                    "(Operation not permitted)");
            }
            platform::AntileakPolicy init_anti{};
            init_anti.strict_unmarked =
                initial_cfg.general.strict_unmarked && caps.has_elevation;
            init_anti.block_dns_leaks = initial_cfg.general.block_dns_leaks;
            const auto anti_res =
                backend_.antileak_controller->sync_antileak(init_anti);
            if (!anti_res) {
                const auto err = anti_res.error();
                if (logger_) {
                    logger_->error(
                        "daemon",
                        "Initial antileak sync failed (" + err.message +
                            "); CAP_NET_ADMIN required (Operation not permitted)");
                }
                stop();
                return common::Result<void>::err(err);
            }
        }
#elif defined(__APPLE__)
        if (use_direct_route_antileak && backend_.antileak_controller) {
            const char* env_pf_uid = std::getenv("JUMPUP_PF_UID");
            const char* env_sudo_uid = std::getenv("SUDO_UID");
            const auto resolved_uid = resolve_pf_uid(
                opts_.pf_uid,
                env_pf_uid != nullptr ? std::optional<std::string_view>(env_pf_uid)
                                      : std::nullopt,
                env_sudo_uid != nullptr
                    ? std::optional<std::string_view>(env_sudo_uid)
                    : std::nullopt,
                static_cast<uint32_t>(::getuid()));
            if (!resolved_uid.has_value()) {
                if (logger_) {
                    logger_->warn(
                        "daemon",
                        "Elevated macOS pf anti-leak requires --pf-uid <uid>, "
                        "JUMPUP_PF_UID, or SUDO_UID to scope rules safely; "
                        "degrading to per-socket steering.");
                }
                backend_.antileak_controller.reset();
                backend_.route_controller.reset();
            } else {
                const std::string uid_str = std::to_string(*resolved_uid);
                (void)::setenv("JUMPUP_PF_UID", uid_str.c_str(), 1);
                platform::AntileakPolicy init_anti{};
                init_anti.strict_unmarked =
                    initial_cfg.general.strict_unmarked && caps.has_elevation;
                init_anti.block_dns_leaks = initial_cfg.general.block_dns_leaks;
                init_anti.uid = resolved_uid;
                const auto anti_res =
                    backend_.antileak_controller->sync_antileak(init_anti);
                if (!anti_res) {
                    if (logger_) {
                        logger_->warn(
                            "daemon",
                            "Initial macOS pf antileak sync failed (" +
                                anti_res.error().message +
                                "); degrading to per-socket steering.");
                    }
                    backend_.antileak_controller.reset();
                    backend_.route_controller.reset();
                }
            }
        }
#endif

        net_discover_ = std::make_unique<net_discover::NetDiscover>(
            std::move(backend_.discovery),
            cfg_mgr_,
            logger_.get(),
            alerts_.get());

        health_mon_ = std::make_unique<health_mon::HealthMonitor>(
            std::shared_ptr<platform::IProbeTransport>(
                std::move(backend_.probe_transport)),
            cfg_mgr_,
            logger_.get(),
            alerts_.get());

        bw_meter_ = std::make_unique<bw_meter::BwMeter>(
            std::shared_ptr<platform::IBwCounters>(
                std::move(backend_.bw_counters)),
            cfg_mgr_,
            logger_.get(),
            alerts_.get());

        peer_sched_ = std::make_unique<peer_sched::PeerScheduler>(
            cfg_mgr_, logger_.get());
        piece_sched_ = std::make_unique<piece_sched::PieceScheduler>(
            piece_sched::PieceSchedulerConfig{}, logger_.get());

#if JUMPUP_HAS_ENGINE
        quarantine_proxy_ =
            std::make_unique<engine::DelegatingQuarantineEnforcer>();
        verifier_ = std::make_unique<verifier::Verifier>(
            alerts_.get(), logger_.get(), quarantine_proxy_.get());
#else
        verifier_ = std::make_unique<verifier::Verifier>(
            alerts_.get(), logger_.get(), nullptr);
#endif

        diag_collector_ = std::make_unique<diag::DiagnosticCollector>(
            alerts_.get(),
            backend_.route_controller.get(),
            backend_.antileak_controller.get());

        mptcp::MptcpOptions mptcp_opts{};
        mptcp_opts.allow_unpriv_fallback = !caps.has_elevation;
#if JUMPUP_HAS_ENGINE
        mptcp_opts.on_fwmark_rules_changed = [this]() {
            if (engine_) {
                engine_->sync_wan_network_policy();
            }
        };
#else
        mptcp_opts.on_fwmark_rules_changed = []() {};
#endif
        std::unique_ptr<mptcp::IMptcpNetlinkOps> mptcp_ops;
#if defined(__linux__)
        if (nethelper_client_) {
            mptcp_ops = std::make_unique<NethelperMptcpOps>(
                nethelper_client_, logger_.get(),
                mptcp_opts.allow_unpriv_fallback);
        }
#endif
        mptcp_mgr_ = std::make_unique<mptcp::MptcpManager>(
            cfg_mgr_,
            net_discover_.get(),
            health_mon_.get(),
            logger_.get(),
            alerts_.get(),
            std::move(mptcp_ops),
            mptcp_opts);

#if defined(__linux__)
        steer_bridge_ = std::make_unique<steer::SteerPolicyBridge>();
        if (!caps.has_elevation) {
            steer_bridge_->set_mode(steer::SteerMode::Bind);
        }
        steer_bridge_->set_allow_unpriv_fallback(!caps.has_elevation);
        steer_bridge_->set_deny_when_no_eligible(true);
#endif

        auto nd_start = net_discover_->start();
        if (!nd_start) {
            const auto err = nd_start.error();
            stop();
            return common::Result<void>::err(err);
        }
        {
            const auto initial_ifaces = net_discover_->snapshot();
            const auto plat_ifaces = extract_platform_infos(initial_ifaces);
            health_mon_->on_interfaces_updated(plat_ifaces);
            bw_meter_->on_interfaces_updated(plat_ifaces);
            peer_sched_->on_interfaces_updated(initial_ifaces);
        }

        nd_sub_id_ = net_discover_->subscribe(
            [this](const net_discover::NetDiscoveryEvent& ev) {
                const auto plat_ifaces = extract_platform_infos(ev.snapshot);
                if (health_mon_) {
                    health_mon_->on_interfaces_updated(plat_ifaces);
                }
                if (bw_meter_) {
                    bw_meter_->on_interfaces_updated(plat_ifaces);
                }
                if (peer_sched_) {
                    peer_sched_->on_interfaces_updated(ev.snapshot);
                }
            });

        cfg_sub_id_ = cfg_mgr_->subscribe(
            [this](const config::ConfigChangeEvent& ev) {
                if (peer_sched_) {
                    peer_sched_->on_config_updated(ev.config);
                }
                if (logger_) {
                    if (const auto lvl =
                            diag::parse_log_level(ev.config.general.log_level);
                        lvl.has_value()) {
                        logger_->set_level(lvl.value());
                    }
                }
                if (notifier_) {
                    notifier_->set_enabled(ev.config.general.enable_notifications);
                }
            });

#if JUMPUP_HAS_ENGINE
        {
            engine::EngineDependencies edeps{};
            edeps.config_mgr = cfg_mgr_;
            edeps.net_discover = net_discover_.get();
            edeps.health_mon = health_mon_.get();
            edeps.bw_meter = bw_meter_.get();
            edeps.peer_sched = peer_sched_.get();
            edeps.piece_sched = piece_sched_.get();
            edeps.verifier = verifier_.get();
            edeps.alerts = alerts_.get();
            edeps.logger = logger_.get();
            edeps.route_ctrl = backend_.route_controller.get();
            edeps.antileak_ctrl = backend_.antileak_controller.get();
            edeps.socket_binder = backend_.socket_binder.get();
            edeps.quarantine_proxy = quarantine_proxy_.get();
#if defined(__linux__)
            edeps.steer_bridge = steer_bridge_.get();
#endif
            edeps.active_mptcp_fwmark_provider =
                [this]() -> std::optional<uint32_t> {
                if (!mptcp_mgr_) {
                    return std::nullopt;
                }
                if (const auto fw = mptcp_mgr_->active_fwmark(); fw.has_value()) {
                    return fw;
                }
                if (cfg_mgr_) {
                    const auto mcfg = cfg_mgr_->snapshot().mptcp;
                    if (mcfg.enabled && !mcfg.vps_host.empty() &&
                        mcfg.vps_port != 0u && mcfg.fwmark != 0u &&
                        mptcp_mgr_->mptcp_status().supported) {
                        return mcfg.fwmark;
                    }
                }
                return std::nullopt;
            };
            edeps.active_mptcp_relay_port_provider =
                [this]() -> std::optional<uint16_t> {
                if (!mptcp_mgr_ || !mptcp_mgr_->tunnel_active()) {
                    return std::nullopt;
                }
                const uint16_t port = mptcp_mgr_->local_relay_port();
                return port != 0u ? std::optional<uint16_t>(port)
                                  : std::nullopt;
            };
            edeps.on_mptcp_redirect_register =
                [this](uint64_t sockfd_key,
                       uint16_t client_port,
                       std::string orig_ip,
                       uint16_t orig_port) {
                    if (mptcp_mgr_) {
                        mptcp_mgr_->register_redirect(
                            sockfd_key, client_port, std::move(orig_ip), orig_port);
                    }
                };
            edeps.on_mptcp_redirect_close = [this](uint64_t sockfd_key) {
                if (mptcp_mgr_) {
                    mptcp_mgr_->unregister_redirect(sockfd_key);
                }
            };
            edeps.on_desktop_notify =
                [this](const platform::DesktopNotification& n) {
                    if (notifier_) {
                        notifier_->dispatch(n);
                    }
                };

            engine::EngineOptions eopts{};
            eopts.allow_strict_unmarked = caps.has_elevation;
            eopts.enable_upnp = initial_cfg.general.enable_upnp;
            eopts.enable_natpmp = initial_cfg.general.enable_natpmp;
            eopts.disk_warn_free_bytes = initial_cfg.general.disk_warn_free_bytes;
            eopts.pause_on_disk_full = initial_cfg.general.pause_on_disk_full;
            if (opts_.enable_state_persistence) {
                eopts.state_dir = opts_.state_dir.has_value()
                                      ? opts_.state_dir
                                      : engine::resolve_default_state_dir();
            }
            engine_ = std::make_unique<engine::TorrentEngine>(edeps, eopts);
        }

        recovery_mgr_ = std::make_unique<recovery_mgr::RecoveryManager>(
            engine_.get(),
            cfg_mgr_,
            health_mon_.get(),
            net_discover_.get(),
            logger_.get(),
            alerts_.get());
#else
        recovery_mgr_ = std::make_unique<recovery_mgr::RecoveryManager>(
            nullptr,
            cfg_mgr_,
            health_mon_.get(),
            net_discover_.get(),
            logger_.get(),
            alerts_.get());
#endif

        peer_sched_->set_warmup_factor_provider(
            [this](std::string_view ifname,
                   std::chrono::steady_clock::time_point now) {
                return recovery_mgr_
                           ? recovery_mgr_->warmup_weight_factor(ifname, now)
                           : std::optional<double>{};
            });

        recovery_mgr_->start();

        auto mptcp_start = mptcp_mgr_->start();
        if (!mptcp_start) {
            const auto err = mptcp_start.error();
            stop();
            return common::Result<void>::err(err);
        }

#if JUMPUP_HAS_ENGINE
#if defined(__linux__)
        if (steer_bridge_) {
            if (!steer_bridge_->install_in_process()) {
                if (logger_) {
                    logger_->error("steer",
                                   "Failed to install in-process steering hook");
                }
                stop();
                return common::Result<void>::err(
                    ENOSYS, "failed to install in-process steering hook");
            }
        }
#endif
        const auto eng_start = engine_->start();
        if (!eng_start) {
            const auto err = eng_start.error();
            stop();
            return common::Result<void>::err(err);
        }
        torrent_ctrl_ = std::make_unique<EngineTorrentControlAdapter>(*engine_);
#else
        torrent_ctrl_ = std::make_unique<EngineDisabledTorrentControl>();
#endif

        auto hm_start = health_mon_->start();
        if (!hm_start) {
            const auto err = hm_start.error();
            stop();
            return common::Result<void>::err(err);
        }
        peer_sched_->on_health_updated(health_mon_->snapshot());
        hm_sub_id_ = health_mon_->subscribe_detailed(
            [this](const health_mon::HealthTransitionEvent& ev) {
                if (peer_sched_ && health_mon_) {
                    peer_sched_->on_health_updated(health_mon_->snapshot());
                    peer_sched_->on_health_transition(ev);
                }
                forward_alerts_to_notifier();
            });

        auto bw_start = bw_meter_->start();
        if (!bw_start) {
            const auto err = bw_start.error();
            stop();
            return common::Result<void>::err(err);
        }

        last_mptcp_active_ = mptcp_mgr_ ? mptcp_mgr_->tunnel_active() : false;
        last_mptcp_fwmark_ =
            mptcp_mgr_ ? mptcp_mgr_->active_fwmark() : std::optional<uint32_t>{};

        stats::StatsDependencies sdeps{};
        sdeps.config_mgr = cfg_mgr_;
        sdeps.net_discover = net_discover_.get();
        sdeps.health_mon = health_mon_.get();
        sdeps.bw_meter = bw_meter_.get();
        sdeps.peer_sched = peer_sched_.get();
        sdeps.piece_sched = piece_sched_.get();
        sdeps.recovery_mgr = recovery_mgr_.get();
        sdeps.verifier = verifier_.get();
        sdeps.alerts = alerts_.get();
        sdeps.diag_collector = diag_collector_.get();
#if JUMPUP_HAS_ENGINE
        sdeps.engine_provider = engine_.get();
#endif
        sdeps.mptcp_provider = mptcp_mgr_.get();

        stats_ = std::make_unique<stats::StatsAggregator>(std::move(sdeps));
        stats_->tick();

        stats::TelemetryStreamOptions ts_opts{};
        ts_opts.tick_aggregator = true;
        ts_opts.push_interval = opts_.ui_ws_push_interval;
        telemetry_stream_ =
            std::make_unique<stats::TelemetryStream>(*stats_, ts_opts);
        const auto ts_start = telemetry_stream_->start();
        if (!ts_start) {
            const auto err = ts_start.error();
            stop();
            return common::Result<void>::err(err);
        }

        ui::UiDependencies udeps{};
        udeps.config_mgr = cfg_mgr_;
        udeps.stats = stats_.get();
        udeps.telemetry_stream = telemetry_stream_.get();
        udeps.torrent_ctrl = torrent_ctrl_.get();
        udeps.logger = logger_.get();
        udeps.alerts = alerts_.get();
        udeps.get_disk_status = [this]() -> ui::DiskStatusSnapshot {
            return current_disk_status();
        };
        udeps.on_shutdown_requested = [this]() {
            request_stop();
        };
        udeps.on_policy_changed = [this]() {
            const auto cfg =
                cfg_mgr_ ? cfg_mgr_->snapshot() : config::JumpUpConfig{};
#if JUMPUP_HAS_ENGINE
            if (engine_) {
                engine_->apply_general_policy(cfg.general);
                engine_->sync_wan_network_policy();
            }
#endif
            if (notifier_) {
                notifier_->set_enabled(cfg.general.enable_notifications);
            }
            sync_tray_enabled(cfg.ui.enable_tray);
            if (mptcp_mgr_) {
                mptcp_mgr_->sync_now();
            }
            if (stats_) {
                stats_->tick();
            }
            update_tray_status();
            forward_alerts_to_notifier();
            if (telemetry_stream_) {
                telemetry_stream_->notify_now();
            }
        };
        udeps.on_mptcp_changed = [this](const config::MptcpConfig& next_mptcp) {
            if (mptcp_mgr_) {
                mptcp_mgr_->on_config_changed(next_mptcp);
            }
#if JUMPUP_HAS_ENGINE
            if (engine_) {
                engine_->sync_wan_network_policy();
            }
#endif
            if (stats_) {
                stats_->tick();
            }
            update_tray_status();
            if (telemetry_stream_) {
                telemetry_stream_->notify_now();
            }
        };

        const bool auth_required = config::is_ui_auth_required(initial_cfg.ui);
        std::string effective_auth_token = initial_cfg.ui.auth_token;
        bool generated_ephemeral_ui_token = false;
        if (auth_required && effective_auth_token.empty() &&
            initial_cfg.ui.auth_password_hash.empty()) {
            auto tok_res = common::crypto::generate_random_hex_token(32);
            if (!tok_res) {
                const auto err = tok_res.error();
                if (logger_) {
                    const auto fe =
                        diag::translate_error(err.err_no, err.message);
                    logger_->error("ui",
                                   "Failed to generate UI auth token: " +
                                       fe.summary + " (" + err.message + ")");
                }
                stop();
                return common::Result<void>::err(err);
            }
            effective_auth_token = std::move(tok_res.value());
            generated_ephemeral_ui_token = true;
        }

        std::string local_ipc_token;
        {
            auto ltok_res = common::crypto::generate_random_hex_token(32);
            if (!ltok_res) {
                const auto err = ltok_res.error();
                if (logger_) {
                    const auto fe =
                        diag::translate_error(err.err_no, err.message);
                    logger_->error("ui",
                                   "Failed to generate local IPC token: " +
                                       fe.summary + " (" + err.message + ")");
                }
                stop();
                return common::Result<void>::err(err);
            }
            local_ipc_token = std::move(ltok_res.value());
        }

        {
            const auto tok_res = prepare_token_files(
                initial_cfg, local_ipc_token, effective_auth_token,
                generated_ephemeral_ui_token);
            if (!tok_res) {
                const auto err = tok_res.error();
                stop();
                return common::Result<void>::err(err);
            }
        }

        ui::UiServerOptions uopts{};
        uopts.bind = initial_cfg.ui.bind;
        uopts.port = initial_cfg.ui.port;
        uopts.ws_push_interval = opts_.ui_ws_push_interval;
        uopts.auth_enabled = initial_cfg.ui.auth_enabled;
        uopts.auth_token = effective_auth_token;
        uopts.auth_username = initial_cfg.ui.auth_username;
        uopts.auth_password_hash = initial_cfg.ui.auth_password_hash;
        uopts.local_ipc_token = local_ipc_token;
        uopts.allowed_origins = initial_cfg.ui.allowed_origins;

        ui_server_ =
            std::make_unique<ui::UiServer>(std::move(udeps), std::move(uopts));
        const auto ui_start = ui_server_->start();
        if (!ui_start) {
            const auto err = ui_start.error();
            if (logger_) {
                const auto fe = diag::translate_error(err.err_no, err.message);
                logger_->error("ui",
                               "Failed to start UI server on " +
                                   initial_cfg.ui.bind + ":" +
                                   std::to_string(initial_cfg.ui.port) + ": " +
                                   fe.summary + " " + fe.hint);
            }
            stop();
            return common::Result<void>::err(err);
        }

        sync_tray_enabled(initial_cfg.ui.enable_tray);
        update_tray_status();
        forward_alerts_to_notifier();

        if (logger_) {
            logger_->info("daemon",
                          "JumpUp daemon started (ui=" +
                              ui_server_->base_url() + ")");
        }
        return common::Result<void>::ok();
    }

    void tick_once() {
        const auto now = std::chrono::steady_clock::now();
        if (bw_meter_) {
            const auto bw_snap = bw_meter_->snapshot();
            if (peer_sched_) {
                peer_sched_->on_bandwidth_updated(bw_snap);
            }
            if (recovery_mgr_) {
                recovery_mgr_->on_bandwidth_snapshot(bw_snap, now);
            }
        }
        if (peer_sched_) {
            peer_sched_->tick(now);
        }
        if (mptcp_mgr_) {
            mptcp_mgr_->tick();
            const bool cur_active = mptcp_mgr_->tunnel_active();
            const std::optional<uint32_t> cur_fwmark =
                mptcp_mgr_->active_fwmark();
            if (cur_active != last_mptcp_active_ ||
                cur_fwmark != last_mptcp_fwmark_) {
                last_mptcp_active_ = cur_active;
                last_mptcp_fwmark_ = cur_fwmark;
#if JUMPUP_HAS_ENGINE
                if (engine_) {
                    engine_->sync_wan_network_policy();
                }
#endif
            }
        }
        forward_alerts_to_notifier();
        update_tray_status();
    }

    void run_loop(std::atomic<bool>& stop_requested) {
        const auto interval = std::max(
            std::chrono::milliseconds(50), opts_.loop_interval);
        constexpr auto kSlice = std::chrono::milliseconds(50);

        while (!stop_requested.load(std::memory_order_acquire) &&
               !stop_requested_.load(std::memory_order_acquire)) {
            tick_once();
            auto waited = std::chrono::milliseconds(0);
            while (waited < interval &&
                   !stop_requested.load(std::memory_order_acquire) &&
                   !stop_requested_.load(std::memory_order_acquire)) {
                const auto step = std::min(kSlice, interval - waited);
#if defined(__APPLE__)
                const auto slice_start = std::chrono::steady_clock::now();
                const bool pumped =
                    is_tray_running() &&
                    platform::detail::pump_macos_tray_events(
                        static_cast<int>(step.count()));
                if (pumped) {
                    const auto elapsed =
                        std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - slice_start);
                    waited += std::max(std::chrono::milliseconds(1), elapsed);
                } else {
                    std::this_thread::sleep_for(step);
                    waited += step;
                }
#else
                std::this_thread::sleep_for(step);
                waited += step;
#endif
            }
        }
    }

    void request_stop() noexcept {
        stop_requested_.store(true, std::memory_order_release);
    }

    [[nodiscard]] bool is_stop_requested() const noexcept {
        return stop_requested_.load(std::memory_order_acquire);
    }

    void stop() noexcept {
        stop_tray();
        if (ui_server_) {
            ui_server_->stop();
            ui_server_.reset();
        }
        cleanup_token_files();
        config_auto_saver_.reset();
        if (telemetry_stream_) {
            telemetry_stream_->stop();
            telemetry_stream_.reset();
        }
        torrent_ctrl_.reset();

#if JUMPUP_HAS_ENGINE
        if (quarantine_proxy_) {
            quarantine_proxy_->bind(nullptr);
        }
        if (engine_) {
            engine_->stop();
            engine_.reset();
        }
        quarantine_proxy_.reset();
#endif

#if defined(__linux__)
        if (steer_bridge_) {
            steer_bridge_->uninstall_in_process();
            steer_bridge_->clear_resolver();
            steer_bridge_.reset();
        }
#endif

        if (mptcp_mgr_) {
            mptcp_mgr_->stop();
            mptcp_mgr_.reset();
        }

        if (opts_.enable_platform_route_antileak) {
            if (backend_.antileak_controller) {
                (void)backend_.antileak_controller->teardown();
            }
            if (backend_.route_controller) {
                (void)backend_.route_controller->teardown();
            }
        }

        if (recovery_mgr_) {
            recovery_mgr_->stop();
            recovery_mgr_.reset();
        }

        if (cfg_mgr_ && cfg_sub_id_ != 0u) {
            cfg_mgr_->unsubscribe(cfg_sub_id_);
            cfg_sub_id_ = 0;
        }
        if (health_mon_ && hm_sub_id_ != 0u) {
            health_mon_->unsubscribe(hm_sub_id_);
            hm_sub_id_ = 0;
        }
        if (net_discover_ && nd_sub_id_ != 0u) {
            net_discover_->unsubscribe(nd_sub_id_);
            nd_sub_id_ = 0;
        }

        if (bw_meter_) {
            bw_meter_->stop();
            bw_meter_.reset();
        }
        if (health_mon_) {
            health_mon_->stop();
            health_mon_.reset();
        }
        if (net_discover_) {
            net_discover_->stop();
            net_discover_.reset();
        }

        stats_.reset();
        diag_collector_.reset();
        verifier_.reset();
        piece_sched_.reset();
        peer_sched_.reset();
        backend_ = platform::PlatformBackend{};
#if defined(__linux__)
        if (nethelper_client_) {
            nethelper_client_->close();
            nethelper_client_.reset();
        }
#endif
        notifier_.reset();
        notifier_sink_.reset();
        alerts_.reset();
        logger_.reset();
        cfg_mgr_.reset();
        last_mptcp_active_ = false;
        last_mptcp_fwmark_.reset();
        last_notified_alert_id_ = 0;
    }

    [[nodiscard]] uint16_t actual_ui_port() const noexcept {
        return ui_server_ ? ui_server_->actual_port() : 0u;
    }

    [[nodiscard]] std::string ui_base_url() const {
        return ui_server_ ? ui_server_->base_url() : std::string{};
    }

    [[nodiscard]] std::optional<std::filesystem::path> local_token_path() const {
        return created_local_token_path_;
    }

    [[nodiscard]] std::optional<std::filesystem::path> ui_token_path() const {
        return created_ui_token_path_;
    }

    [[nodiscard]] bool is_tray_running() const {
        std::lock_guard<std::mutex> lk(tray_mutex_);
        return tray_ && tray_->is_running();
    }

    [[nodiscard]] bool has_tray_instance() const {
        std::lock_guard<std::mutex> lk(tray_mutex_);
        return static_cast<bool>(tray_);
    }

    [[nodiscard]] bool is_notifier_enabled() const noexcept {
        return notifier_ && notifier_->is_enabled();
    }

    [[nodiscard]] bool has_route_controller() const noexcept {
        return static_cast<bool>(backend_.route_controller);
    }

    [[nodiscard]] bool has_antileak_controller() const noexcept {
        return static_cast<bool>(backend_.antileak_controller);
    }

    [[nodiscard]] bool has_socket_binder() const noexcept {
        return static_cast<bool>(backend_.socket_binder);
    }

    [[nodiscard]] ui::DiskStatusSnapshot current_disk_status() const {
        const auto gcfg = cfg_mgr_ ? cfg_mgr_->snapshot().general
                                   : config::GeneralConfig{};
#if JUMPUP_HAS_ENGINE
        if (engine_) {
            const auto ds = engine_->disk_status();
            ui::DiskStatusSnapshot out{};
            out.path = ds.path;
            out.available_bytes = ds.available_bytes;
            out.total_bytes = ds.total_bytes;
            out.warn_threshold_bytes = ds.warn_threshold_bytes;
            out.status = ds.status;
            out.error = ds.error;
            return out;
        }
#endif
        return query_disk_status_portable(
            std::filesystem::path(gcfg.save_dir), gcfg.disk_warn_free_bytes);
    }

private:
    common::Result<void> prepare_token_files(
        const config::JumpUpConfig& initial_cfg,
        std::string_view local_ipc_token,
        std::string_view effective_auth_token,
        bool generated_ephemeral_ui_token) {
        const auto candidates = resolve_token_dir_candidates(
            platform::current_platform_os(),
            opts_.config_save_path,
            opts_.xdg_runtime_dir_override,
            opts_.win_appdata_override,
            opts_.win_local_appdata_override);

        if (candidates.empty()) {
            if (generated_ephemeral_ui_token &&
                !config::is_loopback_bind(initial_cfg.ui.bind) && logger_) {
                logger_->info(
                    "ui",
                    "Non-loopback UI bind enabled with ephemeral in-memory "
                    "auth token (no runtime/config directory configured for "
                    "ui.token)");
            }
            return common::Result<void>::ok();
        }

        common::Error last_err{};
        for (const auto& dir : candidates) {
            const auto dir_res = ensure_private_dir_0700(dir);
            if (!dir_res) {
                last_err = dir_res.error();
                if (logger_) {
                    logger_->warn("ui",
                                  "Failed to prepare token directory '" +
                                      dir.string() +
                                      "': " + dir_res.error().message);
                }
                continue;
            }

            const auto local_path = dir / "local.token";
            const auto lres = write_token_file_0600(local_path, local_ipc_token);
            if (!lres) {
                last_err = lres.error();
                if (logger_) {
                    logger_->warn("ui",
                                  "Failed to write local.token at '" +
                                      local_path.string() +
                                      "': " + lres.error().message);
                }
                continue;
            }
            created_local_token_path_ = local_path;

            if (generated_ephemeral_ui_token) {
                const auto ui_path = dir / "ui.token";
                const auto ures =
                    write_token_file_0600(ui_path, effective_auth_token);
                if (!ures) {
                    last_err = ures.error();
                    std::error_code rm_ec;
                    std::filesystem::remove(*created_local_token_path_, rm_ec);
                    created_local_token_path_.reset();
                    if (logger_) {
                        logger_->warn("ui",
                                      "Failed to write ui.token at '" +
                                          ui_path.string() +
                                          "': " + ures.error().message);
                    }
                    continue;
                }
                created_ui_token_path_ = ui_path;
                if (!config::is_loopback_bind(initial_cfg.ui.bind) && logger_) {
                    logger_->info(
                        "ui",
                        "Non-loopback UI bind enabled; ephemeral UI token "
                        "written to '" +
                            ui_path.string() + "'");
                }
            }
            return common::Result<void>::ok();
        }

        if (generated_ephemeral_ui_token &&
            !config::is_loopback_bind(initial_cfg.ui.bind)) {
            return common::Result<void>::err(last_err);
        }
        return common::Result<void>::ok();
    }

    void cleanup_token_files() noexcept {
        std::error_code ec;
        if (created_local_token_path_.has_value()) {
            std::filesystem::remove(*created_local_token_path_, ec);
            created_local_token_path_.reset();
        }
        if (created_ui_token_path_.has_value()) {
            std::filesystem::remove(*created_ui_token_path_, ec);
            created_ui_token_path_.reset();
        }
    }

    platform::TrayCallbacks make_tray_callbacks() {
        platform::TrayCallbacks cbs{};
        cbs.on_open_ui = [this]() {
            if (ui_server_) {
                const std::string url =
                    format_browser_ui_url(ui_server_->base_url());
                open_url_in_browser(url);
            }
        };
        cbs.on_toggle_pause = [this]() {
            if (!torrent_ctrl_ || !stats_) {
                return;
            }
            const auto tors = stats_->torrents_snapshot();
            if (tors.empty()) {
                return;
            }
            bool any_running = false;
            for (const auto& t : tors) {
                if (!t.paused) {
                    any_running = true;
                    break;
                }
            }
            for (const auto& t : tors) {
                if (any_running) {
                    if (!t.paused) {
                        (void)torrent_ctrl_->pause_torrent(t.id);
                    }
                } else {
                    (void)torrent_ctrl_->resume_torrent(t.id);
                }
            }
            stats_->tick();
            update_tray_status();
            if (telemetry_stream_) {
                telemetry_stream_->notify_now();
            }
        };
        cbs.on_quit = [this]() {
            request_stop();
        };
        return cbs;
    }

    void sync_tray_enabled(bool enable) {
        if (enable) {
            std::lock_guard<std::mutex> lk(tray_mutex_);
            if (tray_stopping_) {
                return;
            }
            if (!tray_) {
                tray_ = platform::create_tray_indicator(make_tray_callbacks());
                if (tray_) {
                    const auto res = tray_->start();
                    if (!res && logger_) {
                        logger_->warn("tray",
                                      "Failed to start tray indicator: " +
                                          res.error().message);
                    }
                }
            }
        } else {
            std::unique_ptr<platform::ITrayIndicator> to_stop;
            {
                std::lock_guard<std::mutex> lk(tray_mutex_);
                to_stop = std::move(tray_);
            }
            if (to_stop) {
                to_stop->stop();
            }
        }
    }

    void stop_tray() noexcept {
        std::unique_ptr<platform::ITrayIndicator> to_stop;
        {
            std::lock_guard<std::mutex> lk(tray_mutex_);
            tray_stopping_ = true;
            to_stop = std::move(tray_);
        }
        if (to_stop) {
            to_stop->stop();
        }
    }

    void update_tray_status() {
        std::lock_guard<std::mutex> lk(tray_mutex_);
        if (!tray_ || !stats_) {
            return;
        }
        const auto snap = stats_->snapshot();
        uint32_t active_wans = 0;
        uint32_t total_wans = 0;
        for (const auto& iface : snap.interfaces) {
            if (iface.type == platform::PlatformInterfaceType::Loopback) {
                continue;
            }
            if (iface.is_eligible_wan) {
                ++total_wans;
                if (iface.enabled &&
                    common::is_active_wan_state(iface.state) &&
                    !(iface.metered && iface.metered_cap_reached)) {
                    ++active_wans;
                }
            }
        }
        const auto disk = current_disk_status();

        platform::TrayStatus ts{};
        ts.title = "JumpUp";
        ts.active_wans = active_wans;
        ts.total_wans = total_wans;
        ts.active_torrents = snap.status.active_torrents;
        ts.download_rate_bps =
            static_cast<uint64_t>(std::max(0.0, snap.status.dl_rate));
        ts.upload_rate_bps =
            static_cast<uint64_t>(std::max(0.0, snap.status.ul_rate));
        ts.paused = snap.status.all_wans_down_paused ||
                    (snap.status.total_torrents > 0u &&
                     snap.status.active_torrents == 0u);
        ts.needs_attention = (active_wans == 0u) ||
                             snap.status.all_wans_down_paused ||
                             (disk.status == "full");

        std::ostringstream tip;
        tip << "JumpUp (" << active_wans << "/" << total_wans << " WANs, "
            << snap.status.active_torrents << " active torrents)";
        if (disk.status == "full") {
            tip << " - Disk full";
        } else if (ts.paused) {
            tip << " - Paused";
        }
        ts.tooltip = tip.str();
        tray_->update_status(ts);
    }

    void forward_alerts_to_notifier() {
        if (!alerts_ || !notifier_) {
            return;
        }
        std::vector<diag::AlertEntry> fresh;
        {
            std::lock_guard<std::mutex> lk(notify_alert_mutex_);
            fresh = alerts_->alerts_since(last_notified_alert_id_);
            if (!fresh.empty()) {
                last_notified_alert_id_ = fresh.back().id;
            }
        }
        for (const auto& a : fresh) {
            platform::DesktopNotification n{};
            if (a.code == "wan_failover") {
                n.dedup_key = "wan_failover:" + a.ifname;
                n.title = a.ifname.empty()
                              ? std::string("WAN Disconnected")
                              : ("WAN Disconnected: " + a.ifname);
                n.body = a.message;
                n.urgency = platform::NotificationUrgency::Normal;
                n.category = "network.disconnected";
            } else if (a.code == "wan_disabled_abort") {
                n.dedup_key = "wan_disabled_abort:" + a.ifname;
                n.title = a.ifname.empty()
                              ? std::string("WAN Disabled")
                              : ("WAN Disabled: " + a.ifname);
                n.body = a.message;
                n.urgency = platform::NotificationUrgency::Normal;
                n.category = "network";
            } else if (a.code == "wan_removed") {
                n.dedup_key = "wan_removed:" + a.ifname;
                n.title = a.ifname.empty()
                              ? std::string("WAN Interface Removed")
                              : ("WAN Interface Removed: " + a.ifname);
                n.body = a.message;
                n.urgency = platform::NotificationUrgency::Normal;
                n.category = "network.disconnected";
            } else if (a.code == "metered_cap_reached") {
                n.dedup_key = "metered_cap_reached:" + a.ifname;
                n.title = a.ifname.empty()
                              ? std::string("Metered Data Cap Reached")
                              : ("Metered Cap Reached: " + a.ifname);
                n.body = a.message;
                n.urgency = platform::NotificationUrgency::Critical;
                n.category = "network";
            } else {
                continue;
            }
            (void)notifier_->dispatch(n);
        }
    }

private:
    DaemonRuntimeOptions opts_;
    std::shared_ptr<config::ConfigManager> cfg_mgr_{};
    std::unique_ptr<diag::Logger> logger_{};
    std::unique_ptr<diag::AlertRingBuffer> alerts_{};
    std::unique_ptr<config::ConfigAutoSaver> config_auto_saver_{};
    platform::PlatformBackend backend_{};
    std::unique_ptr<net_discover::NetDiscover> net_discover_{};
    std::unique_ptr<health_mon::HealthMonitor> health_mon_{};
    std::unique_ptr<bw_meter::BwMeter> bw_meter_{};
    std::unique_ptr<peer_sched::PeerScheduler> peer_sched_{};
    std::unique_ptr<piece_sched::PieceScheduler> piece_sched_{};
    std::unique_ptr<verifier::Verifier> verifier_{};
#if JUMPUP_HAS_ENGINE
    std::unique_ptr<engine::DelegatingQuarantineEnforcer> quarantine_proxy_{};
    std::unique_ptr<engine::TorrentEngine> engine_{};
#endif
    std::unique_ptr<recovery_mgr::RecoveryManager> recovery_mgr_{};
    std::unique_ptr<diag::DiagnosticCollector> diag_collector_{};
    std::unique_ptr<mptcp::MptcpManager> mptcp_mgr_{};
#if defined(__linux__)
    std::shared_ptr<nethelper::NethelperClient> nethelper_client_{};
    std::unique_ptr<steer::SteerPolicyBridge> steer_bridge_{};
#endif
    std::unique_ptr<ui::ITorrentControl> torrent_ctrl_{};
    std::unique_ptr<stats::StatsAggregator> stats_{};
    std::unique_ptr<stats::TelemetryStream> telemetry_stream_{};
    std::unique_ptr<ui::UiServer> ui_server_{};
    std::shared_ptr<platform::INotificationSink> notifier_sink_{};
    std::unique_ptr<platform::NotificationDispatcher> notifier_{};
    mutable std::mutex tray_mutex_{};
    bool tray_stopping_{false};
    std::unique_ptr<platform::ITrayIndicator> tray_{};

    std::atomic<bool> stop_requested_{false};
    std::mutex notify_alert_mutex_{};
    uint64_t last_notified_alert_id_ = 0;
    std::optional<std::filesystem::path> created_local_token_path_{};
    std::optional<std::filesystem::path> created_ui_token_path_{};

    net_discover::INetDiscoveryService::SubscriptionId nd_sub_id_ = 0;
    health_mon::IHealthMonitor::SubscriptionId hm_sub_id_ = 0;
    config::ConfigManager::SubscriptionId cfg_sub_id_ = 0;
    bool last_mptcp_active_ = false;
    std::optional<uint32_t> last_mptcp_fwmark_{};
};

}  // namespace jumpup::app

#if !defined(JUMPUP_DAEMON_UNIT_TEST)
namespace {

std::atomic<bool> g_stop_requested{false};

#if defined(_WIN32)
BOOL WINAPI win_console_ctrl_handler(DWORD ctrl_type) {
    switch (ctrl_type) {
        case CTRL_C_EVENT:
        case CTRL_BREAK_EVENT:
        case CTRL_CLOSE_EVENT:
        case CTRL_SHUTDOWN_EVENT:
            g_stop_requested.store(true, std::memory_order_release);
            return TRUE;
        default:
            return FALSE;
    }
}
#else
void posix_signal_handler(int) {
    g_stop_requested.store(true, std::memory_order_release);
}
#endif

void install_signal_handlers() {
#if defined(_WIN32)
    (void)::SetConsoleCtrlHandler(win_console_ctrl_handler, TRUE);
#else
    struct sigaction sa {};
    sa.sa_handler = posix_signal_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    (void)::sigaction(SIGINT, &sa, nullptr);
    (void)::sigaction(SIGTERM, &sa, nullptr);
    struct sigaction ign {};
    ign.sa_handler = SIG_IGN;
    sigemptyset(&ign.sa_mask);
    (void)::sigaction(SIGPIPE, &ign, nullptr);
#endif
}

}  // namespace

int main(int argc, char** argv) {
    auto cli_res = jumpup::app::parse_cli_args(argc, argv);
    if (!cli_res) {
        std::cerr << "jumpup: " << cli_res.error().message << "\n";
        return 1;
    }
    if (cli_res.value().exit_early) {
        std::cout << cli_res.value().stdout_text;
        return cli_res.value().exit_code;
    }

    std::vector<std::string> config_warnings;
    auto cfg_res = jumpup::app::load_or_create_daemon_config(
        cli_res.value().options,
        &config_warnings,
        jumpup::app::default_config_path_env(),
        /*persist_missing=*/false);
    if (!cfg_res) {
        const auto fe = jumpup::diag::translate_error(
            cfg_res.error().err_no, cfg_res.error().message, "config");
        std::cerr << "jumpup: configuration error: " << fe.summary
                  << " (" << cfg_res.error().message << ")\n"
                  << "Hint: " << fe.hint << "\n";
        return 1;
    }

    if (cfg_res.value().needs_initial_save) {
        const bool interactive = jumpup::app::is_stdin_interactive() &&
                                 !cli_res.value().options.non_interactive;
        const auto onb_res = jumpup::app::run_first_run_onboarding(
            cfg_res.value().config, std::cin, std::cout, interactive);
        if (!onb_res) {
            const auto fe = jumpup::diag::translate_error(
                onb_res.error().err_no, onb_res.error().message);
            std::cerr << "jumpup: onboarding failed: " << fe.summary
                      << " (" << onb_res.error().message << ")\n"
                      << "Hint: " << fe.hint << "\n";
            return 1;
        }
        jumpup::app::persist_initial_daemon_config(
            cfg_res.value(), &config_warnings);
    }

    install_signal_handlers();

    jumpup::app::DaemonRuntimeOptions rt_opts{};
    if (argc > 0 && argv != nullptr && argv[0] != nullptr) {
        rt_opts.executable_path = argv[0];
    }
    rt_opts.config_save_path = cfg_res.value().active_config_path;
    rt_opts.persisted_ui_bind_override = cfg_res.value().persisted_ui_bind;
    rt_opts.persisted_ui_port_override = cfg_res.value().persisted_ui_port;
    rt_opts.enable_state_persistence = true;
    rt_opts.nethelper_socket_path = cli_res.value().options.nethelper_socket_path;
    rt_opts.allow_pkexec_fallback = !cli_res.value().options.no_pkexec;
    rt_opts.pf_uid = cli_res.value().options.pf_uid;

    jumpup::app::DaemonRunner runner(std::move(rt_opts));
    const auto start_res =
        runner.start(cfg_res.value().config, config_warnings);
    if (!start_res) {
        const auto fe = jumpup::diag::translate_error(
            start_res.error().err_no, start_res.error().message);
        std::cerr << "jumpup: startup failed: " << fe.summary
                  << " (" << start_res.error().message << ")\n"
                  << "Hint: " << fe.hint << "\n";
        if (start_res.error().err_no == EPERM ||
            start_res.error().err_no == EACCES) {
            return 77;
        }
        return 1;
    }

    runner.run_loop(g_stop_requested);
    runner.stop();
    return 0;
}
#endif
