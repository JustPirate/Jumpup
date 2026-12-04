#define JUMPUP_DAEMON_UNIT_TEST 1
#include "../../src/app/main.cpp"

#include <gtest/gtest.h>

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

std::filesystem::path make_temp_dir(const std::string& name) {
    const auto base = std::filesystem::temp_directory_path() /
                      ("jumpup_daemon_test_" + name);
    std::error_code ec;
    std::filesystem::remove_all(base, ec);
    std::filesystem::create_directories(base, ec);
    return base;
}

TEST(DaemonCliTest, VersionAndHelp) {
    const char* ver_argv[] = {"jumpup", "--version"};
    const auto ver_res = jumpup::app::parse_cli_args(2, ver_argv);
    ASSERT_TRUE(ver_res.has_value());
    EXPECT_TRUE(ver_res.value().exit_early);
    EXPECT_EQ(ver_res.value().exit_code, 0);
    EXPECT_EQ(ver_res.value().stdout_text, "jumpup 0.1.0\n");

    const char* short_ver_argv[] = {"jumpup", "-v"};
    const auto sver_res = jumpup::app::parse_cli_args(2, short_ver_argv);
    ASSERT_TRUE(sver_res.has_value());
    EXPECT_EQ(sver_res.value().stdout_text, "jumpup 0.1.0\n");

    const char* help_argv[] = {"jumpup", "--help"};
    const auto help_res = jumpup::app::parse_cli_args(2, help_argv);
    ASSERT_TRUE(help_res.has_value());
    EXPECT_TRUE(help_res.value().exit_early);
    EXPECT_EQ(help_res.value().exit_code, 0);
    EXPECT_NE(help_res.value().stdout_text.find("--config"), std::string::npos);
    EXPECT_NE(help_res.value().stdout_text.find("--ui-bind"), std::string::npos);
    EXPECT_NE(help_res.value().stdout_text.find("--ui-port"), std::string::npos);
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
    ASSERT_TRUE(res.value().options.config_path.has_value());
    EXPECT_EQ(res.value().options.config_path->string(), "/tmp/custom.toml");
    ASSERT_TRUE(res.value().options.ui_bind.has_value());
    EXPECT_EQ(*res.value().options.ui_bind, "::1");
    ASSERT_TRUE(res.value().options.ui_port.has_value());
    EXPECT_EQ(*res.value().options.ui_port, 9091u);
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
    EXPECT_EQ(out, "jumpup 0.1.0\n");
}
#endif

}  // namespace
