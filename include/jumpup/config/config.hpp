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

struct DownloadPathEnv {
    std::optional<std::string> home{};
    std::optional<std::string> xdg_config_home{};
    std::optional<std::string> xdg_download_dir{};
    std::optional<std::string> user_profile{};
};

// Resolves the user's default Downloads directory:
// POSIX:
//   1. $XDG_DOWNLOAD_DIR (if non-empty and absolute)
//   2. XDG_DOWNLOAD_DIR="..." from $XDG_CONFIG_HOME/user-dirs.dirs or
//      $HOME/.config/user-dirs.dirs (expanding leading $HOME or ${HOME})
//   3. $HOME/Downloads
//   4. Fallback "./downloads" only if HOME is unset/empty
// Windows:
//   1. %USERPROFILE%\Downloads (or %HOME%\Downloads)
//   2. Fallback "./downloads" if unset
[[nodiscard]] std::filesystem::path resolve_default_download_dir();
[[nodiscard]] std::filesystem::path resolve_default_download_dir(
    const DownloadPathEnv& env);

[[nodiscard]] std::string default_save_dir();

// Expands leading "~" / "~/" and validates that the path is syntactically
// valid, not a non-directory file, and writable (or has a writable existing
// ancestor; creates directory if create_if_missing == true).
// Returns the normalized path on success, or an Error (EINVAL / ENOTDIR /
// EACCES / EROFS).
[[nodiscard]] common::Result<std::filesystem::path> validate_download_dir_path(
    std::string_view raw_path,
    bool create_if_missing = false);
[[nodiscard]] common::Result<std::filesystem::path> validate_download_dir_path(
    std::string_view raw_path,
    const DownloadPathEnv& env,
    bool create_if_missing = false);

struct GeneralConfig {
    std::string save_dir = default_save_dir();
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
    bool enable_upnp = false;
    bool enable_natpmp = false;
    bool onboarding_completed = false;
    bool enable_notifications = true;
    uint64_t disk_warn_free_bytes = 1073741824ULL;
    bool pause_on_disk_full = true;

    bool operator==(const GeneralConfig&) const = default;
};

struct UiConfig {
    std::string bind = "127.0.0.1";
    uint16_t port = 8080;
    bool auth_enabled = false;
    std::string auth_token{};
    std::string auth_username = "jumpup";
    std::string auth_password_hash{};
    bool enable_tray = true;
    std::vector<std::string> allowed_origins{};

    bool operator==(const UiConfig&) const = default;
};

[[nodiscard]] bool is_loopback_bind(std::string_view bind_addr) noexcept;
[[nodiscard]] bool is_valid_ui_bind(std::string_view bind_addr) noexcept;
[[nodiscard]] bool is_ui_auth_required(const UiConfig& ui) noexcept;

struct HealthConfig {
    std::vector<std::string> probe_targets = {"1.1.1.1:443", "8.8.8.8:443", "9.9.9.9:443"};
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

// Returns the user-writable default config path (e.g., $XDG_CONFIG_HOME/jumpup/config.toml
// or $HOME/.config/jumpup/config.toml on POSIX; %APPDATA%\jumpup\config.toml on Windows),
// or std::nullopt if no user environment directory is available.
[[nodiscard]] std::optional<std::filesystem::path> resolve_user_config_path();
[[nodiscard]] std::optional<std::filesystem::path> resolve_user_config_path(
    const ConfigPathEnv& env);

// Checks whether `dir` exists as a directory and permits creating/writing files
// (accounting for Windows shell folders with FILE_ATTRIBUTE_READONLY).
[[nodiscard]] bool is_directory_writable(
    const std::filesystem::path& dir) noexcept;

// Checks whether `path` can be atomically written/replaced (i.e. target file if existing
// is writable AND its parent directory—or nearest existing ancestor if creating—is
// writable/searchable). On POSIX uses ::access(..., W_OK | X_OK).
[[nodiscard]] bool is_config_path_writable(const std::filesystem::path& path);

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
