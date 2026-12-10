#include "jumpup/bw_meter/bw_meter.hpp"
#include "jumpup/common/types.hpp"
#include "jumpup/config/config.hpp"
#include "jumpup/config/config_manager.hpp"
#include "jumpup/diag/alerts.hpp"
#include "jumpup/diag/diagnostics.hpp"
#include "jumpup/health_mon/health_mon.hpp"
#include "jumpup/net_discover/net_discover.hpp"
#include "jumpup/peer_sched/peer_sched.hpp"
#include "jumpup/piece_sched/piece_sched.hpp"
#include "jumpup/platform/interfaces.hpp"
#include "jumpup/platform/platform.hpp"
#include "jumpup/platform/types.hpp"
#include "jumpup/recovery_mgr/recovery_mgr.hpp"
#include "jumpup/stats/stats.hpp"
#include "jumpup/ui/ui_server.hpp"
#include "jumpup/verifier/verifier.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <poll.h>
#include <unistd.h>
#endif

namespace {

using namespace jumpup;
using namespace jumpup::ui;
using namespace jumpup::stats;

std::atomic<bool> g_stop_requested{false};

void handle_signal(int) noexcept {
    g_stop_requested.store(true, std::memory_order_release);
}

class HarnessNetDiscovery final : public platform::INetDiscovery {
public:
    common::Result<std::vector<platform::PlatformInterfaceInfo>>
    enumerate_interfaces() override {
        std::lock_guard<std::mutex> lock(mutex_);
        return common::Result<std::vector<platform::PlatformInterfaceInfo>>::ok(
            interfaces_);
    }

    common::Result<void> start_watch(WatchCallback) override {
        return common::Result<void>::ok();
    }

    void stop_watch() override {}

    void set_interfaces(std::vector<platform::PlatformInterfaceInfo> next) {
        std::lock_guard<std::mutex> lock(mutex_);
        interfaces_ = std::move(next);
    }

private:
    std::mutex mutex_{};
    std::vector<platform::PlatformInterfaceInfo> interfaces_{};
};

class HarnessHealthMonitor final : public health_mon::IHealthMonitor {
public:
    common::Result<void> start() override { return common::Result<void>::ok(); }
    void stop() override {}
    void on_interfaces_updated(
        const std::vector<platform::PlatformInterfaceInfo>&) override {}
    common::Result<void> probe_once() override {
        return common::Result<void>::ok();
    }

    std::vector<health_mon::InterfaceHealth> snapshot() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return healths_;
    }

    std::optional<health_mon::InterfaceHealth> interface_health(
        std::string_view key) const override {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& h : healths_) {
            if (h.ifname == key || h.native_id == key) {
                return h;
            }
        }
        return std::nullopt;
    }

    SubscriptionId subscribe(health_mon::HealthTransitionCallback) override {
        return 1;
    }
    SubscriptionId subscribe_detailed(health_mon::DetailedHealthCallback) override {
        return 1;
    }
    void unsubscribe(SubscriptionId) override {}

    void set_healths(std::vector<health_mon::InterfaceHealth> next) {
        std::lock_guard<std::mutex> lock(mutex_);
        healths_ = std::move(next);
    }

private:
    mutable std::mutex mutex_{};
    std::vector<health_mon::InterfaceHealth> healths_{};
};

class HarnessBwMeter final : public bw_meter::IBwMeter {
public:
    common::Result<void> start() override { return common::Result<void>::ok(); }
    void stop() override {}

    common::Result<std::vector<bw_meter::InterfaceBandwidth>>
    sample_once() override {
        return common::Result<std::vector<bw_meter::InterfaceBandwidth>>::ok(
            snapshot());
    }

    std::vector<bw_meter::InterfaceBandwidth> snapshot() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return bws_;
    }

    std::optional<bw_meter::InterfaceBandwidth> interface_snapshot(
        std::string_view key) const override {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& b : bws_) {
            if (b.ifname == key || b.native_id == key) {
                return b;
            }
        }
        return std::nullopt;
    }

    void record_torrent_bytes(std::string_view, uint64_t, uint64_t) override {}
    void on_interfaces_updated(
        const std::vector<platform::PlatformInterfaceInfo>&) override {}
    void reset_metered_usage(std::string_view) override {}

    void set_bws(std::vector<bw_meter::InterfaceBandwidth> next) {
        std::lock_guard<std::mutex> lock(mutex_);
        bws_ = std::move(next);
    }

private:
    mutable std::mutex mutex_{};
    std::vector<bw_meter::InterfaceBandwidth> bws_{};
};

class HarnessTorrentState final : public IEngineStatsProvider,
                                  public ITorrentControl {
public:
    void seed(std::vector<TorrentDetailsSnapshot> items) {
        std::lock_guard<std::mutex> lock(mutex_);
        torrents_ = std::move(items);
    }

    void tick_rates(uint64_t step) {
        std::lock_guard<std::mutex> lock(mutex_);
        const double wave = (step % 4u == 0u)   ? 1.04
                          : (step % 4u == 1u) ? 0.97
                          : (step % 4u == 2u) ? 1.07
                                              : 0.94;
        for (auto& item : torrents_) {
            if (item.summary.paused || item.summary.state == "paused" ||
                item.summary.state == "checking_files") {
                continue;
            }
            if (item.summary.state == "downloading") {
                item.summary.dl_rate =
                    std::max(120000.0, item.summary.dl_rate * wave);
                item.summary.ul_rate =
                    std::max(45000.0, item.summary.ul_rate * wave);
                const uint64_t gain = static_cast<uint64_t>(item.summary.dl_rate * 0.25);
                if (item.summary.verified_bytes + gain < item.summary.total_bytes) {
                    item.summary.verified_bytes += gain;
                    item.summary.progress =
                        static_cast<double>(item.summary.verified_bytes) /
                        static_cast<double>(std::max<uint64_t>(1u, item.summary.total_bytes));
                }
            } else if (item.summary.state == "seeding") {
                item.summary.ul_rate =
                    std::max(80000.0, item.summary.ul_rate * wave);
            }
        }
    }

    std::vector<TorrentTelemetrySnapshot> torrents_snapshot() const override {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<TorrentTelemetrySnapshot> out;
        out.reserve(torrents_.size());
        for (const auto& d : torrents_) {
            out.push_back(d.summary);
        }
        return out;
    }

    std::string libtorrent_version() const override { return "2.1.3.0"; }

    std::vector<diag::SocketDiagEntry> active_peer_sockets() const override {
        std::vector<diag::SocketDiagEntry> sockets;
        sockets.push_back(diag::SocketDiagEntry{
            "tcp", "ESTAB", "192.168.1.42:49210", "198.51.100.24:6881",
            0x1002u, 1000u, 81201u, "jumpup"});
        sockets.push_back(diag::SocketDiagEntry{
            "utp", "ESTAB", "10.172.20.77:51881", "203.0.113.45:51413",
            0x1004u, 1000u, 81202u, "jumpup"});
        sockets.push_back(diag::SocketDiagEntry{
            "tcp", "ESTAB", "192.168.1.88:44102", "192.0.2.99:6889",
            0x1003u, 1000u, 81203u, "jumpup"});
        return sockets;
    }

    std::optional<TorrentDetailsSnapshot> torrent_details(
        std::string_view id_or_infohash) const override {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& d : torrents_) {
            if (d.summary.id == id_or_infohash ||
                d.summary.infohash == id_or_infohash) {
                return d;
            }
        }
        return std::nullopt;
    }

    common::Result<UiTorrentAddResult> add_torrent_base64(
        std::string_view base64_torrent,
        std::string_view save_dir) override {
        if (base64_torrent == "invalid" || base64_torrent.empty()) {
            return common::Result<UiTorrentAddResult>::err(
                EINVAL, "invalid base64 torrent");
        }
        std::lock_guard<std::mutex> lock(mutex_);
        const uint64_t seq = next_add_seq_++;
        const std::string id = "b64_" + std::to_string(seq);
        const std::string dir =
            save_dir.empty() ? "/downloads" : std::string(save_dir);
        TorrentDetailsSnapshot det = make_added_torrent(
            id, "uploaded-distro-" + std::to_string(seq) + ".iso", dir);
        torrents_.push_back(det);

        UiTorrentAddResult r{};
        r.id = det.summary.id;
        r.infohash = det.summary.infohash;
        r.name = det.summary.name;
        r.save_dir = det.summary.save_dir;
        r.already_existed = false;
        return common::Result<UiTorrentAddResult>::ok(std::move(r));
    }

    common::Result<UiTorrentAddResult> add_magnet(
        std::string_view magnet_uri,
        std::string_view save_dir) override {
        if (magnet_uri.rfind("magnet:?", 0) != 0) {
            return common::Result<UiTorrentAddResult>::err(
                EINVAL, "invalid magnet URI");
        }
        std::lock_guard<std::mutex> lock(mutex_);
        const uint64_t seq = next_add_seq_++;
        std::string infohash = extract_btih(magnet_uri);
        if (infohash.empty()) {
            infohash = "mag_" + std::to_string(seq);
        }
        for (const auto& existing : torrents_) {
            if (existing.summary.id == infohash ||
                existing.summary.infohash == infohash) {
                UiTorrentAddResult dup{};
                dup.id = existing.summary.id;
                dup.infohash = existing.summary.infohash;
                dup.name = existing.summary.name;
                dup.save_dir = existing.summary.save_dir;
                dup.already_existed = true;
                return common::Result<UiTorrentAddResult>::ok(std::move(dup));
            }
        }
        std::string name = extract_dn(magnet_uri);
        if (name.empty()) {
            name = "magnet-torrent-" + std::to_string(seq) + ".iso";
        }
        const std::string dir =
            save_dir.empty() ? "/downloads" : std::string(save_dir);
        TorrentDetailsSnapshot det = make_added_torrent(infohash, name, dir);
        torrents_.push_back(det);

        UiTorrentAddResult r{};
        r.id = det.summary.id;
        r.infohash = det.summary.infohash;
        r.name = det.summary.name;
        r.save_dir = det.summary.save_dir;
        r.already_existed = false;
        return common::Result<UiTorrentAddResult>::ok(std::move(r));
    }

    common::Result<void> pause_torrent(std::string_view id_or_infohash) override {
        std::lock_guard<std::mutex> lock(mutex_);
        auto* det = find_locked(id_or_infohash);
        if (det == nullptr) {
            return common::Result<void>::err(ENOENT, "torrent not found");
        }
        det->summary.paused = true;
        det->summary.state = "paused";
        det->summary.dl_rate = 0.0;
        det->summary.ul_rate = 0.0;
        det->summary.active_peers = 0;
        det->summary.peers_by_wan.clear();
        det->summary.eta_sec = -1;
        return common::Result<void>::ok();
    }

    common::Result<void> resume_torrent(std::string_view id_or_infohash) override {
        std::lock_guard<std::mutex> lock(mutex_);
        auto* det = find_locked(id_or_infohash);
        if (det == nullptr) {
            return common::Result<void>::err(ENOENT, "torrent not found");
        }
        det->summary.paused = false;
        if (det->summary.progress >= 0.9999) {
            det->summary.state = "seeding";
            det->summary.dl_rate = 0.0;
            det->summary.ul_rate = 640000.0;
            det->summary.peers_by_wan = {{"enp3s0", 4}, {"enp0s20f0u2", 2}};
            det->summary.active_peers = 6;
        } else {
            det->summary.state = "downloading";
            det->summary.dl_rate = 4800000.0;
            det->summary.ul_rate = 320000.0;
            det->summary.peers_by_wan = {
                {"enp3s0", 6}, {"enp0s20f0u2", 3}, {"wlan0", 2}};
            det->summary.active_peers = 11;
            det->summary.eta_sec = 180;
        }
        return common::Result<void>::ok();
    }

    common::Result<void> remove_torrent(std::string_view id_or_infohash,
                                        bool) override {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto it = torrents_.begin(); it != torrents_.end(); ++it) {
            if (it->summary.id == id_or_infohash ||
                it->summary.infohash == id_or_infohash) {
                torrents_.erase(it);
                return common::Result<void>::ok();
            }
        }
        return common::Result<void>::err(ENOENT, "torrent not found");
    }

    common::Result<void> set_file_priority(std::string_view id_or_infohash,
                                           int32_t file_index,
                                           int32_t priority) override {
        std::lock_guard<std::mutex> lock(mutex_);
        auto* det = find_locked(id_or_infohash);
        if (det == nullptr) {
            return common::Result<void>::err(ENOENT, "torrent not found");
        }
        if (file_index < 0 || priority < 0 || priority > 7) {
            return common::Result<void>::err(EINVAL, "invalid file priority");
        }
        for (auto& f : det->files) {
            if (f.index == file_index) {
                f.priority = priority;
                return common::Result<void>::ok();
            }
        }
        return common::Result<void>::err(ENOENT, "file index not found");
    }

private:
    TorrentDetailsSnapshot* find_locked(std::string_view id_or_infohash) {
        for (auto& d : torrents_) {
            if (d.summary.id == id_or_infohash ||
                d.summary.infohash == id_or_infohash) {
                return &d;
            }
        }
        return nullptr;
    }

    static std::string extract_btih(std::string_view uri) {
        const std::string_view needle = "xt=urn:btih:";
        const std::size_t pos = uri.find(needle);
        if (pos == std::string_view::npos) {
            return {};
        }
        const std::size_t start = pos + needle.size();
        const std::size_t end = uri.find('&', start);
        return std::string(
            uri.substr(start, end == std::string_view::npos ? end : end - start));
    }

    static std::string extract_dn(std::string_view uri) {
        const std::string_view needle = "dn=";
        const std::size_t pos = uri.find(needle);
        if (pos == std::string_view::npos) {
            return {};
        }
        const std::size_t start = pos + needle.size();
        const std::size_t end = uri.find('&', start);
        return std::string(
            uri.substr(start, end == std::string_view::npos ? end : end - start));
    }

    static TorrentDetailsSnapshot make_added_torrent(const std::string& id,
                                                     const std::string& name,
                                                     const std::string& dir) {
        TorrentDetailsSnapshot det{};
        det.summary.id = id;
        det.summary.infohash = id;
        det.summary.name = name;
        det.summary.state = "downloading";
        det.summary.save_dir = dir;
        det.summary.progress = 0.05;
        det.summary.total_bytes = 1048576000ULL;
        det.summary.verified_bytes = 52428800ULL;
        det.summary.dl_rate = 3200000.0;
        det.summary.ul_rate = 210000.0;
        det.summary.active_peers = 8;
        det.summary.peers_by_wan = {{"enp3s0", 5}, {"enp0s20f0u2", 3}};
        det.summary.eta_sec = 311;
        det.summary.paused = false;
        det.trackers.push_back(TorrentTrackerSnapshot{
            "https://tracker.jumpup.invalid/announce", 0, "working", 18, 90, "ok"});
        det.peers.push_back(TorrentPeerSnapshot{
            "198.51.100.77:6881", "192.168.1.42:49215", "enp3s0",
            "libtorrent 2.1", "tcp", "I D", 2100000.0, 140000.0, 0.88});
        det.peers.push_back(TorrentPeerSnapshot{
            "203.0.113.88:51413", "10.172.20.77:51889", "enp0s20f0u2",
            "qBittorrent 5.0", "utp", "I D", 1100000.0, 70000.0, 0.65});
        det.files.push_back(TorrentFileSnapshot{0, name, 1048000000ULL, 0.05, 1});
        det.files.push_back(
            TorrentFileSnapshot{1, name + ".sha256", 576000ULL, 1.0, 4});
        return det;
    }

    mutable std::mutex mutex_{};
    std::vector<TorrentDetailsSnapshot> torrents_{};
    uint64_t next_add_seq_ = 1;
};

class HarnessRouteController final : public platform::IRouteController {
public:
    common::Result<platform::WanRouteStatus> apply_wan_route(
        const platform::WanRouteSpec&,
        std::vector<std::string>*) override {
        return common::Result<platform::WanRouteStatus>::ok({});
    }
    common::Result<void> remove_wan_route(std::string_view, uint32_t) override {
        return common::Result<void>::ok();
    }
    common::Result<void> teardown() override {
        return common::Result<void>::ok();
    }
    common::Result<std::vector<platform::WanRouteStatus>> status() override {
        std::lock_guard<std::mutex> lock(mutex_);
        return common::Result<std::vector<platform::WanRouteStatus>>::ok(
            statuses_);
    }

    void set_statuses(std::vector<platform::WanRouteStatus> next) {
        std::lock_guard<std::mutex> lock(mutex_);
        statuses_ = std::move(next);
    }

private:
    std::mutex mutex_{};
    std::vector<platform::WanRouteStatus> statuses_{};
};

class HarnessAntiLeakController final : public platform::IAntiLeakController {
public:
    common::Result<platform::AntileakStatus> sync_antileak(
        const platform::AntileakPolicy&) override {
        return status();
    }
    common::Result<void> disable_interface(std::string_view) override {
        return common::Result<void>::ok();
    }
    common::Result<void> teardown() override {
        return common::Result<void>::ok();
    }
    common::Result<platform::AntileakStatus> status() override {
        platform::AntileakStatus st{};
        st.active = true;
        st.enforced = true;
        st.backend_name = "nftables-mock";
        st.detail = "table inet jumpup_antileak active (harness mock)";
        return common::Result<platform::AntileakStatus>::ok(std::move(st));
    }
};

class HarnessCommandRunner final : public diag::ICommandRunner {
public:
    common::Result<diag::CommandOutput> run(
        const std::vector<std::string>& args,
        std::chrono::milliseconds) override {
        if (args.empty()) {
            return common::Result<diag::CommandOutput>::ok({});
        }
        const std::string& bin = args[0];
        if (bin == "ip" && args.size() >= 2 && args[1] == "rule") {
            return common::Result<diag::CommandOutput>::ok(diag::CommandOutput{
                0,
                "32761:\tfrom all fwmark 0x1002 lookup 202\n"
                "32762:\tfrom all fwmark 0x1003 lookup 203\n"
                "32763:\tfrom all fwmark 0x1004 lookup 204\n",
                ""});
        }
        if (bin == "ip" && args.size() >= 2 && args[1] == "route") {
            return common::Result<diag::CommandOutput>::ok(diag::CommandOutput{
                0,
                "default via 192.168.1.1 dev enp3s0 table 202 proto static\n"
                "default via 192.168.1.1 dev wlan0 table 203 proto static\n"
                "default via 10.172.20.1 dev enp0s20f0u2 table 204 proto static\n",
                ""});
        }
        return common::Result<diag::CommandOutput>::ok({});
    }
};

class HarnessMptcpProvider final : public IMptcpStatusProvider {
public:
    explicit HarnessMptcpProvider(std::shared_ptr<config::ConfigManager> cfg_mgr)
        : cfg_mgr_(std::move(cfg_mgr)) {}

    MptcpStatusSnapshot mptcp_status() const override {
        const auto cfg = cfg_mgr_->snapshot();
        MptcpStatusSnapshot st{};
        st.supported = true;
        st.enabled = cfg.mptcp.enabled;
        st.tunnel_active = cfg.mptcp.enabled && !cfg.mptcp.vps_host.empty();
        st.vps_host = cfg.mptcp.vps_host;
        st.vps_port = cfg.mptcp.vps_port;
        st.path_manager = cfg.mptcp.path_manager;
        st.fwmark = cfg.mptcp.fwmark;
        return st;
    }

private:
    std::shared_ptr<config::ConfigManager> cfg_mgr_;
};

class HarnessRecoveryEngineControl final : public recovery_mgr::EngineControl {
public:
    void disconnect_peers_on_wan(std::string_view,
                                 const std::vector<std::string>&) override {}
    void sync_wan_network_policy() override {}
    void reannounce_healthy_wans() override {}
    void set_all_wans_down_pause(bool) override {}
};

struct HarnessOptions {
    bool onboarding_completed = false;
    bool zero_wans = false;
    std::string disk_status = "ok";
    std::string auth_token{};
};

struct HarnessFixture {
    std::filesystem::path temp_save_dir{};
    std::shared_ptr<config::ConfigManager> cfg_mgr;
    diag::AlertRingBuffer alerts{128};
    std::unique_ptr<net_discover::NetDiscover> discover;
    HarnessHealthMonitor health;
    HarnessBwMeter bw;
    std::unique_ptr<peer_sched::PeerScheduler> peer_sched;
    std::unique_ptr<piece_sched::PieceScheduler> piece_sched;
    HarnessRecoveryEngineControl recovery_engine_ctrl;
    std::unique_ptr<recovery_mgr::RecoveryManager> recovery_mgr;
    std::unique_ptr<verifier::Verifier> verifier;
    HarnessTorrentState engine;
    HarnessRouteController route_ctrl;
    HarnessAntiLeakController antileak_ctrl;
    std::shared_ptr<HarnessCommandRunner> runner{
        std::make_shared<HarnessCommandRunner>()};
    std::unique_ptr<diag::DiagnosticCollector> collector;
    std::unique_ptr<HarnessMptcpProvider> mptcp_provider;
    std::unique_ptr<StatsAggregator> stats;
    std::vector<bw_meter::InterfaceBandwidth> base_bws{};
    std::vector<health_mon::InterfaceHealth> base_healths{};

    ~HarnessFixture() {
        if (!temp_save_dir.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(temp_save_dir, ec);
        }
    }

    explicit HarnessFixture(const HarnessOptions& h_opts = {}) {
        {
            std::error_code ec;
            const auto ts = std::chrono::steady_clock::now().time_since_epoch().count();
            temp_save_dir = std::filesystem::temp_directory_path(ec) /
                            ("jumpup_ui_harness_" + std::to_string(ts));
            std::filesystem::create_directories(temp_save_dir, ec);
        }
        config::JumpUpConfig cfg{};
        cfg.general.save_dir = temp_save_dir.string();
        cfg.general.listen_port = 6881;
        cfg.general.max_connections = 250;
        cfg.general.max_connections_per_torrent = 50;
        cfg.general.max_download_rate_bps = 0;
        cfg.general.max_upload_rate_bps = 0;
        cfg.general.onboarding_completed = h_opts.onboarding_completed;

        cfg.mptcp.enabled = false;
        cfg.mptcp.vps_host = "203.0.113.10";
        cfg.mptcp.vps_port = 19045;
        cfg.mptcp.path_manager = "kernel";
        cfg.mptcp.fwmark = 0x2000u;

        if (!h_opts.zero_wans) {
            cfg.interfaces["enp3s0"].enabled = true;
            cfg.interfaces["enp3s0"].cost_weight = 1.0;
            cfg.interfaces["enp3s0"].max_peers = 64;
            cfg.interfaces["enp3s0"].target_peers = 24;
            cfg.interfaces["enp3s0"].fwmark = 0x1002u;
            cfg.interfaces["enp3s0"].table_id = 202u;

            cfg.interfaces["wlan0"].enabled = true;
            cfg.interfaces["wlan0"].cost_weight = 1.5;
            cfg.interfaces["wlan0"].max_peers = 32;
            cfg.interfaces["wlan0"].target_peers = 12;
            cfg.interfaces["wlan0"].fwmark = 0x1003u;
            cfg.interfaces["wlan0"].table_id = 203u;

            cfg.interfaces["enp0s20f0u2"].enabled = true;
            cfg.interfaces["enp0s20f0u2"].is_metered = true;
            cfg.interfaces["enp0s20f0u2"].metered_limit_bytes = 10240ULL * 1024ULL * 1024ULL;
            cfg.interfaces["enp0s20f0u2"].cost_weight = 2.0;
            cfg.interfaces["enp0s20f0u2"].max_peers = 40;
            cfg.interfaces["enp0s20f0u2"].target_peers = 16;
            cfg.interfaces["enp0s20f0u2"].outbound_only = true;
            cfg.interfaces["enp0s20f0u2"].fwmark = 0x1004u;
            cfg.interfaces["enp0s20f0u2"].table_id = 204u;

            cfg.interfaces["wwan0"].enabled = false;
            cfg.interfaces["wwan0"].is_metered = true;
            cfg.interfaces["wwan0"].metered_limit_bytes = 2048ULL * 1024ULL * 1024ULL;
            cfg.interfaces["wwan0"].cost_weight = 4.0;
            cfg.interfaces["wwan0"].max_peers = 20;
            cfg.interfaces["wwan0"].target_peers = 8;
            cfg.interfaces["wwan0"].outbound_only = true;
            cfg.interfaces["wwan0"].fwmark = 0x1005u;
            cfg.interfaces["wwan0"].table_id = 205u;
        }

        auto cfg_res = config::ConfigManager::create_validated(cfg);
        cfg_mgr = std::move(cfg_res.value());

        auto nd = std::make_unique<HarnessNetDiscovery>();
        if (!h_opts.zero_wans) {
            platform::PlatformInterfaceInfo enp3s0{};
            enp3s0.name = "enp3s0";
            enp3s0.native_id = "enp3s0";
            enp3s0.ifindex = 2;
            enp3s0.type = platform::PlatformInterfaceType::Ethernet;
            enp3s0.admin_up = true;
            enp3s0.carrier_up = true;
            enp3s0.mtu = 1500;
            enp3s0.mac_addr = "74:d4:dd:d3:44:9e";
            enp3s0.ipv4_addrs.push_back({"192.168.1.42", 24});
            enp3s0.ipv6_addrs.push_back({"fd00::42", 64});
            enp3s0.gateway_v4 = "192.168.1.1";
            enp3s0.gateway_v6 = "fe80::1";

            platform::PlatformInterfaceInfo wlan0{};
            wlan0.name = "wlan0";
            wlan0.native_id = "wlan0";
            wlan0.ifindex = 3;
            wlan0.type = platform::PlatformInterfaceType::Wifi;
            wlan0.admin_up = true;
            wlan0.carrier_up = true;
            wlan0.mtu = 1500;
            wlan0.mac_addr = "14:b5:cd:eb:fb:ad";
            wlan0.ipv4_addrs.push_back({"192.168.1.88", 24});
            wlan0.gateway_v4 = "192.168.1.1";

            platform::PlatformInterfaceInfo tether{};
            tether.name = "enp0s20f0u2";
            tether.native_id = "enp0s20f0u2";
            tether.ifindex = 4;
            tether.type = platform::PlatformInterfaceType::UsbTether;
            tether.admin_up = true;
            tether.carrier_up = true;
            tether.mtu = 1500;
            tether.mac_addr = "d6:a2:30:c5:93:4d";
            tether.ipv4_addrs.push_back({"10.172.20.77", 24});
            tether.gateway_v4 = "10.172.20.1";
            tether.is_metered_hint = true;

            platform::PlatformInterfaceInfo wwan0{};
            wwan0.name = "wwan0";
            wwan0.native_id = "wwan0";
            wwan0.ifindex = 5;
            wwan0.type = platform::PlatformInterfaceType::Wwan;
            wwan0.admin_up = true;
            wwan0.carrier_up = true;
            wwan0.mtu = 1420;
            wwan0.mac_addr = "02:1a:2b:3c:4d:5e";
            wwan0.ipv4_addrs.push_back({"100.64.12.9", 24});
            wwan0.gateway_v4 = "100.64.12.1";
            wwan0.is_metered_hint = true;

            nd->set_interfaces({enp3s0, wlan0, tether, wwan0});
        }
        discover = std::make_unique<net_discover::NetDiscover>(
            std::move(nd), cfg_mgr, nullptr, &alerts);
        (void)discover->refresh();

        if (!h_opts.zero_wans) {
            health_mon::InterfaceHealth h_eth{};
            h_eth.ifname = "enp3s0";
            h_eth.native_id = "enp3s0";
            h_eth.ifindex = 2;
            h_eth.state = common::WanState::UP_HEALTHY;
            h_eth.ewma_rtt_ms = 11.4;
            h_eth.ewma_jitter_ms = 1.2;
            h_eth.ewma_loss = 0.001;
            h_eth.stability_score = 0.99;

            health_mon::InterfaceHealth h_wifi{};
            h_wifi.ifname = "wlan0";
            h_wifi.native_id = "wlan0";
            h_wifi.ifindex = 3;
            h_wifi.state = common::WanState::DEGRADED;
            h_wifi.ewma_rtt_ms = 68.5;
            h_wifi.ewma_jitter_ms = 18.4;
            h_wifi.ewma_loss = 0.032;
            h_wifi.stability_score = 0.72;

            health_mon::InterfaceHealth h_tether{};
            h_tether.ifname = "enp0s20f0u2";
            h_tether.native_id = "enp0s20f0u2";
            h_tether.ifindex = 4;
            h_tether.state = common::WanState::UP_HEALTHY;
            h_tether.ewma_rtt_ms = 26.2;
            h_tether.ewma_jitter_ms = 6.1;
            h_tether.ewma_loss = 0.004;
            h_tether.stability_score = 0.94;

            health_mon::InterfaceHealth h_wwan{};
            h_wwan.ifname = "wwan0";
            h_wwan.native_id = "wwan0";
            h_wwan.ifindex = 5;
            h_wwan.state = common::WanState::DISABLED_BY_USER;
            h_wwan.ewma_rtt_ms = 44.0;
            h_wwan.ewma_jitter_ms = 11.0;
            h_wwan.ewma_loss = 0.010;
            h_wwan.stability_score = 0.85;

            base_healths = {h_eth, h_wifi, h_tether, h_wwan};
        }
        health.set_healths(base_healths);

        if (!h_opts.zero_wans) {
            bw_meter::InterfaceBandwidth b_eth{};
            b_eth.ifname = "enp3s0";
            b_eth.native_id = "enp3s0";
            b_eth.ifindex = 2;
            b_eth.rx_bps = 18500000.0;
            b_eth.tx_bps = 2400000.0;
            b_eth.torrent_rx_bps = 16200000.0;
            b_eth.torrent_tx_bps = 2100000.0;
            b_eth.background_rx_bps = 2300000.0;
            b_eth.background_tx_bps = 300000.0;
            b_eth.total_rx_bytes = 4820000000ULL;
            b_eth.total_tx_bytes = 640000000ULL;
            b_eth.torrent_rx_bytes = 4100000000ULL;
            b_eth.torrent_tx_bytes = 560000000ULL;
            b_eth.ewma_dl_capacity_mbps = 240.0;
            b_eth.ewma_ul_capacity_mbps = 40.0;
            b_eth.dl_utilization = 0.62;
            b_eth.ul_utilization = 0.48;

            bw_meter::InterfaceBandwidth b_wifi{};
            b_wifi.ifname = "wlan0";
            b_wifi.native_id = "wlan0";
            b_wifi.ifindex = 3;
            b_wifi.rx_bps = 4200000.0;
            b_wifi.tx_bps = 680000.0;
            b_wifi.torrent_rx_bps = 3900000.0;
            b_wifi.torrent_tx_bps = 600000.0;
            b_wifi.background_rx_bps = 300000.0;
            b_wifi.background_tx_bps = 80000.0;
            b_wifi.total_rx_bytes = 1240000000ULL;
            b_wifi.total_tx_bytes = 195000000ULL;
            b_wifi.torrent_rx_bytes = 1120000000ULL;
            b_wifi.torrent_tx_bytes = 170000000ULL;
            b_wifi.ewma_dl_capacity_mbps = 65.0;
            b_wifi.ewma_ul_capacity_mbps = 15.0;
            b_wifi.dl_utilization = 0.52;
            b_wifi.ul_utilization = 0.36;

            bw_meter::InterfaceBandwidth b_tether{};
            b_tether.ifname = "enp0s20f0u2";
            b_tether.native_id = "enp0s20f0u2";
            b_tether.ifindex = 4;
            b_tether.rx_bps = 9800000.0;
            b_tether.tx_bps = 1250000.0;
            b_tether.torrent_rx_bps = 9400000.0;
            b_tether.torrent_tx_bps = 1180000.0;
            b_tether.background_rx_bps = 400000.0;
            b_tether.background_tx_bps = 70000.0;
            b_tether.total_rx_bytes = 2150000000ULL;
            b_tether.total_tx_bytes = 280000000ULL;
            b_tether.torrent_rx_bytes = 2010000000ULL;
            b_tether.torrent_tx_bytes = 250000000ULL;
            b_tether.ewma_dl_capacity_mbps = 110.0;
            b_tether.ewma_ul_capacity_mbps = 22.0;
            b_tether.dl_utilization = 0.71;
            b_tether.ul_utilization = 0.45;
            b_tether.metered_bytes_used = 3420000000ULL;

            bw_meter::InterfaceBandwidth b_wwan{};
            b_wwan.ifname = "wwan0";
            b_wwan.native_id = "wwan0";
            b_wwan.ifindex = 5;
            b_wwan.rx_bps = 0.0;
            b_wwan.tx_bps = 0.0;
            b_wwan.total_rx_bytes = 512000000ULL;
            b_wwan.total_tx_bytes = 64000000ULL;
            b_wwan.ewma_dl_capacity_mbps = 45.0;
            b_wwan.ewma_ul_capacity_mbps = 12.0;
            b_wwan.metered_bytes_used = 512000000ULL;

            base_bws = {b_eth, b_wifi, b_tether, b_wwan};
        }
        bw.set_bws(base_bws);

        peer_sched = std::make_unique<peer_sched::PeerScheduler>(cfg_mgr);
        peer_sched->on_interfaces_updated(discover->snapshot());
        peer_sched->on_health_updated(base_healths);
        peer_sched->on_bandwidth_updated(base_bws);
        if (!h_opts.zero_wans) {
            uint64_t conn_id = 1;
            for (int i = 0; i < 32; ++i) {
                (void)peer_sched->on_peer_connecting(conn_id, "enp3s0");
                peer_sched->on_peer_connected(conn_id++, "enp3s0");
            }
            for (int i = 0; i < 18; ++i) {
                (void)peer_sched->on_peer_connecting(conn_id, "enp0s20f0u2");
                peer_sched->on_peer_connected(conn_id++, "enp0s20f0u2");
            }
            for (int i = 0; i < 7; ++i) {
                (void)peer_sched->on_peer_connecting(conn_id, "wlan0");
                peer_sched->on_peer_connected(conn_id++, "wlan0");
            }
        }
        peer_sched->tick();

        piece_sched = std::make_unique<piece_sched::PieceScheduler>();
        piece_sched->record_block_finished_rtt("enp3s0", 42.5);
        piece_sched->record_block_finished_rtt("wlan0", 138.0);
        piece_sched->record_block_finished_rtt("enp0s20f0u2", 74.2);
        piece_sched->record_block_finished_rtt("wwan0", 185.0);
        piece_sched->on_wan_state_changed("wlan0", common::WanState::DEGRADED);

        recovery_mgr = std::make_unique<recovery_mgr::RecoveryManager>(
            &recovery_engine_ctrl, cfg_mgr, &health, discover.get(), nullptr,
            &alerts);
        recovery_mgr->seed_interfaces(discover->snapshot());
        recovery_mgr->seed_health(base_healths);

        verifier = std::make_unique<verifier::Verifier>(&alerts);
        verifier->on_piece_failed_from_peer("debian-13-amd64-netinst", 42,
                                            "198.51.100.250");
        verifier->on_piece_failed_from_peer("debian-13-amd64-netinst", 43,
                                            "198.51.100.250");

        route_ctrl.set_statuses({
            platform::WanRouteStatus{"enp3s0", 2, true, true, 0x1002u, 202u, 2, 1, 1, 2, 1, {}},
            platform::WanRouteStatus{"wlan0", 3, true, true, 0x1003u, 203u, 2, 1, 0, 2, 0, {"high RTT jitter"}},
            platform::WanRouteStatus{"enp0s20f0u2", 4, true, true, 0x1004u, 204u, 2, 1, 0, 2, 0, {}},
            platform::WanRouteStatus{"wwan0", 5, false, true, 0x1005u, 205u, 2, 0, 0, 0, 0, {}},
        });

        alerts.push_alert(diag::AlertSeverity::Info, "net_discover",
                          "IFACE_DISCOVERED",
                          "Discovered USB tether interface enp0s20f0u2 (10.172.20.77/24)",
                          "enp0s20f0u2");
        alerts.push_alert(diag::AlertSeverity::Warning, "health_mon",
                          "WAN_DEGRADED",
                          "wlan0 entered DEGRADED state (RTT 68.5 ms, loss 3.2%)",
                          "wlan0");
        alerts.push_alert(diag::AlertSeverity::Error, "verifier",
                          "HASH_MISMATCH",
                          "Piece #42 hash check failed; peer 198.51.100.250 quarantined",
                          "enp3s0");
        alerts.push_alert(diag::AlertSeverity::Critical, "route_mgr",
                          "ANTILEAK_DROP",
                          "Blocked unmarked egress attempt on disabled interface wwan0",
                          "wwan0");

        seed_torrents();

        collector = std::make_unique<diag::DiagnosticCollector>(
            &alerts, &route_ctrl, &antileak_ctrl, runner);
        mptcp_provider = std::make_unique<HarnessMptcpProvider>(cfg_mgr);

        StatsDependencies deps{};
        deps.config_mgr = cfg_mgr;
        deps.net_discover = discover.get();
        deps.health_mon = &health;
        deps.bw_meter = &bw;
        deps.peer_sched = peer_sched.get();
        deps.piece_sched = piece_sched.get();
        deps.recovery_mgr = recovery_mgr.get();
        deps.verifier = verifier.get();
        deps.alerts = &alerts;
        deps.diag_collector = collector.get();
        deps.engine_provider = &engine;
        deps.mptcp_provider = mptcp_provider.get();

        StatsAggregatorOptions sopts{};
        sopts.capabilities_override = platform::PlatformCapabilities{
            platform::PlatformOs::Linux,
            "linux",
            true,
            true,
            true,
            true,
            true,
            true,
            true,
            true,
            true};
        stats = std::make_unique<StatsAggregator>(deps, sopts);
        stats->tick();
    }

    void sync_policy_state() {
        const auto cfg = cfg_mgr->snapshot();
        peer_sched->on_config_updated(cfg);
        peer_sched->tick();

        auto updated_bws = base_bws;
        auto updated_healths = base_healths;
        for (std::size_t i = 0; i < updated_bws.size(); ++i) {
            const auto it = cfg.interfaces.find(updated_bws[i].ifname);
            const bool en = (it == cfg.interfaces.end()) ? true : it->second.enabled;
            if (!en) {
                updated_bws[i].rx_bps = 0.0;
                updated_bws[i].tx_bps = 0.0;
                updated_bws[i].torrent_rx_bps = 0.0;
                updated_bws[i].torrent_tx_bps = 0.0;
                updated_bws[i].background_rx_bps = 0.0;
                updated_bws[i].background_tx_bps = 0.0;
                updated_bws[i].dl_utilization = 0.0;
                updated_bws[i].ul_utilization = 0.0;
                updated_healths[i].state = common::WanState::DISABLED_BY_USER;
            } else if (updated_healths[i].state == common::WanState::DISABLED_BY_USER) {
                updated_healths[i].state = common::WanState::UP_HEALTHY;
                if (updated_bws[i].ifname == "wwan0") {
                    updated_bws[i].rx_bps = 3100000.0;
                    updated_bws[i].tx_bps = 450000.0;
                    updated_bws[i].torrent_rx_bps = 2900000.0;
                    updated_bws[i].torrent_tx_bps = 420000.0;
                }
            }
        }
        bw.set_bws(updated_bws);
        health.set_healths(updated_healths);
    }

    void tick_simulation(uint64_t step) {
        engine.tick_rates(step);
        const auto cfg = cfg_mgr->snapshot();
        auto updated_bws = bw.snapshot();
        const double factor = (step % 3u == 0u)   ? 1.05
                            : (step % 3u == 1u) ? 0.96
                                                : 1.01;
        for (auto& b : updated_bws) {
            const auto it = cfg.interfaces.find(b.ifname);
            const bool en = (it == cfg.interfaces.end()) ? true : it->second.enabled;
            if (!en) {
                b.rx_bps = 0.0;
                b.tx_bps = 0.0;
                continue;
            }
            b.rx_bps = std::max(100000.0, b.rx_bps * factor);
            b.tx_bps = std::max(50000.0, b.tx_bps * factor);
            b.torrent_rx_bps = b.rx_bps * 0.9;
            b.torrent_tx_bps = b.tx_bps * 0.9;
            b.total_rx_bytes += static_cast<uint64_t>(b.rx_bps);
            b.total_tx_bytes += static_cast<uint64_t>(b.tx_bps);
            b.torrent_rx_bytes += static_cast<uint64_t>(b.torrent_rx_bps);
            b.torrent_tx_bytes += static_cast<uint64_t>(b.torrent_tx_bps);
            if (it != cfg.interfaces.end() && it->second.is_metered) {
                b.metered_bytes_used += static_cast<uint64_t>(b.rx_bps + b.tx_bps);
            }
        }
        bw.set_bws(updated_bws);
        peer_sched->on_bandwidth_updated(updated_bws);
        peer_sched->tick();
        stats->tick();
    }

private:
    void seed_torrents() {
        TorrentDetailsSnapshot arch{};
        arch.summary.id = "arch-2026-x86_64";
        arch.summary.infohash = "a1b2c3d4e5f60718293a4b5c6d7e8f9012345678";
        arch.summary.name = "archlinux-2026.12.01-x86_64.iso";
        arch.summary.state = "downloading";
        arch.summary.save_dir = "/downloads";
        arch.summary.progress = 0.642;
        arch.summary.total_bytes = 1288490188ULL;
        arch.summary.verified_bytes = 827210700ULL;
        arch.summary.dl_rate = 18400000.0;
        arch.summary.ul_rate = 2150000.0;
        arch.summary.active_peers = 28;
        arch.summary.peers_by_wan = {
            {"enp3s0", 16}, {"enp0s20f0u2", 8}, {"wlan0", 4}};
        arch.summary.eta_sec = 25;
        arch.trackers = {
            {"https://archlinux.org/announce", 0, "working", 64, 112, "ok"},
            {"udp://tracker.opentrackr.org:1337/announce", 1, "working", 41, 240, "ok"},
        };
        arch.peers = {
            {"198.51.100.24:6881", "192.168.1.42:49210", "enp3s0", "libtorrent 2.1.3", "tcp", "I D", 9600000.0, 1120000.0, 1.0},
            {"203.0.113.45:51413", "10.172.20.77:51881", "enp0s20f0u2", "Transmission 4.0", "utp", "I D", 6400000.0, 740000.0, 0.91},
            {"192.0.2.99:6889", "192.168.1.88:44102", "wlan0", "qBittorrent 5.0", "tcp", "I D", 2400000.0, 290000.0, 0.78},
        };
        arch.files = {
            {0, "archlinux-2026.12.01-x86_64.iso", 1288488000ULL, 0.642, 1},
            {1, "archlinux-2026.12.01-x86_64.iso.sig", 566ULL, 1.0, 4},
            {2, "sha256sums.txt", 1622ULL, 1.0, 7},
        };

        TorrentDetailsSnapshot ubuntu{};
        ubuntu.summary.id = "ubuntu-2604-desktop";
        ubuntu.summary.infohash = "11223344556677889900aabbccddeeff00112233";
        ubuntu.summary.name = "ubuntu-26.04-desktop-amd64.iso";
        ubuntu.summary.state = "seeding";
        ubuntu.summary.save_dir = "/downloads";
        ubuntu.summary.progress = 1.0;
        ubuntu.summary.total_bytes = 5368709120ULL;
        ubuntu.summary.verified_bytes = 5368709120ULL;
        ubuntu.summary.dl_rate = 0.0;
        ubuntu.summary.ul_rate = 1480000.0;
        ubuntu.summary.active_peers = 14;
        ubuntu.summary.peers_by_wan = {{"enp3s0", 9}, {"enp0s20f0u2", 5}};
        ubuntu.summary.eta_sec = -1;
        ubuntu.trackers = {
            {"https://torrent.ubuntu.com/announce", 0, "working", 120, 410, "ok"}};
        ubuntu.peers = {
            {"198.51.100.90:51413", "192.168.1.42:49222", "enp3s0", "Deluge 2.1", "tcp", "U", 0.0, 980000.0, 0.42}};
        ubuntu.files = {
            {0, "ubuntu-26.04-desktop-amd64.iso", 5368709120ULL, 1.0, 1}};

        TorrentDetailsSnapshot debian{};
        debian.summary.id = "debian-13-amd64-netinst";
        debian.summary.infohash = "deadbeefcafebabe0123456789abcdef00112233";
        debian.summary.name = "debian-13.2.0-amd64-DVD-1.iso";
        debian.summary.state = "downloading";
        debian.summary.save_dir = "/downloads";
        debian.summary.progress = 0.315;
        debian.summary.total_bytes = 3972844748ULL;
        debian.summary.verified_bytes = 1251446095ULL;
        debian.summary.dl_rate = 7200000.0;
        debian.summary.ul_rate = 520000.0;
        debian.summary.active_peers = 15;
        debian.summary.peers_by_wan = {
            {"enp3s0", 7}, {"enp0s20f0u2", 5}, {"wlan0", 3}};
        debian.summary.eta_sec = 378;
        debian.summary.hash_fail_count = 2;
        debian.trackers = {
            {"http://bttracker.debian.org:6969/announce", 0, "working", 52, 85, "ok"}};
        debian.peers = {
            {"203.0.113.12:6881", "192.168.1.42:49240", "enp3s0", "libtorrent 2.0", "tcp", "I D", 4800000.0, 310000.0, 1.0}};
        debian.files = {
            {0, "debian-13.2.0-amd64-DVD-1.iso", 3972844748ULL, 0.315, 1}};

        TorrentDetailsSnapshot fedora{};
        fedora.summary.id = "fedora-workstation-43";
        fedora.summary.infohash = "ffeeddccbbaa99887766554433221100ffeeddcc";
        fedora.summary.name = "Fedora-Workstation-Live-x86_64-43.iso";
        fedora.summary.state = "paused";
        fedora.summary.save_dir = "/downloads";
        fedora.summary.progress = 0.48;
        fedora.summary.total_bytes = 2362232012ULL;
        fedora.summary.verified_bytes = 1133871365ULL;
        fedora.summary.paused = true;
        fedora.files = {
            {0, "Fedora-Workstation-Live-x86_64-43.iso", 2362232012ULL, 0.48, 1}};

        TorrentDetailsSnapshot nixos{};
        nixos.summary.id = "nixos-minimal-2605";
        nixos.summary.infohash = "00112233445566778899aabbccddeeff99887766";
        nixos.summary.name = "nixos-minimal-26.05-x86_64-linux.iso";
        nixos.summary.state = "checking_files";
        nixos.summary.save_dir = "/downloads";
        nixos.summary.progress = 0.88;
        nixos.summary.total_bytes = 1073741824ULL;
        nixos.summary.verified_bytes = 944892805ULL;
        nixos.files = {
            {0, "nixos-minimal-26.05-x86_64-linux.iso", 1073741824ULL, 0.88, 1}};

        TorrentDetailsSnapshot alpine{};
        alpine.summary.id = "alpine-standard-322";
        alpine.summary.infohash = "abcdef0123456789abcdef0123456789abcdef01";
        alpine.summary.name = "alpine-standard-3.22.0-x86_64.iso";
        alpine.summary.state = "finished";
        alpine.summary.save_dir = "/downloads";
        alpine.summary.progress = 1.0;
        alpine.summary.total_bytes = 220200960ULL;
        alpine.summary.verified_bytes = 220200960ULL;
        alpine.files = {
            {0, "alpine-standard-3.22.0-x86_64.iso", 220200960ULL, 1.0, 1}};

        engine.seed({arch, ubuntu, debian, fedora, nixos, alpine});
    }
};

bool stdin_eof_or_stop() {
    if (g_stop_requested.load(std::memory_order_acquire)) {
        return true;
    }
#if defined(_WIN32)
    return false;
#else
    pollfd pfd{};
    pfd.fd = STDIN_FILENO;
    pfd.events = POLLIN | POLLHUP | POLLERR;
    const int rc = ::poll(&pfd, 1, 100);
    if (rc < 0) {
        return errno != EINTR;
    }
    if (rc == 0) {
        return false;
    }
    if ((pfd.revents & (POLLHUP | POLLERR | POLLNVAL)) != 0) {
        if ((pfd.revents & POLLIN) == 0) {
            return true;
        }
    }
    if ((pfd.revents & POLLIN) != 0) {
        char buf[64]{};
        const ssize_t n = ::read(STDIN_FILENO, buf, sizeof(buf));
        if (n <= 0) {
            return true;
        }
    }
    return false;
#endif
}

}  // namespace

int main(int argc, char** argv) {
    std::string bind_addr = "127.0.0.1";
    uint16_t port = 0;
    HarnessOptions h_opts{};
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--bind" && i + 1 < argc) {
            bind_addr = argv[++i];
        } else if (arg == "--port" && i + 1 < argc) {
            port = static_cast<uint16_t>(std::strtoul(argv[++i], nullptr, 10));
        } else if (arg == "--onboarding-completed") {
            h_opts.onboarding_completed = true;
        } else if (arg == "--zero-wans") {
            h_opts.zero_wans = true;
        } else if (arg == "--disk-status" && i + 1 < argc) {
            h_opts.disk_status = argv[++i];
        } else if (arg == "--auth-token" && i + 1 < argc) {
            h_opts.auth_token = argv[++i];
        }
    }

    std::signal(SIGINT, handle_signal);
    std::signal(SIGTERM, handle_signal);

    HarnessFixture fixture(h_opts);

    UiDependencies deps{};
    deps.config_mgr = fixture.cfg_mgr;
    deps.stats = fixture.stats.get();
    deps.torrent_ctrl = &fixture.engine;
    deps.on_policy_changed = [&]() { fixture.sync_policy_state(); };
    deps.get_disk_status = [&, h_opts]() -> DiskStatusSnapshot {
        const auto cfg = fixture.cfg_mgr->snapshot();
        DiskStatusSnapshot d{};
        d.path = cfg.general.save_dir;
        d.total_bytes = 100ULL * 1024ULL * 1024ULL * 1024ULL;
        d.warn_threshold_bytes = cfg.general.disk_warn_free_bytes;
        if (h_opts.disk_status == "full") {
            d.available_bytes = 32ULL * 1024ULL * 1024ULL;
            d.status = "full";
        } else if (h_opts.disk_status == "low") {
            d.available_bytes = 512ULL * 1024ULL * 1024ULL;
            d.status = "low";
        } else {
            d.available_bytes = 50ULL * 1024ULL * 1024ULL * 1024ULL;
            if (d.warn_threshold_bytes > 0 &&
                d.available_bytes < d.warn_threshold_bytes) {
                d.status = "low";
            } else {
                d.status = "ok";
            }
        }
        return d;
    };
    deps.on_shutdown_requested = [&]() {
        g_stop_requested.store(true, std::memory_order_release);
    };

    UiServerOptions opts{};
    opts.bind = bind_addr;
    opts.port = port;
    opts.ws_push_interval = std::chrono::milliseconds(500);
    if (!h_opts.auth_token.empty()) {
        opts.auth_enabled = true;
        opts.auth_token = h_opts.auth_token;
    }

    UiServer srv(deps, opts);
    const auto start_res = srv.start();
    if (!start_res) {
        std::cerr << "Failed to start UiServer: "
                  << start_res.error().message << "\n";
        return 1;
    }

    std::cout << "URL=" << srv.base_url() << "\n" << std::flush;

    std::atomic<bool> ticker_stop{false};
    std::thread ticker([&]() {
        uint64_t step = 0;
        while (!ticker_stop.load(std::memory_order_acquire) &&
               !g_stop_requested.load(std::memory_order_acquire)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            if (ticker_stop.load(std::memory_order_acquire) ||
                g_stop_requested.load(std::memory_order_acquire)) {
                break;
            }
            fixture.tick_simulation(++step);
        }
    });

#if defined(_WIN32)
    std::thread stdin_thread([&]() {
        char ch = 0;
        while (std::cin.get(ch)) {
        }
        g_stop_requested.store(true, std::memory_order_release);
    });
    stdin_thread.detach();
    while (!g_stop_requested.load(std::memory_order_acquire)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
#else
    while (!stdin_eof_or_stop()) {
    }
#endif

    ticker_stop.store(true, std::memory_order_release);
    if (ticker.joinable()) {
        ticker.join();
    }
    srv.stop();
    return 0;
}
