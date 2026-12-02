#include "jumpup/bw_meter/bw_meter.hpp"
#include "jumpup/common/types.hpp"
#include "jumpup/config/config.hpp"
#include "jumpup/config/config_manager.hpp"
#include "jumpup/diag/alerts.hpp"
#include "jumpup/diag/diagnostics.hpp"
#include "jumpup/diag/logger.hpp"
#include "jumpup/health_mon/health_mon.hpp"
#include "jumpup/net_discover/net_discover.hpp"
#include "jumpup/peer_sched/peer_sched.hpp"
#include "jumpup/piece_sched/piece_sched.hpp"
#include "jumpup/platform/platform.hpp"
#include "jumpup/platform/types.hpp"
#include "jumpup/recovery_mgr/recovery_mgr.hpp"
#include "jumpup/stats/stats.hpp"
#include "jumpup/stats/telemetry_stream.hpp"
#include "jumpup/stats/websocket.hpp"
#include "jumpup/ui/ui_server.hpp"
#include "jumpup/verifier/verifier.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdint>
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

namespace {

std::atomic<bool> g_stop_requested{false};

void handle_signal(int) {
    g_stop_requested.store(true, std::memory_order_release);
}

void print_usage(std::ostream& os) {
    os << "Usage: jumpup_ui_preview [options]\n\n"
       << "Options:\n"
       << "  --ui-bind <ip>     Numeric IPv4/IPv6 bind address or 'localhost' (default: 127.0.0.1)\n"
       << "  --ui-port <port>   HTTP/WebSocket port in [1, 65535] (default: 8080)\n"
       << "  --config <path>    Optional TOML configuration file\n"
       << "  --preview          Run with clearly labeled simulated multi-WAN fixtures & interactive\n"
       << "                     in-memory torrent controls (not real multi-WAN networking)\n"
       << "  -h, --help         Show this help message\n"
       << "  -v, --version      Show version information\n";
}

std::optional<uint16_t> parse_cli_port(std::string_view sv) noexcept {
    if (sv.empty()) {
        return std::nullopt;
    }
    for (const char ch : sv) {
        if (ch < '0' || ch > '9') {
            return std::nullopt;
        }
    }
    uint32_t v = 0;
    const auto [ptr, ec] =
        std::from_chars(sv.data(), sv.data() + sv.size(), v, 10);
    if (ec != std::errc{} || ptr != sv.data() + sv.size() || v == 0u ||
        v > 65535u) {
        return std::nullopt;
    }
    return static_cast<uint16_t>(v);
}

std::string hex_digest_for(std::string_view input) {
    const auto digest = jumpup::stats::sha1_digest(input);
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(40u);
    for (const uint8_t b : digest) {
        out.push_back(kHex[(b >> 4) & 0x0Fu]);
        out.push_back(kHex[b & 0x0Fu]);
    }
    return out;
}

std::string ascii_lower(std::string_view sv) {
    std::string out(sv.size(), '\0');
    for (std::size_t i = 0; i < sv.size(); ++i) {
        out[i] = static_cast<char>(
            std::tolower(static_cast<unsigned char>(sv[i])));
    }
    return out;
}

bool is_valid_base64_string(std::string_view sv) noexcept {
    std::size_t non_ws = 0;
    bool seen_pad = false;
    for (const char ch : sv) {
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
            continue;
        }
        ++non_ws;
        if (ch == '=') {
            seen_pad = true;
            continue;
        }
        if (seen_pad) {
            return false;
        }
        const bool ok = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                        (ch >= '0' && ch <= '9') || ch == '+' || ch == '/';
        if (!ok) {
            return false;
        }
    }
    return non_ws >= 4u && (non_ws % 4u) == 0u;
}

std::string url_decode_plus(std::string_view sv) {
    auto hex_digit = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    };
    std::string out;
    out.reserve(sv.size());
    for (std::size_t i = 0; i < sv.size(); ++i) {
        if (sv[i] == '+') {
            out.push_back(' ');
        } else if (sv[i] == '%' && i + 2u < sv.size()) {
            const int hi = hex_digit(sv[i + 1u]);
            const int lo = hex_digit(sv[i + 2u]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2u;
                continue;
            }
            out.push_back(sv[i]);
        } else {
            out.push_back(sv[i]);
        }
    }
    return out;
}

struct ParsedMagnet {
    std::string infohash{};
    std::string name{};
};

std::optional<ParsedMagnet> parse_magnet_uri(std::string_view uri) {
    if (uri.rfind("magnet:?", 0) != 0) {
        return std::nullopt;
    }
    const std::string_view query = uri.substr(8u);
    std::string xt;
    std::string dn;
    std::size_t pos = 0;
    while (pos <= query.size()) {
        const std::size_t amp = query.find('&', pos);
        const std::string_view part =
            (amp == std::string_view::npos) ? query.substr(pos)
                                            : query.substr(pos, amp - pos);
        const std::size_t eq = part.find('=');
        if (eq != std::string_view::npos) {
            const std::string_view k = part.substr(0, eq);
            const std::string_view v = part.substr(eq + 1u);
            if (k == "xt" && xt.empty()) {
                xt = std::string(v);
            } else if (k == "dn" && dn.empty()) {
                dn = url_decode_plus(v);
            }
        }
        if (amp == std::string_view::npos) {
            break;
        }
        pos = amp + 1u;
    }

    const std::string xt_low = ascii_lower(xt);
    if (xt_low.rfind("urn:btih:", 0) == 0) {
        const std::string hash = xt_low.substr(9u);
        if (hash.size() != 40u && hash.size() != 32u) {
            return std::nullopt;
        }
        ParsedMagnet out{};
        out.infohash = (hash.size() == 40u) ? hash : hex_digest_for(uri);
        out.name = dn.empty() ? ("magnet-" + out.infohash.substr(0, 8)) : dn;
        return out;
    }
    if (xt_low.rfind("urn:btmh:1220", 0) == 0 && xt_low.size() == 77u) {
        ParsedMagnet out{};
        out.infohash = xt_low.substr(13u, 40u);
        out.name = dn.empty() ? ("magnet-" + out.infohash.substr(0, 8)) : dn;
        return out;
    }
    return std::nullopt;
}

// -----------------------------------------------------------------------------
// Simulated Preview Fixtures (explicitly labeled for UI preview mode ONLY)
// -----------------------------------------------------------------------------

struct PreviewWanFixture {
    jumpup::platform::PlatformInterfaceInfo info{};
    double base_rtt_ms = 15.0;
    double base_jitter_ms = 2.0;
    double base_loss = 0.0;
    double stability = 0.98;
    double cap_dl_mbps = 100.0;
    double cap_ul_mbps = 40.0;
    double sim_dl_bps = 0.0;
    double sim_ul_bps = 0.0;
    double sim_bg_rx_bps = 0.0;
    double sim_bg_tx_bps = 0.0;
    uint64_t total_rx = 0;
    uint64_t total_tx = 0;
    uint64_t torrent_rx = 0;
    uint64_t torrent_tx = 0;
    uint64_t metered_used = 0;
};

std::vector<PreviewWanFixture> make_preview_fixtures() {
    using jumpup::platform::PlatformInterfaceType;
    std::vector<PreviewWanFixture> out;

    {
        PreviewWanFixture f{};
        f.info.name = "enp63s0";
        f.info.native_id = "enp63s0";
        f.info.ifindex = 2;
        f.info.type = PlatformInterfaceType::Ethernet;
        f.info.admin_up = true;
        f.info.carrier_up = true;
        f.info.ipv4_addrs.push_back({"192.168.1.42", 24});
        f.info.ipv6_addrs.push_back({"fd00:10::42", 64});
        f.info.gateway_v4 = "192.168.1.1";
        f.info.mac_addr = "02:11:22:33:44:01";
        f.info.mtu = 1500;
        f.base_rtt_ms = 11.4;
        f.base_jitter_ms = 0.9;
        f.base_loss = 0.0;
        f.stability = 0.99;
        f.cap_dl_mbps = 300.0;
        f.cap_ul_mbps = 100.0;
        f.sim_bg_rx_bps = 48000.0;
        f.sim_bg_tx_bps = 12000.0;
        f.total_rx = 824ULL * 1024ULL * 1024ULL;
        f.total_tx = 112ULL * 1024ULL * 1024ULL;
        f.torrent_rx = 690ULL * 1024ULL * 1024ULL;
        f.torrent_tx = 95ULL * 1024ULL * 1024ULL;
        out.push_back(std::move(f));
    }
    {
        PreviewWanFixture f{};
        f.info.name = "wlan0";
        f.info.native_id = "wlan0";
        f.info.ifindex = 3;
        f.info.type = PlatformInterfaceType::Wifi;
        f.info.admin_up = true;
        f.info.carrier_up = true;
        f.info.ipv4_addrs.push_back({"192.168.1.88", 24});
        f.info.gateway_v4 = "192.168.1.1";
        f.info.mac_addr = "02:11:22:33:44:02";
        f.info.mtu = 1500;
        f.base_rtt_ms = 18.7;
        f.base_jitter_ms = 3.2;
        f.base_loss = 0.004;
        f.stability = 0.95;
        f.cap_dl_mbps = 120.0;
        f.cap_ul_mbps = 40.0;
        f.sim_bg_rx_bps = 92000.0;
        f.sim_bg_tx_bps = 24000.0;
        f.total_rx = 410ULL * 1024ULL * 1024ULL;
        f.total_tx = 64ULL * 1024ULL * 1024ULL;
        f.torrent_rx = 310ULL * 1024ULL * 1024ULL;
        f.torrent_tx = 48ULL * 1024ULL * 1024ULL;
        out.push_back(std::move(f));
    }
    {
        PreviewWanFixture f{};
        f.info.name = "usb0";
        f.info.native_id = "usb0";
        f.info.ifindex = 4;
        f.info.type = PlatformInterfaceType::UsbTether;
        f.info.admin_up = true;
        f.info.carrier_up = true;
        f.info.ipv4_addrs.push_back({"10.42.0.15", 24});
        f.info.gateway_v4 = "10.42.0.1";
        f.info.mac_addr = "02:11:22:33:44:03";
        f.info.mtu = 1500;
        f.base_rtt_ms = 26.3;
        f.base_jitter_ms = 5.8;
        f.base_loss = 0.008;
        f.stability = 0.91;
        f.cap_dl_mbps = 65.0;
        f.cap_ul_mbps = 20.0;
        f.sim_bg_rx_bps = 15000.0;
        f.sim_bg_tx_bps = 6000.0;
        f.total_rx = 165ULL * 1024ULL * 1024ULL;
        f.total_tx = 22ULL * 1024ULL * 1024ULL;
        f.torrent_rx = 148ULL * 1024ULL * 1024ULL;
        f.torrent_tx = 18ULL * 1024ULL * 1024ULL;
        out.push_back(std::move(f));
    }
    {
        PreviewWanFixture f{};
        f.info.name = "wwan0";
        f.info.native_id = "wwan0";
        f.info.ifindex = 5;
        f.info.type = PlatformInterfaceType::Wwan;
        f.info.admin_up = true;
        f.info.carrier_up = true;
        f.info.ipv4_addrs.push_back({"100.68.12.9", 30});
        f.info.gateway_v4 = "100.68.12.1";
        f.info.mac_addr = "02:11:22:33:44:04";
        f.info.mtu = 1420;
        f.info.is_metered_hint = true;
        f.base_rtt_ms = 34.5;
        f.base_jitter_ms = 8.1;
        f.base_loss = 0.012;
        f.stability = 0.88;
        f.cap_dl_mbps = 45.0;
        f.cap_ul_mbps = 12.0;
        f.sim_bg_rx_bps = 8000.0;
        f.sim_bg_tx_bps = 3500.0;
        f.total_rx = 94ULL * 1024ULL * 1024ULL;
        f.total_tx = 11ULL * 1024ULL * 1024ULL;
        f.torrent_rx = 88ULL * 1024ULL * 1024ULL;
        f.torrent_tx = 9ULL * 1024ULL * 1024ULL;
        f.metered_used = f.torrent_rx + f.torrent_tx;
        out.push_back(std::move(f));
    }
    return out;
}

// Separate interface adapters to avoid ambiguous snapshot() virtual overrides.
class PreviewDiscoverAdapter final
    : public jumpup::net_discover::INetDiscoveryService {
public:
    explicit PreviewDiscoverAdapter(
        std::shared_ptr<jumpup::config::ConfigManager> cfg,
        std::vector<PreviewWanFixture> fixtures)
        : cfg_mgr_(std::move(cfg)), fixtures_(std::move(fixtures)) {}

    jumpup::common::Result<void> start() override {
        return jumpup::common::Result<void>::ok();
    }
    void stop() override {}
    jumpup::common::Result<std::vector<jumpup::net_discover::DiscoveredInterface>>
    refresh() override {
        return jumpup::common::Result<
            std::vector<jumpup::net_discover::DiscoveredInterface>>::ok(
            snapshot());
    }
    std::vector<jumpup::net_discover::DiscoveredInterface> snapshot()
        const override {
        const auto cfg = cfg_mgr_->snapshot();
        std::vector<jumpup::net_discover::DiscoveredInterface> out;
        out.reserve(fixtures_.size());
        const auto now = std::chrono::steady_clock::now();
        for (const auto& f : fixtures_) {
            jumpup::net_discover::DiscoveredInterface d{};
            d.platform_info = f.info;
            if (const auto it = cfg.interfaces.find(f.info.name);
                it != cfg.interfaces.end()) {
                d.policy = it->second;
            }
            d.effective_fwmark = jumpup::net_discover::resolve_effective_fwmark(
                f.info, d.policy);
            d.effective_table_id =
                jumpup::net_discover::resolve_effective_table_id(f.info,
                                                                 d.policy);
            d.is_eligible_wan = jumpup::net_discover::is_interface_eligible_wan(
                f.info, d.policy);
            d.manager_info.host_manager =
                jumpup::net_discover::NetworkBackendManager::Unmanaged;
            d.manager_info.state_detail = "preview-simulated";
            d.first_seen = now;
            d.last_updated = now;
            out.push_back(std::move(d));
        }
        return out;
    }
    std::optional<jumpup::net_discover::DiscoveredInterface> find_interface(
        std::string_view name_or_native_id) const override {
        for (const auto& d : snapshot()) {
            if (d.platform_info.name == name_or_native_id ||
                d.platform_info.native_id == name_or_native_id) {
                return d;
            }
        }
        return std::nullopt;
    }
    jumpup::net_discover::NetworkBackendManager host_manager()
        const noexcept override {
        return jumpup::net_discover::NetworkBackendManager::Unmanaged;
    }
    SubscriptionId subscribe(DiscoveryCallback) override { return 0; }
    void unsubscribe(SubscriptionId) override {}

private:
    std::shared_ptr<jumpup::config::ConfigManager> cfg_mgr_;
    std::vector<PreviewWanFixture> fixtures_;
};

class PreviewHealthAdapter final : public jumpup::health_mon::IHealthMonitor {
public:
    explicit PreviewHealthAdapter(
        std::shared_ptr<jumpup::config::ConfigManager> cfg,
        std::vector<PreviewWanFixture> fixtures)
        : cfg_mgr_(std::move(cfg)), fixtures_(std::move(fixtures)) {}

    jumpup::common::Result<void> start() override {
        return jumpup::common::Result<void>::ok();
    }
    void stop() override {}
    void on_interfaces_updated(
        const std::vector<jumpup::platform::PlatformInterfaceInfo>&) override {}
    jumpup::common::Result<void> probe_once() override {
        return jumpup::common::Result<void>::ok();
    }
    std::vector<jumpup::health_mon::InterfaceHealth> snapshot() const override {
        const auto cfg = cfg_mgr_->snapshot();
        const uint64_t t = tick_.load(std::memory_order_relaxed);
        const double wave = std::sin(static_cast<double>(t) * 0.35);
        std::vector<jumpup::health_mon::InterfaceHealth> out;
        out.reserve(fixtures_.size());
        for (std::size_t i = 0; i < fixtures_.size(); ++i) {
            const auto& f = fixtures_[i];
            jumpup::config::InterfacePolicyConfig pol{};
            if (const auto it = cfg.interfaces.find(f.info.name);
                it != cfg.interfaces.end()) {
                pol = it->second;
            }
            jumpup::health_mon::InterfaceHealth h{};
            h.ifname = f.info.name;
            h.native_id = f.info.native_id;
            h.ifindex = f.info.ifindex;
            h.state = pol.enabled ? jumpup::common::WanState::UP_HEALTHY
                                  : jumpup::common::WanState::DISABLED_BY_USER;
            h.ewma_rtt_ms = std::max(
                1.0, f.base_rtt_ms + wave * (1.0 + static_cast<double>(i)));
            h.ewma_jitter_ms = std::max(0.2, f.base_jitter_ms + wave * 0.4);
            h.ewma_loss = f.base_loss;
            h.last_rtt_ms = h.ewma_rtt_ms;
            h.stability_score = f.stability;
            out.push_back(std::move(h));
        }
        return out;
    }
    std::optional<jumpup::health_mon::InterfaceHealth> interface_health(
        std::string_view ifname_or_native_id) const override {
        for (const auto& h : snapshot()) {
            if (h.ifname == ifname_or_native_id ||
                h.native_id == ifname_or_native_id) {
                return h;
            }
        }
        return std::nullopt;
    }
    SubscriptionId subscribe(jumpup::health_mon::HealthTransitionCallback) override {
        return 0;
    }
    SubscriptionId subscribe_detailed(
        jumpup::health_mon::DetailedHealthCallback) override {
        return 0;
    }
    void unsubscribe(SubscriptionId) override {}
    void bump_tick() noexcept { tick_.fetch_add(1u, std::memory_order_relaxed); }

private:
    std::shared_ptr<jumpup::config::ConfigManager> cfg_mgr_;
    std::vector<PreviewWanFixture> fixtures_;
    std::atomic<uint64_t> tick_{0};
};

class PreviewBwAdapter final : public jumpup::bw_meter::IBwMeter {
public:
    explicit PreviewBwAdapter(
        std::shared_ptr<jumpup::config::ConfigManager> cfg,
        std::vector<PreviewWanFixture> fixtures)
        : cfg_mgr_(std::move(cfg)), fixtures_(std::move(fixtures)) {}

    jumpup::common::Result<void> start() override {
        return jumpup::common::Result<void>::ok();
    }
    void stop() override {}
    jumpup::common::Result<std::vector<jumpup::bw_meter::InterfaceBandwidth>>
    sample_once() override {
        return jumpup::common::Result<
            std::vector<jumpup::bw_meter::InterfaceBandwidth>>::ok(snapshot());
    }
    std::vector<jumpup::bw_meter::InterfaceBandwidth> snapshot()
        const override {
        const auto cfg = cfg_mgr_->snapshot();
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<jumpup::bw_meter::InterfaceBandwidth> out;
        out.reserve(fixtures_.size());
        for (const auto& f : fixtures_) {
            jumpup::config::InterfacePolicyConfig pol{};
            if (const auto it = cfg.interfaces.find(f.info.name);
                it != cfg.interfaces.end()) {
                pol = it->second;
            }
            jumpup::bw_meter::InterfaceBandwidth b{};
            b.ifname = f.info.name;
            b.native_id = f.info.native_id;
            b.ifindex = f.info.ifindex;
            b.torrent_rx_bps = pol.enabled ? f.sim_dl_bps : 0.0;
            b.torrent_tx_bps = pol.enabled ? f.sim_ul_bps : 0.0;
            b.background_rx_bps = f.sim_bg_rx_bps;
            b.background_tx_bps = f.sim_bg_tx_bps;
            b.rx_bps = b.torrent_rx_bps + b.background_rx_bps;
            b.tx_bps = b.torrent_tx_bps + b.background_tx_bps;
            b.total_rx_bytes = f.total_rx;
            b.total_tx_bytes = f.total_tx;
            b.torrent_rx_bytes = f.torrent_rx;
            b.torrent_tx_bytes = f.torrent_tx;
            b.ewma_dl_capacity_mbps = f.cap_dl_mbps;
            b.ewma_ul_capacity_mbps = f.cap_ul_mbps;
            b.dl_utilization =
                std::clamp((b.rx_bps * 8.0 / 1e6) / f.cap_dl_mbps, 0.0, 1.0);
            b.ul_utilization =
                std::clamp((b.tx_bps * 8.0 / 1e6) / f.cap_ul_mbps, 0.0, 1.0);
            b.is_metered = pol.is_metered;
            b.metered_limit_bytes = pol.metered_limit_bytes;
            b.metered_bytes_used = f.metered_used;
            b.metered_cap_reached =
                pol.is_metered && pol.metered_limit_bytes > 0u &&
                f.metered_used >= pol.metered_limit_bytes;
            out.push_back(std::move(b));
        }
        return out;
    }
    std::optional<jumpup::bw_meter::InterfaceBandwidth> interface_snapshot(
        std::string_view ifname_or_native_id) const override {
        for (const auto& b : snapshot()) {
            if (b.ifname == ifname_or_native_id ||
                b.native_id == ifname_or_native_id) {
                return b;
            }
        }
        return std::nullopt;
    }
    void record_torrent_bytes(std::string_view, uint64_t, uint64_t) override {}
    void on_interfaces_updated(
        const std::vector<jumpup::platform::PlatformInterfaceInfo>&) override {}
    void reset_metered_usage(std::string_view ifname) override {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& f : fixtures_) {
            if (f.info.name == ifname || f.info.native_id == ifname) {
                f.metered_used = 0;
            }
        }
    }

    void update_rates(const std::vector<double>& dl_bps,
                      const std::vector<double>& ul_bps,
                      double dt_sec) {
        std::lock_guard<std::mutex> lock(mutex_);
        for (std::size_t i = 0; i < fixtures_.size() && i < dl_bps.size(); ++i) {
            auto& f = fixtures_[i];
            f.sim_dl_bps = dl_bps[i];
            f.sim_ul_bps = ul_bps[i];
            const uint64_t tor_rx_d =
                static_cast<uint64_t>(f.sim_dl_bps * dt_sec);
            const uint64_t tor_tx_d =
                static_cast<uint64_t>(f.sim_ul_bps * dt_sec);
            const uint64_t bg_rx_d =
                static_cast<uint64_t>(f.sim_bg_rx_bps * dt_sec);
            const uint64_t bg_tx_d =
                static_cast<uint64_t>(f.sim_bg_tx_bps * dt_sec);
            f.torrent_rx += tor_rx_d;
            f.torrent_tx += tor_tx_d;
            f.total_rx += tor_rx_d + bg_rx_d;
            f.total_tx += tor_tx_d + bg_tx_d;
            f.metered_used += tor_rx_d + tor_tx_d;
        }
    }

private:
    std::shared_ptr<jumpup::config::ConfigManager> cfg_mgr_;
    mutable std::mutex mutex_{};
    std::vector<PreviewWanFixture> fixtures_;
};

class PreviewTorrentEngineSim final : public jumpup::stats::IEngineStatsProvider,
                                      public jumpup::ui::ITorrentControl {
public:
    PreviewTorrentEngineSim(std::shared_ptr<jumpup::config::ConfigManager> cfg,
                            jumpup::diag::AlertRingBuffer* alerts,
                            std::vector<PreviewWanFixture> fixtures)
        : cfg_mgr_(std::move(cfg)),
          alerts_(alerts),
          fixtures_(std::move(fixtures)) {
        {
            jumpup::stats::TorrentTelemetrySnapshot t1{};
            t1.id = "0123456789abcdef0123456789abcdef01234567";
            t1.infohash = t1.id;
            t1.name = "archlinux-2026.11.01-x86_64.iso [SIMULATED]";
            t1.state = "downloading";
            t1.save_dir = "./downloads";
            t1.total_bytes = 1280ULL * 1024ULL * 1024ULL;
            t1.verified_bytes = 540ULL * 1024ULL * 1024ULL;
            t1.progress = static_cast<double>(t1.verified_bytes) /
                          static_cast<double>(t1.total_bytes);
            t1.dl_rate = 18.4 * 1024.0 * 1024.0;
            t1.ul_rate = 1.6 * 1024.0 * 1024.0;
            t1.paused = false;
            torrents_.push_back(std::move(t1));
        }
        {
            jumpup::stats::TorrentTelemetrySnapshot t2{};
            t2.id = "fedcba9876543210fedcba9876543210fedcba98";
            t2.infohash = t2.id;
            t2.name = "debian-13.1.0-amd64-netinst.iso [SIMULATED]";
            t2.state = "seeding";
            t2.save_dir = "./downloads";
            t2.total_bytes = 648ULL * 1024ULL * 1024ULL;
            t2.verified_bytes = t2.total_bytes;
            t2.progress = 1.0;
            t2.dl_rate = 0.0;
            t2.ul_rate = 2.4 * 1024.0 * 1024.0;
            t2.paused = false;
            t2.eta_sec = 0;
            torrents_.push_back(std::move(t2));
        }
        recompute_peers_locked();
    }

    std::vector<jumpup::stats::TorrentTelemetrySnapshot> torrents_snapshot()
        const override {
        std::lock_guard<std::mutex> lock(mutex_);
        return torrents_;
    }

    std::string libtorrent_version() const override {
        return "preview-simulated";
    }

    std::vector<jumpup::diag::SocketDiagEntry> active_peer_sockets()
        const override {
        const auto cfg = cfg_mgr_->snapshot();
        std::vector<jumpup::diag::SocketDiagEntry> out;
        for (const auto& f : fixtures_) {
            const auto it = cfg.interfaces.find(f.info.name);
            if (it != cfg.interfaces.end() && !it->second.enabled) {
                continue;
            }
            if (f.info.ipv4_addrs.empty()) {
                continue;
            }
            jumpup::diag::SocketDiagEntry e{};
            e.proto = "tcp";
            e.state = "ESTAB";
            e.local_addr = f.info.ipv4_addrs.front().address + ":" +
                           std::to_string(42000u + f.info.ifindex);
            e.remote_addr = "198.51.100." +
                            std::to_string(10u + f.info.ifindex) + ":51413";
            e.fwmark = jumpup::common::mark_for_ifindex(
                           static_cast<int>(f.info.ifindex))
                           .value_or(0x1000u);
            e.process = "jumpup_ui_preview(sim)";
            out.push_back(std::move(e));
        }
        return out;
    }

    jumpup::common::Result<jumpup::ui::UiTorrentAddResult> add_torrent_base64(
        std::string_view base64_torrent,
        std::string_view save_dir) override {
        if (!is_valid_base64_string(base64_torrent)) {
            return jumpup::common::Result<jumpup::ui::UiTorrentAddResult>::err(
                EINVAL, "Invalid base64 torrent payload");
        }
        const std::string hash = hex_digest_for(base64_torrent);
        const std::string dir =
            save_dir.empty() ? cfg_mgr_->snapshot().general.save_dir
                             : std::string(save_dir);

        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& t : torrents_) {
            if (t.infohash == hash) {
                return jumpup::common::Result<
                    jumpup::ui::UiTorrentAddResult>::ok(
                    {t.id, t.infohash, t.name, t.save_dir, true});
            }
        }
        jumpup::stats::TorrentTelemetrySnapshot t{};
        t.id = hash;
        t.infohash = hash;
        t.name = "upload-" + hash.substr(0, 8) + ".torrent [SIMULATED]";
        t.state = "downloading";
        t.save_dir = dir;
        t.total_bytes = 512ULL * 1024ULL * 1024ULL;
        t.verified_bytes = 0;
        t.progress = 0.0;
        t.paused = false;
        torrents_.push_back(t);
        recompute_peers_locked();
        if (alerts_ != nullptr) {
            alerts_->push_alert(jumpup::diag::AlertSeverity::Info, "preview",
                                "TORRENT_ADDED",
                                "Simulated torrent added: " + t.name);
        }
        return jumpup::common::Result<jumpup::ui::UiTorrentAddResult>::ok(
            {t.id, t.infohash, t.name, t.save_dir, false});
    }

    jumpup::common::Result<jumpup::ui::UiTorrentAddResult> add_magnet(
        std::string_view magnet_uri,
        std::string_view save_dir) override {
        const auto parsed = parse_magnet_uri(magnet_uri);
        if (!parsed.has_value()) {
            return jumpup::common::Result<jumpup::ui::UiTorrentAddResult>::err(
                EINVAL,
                "Invalid magnet URI (expected magnet:?xt=urn:btih:...)");
        }
        const std::string dir =
            save_dir.empty() ? cfg_mgr_->snapshot().general.save_dir
                             : std::string(save_dir);

        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& t : torrents_) {
            if (t.infohash == parsed->infohash) {
                return jumpup::common::Result<
                    jumpup::ui::UiTorrentAddResult>::ok(
                    {t.id, t.infohash, t.name, t.save_dir, true});
            }
        }
        jumpup::stats::TorrentTelemetrySnapshot t{};
        t.id = parsed->infohash;
        t.infohash = parsed->infohash;
        t.name = parsed->name + " [SIMULATED]";
        t.state = "downloading";
        t.save_dir = dir;
        t.total_bytes = 256ULL * 1024ULL * 1024ULL;
        t.verified_bytes = 0;
        t.progress = 0.0;
        t.paused = false;
        torrents_.push_back(t);
        recompute_peers_locked();
        if (alerts_ != nullptr) {
            alerts_->push_alert(jumpup::diag::AlertSeverity::Info, "preview",
                                "TORRENT_ADDED",
                                "Simulated magnet added: " + t.name);
        }
        return jumpup::common::Result<jumpup::ui::UiTorrentAddResult>::ok(
            {t.id, t.infohash, t.name, t.save_dir, false});
    }

    jumpup::common::Result<void> pause_torrent(
        std::string_view id_or_infohash) override {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& t : torrents_) {
            if (t.id == id_or_infohash || t.infohash == id_or_infohash) {
                t.paused = true;
                t.state = "paused";
                t.dl_rate = 0.0;
                t.ul_rate = 0.0;
                t.active_peers = 0;
                t.peers_by_wan.clear();
                t.eta_sec = -1;
                return jumpup::common::Result<void>::ok();
            }
        }
        return jumpup::common::Result<void>::err(ENOENT, "Torrent not found");
    }

    jumpup::common::Result<void> resume_torrent(
        std::string_view id_or_infohash) override {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& t : torrents_) {
            if (t.id == id_or_infohash || t.infohash == id_or_infohash) {
                t.paused = false;
                t.state = (t.progress >= 1.0) ? "seeding" : "downloading";
                recompute_peers_locked();
                return jumpup::common::Result<void>::ok();
            }
        }
        return jumpup::common::Result<void>::err(ENOENT, "Torrent not found");
    }

    jumpup::common::Result<void> remove_torrent(
        std::string_view id_or_infohash,
        bool delete_files) override {
        (void)delete_files;
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto it = torrents_.begin(); it != torrents_.end(); ++it) {
            if (it->id == id_or_infohash || it->infohash == id_or_infohash) {
                torrents_.erase(it);
                return jumpup::common::Result<void>::ok();
            }
        }
        return jumpup::common::Result<void>::err(ENOENT, "Torrent not found");
    }

    std::pair<std::vector<double>, std::vector<double>> step(
        double dt_sec,
        const std::vector<jumpup::bw_meter::InterfaceBandwidth>& bw_snap) {
        const auto cfg = cfg_mgr_->snapshot();
        std::lock_guard<std::mutex> lock(mutex_);
        ++tick_count_;

        double total_weight = 0.0;
        std::vector<double> weights(fixtures_.size(), 0.0);
        for (std::size_t i = 0; i < fixtures_.size(); ++i) {
            jumpup::config::InterfacePolicyConfig pol{};
            if (const auto it = cfg.interfaces.find(fixtures_[i].info.name);
                it != cfg.interfaces.end()) {
                pol = it->second;
            }
            const bool cap_hit =
                (i < bw_snap.size()) && bw_snap[i].metered_cap_reached;
            if (pol.enabled && !cap_hit && pol.max_peers > 0u) {
                weights[i] =
                    fixtures_[i].cap_dl_mbps / std::max(1.0, pol.cost_weight);
                total_weight += weights[i];
            }
        }

        const bool any_enabled = (total_weight > 0.0);
        double agg_dl = 0.0;
        double agg_ul = 0.0;
        const double wave =
            0.85 + 0.25 * std::sin(static_cast<double>(tick_count_) * 0.4);

        for (auto& t : torrents_) {
            if (t.paused || !any_enabled) {
                t.dl_rate = 0.0;
                t.ul_rate = 0.0;
                t.active_peers = 0;
                t.peers_by_wan.clear();
                t.eta_sec = -1;
                if (!any_enabled && !t.paused) {
                    t.state = "paused_all_wans_down";
                }
                continue;
            }
            if (t.verified_bytes >= t.total_bytes && t.total_bytes > 0u) {
                t.progress = 1.0;
                t.state = "seeding";
                t.dl_rate = 0.0;
                t.ul_rate = 1.8e6 * wave;
                t.eta_sec = 0;
            } else {
                t.state = "downloading";
                t.dl_rate =
                    (14.0e6 * wave) * std::min(1.0, total_weight / 180.0);
                t.ul_rate = 1.2e6 * wave;
                const uint64_t add = static_cast<uint64_t>(t.dl_rate * dt_sec);
                t.verified_bytes =
                    std::min(t.total_bytes, t.verified_bytes + add);
                if (t.total_bytes > 0u) {
                    t.progress = static_cast<double>(t.verified_bytes) /
                                 static_cast<double>(t.total_bytes);
                }
                if (t.verified_bytes >= t.total_bytes) {
                    t.progress = 1.0;
                    t.state = "seeding";
                    t.eta_sec = 0;
                } else if (t.dl_rate > 100.0) {
                    t.eta_sec = static_cast<int64_t>(
                        static_cast<double>(t.total_bytes - t.verified_bytes) /
                        t.dl_rate);
                } else {
                    t.eta_sec = -1;
                }
            }
            agg_dl += t.dl_rate;
            agg_ul += t.ul_rate;
        }
        recompute_peers_locked();

        std::vector<double> dl_bps(fixtures_.size(), 0.0);
        std::vector<double> ul_bps(fixtures_.size(), 0.0);
        for (std::size_t i = 0; i < fixtures_.size(); ++i) {
            const double share =
                (total_weight > 0.0) ? (weights[i] / total_weight) : 0.0;
            dl_bps[i] = agg_dl * share;
            ul_bps[i] = agg_ul * share;
        }
        return {std::move(dl_bps), std::move(ul_bps)};
    }

    void sync_policy() {
        std::lock_guard<std::mutex> lock(mutex_);
        recompute_peers_locked();
    }

private:
    void recompute_peers_locked() {
        const auto cfg = cfg_mgr_->snapshot();
        std::vector<std::pair<std::string, uint32_t>> active_wans;
        for (const auto& f : fixtures_) {
            jumpup::config::InterfacePolicyConfig pol{};
            if (const auto it = cfg.interfaces.find(f.info.name);
                it != cfg.interfaces.end()) {
                pol = it->second;
            }
            if (pol.enabled && pol.max_peers > 0u) {
                const uint32_t target = std::max<uint32_t>(
                    1u,
                    std::min<uint32_t>(
                        pol.max_peers,
                        static_cast<uint32_t>(std::round(
                            f.cap_dl_mbps /
                            (15.0 * std::max(1.0, pol.cost_weight))))));
                active_wans.emplace_back(f.info.name, target);
            }
        }
        for (auto& t : torrents_) {
            t.peers_by_wan.clear();
            t.active_peers = 0;
            if (t.paused || active_wans.empty()) {
                continue;
            }
            for (const auto& [wname, cnt] : active_wans) {
                t.peers_by_wan.emplace(wname, cnt);
                t.active_peers += cnt;
            }
        }
    }

    std::shared_ptr<jumpup::config::ConfigManager> cfg_mgr_;
    jumpup::diag::AlertRingBuffer* alerts_;
    std::vector<PreviewWanFixture> fixtures_;
    mutable std::mutex mutex_{};
    std::vector<jumpup::stats::TorrentTelemetrySnapshot> torrents_{};
    uint64_t tick_count_ = 0;
};

int run_preview_mode(std::shared_ptr<jumpup::config::ConfigManager> cfg_mgr,
                     const std::string& bind_ip,
                     uint16_t port) {
    // Seed default policies for preview WAN fixtures if absent in config.
    {
        auto cur = cfg_mgr->snapshot();
        if (cur.interfaces.find("enp63s0") == cur.interfaces.end()) {
            (void)cfg_mgr->update_interface_policy(
                "enp63s0", {.enabled = true, .cost_weight = 1.0, .max_peers = 64, .target_peers = 16});
        }
        if (cur.interfaces.find("wlan0") == cur.interfaces.end()) {
            (void)cfg_mgr->update_interface_policy(
                "wlan0", {.enabled = true, .cost_weight = 1.2, .max_peers = 48, .target_peers = 12});
        }
        if (cur.interfaces.find("usb0") == cur.interfaces.end()) {
            (void)cfg_mgr->update_interface_policy(
                "usb0", {.enabled = true, .cost_weight = 1.5, .max_peers = 32, .target_peers = 8});
        }
        if (cur.interfaces.find("wwan0") == cur.interfaces.end()) {
            (void)cfg_mgr->update_interface_policy(
                "wwan0",
                {.enabled = true,
                 .is_metered = true,
                 .metered_limit_bytes = 5000ULL * 1048576ULL,
                 .cost_weight = 3.0,
                 .max_peers = 16,
                 .target_peers = 4,
                 .outbound_only = true});
        }
    }

    jumpup::diag::Logger logger;
    logger.add_sink(std::make_shared<jumpup::diag::ConsoleLogSink>(std::cerr));
    jumpup::diag::AlertRingBuffer alerts(256);
    alerts.push_alert(
        jumpup::diag::AlertSeverity::Warning, "preview", "PREVIEW_MODE",
        "Simulated multi-WAN telemetry active; not real multi-WAN networking.");
    alerts.push_alert(
        jumpup::diag::AlertSeverity::Info, "health_mon", "WAN_UP",
        "Simulated interface enp63s0 is UP_HEALTHY (11.4 ms RTT)", "enp63s0");
    alerts.push_alert(
        jumpup::diag::AlertSeverity::Info, "bw_meter", "METERED_POLICY",
        "Simulated interface wwan0 metered cap configured (5000 MB)", "wwan0");

    auto fixtures = make_preview_fixtures();
    PreviewDiscoverAdapter disc(cfg_mgr, fixtures);
    PreviewHealthAdapter health(cfg_mgr, fixtures);
    PreviewBwAdapter bw(cfg_mgr, fixtures);
    PreviewTorrentEngineSim engine_sim(cfg_mgr, &alerts, fixtures);

    jumpup::peer_sched::PeerScheduler peer_sched(cfg_mgr, &logger);
    jumpup::piece_sched::PieceScheduler piece_sched({}, &logger);
    jumpup::verifier::Verifier verifier(&alerts, &logger);
    jumpup::recovery_mgr::RecoveryManager recovery_mgr(
        nullptr, cfg_mgr, &health, &disc, &logger, &alerts);
    jumpup::diag::DiagnosticCollector diag_col(&alerts, nullptr, nullptr);

    peer_sched.set_warmup_factor_provider(
        [&](std::string_view ifname, std::chrono::steady_clock::time_point now)
            -> std::optional<double> {
            return recovery_mgr.warmup_weight_factor(ifname, now);
        });

    auto sync_components = [&]() {
        const auto dsnap = disc.snapshot();
        const auto hsnap = health.snapshot();
        const auto bsnap = bw.snapshot();
        recovery_mgr.seed_interfaces(dsnap);
        recovery_mgr.seed_health(hsnap);
        recovery_mgr.on_bandwidth_snapshot(bsnap);
        peer_sched.on_config_updated(cfg_mgr->snapshot());
        peer_sched.on_interfaces_updated(dsnap);
        peer_sched.on_health_updated(hsnap);
        peer_sched.on_bandwidth_updated(bsnap);
        peer_sched.tick();
        engine_sim.sync_policy();
    };
    sync_components();

    jumpup::stats::StatsDependencies sdeps{};
    sdeps.config_mgr = cfg_mgr;
    sdeps.net_discover = &disc;
    sdeps.health_mon = &health;
    sdeps.bw_meter = &bw;
    sdeps.peer_sched = &peer_sched;
    sdeps.piece_sched = &piece_sched;
    sdeps.recovery_mgr = &recovery_mgr;
    sdeps.verifier = &verifier;
    sdeps.alerts = &alerts;
    sdeps.diag_collector = &diag_col;
    sdeps.engine_provider = &engine_sim;

    jumpup::stats::StatsAggregator stats(std::move(sdeps));
    stats.tick();

    jumpup::ui::UiDependencies udeps{};
    udeps.config_mgr = cfg_mgr;
    udeps.stats = &stats;
    udeps.torrent_ctrl = &engine_sim;
    udeps.logger = &logger;
    udeps.on_policy_changed = sync_components;

    jumpup::ui::UiServerOptions uopts{};
    uopts.bind = bind_ip;
    uopts.port = port;
    uopts.preview_mode = true;

    jumpup::ui::UiServer server(std::move(udeps), std::move(uopts));
    const auto sres = server.start();
    if (!sres) {
        std::cerr << "Failed to start UI server: " << sres.error().message
                  << '\n';
        return 1;
    }

    std::cout << "========================================================================\n"
              << "  JUMPUP UI PREVIEW MODE (SIMULATED TELEMETRY ONLY)\n"
              << "  Simulated multi-WAN fixtures (enp63s0, wlan0, usb0, wwan0) and\n"
              << "  in-memory torrent controls; NOT real multi-WAN networking.\n"
              << "  Dashboard URL: " << server.base_url() << "\n"
              << "  Press Ctrl+C to stop.\n"
              << "========================================================================\n"
              << std::flush;

    while (!g_stop_requested.load(std::memory_order_acquire)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        if (g_stop_requested.load(std::memory_order_acquire)) {
            break;
        }
        health.bump_tick();
        const auto [dl_bps, ul_bps] = engine_sim.step(0.5, bw.snapshot());
        bw.update_rates(dl_bps, ul_bps, 0.5);
        const auto hsnap = health.snapshot();
        const auto bsnap = bw.snapshot();
        recovery_mgr.seed_health(hsnap);
        recovery_mgr.on_bandwidth_snapshot(bsnap);
        peer_sched.on_health_updated(hsnap);
        peer_sched.on_bandwidth_updated(bsnap);
        peer_sched.tick();
    }

    server.stop();
    return 0;
}

int run_live_readonly_mode(
    std::shared_ptr<jumpup::config::ConfigManager> cfg_mgr,
    const std::string& bind_ip,
    uint16_t port) {
    jumpup::diag::Logger logger;
    logger.add_sink(std::make_shared<jumpup::diag::ConsoleLogSink>(std::cerr));
    jumpup::diag::AlertRingBuffer alerts(256);

    auto pal_disc = jumpup::platform::create_net_discovery();
    if (!pal_disc) {
        std::cerr << "Failed to create platform net discovery: "
                  << pal_disc.error().message << '\n';
        return 1;
    }
    auto pal_probe = jumpup::platform::create_probe_transport();
    if (!pal_probe) {
        std::cerr << "Failed to create platform probe transport: "
                  << pal_probe.error().message << '\n';
        return 1;
    }
    auto pal_bw = jumpup::platform::create_bw_counters();
    if (!pal_bw) {
        std::cerr << "Failed to create platform bw counters: "
                  << pal_bw.error().message << '\n';
        return 1;
    }

    jumpup::net_discover::NetDiscoveryOptions disc_opts{};
    disc_opts.poll_interval_ms = 2000;
    disc_opts.include_loopback = false;
    disc_opts.detect_host_manager = true;
    disc_opts.run_initial_refresh_on_start = true;

    jumpup::net_discover::NetDiscover net_discover(
        std::move(pal_disc.value()), cfg_mgr, &logger, &alerts, nullptr,
        disc_opts);

    std::shared_ptr<jumpup::platform::IProbeTransport> probe_shared(
        std::move(pal_probe.value()));
    jumpup::health_mon::HealthMonitor health_mon(
        std::move(probe_shared), cfg_mgr, &logger, &alerts);

    std::shared_ptr<jumpup::platform::IBwCounters> bw_shared(
        std::move(pal_bw.value()));
    jumpup::bw_meter::BwMeter bw_meter(
        std::move(bw_shared), cfg_mgr, &logger, &alerts);

    jumpup::peer_sched::PeerScheduler peer_sched(cfg_mgr, &logger);
    jumpup::piece_sched::PieceScheduler piece_sched({}, &logger);
    jumpup::verifier::Verifier verifier(&alerts, &logger);
    jumpup::recovery_mgr::RecoveryManager recovery_mgr(
        nullptr, cfg_mgr, &health_mon, &net_discover, &logger, &alerts);
    jumpup::diag::DiagnosticCollector diag_col(&alerts, nullptr, nullptr);

    peer_sched.set_warmup_factor_provider(
        [&](std::string_view ifname, std::chrono::steady_clock::time_point now)
            -> std::optional<double> {
            return recovery_mgr.warmup_weight_factor(ifname, now);
        });

    auto to_platform_vec =
        [](const std::vector<jumpup::net_discover::DiscoveredInterface>& snap) {
            std::vector<jumpup::platform::PlatformInterfaceInfo> out;
            out.reserve(snap.size());
            for (const auto& d : snap) {
                out.push_back(d.platform_info);
            }
            return out;
        };

    const auto disc_sub = net_discover.subscribe(
        [&](const jumpup::net_discover::NetDiscoveryEvent& ev) {
            const auto pinfos = to_platform_vec(ev.snapshot);
            health_mon.on_interfaces_updated(pinfos);
            bw_meter.on_interfaces_updated(pinfos);
            peer_sched.on_interfaces_updated(ev.snapshot);
        });

    const auto health_sub = health_mon.subscribe_detailed(
        [&](const jumpup::health_mon::HealthTransitionEvent& ev) {
            peer_sched.on_health_transition(ev);
        });

    if (const auto r = net_discover.start(); !r) {
        std::cerr << "NetDiscover::start failed: " << r.error().message << '\n';
        net_discover.unsubscribe(disc_sub);
        health_mon.unsubscribe(health_sub);
        return 1;
    }

    {
        const auto dsnap = net_discover.snapshot();
        const auto pinfos = to_platform_vec(dsnap);
        health_mon.on_interfaces_updated(pinfos);
        bw_meter.on_interfaces_updated(pinfos);
        peer_sched.on_interfaces_updated(dsnap);
        recovery_mgr.seed_interfaces(dsnap);
    }

    (void)bw_meter.sample_once();

    recovery_mgr.seed_health(health_mon.snapshot());
    recovery_mgr.on_bandwidth_snapshot(bw_meter.snapshot());
    peer_sched.on_health_updated(health_mon.snapshot());
    peer_sched.on_bandwidth_updated(bw_meter.snapshot());
    peer_sched.tick();

    if (const auto r = health_mon.start(); !r) {
        std::cerr << "HealthMonitor::start failed: " << r.error().message
                  << '\n';
        net_discover.unsubscribe(disc_sub);
        health_mon.unsubscribe(health_sub);
        net_discover.stop();
        return 1;
    }
    if (const auto r = bw_meter.start(); !r) {
        std::cerr << "BwMeter::start failed: " << r.error().message << '\n';
        health_mon.stop();
        net_discover.unsubscribe(disc_sub);
        health_mon.unsubscribe(health_sub);
        net_discover.stop();
        return 1;
    }
    recovery_mgr.start();

    jumpup::stats::StatsDependencies sdeps{};
    sdeps.config_mgr = cfg_mgr;
    sdeps.net_discover = &net_discover;
    sdeps.health_mon = &health_mon;
    sdeps.bw_meter = &bw_meter;
    sdeps.peer_sched = &peer_sched;
    sdeps.piece_sched = &piece_sched;
    sdeps.recovery_mgr = &recovery_mgr;
    sdeps.verifier = &verifier;
    sdeps.alerts = &alerts;
    sdeps.diag_collector = &diag_col;
    sdeps.engine_provider = nullptr;

    jumpup::stats::StatsAggregator stats(std::move(sdeps));
    stats.tick();

    jumpup::ui::UiDependencies udeps{};
    udeps.config_mgr = cfg_mgr;
    udeps.stats = &stats;
    udeps.torrent_ctrl = nullptr;
    udeps.logger = &logger;
    udeps.on_policy_changed = [&]() {
        peer_sched.on_config_updated(cfg_mgr->snapshot());
        peer_sched.tick();
    };

    jumpup::ui::UiServerOptions uopts{};
    uopts.bind = bind_ip;
    uopts.port = port;
    uopts.preview_mode = false;

    jumpup::ui::UiServer server(std::move(udeps), std::move(uopts));
    const auto sres = server.start();
    if (!sres) {
        std::cerr << "Failed to start UI server: " << sres.error().message
                  << '\n';
        recovery_mgr.stop();
        bw_meter.stop();
        health_mon.stop();
        health_mon.unsubscribe(health_sub);
        net_discover.unsubscribe(disc_sub);
        net_discover.stop();
        return 1;
    }

    std::cout << "JumpUp Web UI (read-only host NIC telemetry; no torrent engine attached)\n"
              << "Listening on: " << server.base_url() << "\n"
              << "Press Ctrl+C to stop.\n"
              << std::flush;

    while (!g_stop_requested.load(std::memory_order_acquire)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        if (g_stop_requested.load(std::memory_order_acquire)) {
            break;
        }
        const auto hsnap = health_mon.snapshot();
        const auto bsnap = bw_meter.snapshot();
        recovery_mgr.on_bandwidth_snapshot(bsnap);
        peer_sched.on_health_updated(hsnap);
        peer_sched.on_bandwidth_updated(bsnap);
        peer_sched.tick();
    }

    server.stop();
    recovery_mgr.stop();
    bw_meter.stop();
    health_mon.stop();
    health_mon.unsubscribe(health_sub);
    net_discover.unsubscribe(disc_sub);
    net_discover.stop();
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    std::optional<std::string> cli_bind;
    std::optional<uint16_t> cli_port;
    std::optional<std::filesystem::path> config_path;
    bool preview_mode = false;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        auto next_val =
            [&](std::string_view flag) -> std::optional<std::string_view> {
            if (i + 1 >= argc) {
                std::cerr << "Missing value for " << flag << '\n';
                return std::nullopt;
            }
            return std::string_view(argv[++i]);
        };

        if (arg == "-h" || arg == "--help") {
            print_usage(std::cout);
            return 0;
        }
        if (arg == "-v" || arg == "--version") {
            std::cout << "jumpup_ui_preview 0.1.0\n";
            return 0;
        }
        if (arg == "--preview") {
            preview_mode = true;
        } else if (arg == "--ui-bind") {
            auto v = next_val(arg);
            if (!v) return 1;
            cli_bind = std::string(*v);
        } else if (arg == "--ui-port") {
            auto v = next_val(arg);
            if (!v) return 1;
            const auto p = parse_cli_port(*v);
            if (!p.has_value()) {
                std::cerr << "Invalid --ui-port '" << *v
                          << "': must be integer in [1, 65535]\n";
                return 1;
            }
            cli_port = *p;
        } else if (arg == "--config") {
            auto v = next_val(arg);
            if (!v) return 1;
            config_path = std::filesystem::path(std::string(*v));
        } else {
            std::cerr << "Unknown option: " << arg << '\n';
            print_usage(std::cerr);
            return 1;
        }
    }

    jumpup::config::JumpUpConfig cfg{};
    if (config_path.has_value()) {
        auto loaded = jumpup::config::load_config(*config_path);
        if (!loaded) {
            std::cerr << "Failed to load config '" << config_path->string()
                      << "': " << loaded.error().message << '\n';
            return 1;
        }
        cfg = std::move(loaded.value());
    }

    auto cfg_mgr_res =
        jumpup::config::ConfigManager::create_validated(std::move(cfg));
    if (!cfg_mgr_res) {
        std::cerr << "Invalid configuration: " << cfg_mgr_res.error().message
                  << '\n';
        return 1;
    }
    std::shared_ptr<jumpup::config::ConfigManager> cfg_mgr(
        std::move(cfg_mgr_res.value()));

    const auto cur_cfg = cfg_mgr->snapshot();
    const std::string bind_ip = cli_bind.value_or(cur_cfg.ui.bind);
    const uint16_t port = cli_port.value_or(cur_cfg.ui.port);
    if (port == 0u) {
        std::cerr << "UI port must be in [1, 65535]\n";
        return 1;
    }

    std::signal(SIGINT, handle_signal);
    std::signal(SIGTERM, handle_signal);

    if (preview_mode) {
        return run_preview_mode(std::move(cfg_mgr), bind_ip, port);
    }
    return run_live_readonly_mode(std::move(cfg_mgr), bind_ip, port);
}
