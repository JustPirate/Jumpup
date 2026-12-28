#define JUMPUP_DAEMON_UNIT_TEST 1
#include "../../src/app/main.cpp"

#include "jumpup/stats/json.hpp"
#if defined(__linux__)
#include "jumpup/nethelper/server.hpp"
#include <sys/wait.h>
#endif

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {

std::filesystem::path make_temp_dir(const std::string& name) {
#if defined(_WIN32)
    const unsigned long pid = static_cast<unsigned long>(::GetCurrentProcessId());
#else
    const unsigned long pid = static_cast<unsigned long>(::getpid());
#endif
    const auto base = std::filesystem::temp_directory_path() /
                      ("jumpup_daemon_test_" + std::to_string(pid) + "_" + name);
    std::error_code ec;
    std::filesystem::remove_all(base, ec);
    std::filesystem::create_directories(base, ec);
    return base;
}

struct ScopedTempDir {
    std::filesystem::path path;
    explicit ScopedTempDir(const std::string& name)
        : path(make_temp_dir(name)) {}
    ~ScopedTempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
    ScopedTempDir(const ScopedTempDir&) = delete;
    ScopedTempDir& operator=(const ScopedTempDir&) = delete;
};

uint16_t allocate_free_ui_port() {
    auto cfg_mgr = std::make_shared<jumpup::config::ConfigManager>();
    jumpup::stats::StatsAggregator stats;
    jumpup::ui::UiDependencies udeps{};
    udeps.config_mgr = cfg_mgr;
    udeps.stats = &stats;

    jumpup::ui::UiServer probe(
        std::move(udeps),
        jumpup::ui::UiServerOptions{.bind = "127.0.0.1", .port = 0});
    if (!probe.start().has_value()) {
        return 0;
    }
    const uint16_t port = probe.actual_port();
    probe.stop();
    return port;
}

struct SimpleHttpResponse {
    bool ok = false;
    int status_code = 0;
    std::string body{};
};

#if defined(_WIN32)
using TestSock = SOCKET;
constexpr TestSock kBadSock = INVALID_SOCKET;
void close_test_sock(TestSock s) noexcept {
    if (s != kBadSock) {
        ::closesocket(s);
    }
}
int poll_test_sock(TestSock s, int timeout_ms) noexcept {
    WSAPOLLFD pfd{s, POLLRDNORM, 0};
    return ::WSAPoll(&pfd, 1, timeout_ms);
}
int send_test_sock(TestSock s, const char* data, std::size_t len) noexcept {
    return ::send(s, data, static_cast<int>(len), 0);
}
int recv_test_sock(TestSock s, char* data, std::size_t len) noexcept {
    return ::recv(s, data, static_cast<int>(len), 0);
}
int last_test_sock_err() noexcept {
    const int w = ::WSAGetLastError();
    if (w == WSAEINTR) return EINTR;
    if (w == WSAEWOULDBLOCK) return EWOULDBLOCK;
    return EIO;
}
#else
using TestSock = int;
constexpr TestSock kBadSock = -1;
void close_test_sock(TestSock fd) noexcept {
    if (fd >= 0) {
        ::close(fd);
    }
}
int poll_test_sock(TestSock fd, int timeout_ms) noexcept {
    pollfd pfd{fd, POLLIN, 0};
    while (true) {
        const int rc = ::poll(&pfd, 1, timeout_ms);
        if (rc < 0 && errno == EINTR) {
            continue;
        }
        return rc;
    }
}
ssize_t send_test_sock(TestSock fd, const char* data, std::size_t len) noexcept {
#if defined(MSG_NOSIGNAL)
    return ::send(fd, data, len, MSG_NOSIGNAL);
#else
    return ::send(fd, data, len, 0);
#endif
}
ssize_t recv_test_sock(TestSock fd, char* data, std::size_t len) noexcept {
    return ::recv(fd, data, len, 0);
}
int last_test_sock_err() noexcept {
    return errno;
}
#endif

SimpleHttpResponse http_request_127(
    uint16_t port,
    std::string_view method,
    std::string_view target,
    std::string_view body = {},
    const std::vector<std::pair<std::string, std::string>>& extra_headers = {}) {
    SimpleHttpResponse out{};
    const TestSock sock = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock == kBadSock) {
        return out;
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (::inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr) != 1 ||
        ::connect(sock, reinterpret_cast<const sockaddr*>(&addr),
                  sizeof(addr)) != 0) {
        close_test_sock(sock);
        return out;
    }

    std::string req;
    req.append(method);
    req.push_back(' ');
    req.append(target);
    req.append(" HTTP/1.1\r\nHost: 127.0.0.1:");
    req.append(std::to_string(port));
    req.append("\r\nConnection: close\r\n");
    for (const auto& [k, v] : extra_headers) {
        req.append(k);
        req.append(": ");
        req.append(v);
        req.append("\r\n");
    }
    if (!body.empty() || method == "POST") {
        req.append("Content-Type: application/json\r\nContent-Length: ");
        req.append(std::to_string(body.size()));
        req.append("\r\n");
    }
    req.append("\r\n");
    req.append(body);

    std::size_t sent = 0;
    while (sent < req.size()) {
        const auto n = send_test_sock(sock, req.data() + sent, req.size() - sent);
        if (n > 0) {
            sent += static_cast<std::size_t>(n);
            continue;
        }
        if (n < 0 && last_test_sock_err() == EINTR) {
            continue;
        }
        close_test_sock(sock);
        return out;
    }

    std::string raw;
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(5000);
    char buf[8192]{};
    while (true) {
        const auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now());
        if (rem.count() <= 0) {
            close_test_sock(sock);
            return out;
        }
        const int prc = poll_test_sock(
            sock, static_cast<int>(std::min<long long>(rem.count(), 250)));
        if (prc < 0) {
            close_test_sock(sock);
            return out;
        }
        if (prc == 0) {
            continue;
        }
        const auto n = recv_test_sock(sock, buf, sizeof(buf));
        if (n > 0) {
            raw.append(buf, static_cast<std::size_t>(n));
            continue;
        }
        if (n == 0) {
            break;
        }
        const int err = last_test_sock_err();
        if (err == EINTR || err == EAGAIN || err == EWOULDBLOCK) {
            continue;
        }
        break;
    }
    close_test_sock(sock);

    const std::size_t hdr_end = raw.find("\r\n\r\n");
    if (hdr_end == std::string::npos) {
        return out;
    }
    const std::size_t first_crlf = raw.find("\r\n");
    const std::string_view sline =
        (first_crlf == std::string::npos || first_crlf > hdr_end)
            ? std::string_view(raw.data(), hdr_end)
            : std::string_view(raw.data(), first_crlf);
    const std::size_t sp1 = sline.find(' ');
    if (sp1 == std::string_view::npos || sp1 + 4u > sline.size()) {
        return out;
    }
    out.status_code = std::stoi(std::string(sline.substr(sp1 + 1u, 3u)));
    out.body = raw.substr(hdr_end + 4u);
    out.ok = true;
    return out;
}

TEST(DaemonCliTest, VersionAndHelp) {
    const char* ver_argv[] = {"jumpup", "--version"};
    const auto ver_res = jumpup::app::parse_cli_args(2, ver_argv);
    ASSERT_TRUE(ver_res.has_value());
    EXPECT_TRUE(ver_res.value().exit_early);
    EXPECT_EQ(ver_res.value().exit_code, 0);
    EXPECT_EQ(ver_res.value().stdout_text, "jumpup 1.0.0\n");

    const char* short_ver_argv[] = {"jumpup", "-v"};
    const auto sver_res = jumpup::app::parse_cli_args(2, short_ver_argv);
    ASSERT_TRUE(sver_res.has_value());
    EXPECT_EQ(sver_res.value().stdout_text, "jumpup 1.0.0\n");

    const char* help_argv[] = {"jumpup", "--help"};
    const auto help_res = jumpup::app::parse_cli_args(2, help_argv);
    ASSERT_TRUE(help_res.has_value());
    EXPECT_TRUE(help_res.value().exit_early);
    EXPECT_EQ(help_res.value().exit_code, 0);
    EXPECT_NE(help_res.value().stdout_text.find("--config"), std::string::npos);
    EXPECT_NE(help_res.value().stdout_text.find("--ui-bind"), std::string::npos);
    EXPECT_NE(help_res.value().stdout_text.find("--ui-port"), std::string::npos);
    EXPECT_NE(help_res.value().stdout_text.find("--non-interactive"),
              std::string::npos);
    EXPECT_NE(help_res.value().stdout_text.find("--nethelper-sock"),
              std::string::npos);
    EXPECT_NE(help_res.value().stdout_text.find("--no-pkexec"),
              std::string::npos);
}

TEST(DaemonCliTest, ParsesValidOptionsAndOverrides) {
    const char* argv[] = {
        "jumpup",
        "--config",
        "/tmp/custom.toml",
        "--ui-bind",
        "::1",
        "--ui-port=9091",
    };
    const auto res = jumpup::app::parse_cli_args(6, argv);
    ASSERT_TRUE(res.has_value()) << res.error().message;
    EXPECT_FALSE(res.value().exit_early);
    EXPECT_FALSE(res.value().options.non_interactive);
    ASSERT_TRUE(res.value().options.config_path.has_value());
    EXPECT_EQ(res.value().options.config_path->string(), "/tmp/custom.toml");
    ASSERT_TRUE(res.value().options.ui_bind.has_value());
    EXPECT_EQ(*res.value().options.ui_bind, "::1");
    ASSERT_TRUE(res.value().options.ui_port.has_value());
    EXPECT_EQ(*res.value().options.ui_port, 9091u);

    const char* ni_argv[] = {"jumpup", "--non-interactive"};
    const auto ni_res = jumpup::app::parse_cli_args(2, ni_argv);
    ASSERT_TRUE(ni_res.has_value()) << ni_res.error().message;
    EXPECT_FALSE(ni_res.value().exit_early);
    EXPECT_TRUE(ni_res.value().options.non_interactive);
    EXPECT_FALSE(ni_res.value().options.no_pkexec);
    EXPECT_FALSE(ni_res.value().options.nethelper_socket_path.has_value());

    const char* nh_argv[] = {
        "jumpup",
        "--nethelper-sock",
        "/tmp/custom-nethelper.sock",
        "--no-pkexec",
    };
    const auto nh_res = jumpup::app::parse_cli_args(4, nh_argv);
    ASSERT_TRUE(nh_res.has_value()) << nh_res.error().message;
    EXPECT_TRUE(nh_res.value().options.no_pkexec);
    ASSERT_TRUE(nh_res.value().options.nethelper_socket_path.has_value());
    EXPECT_EQ(nh_res.value().options.nethelper_socket_path->string(),
              "/tmp/custom-nethelper.sock");

    const char* nh_eq_argv[] = {"jumpup", "--nethelper-sock=/run/nh.sock"};
    const auto nh_eq_res = jumpup::app::parse_cli_args(2, nh_eq_argv);
    ASSERT_TRUE(nh_eq_res.has_value()) << nh_eq_res.error().message;
    ASSERT_TRUE(nh_eq_res.value().options.nethelper_socket_path.has_value());
    EXPECT_EQ(nh_eq_res.value().options.nethelper_socket_path->string(),
              "/run/nh.sock");
}

TEST(DaemonCliTest, RejectsInvalidFlagsBindAndPorts) {
    {
        const char* argv[] = {"jumpup", "--unknown-flag"};
        EXPECT_FALSE(jumpup::app::parse_cli_args(2, argv).has_value());
    }
    {
        const char* argv[] = {"jumpup", "positional"};
        EXPECT_FALSE(jumpup::app::parse_cli_args(2, argv).has_value());
    }
    {
        const char* argv[] = {"jumpup", "--config"};
        EXPECT_FALSE(jumpup::app::parse_cli_args(2, argv).has_value());
    }
    {
        const char* argv[] = {"jumpup", "--ui-bind", "not-an-ip"};
        EXPECT_FALSE(jumpup::app::parse_cli_args(3, argv).has_value());
    }
    {
        const char* argv[] = {"jumpup", "--ui-bind", ""};
        EXPECT_FALSE(jumpup::app::parse_cli_args(3, argv).has_value());
    }
    {
        const char* argv[] = {"jumpup", "--ui-port", "0"};
        EXPECT_FALSE(jumpup::app::parse_cli_args(3, argv).has_value());
    }
    {
        const char* argv[] = {"jumpup", "--ui-port", "65536"};
        EXPECT_FALSE(jumpup::app::parse_cli_args(3, argv).has_value());
    }
    {
        const char* argv[] = {"jumpup", "--ui-port", "abc"};
        EXPECT_FALSE(jumpup::app::parse_cli_args(3, argv).has_value());
    }
    {
        const char* argv[] = {"jumpup", "--ui-port", "08080"};
        EXPECT_FALSE(jumpup::app::parse_cli_args(3, argv).has_value());
    }
    {
        const char* argv[] = {"jumpup", "--nethelper-sock"};
        EXPECT_FALSE(jumpup::app::parse_cli_args(2, argv).has_value());
    }
    {
        const char* argv[] = {"jumpup", "--nethelper-sock="};
        EXPECT_FALSE(jumpup::app::parse_cli_args(2, argv).has_value());
    }
    {
        const char* argv[] = {"jumpup", "--nethelper-sock", ""};
        EXPECT_FALSE(jumpup::app::parse_cli_args(3, argv).has_value());
    }
}

TEST(DaemonConfigTest, RejectsMissingConfigAndInvalidUiBindInToml) {
    {
        jumpup::app::CliOptions opts{};
        opts.config_path = "/tmp/jumpup_definitely_missing_123456.toml";
        const auto res = jumpup::app::load_and_validate_daemon_config(opts);
        EXPECT_FALSE(res.has_value());
        EXPECT_EQ(res.error().err_no, ENOENT);
    }

    const auto dir = make_temp_dir("cfg_validate");
    const auto bad_toml = dir / "bad.toml";
    {
        std::ofstream ofs(bad_toml);
        ofs << "[ui]\n"
            << "bind = \"invalid-host-name\"\n"
            << "port = 8080\n";
    }
    {
        jumpup::app::CliOptions opts{};
        opts.config_path = bad_toml;
        const auto res = jumpup::app::load_and_validate_daemon_config(opts);
        EXPECT_FALSE(res.has_value());
        EXPECT_EQ(res.error().err_no, EINVAL);
    }

    const auto good_toml = dir / "good.toml";
    {
        std::ofstream ofs(good_toml);
        ofs << "[general]\n"
            << "listen_port = 0\n"
            << "[ui]\n"
            << "bind = \"127.0.0.1\"\n"
            << "port = 18080\n";
    }
    {
        jumpup::app::CliOptions opts{};
        opts.config_path = good_toml;
        opts.ui_port = 19090;
        const auto res = jumpup::app::load_and_validate_daemon_config(opts);
        ASSERT_TRUE(res.has_value()) << res.error().message;
        EXPECT_EQ(res.value().ui.port, 19090u);
        EXPECT_EQ(res.value().ui.bind, "127.0.0.1");
    }

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

TEST(DaemonConfigTest, FirstLaunchCreatesDefaultConfigFile) {
    ScopedTempDir tmp("first_launch");
    const auto xdg = tmp.path / "xdg_cfg";
    const auto home = tmp.path / "home";
#if defined(_WIN32)
    const auto appdata = tmp.path / "appdata";
    const auto expected_cfg = appdata / "jumpup" / "config.toml";
#else
    const auto expected_cfg = xdg / "jumpup" / "config.toml";
#endif

    ASSERT_FALSE(std::filesystem::exists(expected_cfg));

    jumpup::config::ConfigPathEnv env{};
    env.xdg_config_home = xdg.string();
    env.home = home.string();
#if defined(_WIN32)
    env.app_data = appdata.string();
#endif

    jumpup::app::CliOptions opts{};
    std::vector<std::string> warnings;
    const auto res = jumpup::app::load_or_create_daemon_config(
        opts, &warnings, env, /*persist_missing=*/true);
    ASSERT_TRUE(res.has_value()) << res.error().message;
    EXPECT_TRUE(res.value().created_default_config);
    EXPECT_FALSE(res.value().needs_initial_save);
    ASSERT_TRUE(res.value().active_config_path.has_value());
    EXPECT_EQ(*res.value().active_config_path, expected_cfg);
    EXPECT_TRUE(std::filesystem::exists(expected_cfg.parent_path()));
    EXPECT_TRUE(std::filesystem::exists(expected_cfg));

    // Reloading directly via load_config succeeds and matches defaults
    const auto reloaded = jumpup::config::load_config(expected_cfg);
    ASSERT_TRUE(reloaded.has_value()) << reloaded.error().message;
    EXPECT_EQ(reloaded.value(), res.value().config);

    // Second launch finds existing config and does not recreate it
    const auto second = jumpup::app::load_or_create_daemon_config(
        opts, &warnings, env, /*persist_missing=*/true);
    ASSERT_TRUE(second.has_value()) << second.error().message;
    EXPECT_FALSE(second.value().created_default_config);
    EXPECT_FALSE(second.value().needs_initial_save);
    ASSERT_TRUE(second.value().active_config_path.has_value());
    EXPECT_EQ(*second.value().active_config_path, expected_cfg);
    EXPECT_EQ(second.value().config, res.value().config);
}

TEST(DaemonTorrentControlTest, EngineDisabledReturnsEnotSup) {
    jumpup::app::EngineDisabledTorrentControl ctrl;

    const auto add_b64 = ctrl.add_torrent_base64("AAAA", "./dl");
    EXPECT_FALSE(add_b64.has_value());
    EXPECT_EQ(add_b64.error().err_no, ENOTSUP);

    const auto add_mag = ctrl.add_magnet("magnet:?xt=urn:btih:0123", "./dl");
    EXPECT_FALSE(add_mag.has_value());
    EXPECT_EQ(add_mag.error().err_no, ENOTSUP);

    const auto pause_res = ctrl.pause_torrent("abc");
    EXPECT_FALSE(pause_res.has_value());
    EXPECT_EQ(pause_res.error().err_no, ENOTSUP);

    const auto resume_res = ctrl.resume_torrent("abc");
    EXPECT_FALSE(resume_res.has_value());
    EXPECT_EQ(resume_res.error().err_no, ENOTSUP);

    const auto rm_res = ctrl.remove_torrent("abc", false);
    EXPECT_FALSE(rm_res.has_value());
    EXPECT_EQ(rm_res.error().err_no, ENOTSUP);

    const auto prio_res = ctrl.set_file_priority("abc", 0, 4);
    EXPECT_FALSE(prio_res.has_value());
    EXPECT_EQ(prio_res.error().err_no, ENOTSUP);
}

TEST(DaemonRunnerTest, StartupFailureOnOccupiedPortRollsBackCleanly) {
    auto cfg_mgr = std::make_shared<jumpup::config::ConfigManager>();
    jumpup::stats::StatsAggregator stats;
    jumpup::ui::UiDependencies udeps{};
    udeps.config_mgr = cfg_mgr;
    udeps.stats = &stats;

    jumpup::ui::UiServer occupier(
        std::move(udeps),
        jumpup::ui::UiServerOptions{.bind = "127.0.0.1", .port = 0});
    ASSERT_TRUE(occupier.start().has_value());
    const uint16_t occupied_port = occupier.actual_port();
    ASSERT_NE(occupied_port, 0u);

    const auto tmp = make_temp_dir("rollback");
    jumpup::config::JumpUpConfig cfg{};
    cfg.general.save_dir = (tmp / "dl").string();
    cfg.general.listen_port = 0;
    cfg.general.enable_dht = false;
    cfg.ui.bind = "127.0.0.1";
    cfg.ui.port = occupied_port;

    jumpup::app::DaemonRuntimeOptions rt_opts{};
    rt_opts.enable_platform_route_antileak = false;
    jumpup::app::DaemonRunner runner(rt_opts);

    const auto start_res = runner.start(cfg);
    EXPECT_FALSE(start_res.has_value());
    EXPECT_EQ(runner.actual_ui_port(), 0u);
    runner.stop();

    occupier.stop();
    std::error_code ec;
    std::filesystem::remove_all(tmp, ec);
}

TEST(DaemonRunnerTest, StartTickAndCleanStop) {
    auto cfg_mgr = std::make_shared<jumpup::config::ConfigManager>();
    jumpup::stats::StatsAggregator stats;
    jumpup::ui::UiDependencies udeps{};
    udeps.config_mgr = cfg_mgr;
    udeps.stats = &stats;

    jumpup::ui::UiServer probe(
        std::move(udeps),
        jumpup::ui::UiServerOptions{.bind = "127.0.0.1", .port = 0});
    ASSERT_TRUE(probe.start().has_value());
    const uint16_t free_port = probe.actual_port();
    probe.stop();

    const auto tmp = make_temp_dir("lifecycle");
    jumpup::config::JumpUpConfig cfg{};
    cfg.general.save_dir = (tmp / "dl").string();
    cfg.general.log_dir = (tmp / "logs").string();
    cfg.general.listen_port = 0;
    cfg.general.enable_dht = false;
    cfg.ui.bind = "127.0.0.1";
    cfg.ui.port = free_port;

    jumpup::app::DaemonRuntimeOptions rt_opts{};
    rt_opts.enable_platform_route_antileak = false;
    jumpup::app::DaemonRunner runner(rt_opts);

    const auto start_res = runner.start(cfg);
    ASSERT_TRUE(start_res.has_value()) << start_res.error().message;
    EXPECT_EQ(runner.actual_ui_port(), free_port);
    runner.tick_once();

    std::atomic<bool> stop_flag{true};
    runner.run_loop(stop_flag);
    runner.stop();
    EXPECT_EQ(runner.actual_ui_port(), 0u);

    std::error_code ec;
    std::filesystem::remove_all(tmp, ec);
}

TEST(DaemonRunnerTest, CliUiOverridesDoNotClobberSavedConfig) {
    ScopedTempDir tmp("cli_override");
    const auto cfg_path = tmp.path / "config.toml";

    const uint16_t override_port = allocate_free_ui_port();
    ASSERT_NE(override_port, 0u);
    constexpr uint16_t kPersistedPort = 18080;
    ASSERT_NE(override_port, kPersistedPort);

    jumpup::config::JumpUpConfig initial{};
    initial.general.save_dir = (tmp.path / "dl").string();
    initial.general.log_dir = (tmp.path / "logs").string();
    initial.general.listen_port = 0;
    initial.general.enable_dht = false;
    initial.ui.bind = "127.0.0.1";
    initial.ui.port = kPersistedPort;
    ASSERT_TRUE(jumpup::config::save_config(cfg_path, initial).has_value());

    jumpup::app::CliOptions cli{};
    cli.config_path = cfg_path;
    cli.ui_port = override_port;
    std::vector<std::string> warnings;
    const auto resolved = jumpup::app::load_or_create_daemon_config(
        cli, &warnings, jumpup::app::default_config_path_env(),
        /*persist_missing=*/true);
    ASSERT_TRUE(resolved.has_value()) << resolved.error().message;
    EXPECT_EQ(resolved.value().config.ui.port, override_port);
    EXPECT_EQ(resolved.value().persisted_ui_port,
              std::optional<uint16_t>(kPersistedPort));
    ASSERT_EQ(resolved.value().active_config_path,
              std::optional<std::filesystem::path>(cfg_path));

    jumpup::app::DaemonRuntimeOptions rt_opts{};
    rt_opts.enable_platform_route_antileak = false;
    rt_opts.config_save_path = resolved.value().active_config_path;
    rt_opts.persisted_ui_bind_override = resolved.value().persisted_ui_bind;
    rt_opts.persisted_ui_port_override = resolved.value().persisted_ui_port;

    jumpup::app::DaemonRunner runner(rt_opts);
    ASSERT_TRUE(runner.start(resolved.value().config, warnings).has_value());
    ASSERT_EQ(runner.actual_ui_port(), override_port);

    const auto resp = http_request_127(
        runner.actual_ui_port(), "POST", "/api/v1/settings",
        R"({"max_download_rate_bps": 2097152, "max_upload_rate_bps": 524288})");
    ASSERT_TRUE(resp.ok);
    EXPECT_EQ(resp.status_code, 200) << resp.body;

    runner.stop();

    const auto reloaded = jumpup::config::load_config(cfg_path);
    ASSERT_TRUE(reloaded.has_value()) << reloaded.error().message;
    EXPECT_EQ(reloaded.value().general.max_download_rate_bps, 2097152);
    EXPECT_EQ(reloaded.value().general.max_upload_rate_bps, 524288);
    EXPECT_EQ(reloaded.value().ui.port, kPersistedPort);
    EXPECT_EQ(reloaded.value().ui.bind, "127.0.0.1");
}

TEST(DaemonRunnerTest, WebUiMutationsPersistAcrossDaemonRestart) {
    ScopedTempDir tmp("webui_persist");
    const auto cfg_path = tmp.path / "jumpup" / "config.toml";

    const uint16_t port1 = allocate_free_ui_port();
    ASSERT_NE(port1, 0u);

    jumpup::config::JumpUpConfig seeded{};
    seeded.general.save_dir = (tmp.path / "dl").string();
    seeded.general.log_dir = (tmp.path / "logs").string();
    seeded.general.listen_port = 0;
    seeded.general.enable_dht = false;
    seeded.ui.bind = "127.0.0.1";
    seeded.ui.port = port1;

    jumpup::config::InterfacePolicyConfig wan0{};
    wan0.enabled = true;
    wan0.is_metered = false;
    wan0.metered_limit_bytes = 0;
    seeded.interfaces["wan0"] = wan0;

    ASSERT_TRUE(jumpup::config::save_config(cfg_path, seeded).has_value());

    {
        jumpup::app::DaemonRuntimeOptions rt1{};
        rt1.enable_platform_route_antileak = false;
        rt1.config_save_path = cfg_path;
        jumpup::app::DaemonRunner runner1(rt1);
        const auto s1 = runner1.start(seeded);
        ASSERT_TRUE(s1.has_value()) << s1.error().message;
        const uint16_t actual1 = runner1.actual_ui_port();
        ASSERT_EQ(actual1, port1);

        const auto r_disable = http_request_127(
            actual1, "POST", "/api/v1/interfaces/wan0/disable", "{}");
        ASSERT_TRUE(r_disable.ok);
        EXPECT_EQ(r_disable.status_code, 200) << r_disable.body;

        const auto r_iface_cfg = http_request_127(
            actual1, "POST", "/api/v1/interfaces/wan0/config",
            R"({"is_metered": true, "metered_cap_mb": 250})");
        ASSERT_TRUE(r_iface_cfg.ok);
        EXPECT_EQ(r_iface_cfg.status_code, 200) << r_iface_cfg.body;

        const auto r_settings = http_request_127(
            actual1, "POST", "/api/v1/settings",
            R"({"max_download_rate_bps": 5242880, "max_upload_rate_bps": 1048576})");
        ASSERT_TRUE(r_settings.ok);
        EXPECT_EQ(r_settings.status_code, 200) << r_settings.body;

        const auto r_mptcp = http_request_127(
            actual1, "POST", "/api/v1/mptcp",
            R"({"enabled": true, "vps_host": "198.51.100.42", "vps_port": 19045, "path_manager": "userspace"})");
        ASSERT_TRUE(r_mptcp.ok);
        EXPECT_EQ(r_mptcp.status_code, 200) << r_mptcp.body;

        runner1.stop();
    }

    // Ensure no temp leftovers on disk
    for (const auto& entry :
         std::filesystem::directory_iterator(cfg_path.parent_path())) {
        EXPECT_EQ(entry.path().filename().string().find(".tmp."),
                  std::string::npos)
            << "Leftover temp file: " << entry.path();
    }

    // Reload config.toml into a second DaemonRunner and verify via GET /api/v1/config
    const uint16_t port2 = allocate_free_ui_port();
    ASSERT_NE(port2, 0u);

    jumpup::app::CliOptions cli2{};
    cli2.config_path = cfg_path;
    cli2.ui_port = port2;
    std::vector<std::string> warnings2;
    const auto resolved2 = jumpup::app::load_or_create_daemon_config(
        cli2, &warnings2, jumpup::app::default_config_path_env(),
        /*persist_missing=*/true);
    ASSERT_TRUE(resolved2.has_value()) << resolved2.error().message;

    jumpup::app::DaemonRuntimeOptions rt2{};
    rt2.enable_platform_route_antileak = false;
    rt2.config_save_path = resolved2.value().active_config_path;
    rt2.persisted_ui_bind_override = resolved2.value().persisted_ui_bind;
    rt2.persisted_ui_port_override = resolved2.value().persisted_ui_port;

    jumpup::app::DaemonRunner runner2(rt2);
    const auto s2 = runner2.start(resolved2.value().config, warnings2);
    ASSERT_TRUE(s2.has_value()) << s2.error().message;
    ASSERT_EQ(runner2.actual_ui_port(), port2);

    const auto r_cfg =
        http_request_127(runner2.actual_ui_port(), "GET", "/api/v1/config");
    ASSERT_TRUE(r_cfg.ok);
    EXPECT_EQ(r_cfg.status_code, 200) << r_cfg.body;

    const auto parsed = jumpup::stats::parse_json(r_cfg.body);
    ASSERT_TRUE(parsed.has_value()) << parsed.error().message;
    ASSERT_TRUE(parsed.value().is_object());

    const auto* root = parsed.value().as_object();
    ASSERT_NE(root, nullptr);

    const auto* general = parsed.value().find("general");
    ASSERT_NE(general, nullptr);
    ASSERT_NE(general->find("max_download_rate_bps"), nullptr);
    EXPECT_EQ(general->find("max_download_rate_bps")->as_int64(),
              std::optional<int64_t>(5242880));
    ASSERT_NE(general->find("max_upload_rate_bps"), nullptr);
    EXPECT_EQ(general->find("max_upload_rate_bps")->as_int64(),
              std::optional<int64_t>(1048576));

    const auto* ifaces = parsed.value().find("interfaces");
    ASSERT_NE(ifaces, nullptr);
    const auto* wan0_json = ifaces->find("wan0");
    ASSERT_NE(wan0_json, nullptr);
    EXPECT_EQ(wan0_json->find("enabled")->as_bool(),
              std::optional<bool>(false));
    EXPECT_EQ(wan0_json->find("is_metered")->as_bool(),
              std::optional<bool>(true));
    EXPECT_EQ(wan0_json->find("metered_limit_bytes")->as_uint64(),
              std::optional<uint64_t>(250ULL * 1024ULL * 1024ULL));
    EXPECT_EQ(wan0_json->find("metered_cap_mb")->as_uint64(),
              std::optional<uint64_t>(250ULL));

    const auto* mptcp = parsed.value().find("mptcp");
    ASSERT_NE(mptcp, nullptr);
    EXPECT_EQ(mptcp->find("enabled")->as_bool(), std::optional<bool>(true));
    ASSERT_NE(mptcp->find("vps_host")->as_string(), nullptr);
    EXPECT_EQ(*mptcp->find("vps_host")->as_string(), "198.51.100.42");
    EXPECT_EQ(mptcp->find("vps_port")->as_uint64(),
              std::optional<uint64_t>(19045));
    ASSERT_NE(mptcp->find("path_manager")->as_string(), nullptr);
    EXPECT_EQ(*mptcp->find("path_manager")->as_string(), "userspace");

    runner2.stop();
}

TEST(FirstRunOnboardingTest,
     InteractiveEmptyInputAcceptsXdgDefaultAndCreatesDirectory) {
    ScopedTempDir tmp("onboarding_empty_default");
    const auto home = tmp.path / "home";
#if defined(_WIN32)
    const auto expected_dl = home / "Downloads";
#else
    const auto expected_dl = tmp.path / "xdg_downloads";
#endif
    ASSERT_TRUE(std::filesystem::create_directories(home));

    jumpup::config::DownloadPathEnv dl_env{};
    dl_env.home = home.string();
#if defined(_WIN32)
    dl_env.user_profile = home.string();
#else
    dl_env.xdg_download_dir = expected_dl.string();
#endif

    jumpup::config::JumpUpConfig cfg{};
    cfg.general.save_dir =
        jumpup::config::resolve_default_download_dir(dl_env).string();
    ASSERT_FALSE(std::filesystem::exists(expected_dl));

    std::istringstream in("\n");
    std::ostringstream out;
    const auto res = jumpup::app::run_first_run_onboarding(
        cfg, in, out, /*interactive=*/true, dl_env);
    ASSERT_TRUE(res.has_value()) << res.error().message;
    EXPECT_EQ(cfg.general.save_dir, expected_dl.string());
    EXPECT_TRUE(std::filesystem::is_directory(expected_dl));
    EXPECT_NE(out.str().find("Download directory ["), std::string::npos);
}

TEST(FirstRunOnboardingTest,
     InteractiveRepromptsOnInvalidInputUntilValidPathEntered) {
    ScopedTempDir tmp("onboarding_reprompt");
    const auto home = tmp.path / "home";
    const auto xdg_dl = tmp.path / "xdg_downloads";
    const auto regular_file = tmp.path / "existing_file.txt";
    const auto valid_custom = tmp.path / "chosen_downloads";
    ASSERT_TRUE(std::filesystem::create_directories(home));
    {
        std::ofstream ofs(regular_file);
        ofs << "not a directory\n";
    }

    jumpup::config::DownloadPathEnv dl_env{};
    dl_env.home = home.string();
    dl_env.xdg_download_dir = xdg_dl.string();

    jumpup::config::JumpUpConfig cfg{};
    cfg.general.save_dir =
        jumpup::config::resolve_default_download_dir(dl_env).string();

    std::istringstream in(regular_file.string() + "\n" +
                          valid_custom.string() + "\n");
    std::ostringstream out;
    const auto res = jumpup::app::run_first_run_onboarding(
        cfg, in, out, /*interactive=*/true, dl_env);
    ASSERT_TRUE(res.has_value()) << res.error().message;
    EXPECT_NE(out.str().find("Invalid download directory:"), std::string::npos);
    EXPECT_EQ(cfg.general.save_dir, valid_custom.string());
    EXPECT_TRUE(std::filesystem::is_directory(valid_custom));
}

TEST(FirstRunOnboardingTest,
     InteractiveEofReturnsEinvalAndDoesNotPersistUnconfirmedConfig) {
    ScopedTempDir tmp("onboarding_eof");
    const auto xdg_cfg = tmp.path / "xdg_cfg";
    const auto home = tmp.path / "home";
    const auto regular_file = tmp.path / "existing_file.txt";
    ASSERT_TRUE(std::filesystem::create_directories(home));
    {
        std::ofstream ofs(regular_file);
        ofs << "not a directory\n";
    }

    jumpup::config::ConfigPathEnv cfg_env{};
    cfg_env.xdg_config_home = xdg_cfg.string();
    cfg_env.home = home.string();
#if defined(_WIN32)
    cfg_env.app_data = xdg_cfg.string();
#endif

    jumpup::app::CliOptions cli{};
    std::vector<std::string> warnings;
    auto resolved = jumpup::app::load_or_create_daemon_config(
        cli, &warnings, cfg_env, /*persist_missing=*/false);
    ASSERT_TRUE(resolved.has_value()) << resolved.error().message;
    ASSERT_TRUE(resolved.value().needs_initial_save);
    const auto expected_cfg_path = xdg_cfg / "jumpup" / "config.toml";
    ASSERT_FALSE(std::filesystem::exists(expected_cfg_path));

    jumpup::config::DownloadPathEnv dl_env{};
    dl_env.home = home.string();
    dl_env.xdg_download_dir = (tmp.path / "xdg_dl").string();
#if defined(_WIN32)
    dl_env.user_profile = home.string();
#endif

    // Provide one invalid line followed immediately by EOF (no trailing valid line).
    std::istringstream in(regular_file.string() + "\n");
    std::ostringstream out;
    const auto onb_res = jumpup::app::run_first_run_onboarding(
        resolved.value().config, in, out, /*interactive=*/true, dl_env);
    ASSERT_FALSE(onb_res.has_value());
    EXPECT_EQ(onb_res.error().err_no, EINVAL);
    EXPECT_NE(out.str().find("Invalid download directory:"), std::string::npos);

    // Since onboarding failed, caller skips persist_initial_daemon_config:
    // needs_initial_save remains true and config.toml is not written.
    EXPECT_TRUE(resolved.value().needs_initial_save);
    EXPECT_FALSE(std::filesystem::exists(expected_cfg_path));
}

TEST(FirstRunOnboardingTest,
     NonInteractiveModeUsesXdgDefaultWithoutBlockingAndCreatesDirectory) {
    ScopedTempDir tmp("onboarding_non_interactive");
    const auto home = tmp.path / "home";
#if defined(_WIN32)
    const auto expected_dl = home / "Downloads";
#else
    const auto expected_dl = tmp.path / "non_interactive_dl";
#endif
    ASSERT_TRUE(std::filesystem::create_directories(home));

    jumpup::config::DownloadPathEnv dl_env{};
    dl_env.home = home.string();
#if defined(_WIN32)
    dl_env.user_profile = home.string();
#else
    dl_env.xdg_download_dir = expected_dl.string();
#endif

    jumpup::config::JumpUpConfig cfg{};
    cfg.general.save_dir =
        jumpup::config::resolve_default_download_dir(dl_env).string();
    ASSERT_FALSE(std::filesystem::exists(expected_dl));

    // Empty stream (EOF immediately) would fail in interactive mode, but
    // non-interactive mode must not read from `in` at all.
    std::istringstream in;
    std::ostringstream out;
    const auto res = jumpup::app::run_first_run_onboarding(
        cfg, in, out, /*interactive=*/false, dl_env);
    ASSERT_TRUE(res.has_value()) << res.error().message;
    EXPECT_EQ(cfg.general.save_dir, expected_dl.string());
    EXPECT_TRUE(std::filesystem::is_directory(expected_dl));
}

TEST(FirstRunOnboardingTest,
     FullRoundTripPersistsSelectedDirAndSkipsOnboardingOnSubsequentLaunch) {
    ScopedTempDir tmp("onboarding_round_trip");
    const auto xdg_cfg = tmp.path / "xdg_cfg";
    const auto home = tmp.path / "home";
    const auto custom_dl = tmp.path / "my_custom_downloads";
    ASSERT_TRUE(std::filesystem::create_directories(home));

    jumpup::config::ConfigPathEnv cfg_env{};
    cfg_env.xdg_config_home = xdg_cfg.string();
    cfg_env.home = home.string();
#if defined(_WIN32)
    cfg_env.app_data = xdg_cfg.string();
#endif

    jumpup::config::DownloadPathEnv dl_env{};
    dl_env.home = home.string();
    dl_env.xdg_download_dir = (tmp.path / "default_xdg_dl").string();
#if defined(_WIN32)
    dl_env.user_profile = home.string();
#endif

    // First launch: missing config -> deferred save
    jumpup::app::CliOptions cli{};
    std::vector<std::string> warnings;
    auto first = jumpup::app::load_or_create_daemon_config(
        cli, &warnings, cfg_env, /*persist_missing=*/false);
    ASSERT_TRUE(first.has_value()) << first.error().message;
    EXPECT_TRUE(first.value().needs_initial_save);
    EXPECT_FALSE(first.value().created_default_config);

    // Onboarding chooses custom_dl
    first.value().config.general.save_dir =
        jumpup::config::resolve_default_download_dir(dl_env).string();
    std::istringstream in(custom_dl.string() + "\n");
    std::ostringstream out;
    const auto onb_res = jumpup::app::run_first_run_onboarding(
        first.value().config, in, out, /*interactive=*/true, dl_env);
    ASSERT_TRUE(onb_res.has_value()) << onb_res.error().message;
    EXPECT_EQ(first.value().config.general.save_dir, custom_dl.string());
    EXPECT_TRUE(std::filesystem::is_directory(custom_dl));

    // Persist initial config after successful onboarding
    jumpup::app::persist_initial_daemon_config(first.value(), &warnings);
    EXPECT_TRUE(first.value().created_default_config);
    EXPECT_FALSE(first.value().needs_initial_save);
    const auto cfg_path = xdg_cfg / "jumpup" / "config.toml";
    ASSERT_TRUE(std::filesystem::exists(cfg_path));

    // Subsequent launch loads the persisted custom save_dir with no re-onboarding
    auto second = jumpup::app::load_or_create_daemon_config(
        cli, &warnings, cfg_env, /*persist_missing=*/false);
    ASSERT_TRUE(second.has_value()) << second.error().message;
    EXPECT_FALSE(second.value().needs_initial_save);
    EXPECT_FALSE(second.value().created_default_config);
    EXPECT_EQ(second.value().config.general.save_dir, custom_dl.string());
    ASSERT_TRUE(second.value().active_config_path.has_value());
    EXPECT_EQ(*second.value().active_config_path, cfg_path);
}

#if defined(JUMPUP_DAEMON_BIN) && !defined(_WIN32)
TEST(DaemonSubprocessTest, VersionFlagOutputsExpectedBanner) {
    const std::string cmd = std::string("\"") + JUMPUP_DAEMON_BIN + "\" --version";
    FILE* pipe = ::popen(cmd.c_str(), "r");
    ASSERT_NE(pipe, nullptr);
    char buf[256]{};
    std::string out;
    while (std::fgets(buf, sizeof(buf), pipe) != nullptr) {
        out += buf;
    }
    const int status = ::pclose(pipe);
    EXPECT_EQ(status, 0);
    EXPECT_EQ(out, "jumpup 1.0.0\n");
}
#endif

#if defined(__linux__)

class MockNethelperBackend final : public jumpup::nethelper::INethelperBackend {
public:
    bool has_cap_net_admin() const noexcept override { return true; }

    jumpup::common::Result<jumpup::nethelper::ApplyWanRouteResult>
    apply_wan_route(const jumpup::platform::WanRouteSpec& spec) override {
        std::lock_guard<std::mutex> lock(mu_);
        ++apply_route_calls;
        jumpup::nethelper::ApplyWanRouteResult res{};
        res.route_status.native_id = spec.native_id;
        res.route_status.ifindex = spec.ifindex;
        res.route_status.active = true;
        return jumpup::common::Result<
            jumpup::nethelper::ApplyWanRouteResult>::ok(res);
    }

    jumpup::common::Result<void> remove_wan_route(
        const jumpup::nethelper::RemoveWanRouteRequest&) override {
        std::lock_guard<std::mutex> lock(mu_);
        ++remove_route_calls;
        return jumpup::common::Result<void>::ok();
    }

    jumpup::common::Result<jumpup::route::AntileakPolicy> sync_antileak(
        const jumpup::platform::AntileakPolicy& policy) override {
        std::lock_guard<std::mutex> lock(mu_);
        antileak_policies.push_back(policy);
        jumpup::route::AntileakPolicy out{};
        out.uid = policy.uid;
        out.strict_unmarked = policy.strict_unmarked;
        out.denied_ifaces = policy.denied_native_ids;
        for (const auto& b : policy.allowed_wans) {
            out.allowed_bindings.push_back(
                jumpup::route::AllowedBinding{b.fwmark, b.native_id});
        }
        return jumpup::common::Result<jumpup::route::AntileakPolicy>::ok(
            std::move(out));
    }

    jumpup::common::Result<void> teardown() override {
        std::lock_guard<std::mutex> lock(mu_);
        ++teardown_calls;
        return jumpup::common::Result<void>::ok();
    }

    jumpup::common::Result<jumpup::route::RouteSystemStatus> status() override {
        std::lock_guard<std::mutex> lock(mu_);
        jumpup::route::RouteSystemStatus st{};
        st.antileak_active = !antileak_policies.empty();
        return jumpup::common::Result<jumpup::route::RouteSystemStatus>::ok(
            std::move(st));
    }

    jumpup::common::Result<void> mptcp_sync_fwmark_rule(
        const jumpup::nethelper::MptcpFwmarkRuleSpec&) override {
        std::lock_guard<std::mutex> lock(mu_);
        ++mptcp_rule_sync_calls;
        return jumpup::common::Result<void>::ok();
    }

    jumpup::common::Result<void> mptcp_remove_fwmark_rule(
        const jumpup::nethelper::MptcpRemoveFwmarkRuleSpec&) override {
        std::lock_guard<std::mutex> lock(mu_);
        ++mptcp_rule_remove_calls;
        return jumpup::common::Result<void>::ok();
    }

    jumpup::common::Result<void> mptcp_sync_endpoints(
        const jumpup::nethelper::MptcpEndpointSyncSpec&) override {
        std::lock_guard<std::mutex> lock(mu_);
        ++mptcp_ep_sync_calls;
        return jumpup::common::Result<void>::ok();
    }

    jumpup::common::Result<void> mptcp_flush_endpoints() override {
        std::lock_guard<std::mutex> lock(mu_);
        ++mptcp_flush_calls;
        return jumpup::common::Result<void>::ok();
    }

    std::mutex mu_{};
    int apply_route_calls = 0;
    int remove_route_calls = 0;
    int teardown_calls = 0;
    int mptcp_rule_sync_calls = 0;
    int mptcp_rule_remove_calls = 0;
    int mptcp_ep_sync_calls = 0;
    int mptcp_flush_calls = 0;
    std::vector<jumpup::platform::AntileakPolicy> antileak_policies{};
};

TEST(DaemonNethelperTest,
     WiresMockNethelperOverUnixSocketAndClampsStrictUnmarked) {
    ScopedTempDir tmp("nh_ok");
    const auto sock_path = tmp.path / "nh.sock";

    auto backend = std::make_shared<MockNethelperBackend>();
    jumpup::nethelper::NethelperServerOptions sopts{};
    sopts.mode = jumpup::nethelper::NethelperServerOptions::Mode::UnixSocket;
    sopts.socket_path = sock_path;
    sopts.enforce_peer_uid_policy = false;
    jumpup::nethelper::NethelperServer server(backend, sopts);
    ASSERT_TRUE(server.start().has_value());

    const uint16_t ui_port = allocate_free_ui_port();
    ASSERT_NE(ui_port, 0u);

    jumpup::config::JumpUpConfig cfg{};
    cfg.general.save_dir = (tmp.path / "dl").string();
    cfg.general.log_dir = (tmp.path / "logs").string();
    cfg.general.listen_port = 0;
    cfg.general.enable_dht = false;
    cfg.general.strict_unmarked = true;
    cfg.ui.bind = "127.0.0.1";
    cfg.ui.port = ui_port;

    jumpup::app::DaemonRuntimeOptions rt_opts{};
    rt_opts.enable_platform_route_antileak = true;
    rt_opts.enable_nethelper = true;
    rt_opts.nethelper_socket_path = sock_path;
    rt_opts.allow_pkexec_fallback = false;

    jumpup::app::DaemonRunner runner(rt_opts);
    const auto start_res = runner.start(cfg);
    ASSERT_TRUE(start_res.has_value()) << start_res.error().message;
    runner.tick_once();
    runner.stop();
    server.stop();

    const bool elevated = jumpup::platform::platform_capabilities().has_elevation;
    std::lock_guard<std::mutex> lock(backend->mu_);
    ASSERT_FALSE(backend->antileak_policies.empty());
    for (const auto& pol : backend->antileak_policies) {
        EXPECT_EQ(pol.strict_unmarked, elevated);
    }
    EXPECT_GE(backend->teardown_calls, 1);
}

TEST(DaemonNethelperTest,
     MissingNethelperReturnsEpermUnprivilegedAndExits77InSubprocess) {
    if (jumpup::platform::platform_capabilities().has_elevation) {
        GTEST_SKIP() << "Requires unprivileged process";
    }

    ScopedTempDir tmp("nh_missing");
    const auto missing_sock = tmp.path / "missing.sock";

    jumpup::config::JumpUpConfig cfg{};
    cfg.general.save_dir = (tmp.path / "dl").string();
    cfg.general.listen_port = 0;
    cfg.general.enable_dht = false;
    cfg.ui.bind = "127.0.0.1";
    cfg.ui.port = 18080;

    jumpup::app::DaemonRuntimeOptions rt_opts{};
    rt_opts.enable_platform_route_antileak = true;
    rt_opts.enable_nethelper = true;
    rt_opts.nethelper_socket_path = missing_sock;
    rt_opts.allow_pkexec_fallback = false;

    jumpup::app::DaemonRunner runner(rt_opts);
    const auto start_res = runner.start(cfg);
    ASSERT_FALSE(start_res.has_value());
    EXPECT_EQ(start_res.error().err_no, EPERM);
    EXPECT_NE(start_res.error().message.find("jumpup-nethelper.socket"),
              std::string::npos);

#if defined(JUMPUP_DAEMON_BIN)
    const auto cfg_path = tmp.path / "config.toml";
    ASSERT_TRUE(jumpup::config::save_config(cfg_path, cfg).has_value());

    const pid_t pid = ::fork();
    ASSERT_GE(pid, 0);
    if (pid == 0) {
        std::string bin_s(JUMPUP_DAEMON_BIN);
        std::string cfg_s = cfg_path.string();
        std::string sock_s = missing_sock.string();
        std::string a1 = "--non-interactive";
        std::string a2 = "--no-pkexec";
        std::string a3 = "--config";
        std::string a4 = "--nethelper-sock";
        char* const argv[] = {
            bin_s.data(), a1.data(), a2.data(), a3.data(),
            cfg_s.data(), a4.data(), sock_s.data(), nullptr};
        ::execv(bin_s.c_str(), argv);
        ::_exit(127);
    }

    int status = 0;
    ASSERT_EQ(::waitpid(pid, &status, 0), pid);
    ASSERT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 77);
#endif
}

TEST(DaemonNethelperTest,
     UnauthorizedNethelperClientReturnsEpermWithGroupHint) {
    if (::geteuid() == 0) {
        GTEST_SKIP() << "Requires non-root UID to exercise SO_PEERCRED denial";
    }

    ScopedTempDir tmp("nh_unauth");
    const auto sock_path = tmp.path / "nh.sock";

    auto backend = std::make_shared<MockNethelperBackend>();
    jumpup::nethelper::NethelperServerOptions sopts{};
    sopts.mode = jumpup::nethelper::NethelperServerOptions::Mode::UnixSocket;
    sopts.socket_path = sock_path;
    sopts.enforce_peer_uid_policy = true;
    sopts.allowed_group = "jumpup";
    sopts.group_lookup_fn = [](std::string_view,
                               uint32_t,
                               std::optional<uint32_t>) {
        return jumpup::nethelper::GroupLookupResult{true, 99999u, false};
    };
    jumpup::nethelper::NethelperServer server(backend, sopts);
    ASSERT_TRUE(server.start().has_value());

    jumpup::config::JumpUpConfig cfg{};
    cfg.general.save_dir = (tmp.path / "dl").string();
    cfg.general.listen_port = 0;
    cfg.general.enable_dht = false;
    cfg.ui.bind = "127.0.0.1";
    cfg.ui.port = 18081;

    jumpup::app::DaemonRuntimeOptions rt_opts{};
    rt_opts.enable_platform_route_antileak = true;
    rt_opts.enable_nethelper = true;
    rt_opts.nethelper_socket_path = sock_path;
    rt_opts.allow_pkexec_fallback = false;

    jumpup::app::DaemonRunner runner(rt_opts);
    const auto start_res = runner.start(cfg);
    server.stop();

    ASSERT_FALSE(start_res.has_value());
    EXPECT_EQ(start_res.error().err_no, EPERM);
    EXPECT_NE(start_res.error().message.find("jumpup-nethelper.socket"),
              std::string::npos);
    EXPECT_NE(start_res.error().message.find("sudo usermod -aG jumpup"),
              std::string::npos);
}

#endif

TEST(DaemonRunnerTest,
     NonLoopbackBindGenerates0600TokensNotPersistedToConfigAndCleansOnStop) {
    ScopedTempDir tmp("non_loopback_tokens");
    const auto cfg_path = tmp.path / "cfg" / "config.toml";

    const uint16_t port = allocate_free_ui_port();
    ASSERT_NE(port, 0u);

    jumpup::config::JumpUpConfig cfg{};
    cfg.general.save_dir = (tmp.path / "dl").string();
    cfg.general.log_dir = (tmp.path / "logs").string();
    cfg.general.listen_port = 0;
    cfg.general.enable_dht = false;
    cfg.ui.bind = "0.0.0.0";
    cfg.ui.port = port;
    cfg.ui.auth_enabled = false;
    cfg.ui.auth_token.clear();
    cfg.ui.auth_password_hash.clear();
    ASSERT_TRUE(jumpup::config::save_config(cfg_path, cfg).has_value());

    jumpup::app::DaemonRuntimeOptions rt_opts{};
    rt_opts.enable_platform_route_antileak = false;
    rt_opts.config_save_path = cfg_path;
    rt_opts.xdg_runtime_dir_override = std::string{};

    jumpup::app::DaemonRunner runner(rt_opts);
    const auto start_res = runner.start(cfg);
    ASSERT_TRUE(start_res.has_value()) << start_res.error().message;
    ASSERT_EQ(runner.actual_ui_port(), port);

    const auto local_tok_path = cfg_path.parent_path() / "local.token";
    const auto ui_tok_path = cfg_path.parent_path() / "ui.token";
    EXPECT_EQ(runner.local_token_path(),
              std::optional<std::filesystem::path>(local_tok_path));
    EXPECT_EQ(runner.ui_token_path(),
              std::optional<std::filesystem::path>(ui_tok_path));
    ASSERT_TRUE(std::filesystem::exists(local_tok_path));
    ASSERT_TRUE(std::filesystem::exists(ui_tok_path));

#if !defined(_WIN32)
    struct stat st_local {};
    ASSERT_EQ(::stat(local_tok_path.c_str(), &st_local), 0);
    EXPECT_EQ(st_local.st_mode & 0777, 0600);

    struct stat st_ui {};
    ASSERT_EQ(::stat(ui_tok_path.c_str(), &st_ui), 0);
    EXPECT_EQ(st_ui.st_mode & 0777, 0600);
#endif

    auto read_trimmed = [](const std::filesystem::path& p) {
        std::ifstream ifs(p);
        std::string s;
        std::getline(ifs, s);
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) {
            s.pop_back();
        }
        return s;
    };
    const std::string local_tok = read_trimmed(local_tok_path);
    const std::string ui_tok = read_trimmed(ui_tok_path);
    EXPECT_EQ(local_tok.size(), 64u);
    EXPECT_EQ(ui_tok.size(), 64u);
    EXPECT_NE(local_tok, ui_tok);

    // Trigger config auto-save via an authenticated settings mutation and
    // verify ephemeral auth_token is NEVER written into config.toml.
    const auto unauth = http_request_127(port, "GET", "/api/v1/status");
    ASSERT_TRUE(unauth.ok);
    EXPECT_EQ(unauth.status_code, 401);

    const auto with_bearer = http_request_127(
        port, "GET", "/api/v1/status", {},
        {{"Authorization", "Bearer " + ui_tok}});
    ASSERT_TRUE(with_bearer.ok);
    EXPECT_EQ(with_bearer.status_code, 200) << with_bearer.body;

    const auto with_local = http_request_127(
        port, "POST", "/api/v1/settings",
        R"({"enable_upnp": true, "enable_natpmp": true})",
        {{"X-JumpUp-Local-Token", local_tok}});
    ASSERT_TRUE(with_local.ok);
    EXPECT_EQ(with_local.status_code, 200) << with_local.body;

    runner.stop();

    EXPECT_FALSE(std::filesystem::exists(local_tok_path));
    EXPECT_FALSE(std::filesystem::exists(ui_tok_path));
    EXPECT_FALSE(runner.local_token_path().has_value());
    EXPECT_FALSE(runner.ui_token_path().has_value());

    const auto reloaded = jumpup::config::load_config(cfg_path);
    ASSERT_TRUE(reloaded.has_value()) << reloaded.error().message;
    EXPECT_TRUE(reloaded.value().ui.auth_token.empty());
    EXPECT_TRUE(reloaded.value().general.enable_upnp);
    EXPECT_TRUE(reloaded.value().general.enable_natpmp);
}

TEST(DaemonRunnerTest,
     TokenDirPrefersXdgRuntimeDirAndSkipsCleanlyWhenUnset) {
    ScopedTempDir tmp("token_dir_pref");
    const uint16_t port1 = allocate_free_ui_port();
    ASSERT_NE(port1, 0u);

    jumpup::config::JumpUpConfig cfg{};
    cfg.general.save_dir = (tmp.path / "dl").string();
    cfg.general.listen_port = 0;
    cfg.general.enable_dht = false;
    cfg.ui.bind = "127.0.0.1";
    cfg.ui.port = port1;

    // Case 1: XDG_RUNTIME_DIR set -> $XDG_RUNTIME_DIR/jumpup/local.token (0700 dir, 0600 file)
    {
        const auto xdg_rt = tmp.path / "xdg_runtime";
        jumpup::app::DaemonRuntimeOptions rt_opts{};
        rt_opts.enable_platform_route_antileak = false;
        rt_opts.config_save_path = tmp.path / "cfg" / "config.toml";
        rt_opts.xdg_runtime_dir_override = xdg_rt.string();

        jumpup::app::DaemonRunner runner(rt_opts);
        ASSERT_TRUE(runner.start(cfg).has_value());

        const auto expected_dir = xdg_rt / "jumpup";
        const auto expected_tok = expected_dir / "local.token";
        EXPECT_EQ(runner.local_token_path(),
                  std::optional<std::filesystem::path>(expected_tok));
        EXPECT_FALSE(runner.ui_token_path().has_value());
        EXPECT_TRUE(std::filesystem::exists(expected_tok));
#if !defined(_WIN32)
        struct stat st_dir {};
        ASSERT_EQ(::stat(expected_dir.c_str(), &st_dir), 0);
        EXPECT_EQ(st_dir.st_mode & 0777, 0700);
#endif
        runner.stop();
        EXPECT_FALSE(std::filesystem::exists(expected_tok));
    }

    // Case 2: Both XDG_RUNTIME_DIR and config_save_path unset -> skips cleanly
    {
        const uint16_t port2 = allocate_free_ui_port();
        ASSERT_NE(port2, 0u);
        cfg.ui.port = port2;

        jumpup::app::DaemonRuntimeOptions rt_opts{};
        rt_opts.enable_platform_route_antileak = false;
        rt_opts.xdg_runtime_dir_override = std::string{};
        rt_opts.win_appdata_override = std::string{};
        rt_opts.win_local_appdata_override = std::string{};

        jumpup::app::DaemonRunner runner(rt_opts);
        ASSERT_TRUE(runner.start(cfg).has_value());
        EXPECT_FALSE(runner.local_token_path().has_value());
        EXPECT_FALSE(runner.ui_token_path().has_value());
        runner.stop();
    }
}

TEST(DaemonRunnerTest,
     UiShutdownRequestedExitsRunLoopAndDiskStatusWorksWithoutEngine) {
    ScopedTempDir tmp("shutdown_and_disk");
    const uint16_t port = allocate_free_ui_port();
    ASSERT_NE(port, 0u);

    jumpup::config::JumpUpConfig cfg{};
    // Non-existent nested save_dir must walk up to existing ancestor.
    cfg.general.save_dir = (tmp.path / "missing_sub" / "dl").string();
    cfg.general.listen_port = 0;
    cfg.general.enable_dht = false;
    cfg.general.enable_notifications = true;
    cfg.ui.bind = "127.0.0.1";
    cfg.ui.port = port;
    cfg.ui.enable_tray = true;

    jumpup::app::DaemonRuntimeOptions rt_opts{};
    rt_opts.enable_platform_route_antileak = false;
    rt_opts.xdg_runtime_dir_override = std::string{};

    jumpup::app::DaemonRunner runner(rt_opts);
    ASSERT_TRUE(runner.start(cfg).has_value());
    EXPECT_FALSE(runner.is_stop_requested());
    EXPECT_TRUE(runner.is_notifier_enabled());

    const auto disk_st = runner.current_disk_status();
    EXPECT_NE(disk_st.status, "unknown");
    EXPECT_GT(disk_st.total_bytes, 0u);

    const auto status_resp = http_request_127(port, "GET", "/api/v1/status");
    ASSERT_TRUE(status_resp.ok);
    EXPECT_EQ(status_resp.status_code, 200) << status_resp.body;
    const auto status_json = jumpup::stats::parse_json(status_resp.body);
    ASSERT_TRUE(status_json.has_value());
    const auto* disk_obj = status_json.value().find("disk");
    ASSERT_NE(disk_obj, nullptr);
    ASSERT_NE(disk_obj->find("status"), nullptr);
    ASSERT_NE(disk_obj->find("status")->as_string(), nullptr);
    EXPECT_NE(*disk_obj->find("status")->as_string(), "unknown");

    // Live toggle of enable_notifications and enable_tray via /api/v1/settings
    const auto settings_resp = http_request_127(
        port, "POST", "/api/v1/settings",
        R"({"enable_notifications": false, "enable_tray": false})");
    ASSERT_TRUE(settings_resp.ok);
    EXPECT_EQ(settings_resp.status_code, 200) << settings_resp.body;
    EXPECT_FALSE(runner.is_notifier_enabled());
    EXPECT_FALSE(runner.has_tray_instance());

    std::atomic<bool> external_stop{false};
    std::thread loop_thread([&]() { runner.run_loop(external_stop); });

    const auto shut_resp =
        http_request_127(port, "POST", "/api/v1/system/shutdown", "{}");
    ASSERT_TRUE(shut_resp.ok);
    EXPECT_EQ(shut_resp.status_code, 202) << shut_resp.body;

    loop_thread.join();
    EXPECT_TRUE(runner.is_stop_requested());
    runner.stop();
}

TEST(FirstRunOnboardingTest,
     NonInteractiveLeavesOnboardingCompletedFalseWhileInteractiveSetsTrue) {
    ScopedTempDir tmp("onboarding_flag");
    const auto home = tmp.path / "home";
    const auto xdg_dl = tmp.path / "dl";
    ASSERT_TRUE(std::filesystem::create_directories(home));

    jumpup::config::DownloadPathEnv dl_env{};
    dl_env.home = home.string();
    dl_env.xdg_download_dir = xdg_dl.string();

    jumpup::config::JumpUpConfig cfg{};
    cfg.general.save_dir =
        jumpup::config::resolve_default_download_dir(dl_env).string();
    EXPECT_FALSE(cfg.general.onboarding_completed);

    {
        std::istringstream in;
        std::ostringstream out;
        ASSERT_TRUE(jumpup::app::run_first_run_onboarding(
                        cfg, in, out, /*interactive=*/false, dl_env)
                        .has_value());
        EXPECT_FALSE(cfg.general.onboarding_completed);
    }

    {
        std::istringstream in("\n");
        std::ostringstream out;
        ASSERT_TRUE(jumpup::app::run_first_run_onboarding(
                        cfg, in, out, /*interactive=*/true, dl_env)
                        .has_value());
        EXPECT_TRUE(cfg.general.onboarding_completed);
    }
}

TEST(DaemonRunnerTest, ConcurrentEnableTrayToggleWithStopDoesNotDeadlock) {
    ScopedTempDir tmp("tray_stop_race");

    for (int cycle = 0; cycle < 4; ++cycle) {
        const uint16_t port = allocate_free_ui_port();
        ASSERT_NE(port, 0u);

        jumpup::config::JumpUpConfig cfg{};
        cfg.general.save_dir = (tmp.path / ("dl_" + std::to_string(cycle))).string();
        cfg.general.listen_port = 0;
        cfg.general.enable_dht = false;
        cfg.ui.bind = "127.0.0.1";
        cfg.ui.port = port;
        cfg.ui.enable_tray = true;

        jumpup::app::DaemonRuntimeOptions rt_opts{};
        rt_opts.enable_platform_route_antileak = false;
        rt_opts.xdg_runtime_dir_override = std::string{};
        rt_opts.win_appdata_override = std::string{};
        rt_opts.win_local_appdata_override = std::string{};

        jumpup::app::DaemonRunner runner(rt_opts);
        ASSERT_TRUE(runner.start(cfg).has_value());
        EXPECT_TRUE(runner.has_tray_instance());

        std::atomic<bool> stop_clients{false};
        std::vector<std::thread> clients;
        for (int t = 0; t < 2; ++t) {
            clients.emplace_back([&, t]() {
                int i = t;
                while (!stop_clients.load(std::memory_order_acquire)) {
                    const std::string_view payload =
                        (i % 2 == 0) ? R"({"enable_tray": false})"
                                     : R"({"enable_tray": true})";
                    (void)http_request_127(port, "POST", "/api/v1/settings",
                                           payload);
                    ++i;
                }
            });
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(15));
        runner.stop();
        stop_clients.store(true, std::memory_order_release);
        for (auto& th : clients) {
            th.join();
        }

        EXPECT_FALSE(runner.has_tray_instance());
        EXPECT_EQ(runner.actual_ui_port(), 0u);
    }
}

TEST(DaemonRunnerTest, ConfigSaveFailedAlertScrubsRawErrnoJargon) {
    ScopedTempDir tmp("cfg_save_failed_alert");

    auto verify_case = [&](const std::filesystem::path& bad_cfg_path,
                           const std::string& tag,
                           std::string_view expected_substr) {
        const uint16_t port = allocate_free_ui_port();
        ASSERT_NE(port, 0u) << tag;

        jumpup::config::JumpUpConfig cfg{};
        cfg.general.save_dir = (tmp.path / ("dl_" + tag)).string();
        cfg.general.listen_port = 0;
        cfg.general.enable_dht = false;
        cfg.ui.bind = "127.0.0.1";
        cfg.ui.port = port;

        jumpup::app::DaemonRuntimeOptions rt_opts{};
        rt_opts.enable_platform_route_antileak = false;
        rt_opts.config_save_path = bad_cfg_path;
        rt_opts.xdg_runtime_dir_override = (tmp.path / ("xdg_" + tag)).string();

        jumpup::app::DaemonRunner runner(rt_opts);
        const auto start_res = runner.start(cfg);
        ASSERT_TRUE(start_res.has_value()) << tag << ": " << start_res.error().message;

        const auto mut_resp = http_request_127(
            port, "POST", "/api/v1/settings", R"({"enable_upnp": true})");
        ASSERT_TRUE(mut_resp.ok) << tag;
        EXPECT_EQ(mut_resp.status_code, 200) << tag << ": " << mut_resp.body;

        const auto alerts_resp = http_request_127(port, "GET", "/api/v1/alerts");
        ASSERT_TRUE(alerts_resp.ok) << tag;
        EXPECT_EQ(alerts_resp.status_code, 200) << tag << ": " << alerts_resp.body;

        const auto parsed = jumpup::stats::parse_json(alerts_resp.body);
        ASSERT_TRUE(parsed.has_value()) << tag << ": " << alerts_resp.body;
        const auto* arr = parsed.value().find("alerts")->as_array();
        ASSERT_NE(arr, nullptr) << tag;

        bool found_cfg_alert = false;
        for (const auto& entry : *arr) {
            const auto* code = entry.find("code")->as_string();
            if (code != nullptr && *code == "CONFIG_SAVE_FAILED") {
                found_cfg_alert = true;
                const auto* msg = entry.find("message")->as_string();
                ASSERT_NE(msg, nullptr) << tag;
                EXPECT_FALSE(msg->empty()) << tag;
                EXPECT_NE(msg->find(expected_substr), std::string::npos)
                    << tag << ": " << *msg;
                for (const std::string_view raw_tok :
                     {"EIO", "EACCES", "EISDIR", "ENOTEMPTY", "errno",
                      "strerror", "failed to rename temp config",
                      "open temp config", "Permission denied",
                      "Is a directory"}) {
                    EXPECT_EQ(msg->find(raw_tok), std::string::npos)
                        << tag << ": CONFIG_SAVE_FAILED leaked '" << raw_tok
                        << "' in alert message: " << *msg;
                }
            }
        }
        EXPECT_TRUE(found_cfg_alert) << tag << ": " << alerts_resp.body;

        runner.stop();
    };

    // Case 1: Target path is an existing non-empty directory (EISDIR).
    {
        const auto conflict_dir = tmp.path / "config_dir_conflict";
        ASSERT_TRUE(std::filesystem::create_directories(conflict_dir));
        std::ofstream ofs(conflict_dir / "keep");
        ofs << "non-empty\n";
        verify_case(conflict_dir, "eisdir", "Expected a file path");
    }

    // Case 2: Target parent directory is read-only 0555 (EACCES when unprivileged).
#if !defined(_WIN32)
    if (::geteuid() != 0) {
        const auto ro_dir = tmp.path / "ro_cfg_dir";
        ASSERT_TRUE(std::filesystem::create_directories(ro_dir));
        ASSERT_EQ(::chmod(ro_dir.c_str(), 0555), 0);
        struct RoDirCleanup {
            std::filesystem::path dir;
            ~RoDirCleanup() { (void)::chmod(dir.c_str(), 0755); }
        } ro_cleanup{ro_dir};
        verify_case(ro_dir / "config.toml", "eacces",
                    "Failed to persist config changes to");
    }
#endif
}

TEST(DaemonPortabilityTest,
     ShouldEnablePlatformRouteAntileakDegradesGracefullyNonLinux) {
    using jumpup::app::should_enable_platform_route_antileak;
    using jumpup::platform::PlatformOs;

    EXPECT_FALSE(should_enable_platform_route_antileak(
        false, PlatformOs::Windows, true, false));
    EXPECT_FALSE(should_enable_platform_route_antileak(
        false, PlatformOs::MacOs, true, false));
    EXPECT_FALSE(should_enable_platform_route_antileak(
        false, PlatformOs::Linux, true, false));

    EXPECT_FALSE(should_enable_platform_route_antileak(
        true, PlatformOs::Windows, false, false));
    EXPECT_TRUE(should_enable_platform_route_antileak(
        true, PlatformOs::Windows, true, false));

    EXPECT_FALSE(should_enable_platform_route_antileak(
        true, PlatformOs::MacOs, false, false));
    EXPECT_TRUE(should_enable_platform_route_antileak(
        true, PlatformOs::MacOs, true, false));

    EXPECT_TRUE(should_enable_platform_route_antileak(
        true, PlatformOs::Linux, false, false));
    EXPECT_FALSE(should_enable_platform_route_antileak(
        true, PlatformOs::Linux, false, true));
}

TEST(DaemonPortabilityTest, ResolvePfUidPrecedenceAndValidation) {
    using jumpup::app::parse_strict_uid;
    using jumpup::app::resolve_pf_uid;

    EXPECT_FALSE(parse_strict_uid("").has_value());
    EXPECT_FALSE(parse_strict_uid("0").has_value());
    EXPECT_FALSE(parse_strict_uid("0501").has_value());
    EXPECT_FALSE(parse_strict_uid("abc").has_value());
    EXPECT_FALSE(parse_strict_uid("999999999999999999").has_value());

    const auto ok_uid = parse_strict_uid("501");
    ASSERT_TRUE(ok_uid.has_value());
    EXPECT_EQ(ok_uid.value(), 501u);

    EXPECT_EQ(resolve_pf_uid(502u, "503", "504", 505u),
              std::optional<uint32_t>(502u));
    EXPECT_EQ(resolve_pf_uid(std::nullopt, "503", "504", 505u),
              std::optional<uint32_t>(503u));
    EXPECT_EQ(resolve_pf_uid(std::nullopt, "bad", "504", 0u),
              std::optional<uint32_t>(504u));
    EXPECT_EQ(resolve_pf_uid(std::nullopt, std::nullopt, std::nullopt, 1000u),
              std::optional<uint32_t>(1000u));
    EXPECT_EQ(resolve_pf_uid(std::nullopt, std::nullopt, std::nullopt, 0u),
              std::nullopt);
}

TEST(DaemonPortabilityTest,
     WindowsTokenDirFallbackUsesAppDataAndLocalAppData) {
    using jumpup::app::resolve_token_dir_candidates;
    using jumpup::platform::PlatformOs;

    const auto win_fallback = resolve_token_dir_candidates(
        PlatformOs::Windows,
        std::nullopt,
        std::string{},
        std::string("C:/Users/Alice/AppData/Roaming"),
        std::string("C:/Users/Alice/AppData/Local"));
    ASSERT_EQ(win_fallback.size(), 2u);
    EXPECT_EQ(win_fallback[0],
              std::filesystem::path("C:/Users/Alice/AppData/Roaming") /
                  "jumpup");
    EXPECT_EQ(win_fallback[1],
              std::filesystem::path("C:/Users/Alice/AppData/Local") / "jumpup");

    const auto linux_no_cfg = resolve_token_dir_candidates(
        PlatformOs::Linux,
        std::nullopt,
        std::string{},
        std::string("/ignored/appdata"),
        std::string("/ignored/local"));
    EXPECT_TRUE(linux_no_cfg.empty());
}

#if defined(__APPLE__)
TEST(DaemonCliTest, ParsesAndValidatesMacOsPfUidFlag) {
    const char* help_argv[] = {"jumpup", "--help"};
    const auto help_res = jumpup::app::parse_cli_args(2, help_argv);
    ASSERT_TRUE(help_res.has_value());
    EXPECT_NE(help_res.value().stdout_text.find("--pf-uid"),
              std::string::npos);

    const char* argv1[] = {"jumpup", "--pf-uid", "501"};
    const auto r1 = jumpup::app::parse_cli_args(3, argv1);
    ASSERT_TRUE(r1.has_value()) << r1.error().message;
    EXPECT_EQ(r1.value().options.pf_uid, std::optional<uint32_t>(501u));

    const char* argv2[] = {"jumpup", "--pf-uid=502"};
    const auto r2 = jumpup::app::parse_cli_args(2, argv2);
    ASSERT_TRUE(r2.has_value()) << r2.error().message;
    EXPECT_EQ(r2.value().options.pf_uid, std::optional<uint32_t>(502u));

    const char* bad_zero[] = {"jumpup", "--pf-uid", "0"};
    EXPECT_FALSE(jumpup::app::parse_cli_args(3, bad_zero).has_value());

    const char* bad_str[] = {"jumpup", "--pf-uid=abc"};
    EXPECT_FALSE(jumpup::app::parse_cli_args(2, bad_str).has_value());
}
#endif

#if !defined(__linux__)
TEST(DaemonRunnerTest,
     NonLinuxUnprivilegedStartupDegradesCleanlyWithSocketBinder) {
    if (jumpup::platform::platform_capabilities().has_elevation) {
        GTEST_SKIP() << "Requires unprivileged process";
    }

    const uint16_t port = allocate_free_ui_port();
    ASSERT_NE(port, 0u);

    ScopedTempDir tmp("nonlinux_unpriv");
    jumpup::config::JumpUpConfig cfg{};
    cfg.general.save_dir = (tmp.path / "dl").string();
    cfg.general.log_dir = (tmp.path / "logs").string();
    cfg.general.listen_port = 0;
    cfg.general.enable_dht = false;
    cfg.ui.bind = "127.0.0.1";
    cfg.ui.port = port;

    jumpup::app::DaemonRuntimeOptions rt_opts{};
    rt_opts.enable_platform_route_antileak = true;
    rt_opts.xdg_runtime_dir_override = std::string{};
    rt_opts.win_appdata_override = std::string{};
    rt_opts.win_local_appdata_override = std::string{};

    jumpup::app::DaemonRunner runner(rt_opts);
    const auto start_res = runner.start(cfg);
    ASSERT_TRUE(start_res.has_value()) << start_res.error().message;
    EXPECT_TRUE(runner.has_socket_binder());
    EXPECT_FALSE(runner.has_route_controller());
    EXPECT_FALSE(runner.has_antileak_controller());
    runner.stop();
}
#endif

}  // namespace
