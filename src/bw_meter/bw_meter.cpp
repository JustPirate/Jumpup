#include "jumpup/bw_meter/bw_meter.hpp"

#include "jumpup/platform/platform.hpp"

#include <algorithm>
#include <system_error>
#include <utility>

namespace jumpup::bw_meter {

namespace {

bool is_loopback_counter(const platform::InterfaceCounters& c) {
#if defined(__linux__)
    return c.native_id == "lo";
#elif defined(__APPLE__)
    return c.native_id == "lo0";
#else
    (void)c;
    return false;
#endif
}

}  // namespace

BwMeter::BwMeter(std::shared_ptr<platform::IBwCounters> counters,
                 std::shared_ptr<config::ConfigManager> config_mgr,
                 diag::Logger* logger,
                 diag::AlertRingBuffer* alerts,
                 BwMeterOptions options)
    : counters_(std::move(counters)),
      config_mgr_(std::move(config_mgr)),
      logger_(logger),
      alerts_(alerts),
      options_(options) {
    if (config_mgr_) {
        std::lock_guard<std::mutex> lock(state_mutex_);
        cached_config_ = config_mgr_->snapshot();
        last_seen_config_gen_ = config_mgr_->generation();
    }
}

BwMeter::~BwMeter() {
    stop();
}

common::Result<std::unique_ptr<BwMeter>> BwMeter::create(
    std::shared_ptr<config::ConfigManager> config_mgr,
    diag::Logger* logger,
    diag::AlertRingBuffer* alerts,
    BwMeterOptions options) {
    auto counters_res = platform::create_bw_counters();
    if (!counters_res) {
        return common::Result<std::unique_ptr<BwMeter>>::err(
            counters_res.error());
    }
    std::shared_ptr<platform::IBwCounters> shared_counters(
        std::move(counters_res.value()));
    return common::Result<std::unique_ptr<BwMeter>>::ok(
        std::make_unique<BwMeter>(std::move(shared_counters),
                                  std::move(config_mgr), logger, alerts,
                                  options));
}

common::Result<void> BwMeter::start() {
    std::lock_guard<std::mutex> lc_lock(lifecycle_mutex_);
    if (running_) {
        return common::Result<void>::ok();
    }
    if (!counters_) {
        return common::Result<void>::err(
            std::errc::invalid_argument,
            "BwMeter requires a non-null IBwCounters backend");
    }

    config::ConfigManager::SubscriptionId cfg_sub = 0;
    if (config_mgr_) {
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            cached_config_ = config_mgr_->snapshot();
            last_seen_config_gen_ = config_mgr_->generation();
        }
        cfg_sub = config_mgr_->subscribe(
            [this](const config::ConfigChangeEvent& ev) {
                handle_config_event(ev);
            });
    }

    config_sub_id_ = cfg_sub;
    stop_requested_.store(false, std::memory_order_release);
    running_ = true;
    sample_thread_ = std::thread([this]() { sample_loop(); });

    if (logger_) {
        logger_->info("bw_meter", "Bandwidth meter started");
    }
    return common::Result<void>::ok();
}

void BwMeter::stop() {
    std::lock_guard<std::mutex> lc_lock(lifecycle_mutex_);
    if (!running_) {
        return;
    }

    stop_requested_.store(true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lk(wake_mutex_);
        wake_cv_.notify_all();
    }

    if (config_mgr_ && config_sub_id_ != 0u) {
        config_mgr_->unsubscribe(config_sub_id_);
        config_sub_id_ = 0;
    }
    if (sample_thread_.joinable()) {
        sample_thread_.join();
    }

    running_ = false;
    if (logger_) {
        logger_->info("bw_meter", "Bandwidth meter stopped");
    }
}

common::Result<std::vector<InterfaceBandwidth>> BwMeter::sample_once() {
    if (!counters_) {
        return common::Result<std::vector<InterfaceBandwidth>>::err(
            std::errc::invalid_argument,
            "BwMeter requires a non-null IBwCounters backend");
    }

    auto read_res = counters_->read_all_counters();
    if (!read_res) {
        return common::Result<std::vector<InterfaceBandwidth>>::err(
            read_res.error());
    }

    const auto fallback_now = std::chrono::steady_clock::now();
    std::vector<PendingAlert> pending_alerts;
    std::vector<InterfaceBandwidth> snap;

    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        const double alpha =
            std::clamp(cached_config_.scheduler.ewma_alpha, 0.05, 1.0);
        const double init_cap =
            std::max(0.1, cached_config_.scheduler.initial_capacity_mbps);

        for (const auto& c : read_res.value()) {
            const std::string key = c.native_id;
            if (key.empty()) {
                continue;
            }

            std::string display_name = key;
            if (has_known_interfaces_) {
                const auto kit = known_interfaces_.find(key);
                if (kit == known_interfaces_.end()) {
                    // Check if loopback or untracked
                    if (!options_.include_loopback && is_loopback_counter(c)) {
                        continue;
                    }
                } else {
                    if (!options_.include_loopback &&
                        kit->second.type ==
                            platform::PlatformInterfaceType::Loopback) {
                        continue;
                    }
                    if (!kit->second.name.empty()) {
                        display_name = kit->second.name;
                    }
                }
            } else if (!options_.include_loopback && is_loopback_counter(c)) {
                continue;
            }

            auto& track = tracks_[key];
            const bool newly_created =
                track.bw.native_id.empty() && !track.has_baseline;
            track.bw.native_id = key;
            track.bw.ifname = display_name;
            track.bw.ifindex = c.ifindex;

            if (newly_created) {
                track.bw.ewma_dl_capacity_mbps = init_cap;
                track.bw.ewma_ul_capacity_mbps = init_cap;
                track.bw.available_dl_mbps = init_cap;
                track.bw.available_ul_mbps = init_cap;
            }

            apply_policy_to_track_locked(track);

            const auto sample_ts =
                c.timestamp.time_since_epoch().count() != 0 ? c.timestamp
                                                            : fallback_now;

            track.bw.total_rx_bytes = c.rx_bytes;
            track.bw.total_tx_bytes = c.tx_bytes;
            track.bw.rx_packets = c.rx_packets;
            track.bw.tx_packets = c.tx_packets;
            track.bw.rx_errors = c.rx_errors;
            track.bw.tx_errors = c.tx_errors;
            track.bw.rx_dropped = c.rx_dropped;
            track.bw.tx_dropped = c.tx_dropped;
            track.bw.last_sample_at = sample_ts;

            if (!track.has_baseline || track.prev_ifindex != c.ifindex) {
                track.has_baseline = true;
                track.prev_ifindex = c.ifindex;
                track.prev_raw_rx = c.rx_bytes;
                track.prev_raw_tx = c.tx_bytes;
                track.prev_ts = sample_ts;
                track.pending_torrent_rx = 0;
                track.pending_torrent_tx = 0;
                track.bw.rx_bps = 0.0;
                track.bw.tx_bps = 0.0;
                track.bw.torrent_rx_bps = 0.0;
                track.bw.torrent_tx_bps = 0.0;
                track.bw.background_rx_bps = 0.0;
                track.bw.background_tx_bps = 0.0;
                track.bw.dl_utilization = 0.0;
                track.bw.ul_utilization = 0.0;
                track.bw.available_dl_mbps = track.bw.ewma_dl_capacity_mbps;
                track.bw.available_ul_mbps = track.bw.ewma_ul_capacity_mbps;
                continue;
            }

            const double dt_sec =
                std::chrono::duration<double>(sample_ts - track.prev_ts).count();
            if (dt_sec <= 0.001) {
                // Guard against zero/tiny dt; keep previous rates without
                // corrupting baseline.
                continue;
            }

            const uint64_t rx_delta =
                compute_counter_delta(track.prev_raw_rx, c.rx_bytes, dt_sec);
            const uint64_t tx_delta =
                compute_counter_delta(track.prev_raw_tx, c.tx_bytes, dt_sec);

            const uint64_t tor_rx_delta = track.pending_torrent_rx;
            const uint64_t tor_tx_delta = track.pending_torrent_tx;

            track.prev_raw_rx = c.rx_bytes;
            track.prev_raw_tx = c.tx_bytes;
            track.prev_ts = sample_ts;
            track.pending_torrent_rx = 0;
            track.pending_torrent_tx = 0;

            track.bw.rx_bps = (static_cast<double>(rx_delta) * 8.0) / dt_sec;
            track.bw.tx_bps = (static_cast<double>(tx_delta) * 8.0) / dt_sec;
            track.bw.torrent_rx_bps =
                (static_cast<double>(tor_rx_delta) * 8.0) / dt_sec;
            track.bw.torrent_tx_bps =
                (static_cast<double>(tor_tx_delta) * 8.0) / dt_sec;
            track.bw.background_rx_bps =
                std::max(0.0, track.bw.rx_bps - track.bw.torrent_rx_bps);
            track.bw.background_tx_bps =
                std::max(0.0, track.bw.tx_bps - track.bw.torrent_tx_bps);

            if (track.bw.rx_bps >= options_.min_active_bps_for_capacity ||
                track.bw.torrent_rx_bps > 0.0) {
                const double observed_dl_mbps = track.bw.rx_bps / 1.0e6;
                track.bw.ewma_dl_capacity_mbps = std::max(
                    0.1, alpha * observed_dl_mbps +
                             (1.0 - alpha) * track.bw.ewma_dl_capacity_mbps);
            }
            if (track.bw.tx_bps >= options_.min_active_bps_for_capacity ||
                track.bw.torrent_tx_bps > 0.0) {
                const double observed_ul_mbps = track.bw.tx_bps / 1.0e6;
                track.bw.ewma_ul_capacity_mbps = std::max(
                    0.1, alpha * observed_ul_mbps +
                             (1.0 - alpha) * track.bw.ewma_ul_capacity_mbps);
            }

            const double bg_dl_mbps = track.bw.background_rx_bps / 1.0e6;
            const double bg_ul_mbps = track.bw.background_tx_bps / 1.0e6;
            track.bw.available_dl_mbps =
                std::max(0.0, track.bw.ewma_dl_capacity_mbps - bg_dl_mbps);
            track.bw.available_ul_mbps =
                std::max(0.0, track.bw.ewma_ul_capacity_mbps - bg_ul_mbps);

            track.bw.dl_utilization = std::clamp(
                (track.bw.rx_bps / 1.0e6) /
                    std::max(0.1, track.bw.ewma_dl_capacity_mbps),
                0.0, 1.0);
            track.bw.ul_utilization = std::clamp(
                (track.bw.tx_bps / 1.0e6) /
                    std::max(0.1, track.bw.ewma_ul_capacity_mbps),
                0.0, 1.0);

            if (track.bw.is_metered) {
                track.bw.metered_bytes_used += (rx_delta + tx_delta);
                const bool reached =
                    (track.bw.metered_limit_bytes > 0u) &&
                    (track.bw.metered_bytes_used >=
                     track.bw.metered_limit_bytes);
                track.bw.metered_cap_reached = reached;
                if (reached && !track.cap_alert_emitted) {
                    track.cap_alert_emitted = true;
                    pending_alerts.push_back(PendingAlert{
                        diag::AlertSeverity::Warning,
                        "metered_cap_reached",
                        "Metered interface data cap reached",
                        track.bw.ifname,
                    });
                }
            } else {
                track.bw.metered_cap_reached = false;
                track.cap_alert_emitted = false;
            }
        }

        snap = build_snapshot_locked();
    }

    emit_alerts(pending_alerts);
    return common::Result<std::vector<InterfaceBandwidth>>::ok(std::move(snap));
}

std::vector<InterfaceBandwidth> BwMeter::snapshot() const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    return build_snapshot_locked();
}

std::optional<InterfaceBandwidth> BwMeter::interface_snapshot(
    std::string_view ifname_or_native_id) const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    const std::string key = resolve_track_key_locked(ifname_or_native_id);
    if (const auto it = tracks_.find(key); it != tracks_.end()) {
        return it->second.bw;
    }
    return std::nullopt;
}

void BwMeter::record_torrent_bytes(std::string_view ifname,
                                   uint64_t rx_delta,
                                   uint64_t tx_delta) {
    if (ifname.empty() || (rx_delta == 0u && tx_delta == 0u)) {
        return;
    }
    std::lock_guard<std::mutex> lock(state_mutex_);
    const std::string key = resolve_track_key_locked(ifname);
    auto& track = tracks_[key];
    if (track.bw.native_id.empty()) {
        track.bw.native_id = key;
        track.bw.ifname = std::string(ifname);
        const double init_cap =
            std::max(0.1, cached_config_.scheduler.initial_capacity_mbps);
        track.bw.ewma_dl_capacity_mbps = init_cap;
        track.bw.ewma_ul_capacity_mbps = init_cap;
        track.bw.available_dl_mbps = init_cap;
        track.bw.available_ul_mbps = init_cap;
        apply_policy_to_track_locked(track);
    }
    track.bw.torrent_rx_bytes += rx_delta;
    track.bw.torrent_tx_bytes += tx_delta;
    track.pending_torrent_rx += rx_delta;
    track.pending_torrent_tx += tx_delta;
}

void BwMeter::on_interfaces_updated(
    const std::vector<platform::PlatformInterfaceInfo>& interfaces) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    has_known_interfaces_ = true;
    known_interfaces_.clear();

    const double init_cap =
        std::max(0.1, cached_config_.scheduler.initial_capacity_mbps);

    for (const auto& info : interfaces) {
        if (!options_.include_loopback &&
            info.type == platform::PlatformInterfaceType::Loopback) {
            continue;
        }
        const std::string key =
            !info.native_id.empty() ? info.native_id : info.name;
        if (key.empty()) {
            continue;
        }
        known_interfaces_.emplace(key, info);

        auto it = tracks_.find(key);
        if (it == tracks_.end()) {
            // Migrate any pre-recorded torrent track keyed by display name.
            if (!info.name.empty() && info.name != key) {
                if (auto by_name = tracks_.find(info.name);
                    by_name != tracks_.end()) {
                    InterfaceTrack migrated = std::move(by_name->second);
                    tracks_.erase(by_name);
                    it = tracks_.emplace(key, std::move(migrated)).first;
                }
            }
        }
        if (it == tracks_.end()) {
            InterfaceTrack fresh{};
            fresh.bw.native_id = key;
            fresh.bw.ifname = !info.name.empty() ? info.name : key;
            fresh.bw.ifindex = info.ifindex;
            fresh.bw.ewma_dl_capacity_mbps = init_cap;
            fresh.bw.ewma_ul_capacity_mbps = init_cap;
            fresh.bw.available_dl_mbps = init_cap;
            fresh.bw.available_ul_mbps = init_cap;
            apply_policy_to_track_locked(fresh);
            tracks_.emplace(key, std::move(fresh));
        } else {
            it->second.bw.native_id = key;
            it->second.bw.ifname = !info.name.empty() ? info.name : key;
            it->second.bw.ifindex = info.ifindex;
            apply_policy_to_track_locked(it->second);
        }
    }

    // Remove tracks for interfaces no longer present.
    for (auto it = tracks_.begin(); it != tracks_.end();) {
        if (known_interfaces_.find(it->first) == known_interfaces_.end()) {
            it = tracks_.erase(it);
        } else {
            ++it;
        }
    }
}

void BwMeter::reset_metered_usage(std::string_view ifname) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    const std::string key = resolve_track_key_locked(ifname);
    if (const auto it = tracks_.find(key); it != tracks_.end()) {
        it->second.bw.metered_bytes_used = 0;
        it->second.bw.metered_cap_reached = false;
        it->second.cap_alert_emitted = false;
    }
}

void BwMeter::handle_config_event(const config::ConfigChangeEvent& ev) {
    std::vector<PendingAlert> pending_alerts;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (ev.generation <= last_seen_config_gen_) {
            return;
        }
        last_seen_config_gen_ = ev.generation;
        cached_config_ = ev.config;

        for (auto& [key, track] : tracks_) {
            (void)key;
            apply_policy_to_track_locked(track);
            if (track.bw.metered_cap_reached && !track.cap_alert_emitted) {
                track.cap_alert_emitted = true;
                pending_alerts.push_back(PendingAlert{
                    diag::AlertSeverity::Warning,
                    "metered_cap_reached",
                    "Metered interface data cap reached",
                    track.bw.ifname,
                });
            }
        }
    }
    emit_alerts(pending_alerts);
}

void BwMeter::sample_loop() {
    while (!stop_requested_.load(std::memory_order_acquire)) {
        (void)sample_once();

        const uint32_t interval_ms =
            std::max<uint32_t>(50u, options_.sample_interval_ms);
        std::unique_lock<std::mutex> lk(wake_mutex_);
        wake_cv_.wait_for(
            lk, std::chrono::milliseconds(interval_ms), [this]() {
                return stop_requested_.load(std::memory_order_acquire);
            });
    }
}

std::string BwMeter::resolve_track_key_locked(
    std::string_view name_or_id) const {
    const std::string direct(name_or_id);
    if (tracks_.find(direct) != tracks_.end()) {
        return direct;
    }
    for (const auto& [k, info] : known_interfaces_) {
        if (info.name == name_or_id || info.native_id == name_or_id) {
            return k;
        }
    }
    for (const auto& [k, track] : tracks_) {
        if (track.bw.ifname == name_or_id || track.bw.native_id == name_or_id) {
            return k;
        }
    }
    return direct;
}

void BwMeter::apply_policy_to_track_locked(InterfaceTrack& track) const {
    config::InterfacePolicyConfig policy{};
    bool found = false;
    if (!track.bw.ifname.empty()) {
        if (const auto it = cached_config_.interfaces.find(track.bw.ifname);
            it != cached_config_.interfaces.end()) {
            policy = it->second;
            found = true;
        }
    }
    if (!found && !track.bw.native_id.empty()) {
        if (const auto it = cached_config_.interfaces.find(track.bw.native_id);
            it != cached_config_.interfaces.end()) {
            policy = it->second;
        }
    }
    track.bw.is_metered = policy.is_metered;
    track.bw.metered_limit_bytes = policy.metered_limit_bytes;
    if (policy.is_metered && policy.metered_limit_bytes > 0u) {
        track.bw.metered_cap_reached =
            (track.bw.metered_bytes_used >= policy.metered_limit_bytes);
        if (!track.bw.metered_cap_reached) {
            track.cap_alert_emitted = false;
        }
    } else {
        track.bw.metered_cap_reached = false;
        track.cap_alert_emitted = false;
    }
}

std::vector<InterfaceBandwidth> BwMeter::build_snapshot_locked() const {
    std::vector<InterfaceBandwidth> out;
    out.reserve(tracks_.size());
    for (const auto& [key, track] : tracks_) {
        (void)key;
        out.push_back(track.bw);
    }
    return out;
}

void BwMeter::emit_alerts(const std::vector<PendingAlert>& alerts_to_emit) {
    if (!alerts_ || alerts_to_emit.empty()) {
        return;
    }
    for (const auto& a : alerts_to_emit) {
        alerts_->push_alert(a.severity, "bw_meter", a.code, a.message,
                            a.ifname);
    }
}

}  // namespace jumpup::bw_meter
