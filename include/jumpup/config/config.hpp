#pragma once

#include "jumpup/common/types.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace jumpup::config {

struct GeneralConfig {
    std::string save_dir = "./downloads";
    std::string log_level = "info";
    std::string log_dir{};
    uint16_t listen_port = 6881;
    bool enable_tcp = true;
    bool enable_utp = true;
    bool enable_dht = true;
    std::vector<std::string> dht_bootstrap_nodes{};
    bool strict_unmarked = false;
    bool block_dns_leaks = true;
    int64_t max_download_rate_bps = 0;
    int64_t max_upload_rate_bps = 0;
    int32_t max_connections = 200;
    int32_t max_connections_per_torrent = 50;
    bool enable_pex = true;
    bool enable_lsd = false;

    bool operator==(const GeneralConfig&) const = default;
};

struct UiConfig {
    std::string bind = "127.0.0.1";
    uint16_t port = 8080;

    bool operator==(const UiConfig&) const = default;
};

struct HealthConfig {
    std::vector<std::string> probe_targets = {"1.1.1.1:80", "9.9.9.9:80"};
    uint32_t probe_interval_ms = 2000;
    uint32_t probe_timeout_ms = 1500;
    uint32_t degraded_rtt_ms = 100;
    double degraded_loss = 0.15;
    uint32_t down_failures = 3;
    uint32_t recovery_successes = 2;

    bool operator==(const HealthConfig&) const = default;
};

struct SchedulerConfig {
    uint32_t tick_interval_ms = 2000;
    uint32_t warmup_duration_sec = 10;
    double ewma_alpha = 0.3;
    double initial_capacity_mbps = 10.0;

    bool operator==(const SchedulerConfig&) const = default;
};

struct InterfacePolicyConfig {
    bool enabled = true;
    bool is_metered = false;
    uint64_t metered_limit_bytes = 0;
    double cost_weight = 1.0;
    uint32_t max_peers = 64;
    uint32_t target_peers = 16;
    bool outbound_only = false;
    std::optional<uint32_t> fwmark{};
    std::optional<common::RouteTableId> table_id{};

    [[nodiscard]] uint64_t metered_cap_mb() const noexcept {
        return metered_limit_bytes / (1024ULL * 1024ULL);
    }

    bool operator==(const InterfacePolicyConfig&) const = default;
};

struct MptcpConfig {
    bool enabled = false;
    std::string vps_host{};
    uint16_t vps_port = 0;
    std::string path_manager = "kernel";
    uint32_t fwmark = 0x2000u;

    bool operator==(const MptcpConfig&) const = default;
};

struct JumpUpConfig {
    GeneralConfig general{};
    UiConfig ui{};
    HealthConfig health{};
    SchedulerConfig scheduler{};
    std::map<std::string, InterfacePolicyConfig> interfaces{};
    MptcpConfig mptcp{};

    bool operator==(const JumpUpConfig&) const = default;
};

struct ConfigPathEnv {
    std::optional<std::string> home{};
    std::optional<std::string> xdg_config_home{};
    std::optional<std::string> app_data{};
    std::optional<std::string> program_data{};
};

// Returns default config file candidates in priority order:
// [user_path, system_path].
[[nodiscard]] std::vector<std::filesystem::path> resolve_default_config_paths();
[[nodiscard]] std::vector<std::filesystem::path> resolve_default_config_paths(
    const ConfigPathEnv& env);

[[nodiscard]] std::optional<std::filesystem::path> find_existing_config_path();
[[nodiscard]] std::optional<std::filesystem::path> find_existing_config_path(
    const ConfigPathEnv& env);

[[nodiscard]] common::Result<void> validate_interface_policy(
    std::string_view ifname,
    const InterfacePolicyConfig& policy);

[[nodiscard]] common::Result<void> validate_config(const JumpUpConfig& cfg);

[[nodiscard]] common::Result<JumpUpConfig> parse_toml(
    std::string_view toml_text,
    std::vector<std::string>* warnings = nullptr);

[[nodiscard]] common::Result<JumpUpConfig> load_config(
    const std::filesystem::path& path,
    std::vector<std::string>* warnings = nullptr);

[[nodiscard]] common::Result<std::string> serialize_toml(
    const JumpUpConfig& cfg);

[[nodiscard]] common::Result<void> save_config(
    const std::filesystem::path& path,
    const JumpUpConfig& cfg);

}  // namespace jumpup::config
