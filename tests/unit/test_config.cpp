#include "jumpup/config/config.hpp"
#include "jumpup/config/config_manager.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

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

}  // namespace
