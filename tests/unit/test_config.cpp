#include "jumpup/common/crypto.hpp"
#include "jumpup/config/config.hpp"
#include "jumpup/config/config_manager.hpp"
#include "jumpup/diag/error_formatter.hpp"
#include "jumpup/stats/json.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#if !defined(_WIN32)
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {

using namespace jumpup::config;

struct TempDirGuard {
    std::filesystem::path dir;
    explicit TempDirGuard(std::string_view prefix) {
        const auto base = std::filesystem::temp_directory_path();
        const auto stamp =
            std::chrono::steady_clock::now().time_since_epoch().count();
        dir = base / (std::string(prefix) + "_" + std::to_string(stamp));
        std::filesystem::create_directories(dir);
    }
    ~TempDirGuard() {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
    TempDirGuard(const TempDirGuard&) = delete;
    TempDirGuard& operator=(const TempDirGuard&) = delete;
};

TEST(ConfigValidationAndRoundTripTest, DefaultsValidateAndRoundTripViaToml) {
    const JumpUpConfig defaults{};
    ASSERT_TRUE(validate_config(defaults).has_value());

    const auto toml_res = serialize_toml(defaults);
    ASSERT_TRUE(toml_res.has_value()) << toml_res.error().message;

    const auto parsed = parse_toml(toml_res.value());
    ASSERT_TRUE(parsed.has_value()) << parsed.error().message;
    EXPECT_EQ(parsed.value(), defaults);
}

TEST(ConfigValidationAndRoundTripTest, HealthProbeTargetsDefaultToPort443) {
    const JumpUpConfig defaults{};
    const std::vector<std::string> expected{
        "1.1.1.1:443",
        "8.8.8.8:443",
        "9.9.9.9:443",
    };
    EXPECT_EQ(defaults.health.probe_targets, expected);
    for (const auto& target : defaults.health.probe_targets) {
        EXPECT_EQ(target.find(":80"), std::string::npos)
            << "Unexpected port 80 probe target: " << target;
    }

    const auto parsed_empty = parse_toml("");
    ASSERT_TRUE(parsed_empty.has_value()) << parsed_empty.error().message;
    EXPECT_EQ(parsed_empty.value().health.probe_targets, expected);
}

TEST(ConfigSaveLoadTest, AtomicSaveAndLoadRoundTripAndErrors) {
    TempDirGuard tmp("jumpup_cfg_test");
    const auto cfg_path = tmp.dir / "nested" / "config.toml";

    JumpUpConfig cfg{};
    cfg.general.save_dir = "/var/lib/jumpup/dl";
    cfg.general.log_level = "debug";
    cfg.general.log_dir = "/var/log/jumpup";
    cfg.general.listen_port = 51413;
    cfg.general.enable_tcp = false;
    cfg.general.enable_utp = true;
    cfg.general.dht_bootstrap_nodes = {
        "198.51.100.10:19068",
        "router.bittorrent.com:6881",
        "[fd00:9999::10]:19068",
    };
    cfg.general.strict_unmarked = true;
    cfg.general.max_download_rate_bps = 10485760;
    cfg.general.max_upload_rate_bps = 2097152;
    cfg.general.max_connections = 350;
    cfg.general.max_connections_per_torrent = 80;
    cfg.general.enable_pex = false;
    cfg.general.enable_lsd = true;
    cfg.ui.bind = "0.0.0.0";
    cfg.ui.port = 18080;
    cfg.health.probe_targets = {"198.51.100.10:19010", "198.51.100.11:19010"};
    cfg.health.probe_interval_ms = 300;
    cfg.scheduler.tick_interval_ms = 1000;
    cfg.scheduler.ewma_alpha = 0.4;

    InterfacePolicyConfig wan0{};
    wan0.enabled = true;
    wan0.is_metered = true;
    wan0.metered_limit_bytes = 50ULL * 1024ULL * 1024ULL;
    wan0.cost_weight = 2.5;
    wan0.max_peers = 7;
    wan0.target_peers = 16;
    wan0.outbound_only = true;
    wan0.fwmark = 0x1002u;
    wan0.table_id = 1002u;
    cfg.interfaces["wan0"] = wan0;

    cfg.mptcp.enabled = true;
    cfg.mptcp.vps_host = "198.51.100.10";
    cfg.mptcp.vps_port = 19045;
    cfg.mptcp.path_manager = "kernel";
    cfg.mptcp.fwmark = 0x2000u;

    ASSERT_TRUE(save_config(cfg_path, cfg).has_value());
    EXPECT_TRUE(std::filesystem::exists(cfg_path));
#if !defined(_WIN32)
    {
        std::error_code ec;
        const auto perms = std::filesystem::status(cfg_path, ec).permissions();
        ASSERT_FALSE(ec);
        EXPECT_EQ(perms & std::filesystem::perms::all,
                  std::filesystem::perms::owner_read |
                      std::filesystem::perms::owner_write);
    }
#endif

    const auto loaded = load_config(cfg_path);
    ASSERT_TRUE(loaded.has_value()) << loaded.error().message;
    EXPECT_EQ(loaded.value(), cfg);
    EXPECT_EQ(loaded.value().interfaces.at("wan0").metered_cap_mb(), 50u);

    const auto missing = load_config(tmp.dir / "does_not_exist.toml");
    ASSERT_FALSE(missing.has_value());
    EXPECT_EQ(missing.error().err_no, ENOENT);

    const auto is_dir = load_config(tmp.dir);
    ASSERT_FALSE(is_dir.has_value());
    EXPECT_EQ(is_dir.error().err_no, EISDIR);
}

TEST(ConfigParseTest, ParsesE2EStyleConfigsAndAliases) {
    const std::string_view e2e_base = R"toml(
[general]
save_dir = "/tmp/e2e_dl"
log_level = "DEBUG"
enable_tcp = true
enable_utp = true

[ui]
bind = "127.0.0.1"
port = 18080

[health]
probe_targets = ["198.51.100.10:19010", "198.51.100.11:19010"]
probe_interval_ms = 300
degraded_rtt_ms = 100
degraded_loss = 0.15
down_failures = 3

[scheduler]
tick_interval_ms = 2000
warmup_duration_sec = 10
ewma_alpha = 0.3

[interfaces.wan0]
enabled = true
metered = false
cost_weight = 1
max_peers = 32
target_peers = 16
metered_cap_mb = 0
outbound_only = false
fwmark = 0
table_id = 0

[interfaces.wan2]
enabled = false
metered = true
cost_weight = 10.0
max_peers = 0
target_peers = 0
metered_cap_mb = 50
outbound_only = true
fwmark = 0
table_id = 0

[interfaces.veth_jumpup_123]
enabled = true
is_metered = true
metered_limit_bytes = 262144
max_peers = 1

[mptcp]
enabled = true
vps_host = "198.51.100.10"
vps_port = 19045
path_manager = "kernel"
)toml";

    std::vector<std::string> warnings;
    const auto res = parse_toml(e2e_base, &warnings);
    ASSERT_TRUE(res.has_value()) << res.error().message;
    EXPECT_TRUE(warnings.empty());

    const auto& cfg = res.value();
    EXPECT_EQ(cfg.general.log_level, "debug");
    EXPECT_EQ(cfg.ui.port, 18080u);
    ASSERT_EQ(cfg.interfaces.size(), 3u);

    const auto& wan0 = cfg.interfaces.at("wan0");
    EXPECT_TRUE(wan0.enabled);
    EXPECT_FALSE(wan0.is_metered);
    EXPECT_EQ(wan0.metered_limit_bytes, 0u);
    EXPECT_FALSE(wan0.fwmark.has_value());
    EXPECT_FALSE(wan0.table_id.has_value());

    const auto& wan2 = cfg.interfaces.at("wan2");
    EXPECT_FALSE(wan2.enabled);
    EXPECT_TRUE(wan2.is_metered);
    EXPECT_EQ(wan2.metered_limit_bytes, 50ULL * 1024ULL * 1024ULL);
    EXPECT_EQ(wan2.metered_cap_mb(), 50u);
    EXPECT_EQ(wan2.max_peers, 0u);

    const auto& veth = cfg.interfaces.at("veth_jumpup_123");
    EXPECT_TRUE(veth.is_metered);
    EXPECT_EQ(veth.metered_limit_bytes, 262144u);
    EXPECT_EQ(veth.max_peers, 1u);
    EXPECT_EQ(veth.target_peers, 16u);  // max_peers < target_peers allowed

    EXPECT_TRUE(cfg.mptcp.enabled);
    EXPECT_EQ(cfg.mptcp.vps_host, "198.51.100.10");
    EXPECT_EQ(cfg.mptcp.vps_port, 19045u);
    EXPECT_EQ(cfg.mptcp.path_manager, "kernel");

    // Case-insensitive mptcp.path_manager normalization in parse_toml
    const auto upper_mptcp = parse_toml("[mptcp]\npath_manager = \"KERNEL\"\n");
    ASSERT_TRUE(upper_mptcp.has_value()) << upper_mptcp.error().message;
    EXPECT_EQ(upper_mptcp.value().mptcp.path_manager, "kernel");

    const auto mixed_mptcp = parse_toml("[mptcp]\npath_manager = \"UserSpace\"\n");
    ASSERT_TRUE(mixed_mptcp.has_value()) << mixed_mptcp.error().message;
    EXPECT_EQ(mixed_mptcp.value().mptcp.path_manager, "userspace");
}

TEST(ConfigParseTest, EmitsWarningsForUnknownKeysAndSections) {
    const std::string_view toml = R"toml(
[general]
future_flag = true

[future_section]
x = 1
)toml";

    std::vector<std::string> warnings;
    const auto res = parse_toml(toml, &warnings);
    ASSERT_TRUE(res.has_value()) << res.error().message;
    EXPECT_EQ(warnings.size(), 2u);
}

TEST(ConfigParseErrorTest, RejectsConflictingAliasesMalformedTomlAndBadValues) {
    const std::string_view bad_cases[] = {
        "not = valid = toml [[[",
        "[ui]\nport = 0\n",
        "[ui]\nport = 70000\n",
        "[ui]\nport = \"8080\"\n",
        "[ui]\nbind = \"   \"\n",
        "[general]\nsave_dir = \"\"\n",
        "[general]\nlog_level = \"verbose\"\n",
        "[general]\nenable_tcp = \"yes\"\n",
        "[general]\ndht_bootstrap_nodes = \"1.2.3.4:6881\"\n",
        "[general]\ndht_bootstrap_nodes = [123]\n",
        "[general]\ndht_bootstrap_nodes = [\"1.2.3.4:6881\", 123]\n",
        "[general]\ndht_bootstrap_nodes = [\"\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"   \"]\n",
        "[general]\ndht_bootstrap_nodes = [\"1.2.3.4:6881,5.6.7.8:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"1.2.3.4 6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"1.2.3.4:6881\\n\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"1.2.3.4\"]\n",
        "[general]\ndht_bootstrap_nodes = [\":6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"1.2.3.4:\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"1.2.3.4:0\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"1.2.3.4:06881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"1.2.3.4:70000\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"1.2.3.4:abc\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"[::1]:0\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"[::1:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"[]:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"[example.com]:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"fd00::1:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"h\xc3\xb6st:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"[:]:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"[:::]:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"[a:b]:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"[foo:bar]:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"[gggg::1]:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"[1:2:3:4:5:6:7:8:9]:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"[1:2:3:4:5:6:7::8]:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"[1::2::3]:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"[01234::1]:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"[127.0.0.1:6881]:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"[fe80::1%eth0]:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"[fe80::1%25eth0]:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"[::1]]:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"[[::1]]:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"[::1]x:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"[::1]:6881]\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"[::ffff:01.02.03.04]:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"[::ffff:256.0.2.1]:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"[1:2:192.0.2.1::]:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\".:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"-bad:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"bad-:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"bad!host:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"host/path:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"example.com.:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\".example.com:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"a..b:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"01.2.3.4:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"256.1.1.1:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"999.999.999.999:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"1.2.3:6881\"]\n",
        "[general]\ndht_bootstrap_nodes = [\"1.2.3.4.5:6881\"]\n",
        "[health]\ndegrade_probe = 1\nprobe_interval_ms = 0\n",
        "[health]\ndegraded_loss = 1.5\n",
        "[health]\ndegraded_loss = -0.1\n",
        "[health]\ndown_failures = 0\n",
        "[health]\nprobe_targets = [123]\n",
        "[scheduler]\newma_alpha = 0.0\n",
        "[scheduler]\newma_alpha = 1.1\n",
        "[scheduler]\ninitial_capacity_mbps = -5.0\n",
        "[interfaces.wan0]\ncost_weight = -1.0\n",
        "[interfaces.wan0]\ncost_weight = 0.5\n",
        "[interfaces.wan0]\nis_metered = true\nmetered = false\n",
        "[interfaces.wan0]\nmetered_limit_bytes = 1024\nmetered_cap_mb = 1\n",
        "[interfaces.wan0]\nmetered_cap_mb = -1\n",
        "[interfaces.wan0]\ntable_id = 254\n",
        "[interfaces.\"../bad\"]\nenabled = true\n",
        "[interfaces.\"eth0;drop\"]\nenabled = true\n",
        "[interfaces.\"1234567890123456\"]\nenabled = true\n",
        "[mptcp]\npath_manager = \"invalid\"\n",
        "[mptcp]\nvps_host = \"198.51.100.10\"\nvps_port = 0\n",
        "[mptcp]\nvps_host = \"\"\nvps_port = 19045\n",
        "[mptcp]\nfwmark = 0\n",
        "[general]\nmax_download_rate_bps = -1\n",
        "[general]\nmax_upload_rate_bps = -500\n",
        "[general]\nmax_connections = -1\n",
        "[general]\nmax_connections_per_torrent = -5\n",
        "[general]\nmax_connections = 3000000000\n",
        "[general]\nmax_connections_per_torrent = 3000000000\n",
        "[general]\nenable_pex = \"yes\"\n",
        "[general]\nenable_lsd = 1\n",
    };

    for (const std::string_view bad : bad_cases) {
        const auto res = parse_toml(bad);
        ASSERT_FALSE(res.has_value()) << "Expected parse_toml failure for:\n" << bad;
        EXPECT_EQ(res.error().err_no, EINVAL) << bad;
    }

    // NaN validation in C++ struct
    InterfacePolicyConfig nan_pol{};
    nan_pol.cost_weight = std::numeric_limits<double>::quiet_NaN();
    EXPECT_FALSE(validate_interface_policy("wan0", nan_pol).has_value());
}

TEST(ConfigPathResolutionTest, ResolvesUserAndSystemPathsAndFindsExisting) {
    TempDirGuard tmp("jumpup_cfg_paths");
#if defined(_WIN32)
    const auto appdata = tmp.dir / "appdata";
    const auto progdata = tmp.dir / "progdata";
    const auto home = tmp.dir / "home";

    ConfigPathEnv env_appdata{};
    env_appdata.home = home.string();
    env_appdata.app_data = appdata.string();
    env_appdata.program_data = progdata.string();
    const auto paths_appdata = resolve_default_config_paths(env_appdata);
    ASSERT_EQ(paths_appdata.size(), 2u);
    EXPECT_EQ(paths_appdata[0], appdata / "jumpup" / "config.toml");
    EXPECT_EQ(paths_appdata[1], progdata / "jumpup" / "config.toml");

    ConfigPathEnv env_home{};
    env_home.home = home.string();
    const auto paths_home = resolve_default_config_paths(env_home);
    ASSERT_EQ(paths_home.size(), 2u);
    EXPECT_EQ(paths_home[0],
              home / "AppData" / "Roaming" / "jumpup" / "config.toml");
    EXPECT_EQ(paths_home[1],
              std::filesystem::path("C:\\ProgramData\\jumpup\\config.toml"));

    const auto user_cfg = paths_appdata[0];
    ASSERT_TRUE(save_config(user_cfg, JumpUpConfig{}).has_value());
    const auto found = find_existing_config_path(env_appdata);
    ASSERT_TRUE(found.has_value());
    EXPECT_EQ(*found, user_cfg);
#else
    const auto xdg = tmp.dir / "xdg";
    const auto home = tmp.dir / "home";

    ConfigPathEnv env_xdg{};
    env_xdg.home = home.string();
    env_xdg.xdg_config_home = xdg.string();
    const auto paths_xdg = resolve_default_config_paths(env_xdg);
    ASSERT_EQ(paths_xdg.size(), 2u);
    EXPECT_EQ(paths_xdg[0], xdg / "jumpup" / "config.toml");
    EXPECT_EQ(paths_xdg[1], std::filesystem::path("/etc/jumpup/config.toml"));

    ConfigPathEnv env_home{};
    env_home.home = home.string();
    const auto paths_home = resolve_default_config_paths(env_home);
    ASSERT_EQ(paths_home.size(), 2u);
    EXPECT_EQ(paths_home[0], home / ".config" / "jumpup" / "config.toml");
    EXPECT_EQ(paths_home[1], std::filesystem::path("/etc/jumpup/config.toml"));

    // Only write user file if not already existing in /etc/jumpup/config.toml
    const auto user_cfg = paths_home[0];
    ASSERT_TRUE(save_config(user_cfg, JumpUpConfig{}).has_value());
    const auto found = find_existing_config_path(env_home);
    ASSERT_TRUE(found.has_value());
    EXPECT_EQ(*found, user_cfg);
#endif
}

TEST(ConfigPathResolutionTest,
     ResolvesUserConfigPathAndDetectsWritability) {
    TempDirGuard tmp("jumpup_user_cfg_paths");
#if defined(_WIN32)
    const auto appdata = tmp.dir / "appdata";
    const auto home = tmp.dir / "home";

    // APPDATA takes precedence over HOME/AppData/Roaming
    ConfigPathEnv env_both{};
    env_both.app_data = appdata.string();
    env_both.home = home.string();
    const auto both_res = resolve_user_config_path(env_both);
    ASSERT_TRUE(both_res.has_value());
    EXPECT_EQ(*both_res, appdata / "jumpup" / "config.toml");

    // Empty APPDATA falls back to HOME/AppData/Roaming
    ConfigPathEnv env_home_only{};
    env_home_only.app_data = "";
    env_home_only.home = home.string();
    const auto home_res = resolve_user_config_path(env_home_only);
    ASSERT_TRUE(home_res.has_value());
    EXPECT_EQ(*home_res,
              home / "AppData" / "Roaming" / "jumpup" / "config.toml");

    // Unset / empty APPDATA and HOME returns std::nullopt
    ConfigPathEnv env_empty{};
    EXPECT_FALSE(resolve_user_config_path(env_empty).has_value());
    env_empty.app_data = "";
    env_empty.home = "";
    EXPECT_FALSE(resolve_user_config_path(env_empty).has_value());
#else
    const auto xdg = tmp.dir / "xdg";
    const auto home = tmp.dir / "home";

    // XDG_CONFIG_HOME takes precedence over HOME/.config
    ConfigPathEnv env_both{};
    env_both.xdg_config_home = xdg.string();
    env_both.home = home.string();
    const auto both_res = resolve_user_config_path(env_both);
    ASSERT_TRUE(both_res.has_value());
    EXPECT_EQ(*both_res, xdg / "jumpup" / "config.toml");

    // Empty XDG_CONFIG_HOME falls back to HOME/.config
    ConfigPathEnv env_home_only{};
    env_home_only.xdg_config_home = "";
    env_home_only.home = home.string();
    const auto home_res = resolve_user_config_path(env_home_only);
    ASSERT_TRUE(home_res.has_value());
    EXPECT_EQ(*home_res, home / ".config" / "jumpup" / "config.toml");

    // Unset / empty XDG_CONFIG_HOME and HOME returns std::nullopt
    ConfigPathEnv env_empty{};
    EXPECT_FALSE(resolve_user_config_path(env_empty).has_value());
    env_empty.xdg_config_home = "";
    env_empty.home = "";
    EXPECT_FALSE(resolve_user_config_path(env_empty).has_value());
#endif

    // Writability checks
    EXPECT_FALSE(is_config_path_writable(std::filesystem::path{}));

    // Existing directory is not a writable config file path
    EXPECT_FALSE(is_config_path_writable(tmp.dir));

    // Non-existent nested file under a writable ancestor is writable
    const auto new_nested = tmp.dir / "sub1" / "sub2" / "config.toml";
    EXPECT_TRUE(is_config_path_writable(new_nested));

    // Existing writable file is writable
    const auto writable_file = tmp.dir / "writable.toml";
    ASSERT_TRUE(save_config(writable_file, JumpUpConfig{}).has_value());
    EXPECT_TRUE(is_config_path_writable(writable_file));

    // Path whose ancestor is a regular file is not writable (even for uid 0)
    EXPECT_FALSE(is_config_path_writable(writable_file / "config.toml"));

#if !defined(_WIN32)
    if (::geteuid() != 0) {
        const auto ro_file = tmp.dir / "readonly.toml";
        ASSERT_TRUE(save_config(ro_file, JumpUpConfig{}).has_value());
        ASSERT_EQ(::chmod(ro_file.c_str(), 0444), 0);
        EXPECT_FALSE(is_config_path_writable(ro_file));
        (void)::chmod(ro_file.c_str(), 0644);

        const auto ro_dir = tmp.dir / "ro_dir";
        ASSERT_TRUE(std::filesystem::create_directories(ro_dir));
        const auto inside_ro_dir = ro_dir / "nested" / "config.toml";
        ASSERT_EQ(::chmod(ro_dir.c_str(), 0555), 0);
        EXPECT_FALSE(is_config_path_writable(inside_ro_dir));
        (void)::chmod(ro_dir.c_str(), 0755);
    }
#endif
}

TEST(ConfigAutoSaverTest,
     DoesNotWriteOnAttachAndAtomicallyPersistsEachMutation) {
    TempDirGuard tmp("jumpup_autosaver_mutations");
    const auto target_path = tmp.dir / "nested" / "config.toml";

    auto mgr = std::make_shared<ConfigManager>();
    std::vector<jumpup::common::Error> errors;
    ConfigAutoSaver saver(mgr, target_path, [&](const jumpup::common::Error& e) {
        errors.push_back(e);
    });

    EXPECT_EQ(saver.path(), target_path);
    EXPECT_EQ(saver.last_saved_generation(), 0u);
    EXPECT_FALSE(std::filesystem::exists(target_path));

    // 1. Interface policy: enable/disable, is_metered, metered_limit_bytes
    InterfacePolicyPatch iface_patch{};
    iface_patch.enabled = false;
    iface_patch.is_metered = true;
    iface_patch.metered_limit_bytes = 500ULL * 1024ULL * 1024ULL;
    const auto iface_res = mgr->update_interface_policy("wan0", iface_patch);
    ASSERT_TRUE(iface_res.has_value()) << iface_res.error().message;
    EXPECT_EQ(saver.last_saved_generation(), mgr->generation());
    EXPECT_TRUE(std::filesystem::exists(target_path));

    auto loaded = load_config(target_path);
    ASSERT_TRUE(loaded.has_value()) << loaded.error().message;
    EXPECT_EQ(loaded.value(), mgr->snapshot());
    EXPECT_FALSE(loaded.value().interfaces.at("wan0").enabled);
    EXPECT_TRUE(loaded.value().interfaces.at("wan0").is_metered);
    EXPECT_EQ(loaded.value().interfaces.at("wan0").metered_limit_bytes,
              500ULL * 1024ULL * 1024ULL);

    // Re-enable interface
    InterfacePolicyPatch reenable_patch{};
    reenable_patch.enabled = true;
    ASSERT_TRUE(mgr->update_interface_policy("wan0", reenable_patch).has_value());
    EXPECT_EQ(saver.last_saved_generation(), mgr->generation());
    loaded = load_config(target_path);
    ASSERT_TRUE(loaded.has_value()) << loaded.error().message;
    EXPECT_EQ(loaded.value(), mgr->snapshot());
    EXPECT_TRUE(loaded.value().interfaces.at("wan0").enabled);

    // 2. General config: speed limits
    GeneralPolicyPatch gen_patch{};
    gen_patch.max_download_rate_bps = 12582912;
    gen_patch.max_upload_rate_bps = 3145728;
    const auto gen_res = mgr->update_general_config(gen_patch);
    ASSERT_TRUE(gen_res.has_value()) << gen_res.error().message;
    EXPECT_EQ(saver.last_saved_generation(), mgr->generation());
    loaded = load_config(target_path);
    ASSERT_TRUE(loaded.has_value()) << loaded.error().message;
    EXPECT_EQ(loaded.value(), mgr->snapshot());
    EXPECT_EQ(loaded.value().general.max_download_rate_bps, 12582912);
    EXPECT_EQ(loaded.value().general.max_upload_rate_bps, 3145728);

    // 3. MPTCP config
    MptcpPolicyPatch mptcp_patch{};
    mptcp_patch.enabled = true;
    mptcp_patch.vps_host = "198.51.100.25";
    mptcp_patch.vps_port = 19045;
    mptcp_patch.path_manager = "userspace";
    const auto mptcp_res = mgr->update_mptcp_config(mptcp_patch);
    ASSERT_TRUE(mptcp_res.has_value()) << mptcp_res.error().message;
    EXPECT_EQ(saver.last_saved_generation(), mgr->generation());
    loaded = load_config(target_path);
    ASSERT_TRUE(loaded.has_value()) << loaded.error().message;
    EXPECT_EQ(loaded.value(), mgr->snapshot());
    EXPECT_TRUE(loaded.value().mptcp.enabled);
    EXPECT_EQ(loaded.value().mptcp.vps_host, "198.51.100.25");
    EXPECT_EQ(loaded.value().mptcp.vps_port, 19045u);
    EXPECT_EQ(loaded.value().mptcp.path_manager, "userspace");

    EXPECT_TRUE(errors.empty());
}

TEST(ConfigAutoSaverTest, InvalidPatchDoesNotWriteToDisk) {
    TempDirGuard tmp("jumpup_autosaver_invalid");
    const auto target_path = tmp.dir / "config.toml";

    auto mgr = std::make_shared<ConfigManager>();
    ConfigAutoSaver saver(mgr, target_path);

    // Invalid interface patch before any file exists -> file must not be created
    InterfacePolicyPatch bad_iface{};
    bad_iface.cost_weight = 0.25;
    EXPECT_FALSE(mgr->update_interface_policy("wan0", bad_iface).has_value());
    EXPECT_FALSE(std::filesystem::exists(target_path));
    EXPECT_EQ(saver.last_saved_generation(), 0u);

    // Invalid general patch before any file exists -> file must not be created
    GeneralPolicyPatch bad_gen{};
    bad_gen.max_download_rate_bps = -1;
    EXPECT_FALSE(mgr->update_general_config(bad_gen).has_value());
    EXPECT_FALSE(std::filesystem::exists(target_path));
    EXPECT_EQ(saver.last_saved_generation(), 0u);

    // Invalid MPTCP patch before any file exists -> file must not be created
    MptcpPolicyPatch bad_mptcp{};
    bad_mptcp.path_manager = "invalid_pm";
    EXPECT_FALSE(mgr->update_mptcp_config(bad_mptcp).has_value());
    EXPECT_FALSE(std::filesystem::exists(target_path));
    EXPECT_EQ(saver.last_saved_generation(), 0u);

    // Perform one valid mutation, then verify an invalid patch leaves disk untouched
    GeneralPolicyPatch good_gen{};
    good_gen.max_upload_rate_bps = 4096;
    ASSERT_TRUE(mgr->update_general_config(good_gen).has_value());
    const uint64_t saved_gen = saver.last_saved_generation();
    EXPECT_EQ(saved_gen, 2u);
    ASSERT_TRUE(std::filesystem::exists(target_path));

    std::string before_bytes;
    {
        std::ifstream ifs(target_path, std::ios::binary);
        ASSERT_TRUE(ifs.is_open());
        before_bytes.assign((std::istreambuf_iterator<char>(ifs)),
                            std::istreambuf_iterator<char>());
    }

    bad_gen.max_upload_rate_bps = -50;
    EXPECT_FALSE(mgr->update_general_config(bad_gen).has_value());
    EXPECT_EQ(saver.last_saved_generation(), saved_gen);

    std::string after_bytes;
    {
        std::ifstream ifs(target_path, std::ios::binary);
        ASSERT_TRUE(ifs.is_open());
        after_bytes.assign((std::istreambuf_iterator<char>(ifs)),
                           std::istreambuf_iterator<char>());
    }
    EXPECT_EQ(after_bytes, before_bytes);
}

TEST(ConfigAutoSaverTest, SaveFailureInvokesErrorCallbackWithoutUpdatingGeneration) {
    TempDirGuard tmp("jumpup_autosaver_err");
    // Point target_path at an existing directory so save_config fails on rename
    const auto bad_target = tmp.dir / "existing_dir";
    ASSERT_TRUE(std::filesystem::create_directories(bad_target));

    auto mgr = std::make_shared<ConfigManager>();
    std::atomic<int> err_count{0};
    ConfigAutoSaver saver(mgr, bad_target, [&](const jumpup::common::Error&) {
        err_count.fetch_add(1, std::memory_order_relaxed);
    });

    GeneralPolicyPatch patch{};
    patch.max_download_rate_bps = 100000;
    ASSERT_TRUE(mgr->update_general_config(patch).has_value());
    EXPECT_EQ(err_count.load(), 1);
    EXPECT_EQ(saver.last_saved_generation(), 0u);

    // Ensure no .tmp.* files leaked in tmp.dir
    for (const auto& entry : std::filesystem::directory_iterator(tmp.dir)) {
        EXPECT_EQ(entry.path().filename().string().find(".tmp."),
                  std::string::npos)
            << "Leftover temp file: " << entry.path();
    }
}

TEST(ConfigAutoSaverTest,
     ConcurrentWritersAndDetachOrDestructionMatchSnapshotWithNoTmpLeftovers) {
    TempDirGuard tmp("jumpup_autosaver_concurrent");

    // Part A: concurrent writers while attached, then verify on-disk config == snapshot
    {
        const auto cfg_path = tmp.dir / "steady" / "config.toml";
        auto mgr = std::make_shared<ConfigManager>();
        std::atomic<int> err_count{0};
        ConfigAutoSaver saver(mgr, cfg_path, [&](const jumpup::common::Error&) {
            err_count.fetch_add(1, std::memory_order_relaxed);
        });

        std::vector<std::thread> writers;
        for (int t = 0; t < 4; ++t) {
            writers.emplace_back([&, t]() {
                for (int i = 1; i <= 25; ++i) {
                    InterfacePolicyPatch p{};
                    p.max_peers = static_cast<uint32_t>(i);
                    p.cost_weight = 1.0 + static_cast<double>(t);
                    p.is_metered = (i % 2 == 0);
                    p.metered_limit_bytes = static_cast<uint64_t>(i) * 1048576ULL;
                    (void)mgr->update_interface_policy("wan0", p);
                }
            });
        }
        for (auto& th : writers) {
            th.join();
        }

        EXPECT_EQ(err_count.load(), 0);
        EXPECT_EQ(saver.last_saved_generation(), mgr->generation());

        const auto loaded = load_config(cfg_path);
        ASSERT_TRUE(loaded.has_value()) << loaded.error().message;
        EXPECT_EQ(loaded.value(), mgr->snapshot());

        for (const auto& entry :
             std::filesystem::directory_iterator(cfg_path.parent_path())) {
            EXPECT_EQ(entry.path().filename().string().find(".tmp."),
                      std::string::npos)
                << "Leftover temp file: " << entry.path();
        }
    }

    // Part B: concurrent writers racing with detach() and ~ConfigAutoSaver()
    for (int iter = 0; iter < 5; ++iter) {
        const auto cfg_path =
            tmp.dir / ("race_" + std::to_string(iter)) / "config.toml";
        auto mgr = std::make_shared<ConfigManager>();
        auto saver = std::make_unique<ConfigAutoSaver>(mgr, cfg_path);

        std::atomic<bool> start_flag{false};
        std::atomic<bool> stop_writers{false};
        std::vector<std::thread> writers;
        for (int t = 0; t < 3; ++t) {
            writers.emplace_back([&, t]() {
                while (!start_flag.load(std::memory_order_acquire)) {
                    std::this_thread::yield();
                }
                for (int i = 1;
                     i <= 30 && !stop_writers.load(std::memory_order_acquire);
                     ++i) {
                    GeneralPolicyPatch gp{};
                    gp.max_download_rate_bps =
                        static_cast<int64_t>(t * 1000 + i) * 1024;
                    (void)mgr->update_general_config(gp);
                }
            });
        }

        start_flag.store(true, std::memory_order_release);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        if (iter % 2 == 0) {
            saver->detach();
        }
        saver.reset();  // Destroy while writers may still be notifying
        stop_writers.store(true, std::memory_order_release);

        for (auto& th : writers) {
            th.join();
        }

        if (std::filesystem::exists(cfg_path)) {
            const auto loaded = load_config(cfg_path);
            ASSERT_TRUE(loaded.has_value()) << loaded.error().message;
            for (const auto& entry :
                 std::filesystem::directory_iterator(cfg_path.parent_path())) {
                EXPECT_EQ(entry.path().filename().string().find(".tmp."),
                          std::string::npos)
                    << "Leftover temp file: " << entry.path();
            }
        }
    }
}

TEST(ConfigManagerTest, UpdatesPoliciesSafelyNotifiesOutsideLockAndIsThreadSafe) {
    JumpUpConfig invalid_cfg{};
    invalid_cfg.ui.port = 0;
    EXPECT_EQ(ConfigManager::create_validated(invalid_cfg).error().err_no,
              EINVAL);

    auto created = ConfigManager::create_validated(JumpUpConfig{});
    ASSERT_TRUE(created.has_value()) << created.error().message;
    ASSERT_NE(created.value(), nullptr);

    ConfigManager& mgr = *created.value();
    EXPECT_EQ(mgr.generation(), 1u);
    EXPECT_FALSE(mgr.interface_policy("wan0").has_value());
    EXPECT_TRUE(mgr.effective_interface_policy("wan0").enabled);

    std::atomic<int> callback_count{0};
    uint64_t observed_gen = 0;
    std::optional<std::string> observed_iface;

    const auto sub_id = mgr.subscribe([&](const ConfigChangeEvent& ev) {
        callback_count.fetch_add(1, std::memory_order_relaxed);
        observed_gen = ev.generation;
        observed_iface = ev.changed_interface;
        // Must not deadlock when reading snapshot() inside subscriber callback
        const auto snap = mgr.snapshot();
        EXPECT_GE(mgr.generation(), ev.generation);
        EXPECT_FALSE(snap.general.save_dir.empty());
    });
    EXPECT_GT(sub_id, 0u);

    InterfacePolicyPatch patch{};
    patch.enabled = false;
    patch.is_metered = true;
    patch.metered_limit_bytes = 1048576ULL;
    patch.cost_weight = 3.0;
    patch.max_peers = 4;

    const auto up_res = mgr.update_interface_policy("wan0", patch);
    ASSERT_TRUE(up_res.has_value()) << up_res.error().message;
    EXPECT_FALSE(up_res.value().enabled);
    EXPECT_TRUE(up_res.value().is_metered);
    EXPECT_EQ(up_res.value().metered_limit_bytes, 1048576ULL);
    EXPECT_DOUBLE_EQ(up_res.value().cost_weight, 3.0);
    EXPECT_EQ(up_res.value().max_peers, 4u);
    EXPECT_EQ(mgr.generation(), 2u);
    EXPECT_EQ(callback_count.load(), 1);
    EXPECT_EQ(observed_gen, 2u);
    EXPECT_EQ(observed_iface, std::optional<std::string>("wan0"));

    // Invalid patch leaves state and generation untouched and does not notify
    InterfacePolicyPatch bad_patch{};
    bad_patch.cost_weight = 0.5;
    const auto bad_res = mgr.update_interface_policy("wan0", bad_patch);
    ASSERT_FALSE(bad_res.has_value());
    EXPECT_EQ(bad_res.error().err_no, EINVAL);
    EXPECT_EQ(mgr.generation(), 2u);
    EXPECT_EQ(callback_count.load(), 1);

    MptcpPolicyPatch mptcp_patch{};
    mptcp_patch.enabled = true;
    mptcp_patch.vps_host = "198.51.100.10";
    mptcp_patch.vps_port = 19045;
    mptcp_patch.path_manager = "USERSPACE";
    const auto mptcp_res = mgr.update_mptcp_config(mptcp_patch);
    ASSERT_TRUE(mptcp_res.has_value()) << mptcp_res.error().message;
    EXPECT_TRUE(mptcp_res.value().enabled);
    EXPECT_EQ(mptcp_res.value().path_manager, "userspace");
    EXPECT_EQ(mgr.generation(), 3u);
    EXPECT_EQ(callback_count.load(), 2);

    MptcpPolicyPatch upper_kernel{};
    upper_kernel.path_manager = "KERNEL";
    const auto kernel_res = mgr.update_mptcp_config(upper_kernel);
    ASSERT_TRUE(kernel_res.has_value()) << kernel_res.error().message;
    EXPECT_EQ(kernel_res.value().path_manager, "kernel");
    EXPECT_EQ(mgr.generation(), 4u);
    EXPECT_EQ(callback_count.load(), 3);

    MptcpPolicyPatch bad_mptcp{};
    bad_mptcp.path_manager = "BOGUS";
    const auto bad_mptcp_res = mgr.update_mptcp_config(bad_mptcp);
    ASSERT_FALSE(bad_mptcp_res.has_value());
    EXPECT_EQ(bad_mptcp_res.error().err_no, EINVAL);
    EXPECT_EQ(mgr.generation(), 4u);

    GeneralPolicyPatch gen_patch{};
    gen_patch.max_download_rate_bps = 5242880;
    gen_patch.max_upload_rate_bps = 1048576;
    gen_patch.max_connections = 400;
    gen_patch.max_connections_per_torrent = 75;
    gen_patch.enable_pex = false;
    gen_patch.enable_lsd = true;
    gen_patch.log_level = "WARN";
    const auto gen_res = mgr.update_general_config(gen_patch);
    ASSERT_TRUE(gen_res.has_value()) << gen_res.error().message;
    EXPECT_EQ(gen_res.value().max_download_rate_bps, 5242880);
    EXPECT_EQ(gen_res.value().max_upload_rate_bps, 1048576);
    EXPECT_EQ(gen_res.value().max_connections, 400);
    EXPECT_EQ(gen_res.value().max_connections_per_torrent, 75);
    EXPECT_FALSE(gen_res.value().enable_pex);
    EXPECT_TRUE(gen_res.value().enable_lsd);
    EXPECT_EQ(gen_res.value().log_level, "warn");
    EXPECT_EQ(mgr.generation(), 5u);

    GeneralPolicyPatch bad_gen{};
    bad_gen.max_download_rate_bps = -10;
    const auto bad_gen_res = mgr.update_general_config(bad_gen);
    ASSERT_FALSE(bad_gen_res.has_value());
    EXPECT_EQ(bad_gen_res.error().err_no, EINVAL);
    EXPECT_EQ(mgr.generation(), 5u);

    mgr.unsubscribe(sub_id);
    EXPECT_TRUE(mgr.replace_config(JumpUpConfig{}).has_value());
    EXPECT_EQ(mgr.generation(), 6u);
    EXPECT_EQ(callback_count.load(), 4);

    // Concurrent writers and readers
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&, t]() {
            for (int i = 0; i < 50; ++i) {
                InterfacePolicyPatch p{};
                p.max_peers = static_cast<uint32_t>(i + 1);
                p.cost_weight = 1.0 + static_cast<double>(t);
                (void)mgr.update_interface_policy("wan0", p);
                (void)mgr.snapshot();
                (void)mgr.effective_interface_policy("wan0");
            }
        });
    }
    for (auto& th : threads) {
        th.join();
    }
    EXPECT_GE(mgr.generation(), 206u);
}

TEST(ConfigDhtBootstrapNodesTest, ParsesAndValidatesIpv4Ipv6AndHostnames) {
    const std::string_view toml = R"toml(
[general]
enable_dht = true
dht_bootstrap_nodes = [
    "198.51.100.10:19068",
    "127.0.0.1:1",
    "router.bittorrent.com:6881",
    "localhost:6881",
    "0.pool.ntp.org:65535",
    "[::1]:6881",
    "[::]:6881",
    "[2001:db8::1]:6881",
    "[fd00:9999::10]:19068",
    "[::ffff:192.0.2.1]:6881",
    "[1:2:3:4:5:6:7:8]:6881"
]
)toml";

    std::vector<std::string> warnings;
    const auto parsed = parse_toml(toml, &warnings);
    ASSERT_TRUE(parsed.has_value()) << parsed.error().message;
    EXPECT_TRUE(warnings.empty());
    ASSERT_EQ(parsed.value().general.dht_bootstrap_nodes.size(), 11u);
    EXPECT_EQ(parsed.value().general.dht_bootstrap_nodes[0],
              "198.51.100.10:19068");
    EXPECT_EQ(parsed.value().general.dht_bootstrap_nodes[2],
              "router.bittorrent.com:6881");
    EXPECT_EQ(parsed.value().general.dht_bootstrap_nodes[5],
              "[::1]:6881");
    EXPECT_EQ(parsed.value().general.dht_bootstrap_nodes[9],
              "[::ffff:192.0.2.1]:6881");
    EXPECT_EQ(parsed.value().general.dht_bootstrap_nodes[10],
              "[1:2:3:4:5:6:7:8]:6881");

    const auto serialized = serialize_toml(parsed.value());
    ASSERT_TRUE(serialized.has_value()) << serialized.error().message;
    const auto reparsed = parse_toml(serialized.value());
    ASSERT_TRUE(reparsed.has_value()) << reparsed.error().message;
    EXPECT_EQ(reparsed.value(), parsed.value());
}

TEST(ConfigDhtBootstrapNodesTest, AllowsEmptyBootstrapNodesArray) {
    const std::string_view toml = R"toml(
[general]
enable_dht = true
dht_bootstrap_nodes = []
)toml";

    std::vector<std::string> warnings;
    const auto parsed = parse_toml(toml, &warnings);
    ASSERT_TRUE(parsed.has_value()) << parsed.error().message;
    EXPECT_TRUE(warnings.empty());
    EXPECT_TRUE(parsed.value().general.dht_bootstrap_nodes.empty());

    const auto serialized = serialize_toml(parsed.value());
    ASSERT_TRUE(serialized.has_value()) << serialized.error().message;
    const auto reparsed = parse_toml(serialized.value());
    ASSERT_TRUE(reparsed.has_value()) << reparsed.error().message;
    EXPECT_EQ(reparsed.value(), parsed.value());
}

TEST(DownloadPathResolutionTest,
     EnvOverrideUserDirsParsingAndFallbacksWorkCorrectly) {
    TempDirGuard tmp("jumpup_dl_resolve");
    const auto home = tmp.dir / "home";
    const auto xdg_cfg = tmp.dir / "xdg_config";
    const auto env_override = tmp.dir / "env_downloads";
    const auto custom_abs = tmp.dir / "abs_downloads";
    std::filesystem::create_directories(home / ".config");
    std::filesystem::create_directories(xdg_cfg);

    // 1. GeneralConfig default matches default_save_dir() (and is not
    // "./downloads" when HOME is set in process env).
    const GeneralConfig defaults{};
    EXPECT_EQ(defaults.save_dir, default_save_dir());
    const char* proc_home = std::getenv("HOME");
    if (proc_home != nullptr && proc_home[0] != '\0') {
        EXPECT_NE(defaults.save_dir, "./downloads");
    }

#if !defined(_WIN32)
    // 2. Fallback to $HOME/Downloads when user-dirs.dirs is absent.
    {
        DownloadPathEnv env{};
        env.home = home.string();
        env.xdg_config_home = xdg_cfg.string();
        EXPECT_EQ(resolve_default_download_dir(env), home / "Downloads");
    }

    // 3. Fallback to "./downloads" when HOME is unset or empty.
    {
        DownloadPathEnv env_unset{};
        EXPECT_EQ(resolve_default_download_dir(env_unset),
                  std::filesystem::path("./downloads"));

        DownloadPathEnv env_empty{};
        env_empty.home = "";
        env_empty.xdg_download_dir = "";
        EXPECT_EQ(resolve_default_download_dir(env_empty),
                  std::filesystem::path("./downloads"));
    }

    // 4. user-dirs.dirs parsing: $HOME/..., ${HOME}/..., absolute path,
    // comments, whitespace, unrelated/malformed lines.
    const auto user_dirs_file = xdg_cfg / "user-dirs.dirs";
    {
        std::ofstream ofs(user_dirs_file);
        ofs << "# XDG user directories\n"
            << "   # indented comment\n"
            << "XDG_DESKTOP_DIR=\"$HOME/Desktop\"\n"
            << "XDG_DOWNLOAD_DIR  =   \"$HOME/MyXdgDownloads\"  # inline\n"
            << "BOGUS_LINE_WITHOUT_EQUALS\n";
    }
    {
        DownloadPathEnv env{};
        env.home = home.string();
        env.xdg_config_home = xdg_cfg.string();
        EXPECT_EQ(resolve_default_download_dir(env),
                  home / "MyXdgDownloads");
    }

    {
        std::ofstream ofs(user_dirs_file, std::ios::trunc);
        ofs << "# Test ${HOME} expansion and ignoring malformed lines\n"
            << "XDG_DOWNLOAD_DIR = \"${HOME}/MyDownloads\"\n"
            << "XDG_DOWNLOAD_DIR = \"relative/ignored\"\n"
            << "XDG_DOWNLOAD_DIR = \"unclosed_quote\n"
            << "XDG_DOWNLOAD_DIR =\n";
    }
    {
        DownloadPathEnv env{};
        env.home = home.string();
        env.xdg_config_home = xdg_cfg.string();
        EXPECT_EQ(resolve_default_download_dir(env), home / "MyDownloads");
    }

    {
        std::ofstream ofs(user_dirs_file, std::ios::trunc);
        ofs << "XDG_DOWNLOAD_DIR = \"" << custom_abs.string() << "\"\n";
    }
    {
        DownloadPathEnv env{};
        env.home = home.string();
        env.xdg_config_home = xdg_cfg.string();
        EXPECT_EQ(resolve_default_download_dir(env), custom_abs);
    }

    // 5. XDG_DOWNLOAD_DIR env override takes precedence over user-dirs.dirs and
    // $HOME/Downloads.
    {
        DownloadPathEnv env{};
        env.home = home.string();
        env.xdg_config_home = xdg_cfg.string();
        env.xdg_download_dir = env_override.string();
        EXPECT_EQ(resolve_default_download_dir(env), env_override);
    }

    // 6. Malformed/relative XDG_DOWNLOAD_DIR env var falls back cleanly.
    {
        DownloadPathEnv env{};
        env.home = home.string();
        env.xdg_config_home = xdg_cfg.string();
        env.xdg_download_dir = "relative/env_path";
        EXPECT_EQ(resolve_default_download_dir(env), custom_abs);
    }

    // 7. $HOME/.config/user-dirs.dirs is used when XDG_CONFIG_HOME is unset.
    {
        std::ofstream ofs(home / ".config" / "user-dirs.dirs", std::ios::trunc);
        ofs << "XDG_DOWNLOAD_DIR=\"$HOME/FallbackUserDirsDownloads\"\n";
    }
    {
        DownloadPathEnv env{};
        env.home = home.string();
        EXPECT_EQ(resolve_default_download_dir(env),
                  home / "FallbackUserDirsDownloads");
    }
#endif
}

TEST(DownloadPathValidationTest,
     RejectsInvalidAndUnwritablePathsAndAcceptsValidPaths) {
    TempDirGuard tmp("jumpup_dl_validate");
    const auto home = tmp.dir / "home";
    ASSERT_TRUE(std::filesystem::create_directories(home));

    DownloadPathEnv env{};
    env.home = home.string();

    // Empty and whitespace-only
    {
        const auto res = validate_download_dir_path("", env, false);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error().err_no, EINVAL);
    }
    {
        const auto res = validate_download_dir_path("   \t ", env, false);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error().err_no, EINVAL);
    }

    // Control characters (\n and \0)
    {
        const auto res = validate_download_dir_path("/tmp/bad\npath", env, false);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error().err_no, EINVAL);
    }
    {
        const std::string with_nul("/tmp/bad\0path", 13);
        const auto res = validate_download_dir_path(with_nul, env, false);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error().err_no, EINVAL);
    }

    // Unexpanded ~otheruser
    {
        const auto res =
            validate_download_dir_path("~otheruser/Downloads", env, false);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error().err_no, EINVAL);
    }

    // Path pointing to an existing regular file -> ENOTDIR
    const auto regular_file = tmp.dir / "not_a_dir.txt";
    {
        std::ofstream ofs(regular_file);
        ofs << "hello\n";
    }
    {
        const auto res =
            validate_download_dir_path(regular_file.string(), env, true);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error().err_no, ENOTDIR);
    }

    // Path under a regular file -> ENOTDIR
    {
        const auto res = validate_download_dir_path(
            (regular_file / "sub").string(), env, true);
        ASSERT_FALSE(res.has_value());
        EXPECT_EQ(res.error().err_no, ENOTDIR);
    }

    // Existing writable directory -> accepted
    const auto existing_dir = tmp.dir / "existing_dl";
    ASSERT_TRUE(std::filesystem::create_directories(existing_dir));
    {
        const auto res =
            validate_download_dir_path(existing_dir.string(), env, false);
        ASSERT_TRUE(res.has_value()) << res.error().message;
        EXPECT_EQ(res.value(), existing_dir);
    }

    // ~/sub expands ~ to env.home
    {
        const auto res = validate_download_dir_path("~/sub", env, false);
        ASSERT_TRUE(res.has_value()) << res.error().message;
        EXPECT_EQ(res.value(), home / "sub");
        EXPECT_FALSE(std::filesystem::exists(home / "sub"));
    }

    // Creatable new directory with create_if_missing = true creates on disk
    const auto new_dir = tmp.dir / "new_parent" / "created_dl";
    EXPECT_FALSE(std::filesystem::exists(new_dir));
    {
        const auto res =
            validate_download_dir_path(new_dir.string(), env, true);
        ASSERT_TRUE(res.has_value()) << res.error().message;
        EXPECT_EQ(res.value(), new_dir);
        EXPECT_TRUE(std::filesystem::is_directory(new_dir));
    }

    // ~/created_sub with create_if_missing = true creates under env.home
    {
        const auto res =
            validate_download_dir_path("~/created_sub", env, true);
        ASSERT_TRUE(res.has_value()) << res.error().message;
        EXPECT_EQ(res.value(), home / "created_sub");
        EXPECT_TRUE(std::filesystem::is_directory(home / "created_sub"));
    }

#if !defined(_WIN32)
    if (::geteuid() != 0) {
        const auto ro_dir = tmp.dir / "ro_dl";
        ASSERT_TRUE(std::filesystem::create_directories(ro_dir));
        ASSERT_EQ(::chmod(ro_dir.c_str(), 0555), 0);

        const auto ro_res =
            validate_download_dir_path(ro_dir.string(), env, false);
        EXPECT_FALSE(ro_res.has_value());
        if (!ro_res.has_value()) {
            EXPECT_EQ(ro_res.error().err_no, EACCES);
        }

        const auto child_in_ro = ro_dir / "nested";
        const auto child_res =
            validate_download_dir_path(child_in_ro.string(), env, true);
        EXPECT_FALSE(child_res.has_value());
        if (!child_res.has_value()) {
            EXPECT_EQ(child_res.error().err_no, EACCES);
        }

        (void)::chmod(ro_dir.c_str(), 0755);
    }
#endif
}

TEST(CryptoPrimitivesTest, Sha256HmacPbkdf2AndPasswordHashing) {
    using namespace jumpup::common::crypto;

    // SHA-256 (RFC 6234 / NIST)
    const auto d_empty = sha256("");
    EXPECT_EQ(to_hex_lower(d_empty.data(), d_empty.size()),
              "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    const auto d_abc = sha256("abc");
    EXPECT_EQ(to_hex_lower(d_abc.data(), d_abc.size()),
              "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    const auto d_448 =
        sha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq");
    EXPECT_EQ(to_hex_lower(d_448.data(), d_448.size()),
              "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");

    // HMAC-SHA256 (RFC 4231)
    const std::string key1(20, '\x0b');
    const auto h1 = hmac_sha256(key1, "Hi There");
    EXPECT_EQ(to_hex_lower(h1.data(), h1.size()),
              "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");

    const auto h2 = hmac_sha256("Jefe", "what do ya want for nothing?");
    EXPECT_EQ(to_hex_lower(h2.data(), h2.size()),
              "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");

    const std::string key_long(131, '\xaa');
    const auto h_long = hmac_sha256(
        key_long, "Test Using Larger Than Block-Size Key - Hash Key First");
    EXPECT_EQ(to_hex_lower(h_long.data(), h_long.size()),
              "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54");

    // PBKDF2-HMAC-SHA256 (RFC 6070 / RFC 8018)
    const auto p1 = pbkdf2_hmac_sha256("password", "salt", 1);
    EXPECT_EQ(to_hex_lower(p1.data(), p1.size()),
              "120fb6cffcf8b32c43e7225256c4f837a86548c92ccc35480805987cb70be17b");
    const auto p2 = pbkdf2_hmac_sha256("password", "salt", 2);
    EXPECT_EQ(to_hex_lower(p2.data(), p2.size()),
              "ae4d0c95af6b46d32d0adff928f06dd02a303f8ef3c251dfd6e2d85a95474c43");
    const auto p4096 = pbkdf2_hmac_sha256("password", "salt", 4096);
    EXPECT_EQ(to_hex_lower(p4096.data(), p4096.size()),
              "c5e478d59288c841aa530db6845c4c8d962893a001ce4e11a4963873aa98134a");

    // Constant-time comparison
    EXPECT_TRUE(constant_time_equals("abcdef", "abcdef"));
    EXPECT_FALSE(constant_time_equals("abcdef", "abcdeg"));
    EXPECT_FALSE(constant_time_equals("abcdef", "abcde"));

    // CSPRNG token generation
    EXPECT_FALSE(generate_random_hex_token(0).has_value());
    const auto tok1 = generate_random_hex_token(32);
    const auto tok2 = generate_random_hex_token(32);
    ASSERT_TRUE(tok1.has_value());
    ASSERT_TRUE(tok2.has_value());
    EXPECT_EQ(tok1.value().size(), 64u);
    EXPECT_EQ(tok2.value().size(), 64u);
    EXPECT_NE(tok1.value(), tok2.value());

    // Password hashing & verification
    const std::string encoded = hash_password("CorrectHorseBatteryStaple", 10000);
    EXPECT_TRUE(is_valid_password_hash(encoded));
    EXPECT_EQ(encoded.rfind("pbkdf2-sha256$10000$", 0), 0u);
    EXPECT_TRUE(verify_password("CorrectHorseBatteryStaple", encoded));
    EXPECT_FALSE(verify_password("WrongPassword", encoded));

    // Rejects malformed / weak iteration hashes
    EXPECT_FALSE(is_valid_password_hash("not-a-hash"));
    EXPECT_FALSE(is_valid_password_hash(
        "pbkdf2-sha256$9999$0123456789abcdef0123456789abcdef$"
        "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"));
    EXPECT_FALSE(verify_password(
        "secret",
        "pbkdf2-sha256$5000$0123456789abcdef0123456789abcdef$"
        "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"));
}

TEST(ConfigUiHelpersTest, LoopbackBindAndAuthRequirementChecks) {
    EXPECT_TRUE(is_loopback_bind("127.0.0.1"));
    EXPECT_TRUE(is_loopback_bind("127.0.1.1"));
    EXPECT_TRUE(is_loopback_bind("127.255.255.254"));
    EXPECT_TRUE(is_loopback_bind("::1"));
    EXPECT_TRUE(is_loopback_bind("[::1]"));
    EXPECT_TRUE(is_loopback_bind("localhost"));
    EXPECT_TRUE(is_loopback_bind("  LOCALHOST  "));

    EXPECT_FALSE(is_loopback_bind(""));
    EXPECT_FALSE(is_loopback_bind("0.0.0.0"));
    EXPECT_FALSE(is_loopback_bind("::"));
    EXPECT_FALSE(is_loopback_bind("192.168.1.50"));
    EXPECT_FALSE(is_loopback_bind("10.0.0.1"));
    EXPECT_FALSE(is_loopback_bind("fe80::1"));
    EXPECT_FALSE(is_loopback_bind("127.0.0.256"));
    EXPECT_FALSE(is_loopback_bind("[::1"));
    EXPECT_FALSE(is_loopback_bind("example.com"));

    UiConfig ui_default{};
    EXPECT_FALSE(is_ui_auth_required(ui_default));

    UiConfig ui_opt_in{};
    ui_opt_in.auth_enabled = true;
    EXPECT_TRUE(is_ui_auth_required(ui_opt_in));

    UiConfig ui_lan{};
    ui_lan.bind = "0.0.0.0";
    EXPECT_TRUE(is_ui_auth_required(ui_lan));

    UiConfig ui_tok{};
    ui_tok.auth_token = "0123456789abcdef";
    EXPECT_TRUE(is_ui_auth_required(ui_tok));

    UiConfig ui_pw{};
    ui_pw.auth_password_hash =
        jumpup::common::crypto::hash_password("pw", 10000);
    EXPECT_TRUE(is_ui_auth_required(ui_pw));
}

TEST(ConfigConsumerAndSecurityTest,
     NewGeneralAndUiFieldsRoundTripValidateAndPatch) {
    const JumpUpConfig defaults{};
    EXPECT_FALSE(defaults.general.enable_upnp);
    EXPECT_FALSE(defaults.general.enable_natpmp);
    EXPECT_FALSE(defaults.general.onboarding_completed);
    EXPECT_TRUE(defaults.general.enable_notifications);
    EXPECT_EQ(defaults.general.disk_warn_free_bytes, 1073741824ULL);
    EXPECT_TRUE(defaults.general.pause_on_disk_full);

    EXPECT_FALSE(defaults.ui.auth_enabled);
    EXPECT_TRUE(defaults.ui.auth_token.empty());
    EXPECT_EQ(defaults.ui.auth_username, "jumpup");
    EXPECT_TRUE(defaults.ui.auth_password_hash.empty());
    EXPECT_TRUE(defaults.ui.enable_tray);
    EXPECT_TRUE(defaults.ui.allowed_origins.empty());

    JumpUpConfig custom{};
    custom.general.enable_upnp = true;
    custom.general.enable_natpmp = true;
    custom.general.onboarding_completed = true;
    custom.general.enable_notifications = false;
    custom.general.disk_warn_free_bytes = 2147483648ULL;
    custom.general.pause_on_disk_full = false;

    custom.ui.bind = "192.168.1.50";
    custom.ui.port = 9090;
    custom.ui.auth_enabled = true;
    custom.ui.auth_token = "super_secret_token_1234567890";
    custom.ui.auth_username = "alice";
    custom.ui.auth_password_hash =
        jumpup::common::crypto::hash_password("s3cr3t!", 10000);
    custom.ui.enable_tray = false;
    custom.ui.allowed_origins = {
        "https://jumpup.lan:8443",
        "http://127.0.0.1:3000",
        "http://[::1]:8080",
    };

    const auto toml_res = serialize_toml(custom);
    ASSERT_TRUE(toml_res.has_value()) << toml_res.error().message;
    const auto reparsed = parse_toml(toml_res.value());
    ASSERT_TRUE(reparsed.has_value()) << reparsed.error().message;
    EXPECT_EQ(reparsed.value(), custom);

    // Validation failures for [ui] security fields
    const std::string_view bad_ui_cases[] = {
        "[ui]\nauth_token = \"too_short\"\n",
        "[ui]\nauth_token = \"abcdefghijklmnop qrst\"\n",
        "[ui]\nauth_token = \"abcdefghijklmnop\\nqrst\"\n",
        "[ui]\nauth_password_hash = \"bad_hash_format\"\n",
        "[ui]\nauth_password_hash = \"pbkdf2-sha256$5000$0123456789abcdef0123456789abcdef$0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\"\n",
        "[ui]\nauth_username = \"\"\nauth_password_hash = \"pbkdf2-sha256$10000$0123456789abcdef0123456789abcdef$0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\"\n",
        "[ui]\nallowed_origins = [\"jumpup.lan:8443\"]\n",
        "[ui]\nallowed_origins = [\"ftp://jumpup.lan\"]\n",
        "[ui]\nallowed_origins = [\"https://jumpup.lan/path\"]\n",
        "[ui]\nallowed_origins = [\"https://jumpup.lan?q=1\"]\n",
        "[ui]\nallowed_origins = [\"https://jumpup.lan:0\"]\n",
        "[ui]\nallowed_origins = [\"https://jumpup lan\"]\n",
    };
    for (const auto bad : bad_ui_cases) {
        const auto res = parse_toml(bad);
        ASSERT_FALSE(res.has_value()) << "Expected failure for:\n" << bad;
        EXPECT_EQ(res.error().err_no, EINVAL) << bad;
    }

    // ConfigManager GeneralPolicyPatch & UiPolicyPatch
    auto mgr_res = ConfigManager::create_validated(custom);
    ASSERT_TRUE(mgr_res.has_value()) << mgr_res.error().message;
    auto& mgr = *mgr_res.value();

    GeneralPolicyPatch gp{};
    gp.enable_upnp = false;
    gp.enable_natpmp = false;
    gp.onboarding_completed = false;
    gp.enable_notifications = true;
    gp.disk_warn_free_bytes = 0ULL;
    gp.pause_on_disk_full = true;
    const auto g_upd = mgr.update_general_config(gp);
    ASSERT_TRUE(g_upd.has_value()) << g_upd.error().message;
    EXPECT_FALSE(g_upd.value().enable_upnp);
    EXPECT_FALSE(g_upd.value().enable_natpmp);
    EXPECT_FALSE(g_upd.value().onboarding_completed);
    EXPECT_TRUE(g_upd.value().enable_notifications);
    EXPECT_EQ(g_upd.value().disk_warn_free_bytes, 0ULL);
    EXPECT_TRUE(g_upd.value().pause_on_disk_full);

    UiPolicyPatch up{};
    up.enable_tray = true;
    const auto u_upd = mgr.update_ui_config(up);
    ASSERT_TRUE(u_upd.has_value()) << u_upd.error().message;
    EXPECT_TRUE(u_upd.value().enable_tray);
    EXPECT_EQ(u_upd.value().auth_token, custom.ui.auth_token);
    EXPECT_EQ(u_upd.value().auth_password_hash, custom.ui.auth_password_hash);
}

TEST(StatsJsonRedactionTest, RedactsUiSecretsAndEmitsNewGeneralFields) {
    JumpUpConfig cfg{};
    cfg.general.enable_upnp = true;
    cfg.general.enable_natpmp = true;
    cfg.general.onboarding_completed = true;
    cfg.general.enable_notifications = false;
    cfg.general.disk_warn_free_bytes = 536870912ULL;
    cfg.general.pause_on_disk_full = false;

    cfg.ui.bind = "0.0.0.0";
    cfg.ui.port = 8443;
    cfg.ui.auth_enabled = true;
    cfg.ui.auth_token = "VERY_SECRET_TOKEN_VALUE_DO_NOT_LEAK";
    cfg.ui.auth_username = "operator";
    cfg.ui.auth_password_hash =
        jumpup::common::crypto::hash_password("TopSecretPassword!", 10000);
    cfg.ui.enable_tray = false;
    cfg.ui.allowed_origins = {"https://jumpup.lan:8443"};

    const std::string dumped = jumpup::stats::dump_json(jumpup::stats::to_json(cfg));
    EXPECT_EQ(dumped.find(cfg.ui.auth_token), std::string::npos);
    EXPECT_EQ(dumped.find(cfg.ui.auth_password_hash), std::string::npos);
    EXPECT_EQ(dumped.find("auth_token"), std::string::npos);
    EXPECT_EQ(dumped.find("auth_password_hash"), std::string::npos);

    const auto parsed = jumpup::stats::parse_json(dumped);
    ASSERT_TRUE(parsed.has_value()) << parsed.error().message;
    const auto* gen = parsed.value().find("general");
    ASSERT_NE(gen, nullptr);
    EXPECT_EQ(gen->find("enable_upnp")->as_bool(), std::optional<bool>(true));
    EXPECT_EQ(gen->find("enable_natpmp")->as_bool(), std::optional<bool>(true));
    EXPECT_EQ(gen->find("onboarding_completed")->as_bool(),
              std::optional<bool>(true));
    EXPECT_EQ(gen->find("enable_notifications")->as_bool(),
              std::optional<bool>(false));
    EXPECT_EQ(gen->find("disk_warn_free_bytes")->as_uint64(),
              std::optional<uint64_t>(536870912ULL));
    EXPECT_EQ(gen->find("pause_on_disk_full")->as_bool(),
              std::optional<bool>(false));

    const auto* ui = parsed.value().find("ui");
    ASSERT_NE(ui, nullptr);
    EXPECT_EQ(*ui->find("bind")->as_string(), "0.0.0.0");
    EXPECT_EQ(ui->find("port")->as_uint64(), std::optional<uint64_t>(8443u));
    EXPECT_EQ(ui->find("auth_enabled")->as_bool(), std::optional<bool>(true));
    EXPECT_EQ(ui->find("auth_required")->as_bool(), std::optional<bool>(true));
    EXPECT_EQ(*ui->find("auth_username")->as_string(), "operator");
    EXPECT_EQ(ui->find("has_token")->as_bool(), std::optional<bool>(true));
    EXPECT_EQ(ui->find("has_password")->as_bool(), std::optional<bool>(true));
    EXPECT_EQ(ui->find("enable_tray")->as_bool(), std::optional<bool>(false));
    ASSERT_NE(ui->find("allowed_origins")->as_array(), nullptr);
    ASSERT_EQ(ui->find("allowed_origins")->as_array()->size(), 1u);
    EXPECT_EQ(*ui->find("allowed_origins")->as_array()->at(0).as_string(),
              "https://jumpup.lan:8443");
    EXPECT_EQ(ui->find("auth_token"), nullptr);
    EXPECT_EQ(ui->find("auth_password_hash"), nullptr);
}

TEST(ErrorFormatterTest, TranslatesErrnoAndUiErrorsHumanFriendly) {
    using namespace jumpup::diag;

    const auto perm = translate_error(EPERM, "Polkit denied");
    EXPECT_EQ(perm.code, "permission_denied");
    EXPECT_FALSE(perm.summary.empty());
    EXPECT_FALSE(perm.hint.empty());

    EXPECT_EQ(translate_error(EACCES).code, "permission_denied");
    EXPECT_EQ(translate_error(0, "CAP_NET_ADMIN required").code,
              "permission_denied");

    EXPECT_EQ(translate_error(ENOSPC).code, "disk_full");
    EXPECT_EQ(translate_error(0, "disk_full").code, "disk_full");
    EXPECT_EQ(translate_error(EADDRINUSE).code, "port_in_use");
    EXPECT_EQ(translate_error(ENOENT).code, "path_not_found");
    EXPECT_EQ(translate_error(ECONNREFUSED, "", "nethelper").code,
              "nethelper_unavailable");
    EXPECT_EQ(translate_error(ETIMEDOUT, "", "nethelper").code,
              "nethelper_unavailable");
    EXPECT_EQ(translate_error(ENOTCONN, "", "nethelper").code,
              "nethelper_unavailable");
    EXPECT_EQ(translate_error(EAFNOSUPPORT, "", "mptcp").code,
              "mptcp_unsupported");
    EXPECT_EQ(translate_error(EOPNOTSUPP, "", "mptcp").code,
              "mptcp_unsupported");

    const char* ui_codes[] = {
        "auth_required",
        "invalid_credentials",
        "csrf_invalid",
        "invalid_host",
        "invalid_origin",
        "unsupported_media_type",
        "rate_limited",
        "invalid_torrent",
    };
    for (const char* code : ui_codes) {
        const auto fe = translate_ui_error(code);
        EXPECT_EQ(fe.code, code);
        EXPECT_FALSE(fe.summary.empty());
        EXPECT_FALSE(fe.hint.empty());
    }
}

TEST(ConfigValidationTest, AcceptsWindowsAndMacOsAdapterPolicyKeysAndRoundTrips) {
    const std::string toml_in = R"toml(
[interfaces."Ethernet 2"]
enabled = true
cost_weight = 1.5

[interfaces."Local Area Connection* 10"]
enabled = false
is_metered = true
metered_limit_bytes = 104857600

[interfaces."USB 10/100/1000 LAN"]
enabled = true
outbound_only = true

[interfaces."vEthernet (Default Switch)"]
enabled = false

[interfaces."Wi-Fi"]
enabled = true

[interfaces."{12345678-1234-1234-1234-1234567890AB}"]
enabled = true
cost_weight = 2.0
)toml";

    const auto parsed = parse_toml(toml_in);
    ASSERT_TRUE(parsed.has_value()) << parsed.error().message;
    const auto& ifaces = parsed.value().interfaces;
    EXPECT_EQ(ifaces.size(), 6u);
    ASSERT_TRUE(ifaces.contains("Ethernet 2"));
    EXPECT_DOUBLE_EQ(ifaces.at("Ethernet 2").cost_weight, 1.5);
    ASSERT_TRUE(ifaces.contains("Local Area Connection* 10"));
    EXPECT_FALSE(ifaces.at("Local Area Connection* 10").enabled);
    EXPECT_TRUE(ifaces.at("Local Area Connection* 10").is_metered);
    ASSERT_TRUE(ifaces.contains("USB 10/100/1000 LAN"));
    EXPECT_TRUE(ifaces.at("USB 10/100/1000 LAN").outbound_only);
    ASSERT_TRUE(ifaces.contains("vEthernet (Default Switch)"));
    EXPECT_FALSE(ifaces.at("vEthernet (Default Switch)").enabled);
    ASSERT_TRUE(ifaces.contains("Wi-Fi"));
    ASSERT_TRUE(ifaces.contains("{12345678-1234-1234-1234-1234567890AB}"));

    const auto serialized = serialize_toml(parsed.value());
    ASSERT_TRUE(serialized.has_value()) << serialized.error().message;
    const auto reparsed = parse_toml(serialized.value());
    ASSERT_TRUE(reparsed.has_value()) << reparsed.error().message;
    EXPECT_EQ(reparsed.value().interfaces, parsed.value().interfaces);
}

TEST(ConfigValidationParityTest, RejectsInvalidUiBindAndExcessiveInt64Limits) {
    EXPECT_TRUE(is_valid_ui_bind("127.0.0.1"));
    EXPECT_TRUE(is_valid_ui_bind("::1"));
    EXPECT_TRUE(is_valid_ui_bind("[::1]"));
    EXPECT_TRUE(is_valid_ui_bind("localhost"));
    EXPECT_TRUE(is_valid_ui_bind("LOCALHOST"));
    EXPECT_FALSE(is_valid_ui_bind(""));
    EXPECT_FALSE(is_valid_ui_bind("not-an-ip"));
    EXPECT_FALSE(is_valid_ui_bind("127.0.0.1 "));

    JumpUpConfig cfg{};
    cfg.ui.bind = "localhost";
    EXPECT_TRUE(validate_config(cfg).has_value());

    cfg.ui.bind = "[::1]";
    EXPECT_TRUE(validate_config(cfg).has_value());

    cfg.ui.bind = "invalid.hostname.example";
    auto res = validate_config(cfg);
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error().err_no, EINVAL);

    cfg = JumpUpConfig{};
    cfg.general.disk_warn_free_bytes =
        static_cast<uint64_t>(std::numeric_limits<int64_t>::max()) + 1ULL;
    res = validate_config(cfg);
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error().err_no, ERANGE);

    cfg = JumpUpConfig{};
    cfg.interfaces["wan0"].metered_limit_bytes =
        static_cast<uint64_t>(std::numeric_limits<int64_t>::max()) + 1ULL;
    res = validate_config(cfg);
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error().err_no, ERANGE);
}

}  // namespace
