#pragma once

#include "jumpup/common/types.hpp"
#include "jumpup/config/config_manager.hpp"
#include "jumpup/diag/alerts.hpp"
#include "jumpup/diag/logger.hpp"
#include "jumpup/stats/stats.hpp"
#include "jumpup/stats/telemetry_stream.hpp"

#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace jumpup::ui {

struct UiTorrentAddResult {
    std::string id{};
    std::string infohash{};
    std::string name{};
    std::string save_dir{};
    bool already_existed = false;

    bool operator==(const UiTorrentAddResult&) const = default;
};

class ITorrentControl {
public:
    virtual ~ITorrentControl() = default;

    [[nodiscard]] virtual common::Result<UiTorrentAddResult> add_torrent_base64(
        std::string_view base64_torrent,
        std::string_view save_dir = {}) = 0;

    [[nodiscard]] virtual common::Result<UiTorrentAddResult> add_magnet(
        std::string_view magnet_uri,
        std::string_view save_dir = {}) = 0;

    [[nodiscard]] virtual common::Result<void> pause_torrent(
        std::string_view id_or_infohash) = 0;

    [[nodiscard]] virtual common::Result<void> resume_torrent(
        std::string_view id_or_infohash) = 0;

    [[nodiscard]] virtual common::Result<void> remove_torrent(
        std::string_view id_or_infohash,
        bool delete_files = false) = 0;

    [[nodiscard]] virtual common::Result<void> set_file_priority(
        std::string_view id_or_infohash,
        int32_t file_index,
        int32_t priority) {
        (void)id_or_infohash;
        (void)file_index;
        (void)priority;
        return common::Result<void>::err(
            ENOTSUP, "file priority control not supported");
    }
};

struct DiskStatusSnapshot {
    std::string path{};
    uint64_t available_bytes = 0;
    uint64_t total_bytes = 0;
    uint64_t warn_threshold_bytes = 0;
    std::string status = "ok";  // "ok" | "low" | "full" | "unknown"
    std::string error{};

    bool operator==(const DiskStatusSnapshot&) const = default;
};

struct UiDependencies {
    std::shared_ptr<config::ConfigManager> config_mgr{};
    stats::StatsAggregator* stats = nullptr;
    stats::TelemetryStream* telemetry_stream = nullptr;
    ITorrentControl* torrent_ctrl = nullptr;
    diag::Logger* logger = nullptr;
    diag::AlertRingBuffer* alerts = nullptr;
    std::function<void()> on_policy_changed{};
    std::function<void(const config::MptcpConfig&)> on_mptcp_changed{};
    std::function<DiskStatusSnapshot()> get_disk_status{};
    std::function<void()> on_shutdown_requested{};
};

struct UiServerOptions {
    std::string bind = "127.0.0.1";
    uint16_t port = 8080;  // 0 permitted in programmatic tests -> ephemeral port
    std::chrono::milliseconds ws_push_interval{1000};
    std::chrono::milliseconds request_timeout{5000};
    std::size_t max_header_bytes = 16384;
    std::size_t max_body_bytes = 16u * 1024u * 1024u;
    std::size_t max_ws_clients = 64;
    std::size_t worker_threads = 4;
    bool auth_enabled = false;
    std::string auth_token{};
    std::string auth_username = "jumpup";
    std::string auth_password_hash{};
    std::string local_ipc_token{};       // Accepted ONLY from loopback TCP peer via X-JumpUp-Local-Token
    std::vector<std::string> allowed_origins{};
};

class UiServer {
public:
    explicit UiServer(UiDependencies deps, UiServerOptions options = {});
    ~UiServer();

    UiServer(const UiServer&) = delete;
    UiServer& operator=(const UiServer&) = delete;
    UiServer(UiServer&&) = delete;
    UiServer& operator=(UiServer&&) = delete;

    [[nodiscard]] common::Result<void> start();
    void stop();

    [[nodiscard]] bool is_running() const noexcept;
    [[nodiscard]] uint16_t actual_port() const noexcept;
    [[nodiscard]] std::string base_url() const;
    [[nodiscard]] std::size_t active_ws_clients() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace jumpup::ui
