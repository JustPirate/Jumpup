#include "jumpup/health_mon/health_mon.hpp"

#include "jumpup/platform/platform.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <future>
#include <system_error>
#include <utility>

namespace jumpup::health_mon {

namespace {

std::string policy_lookup_key(const platform::PlatformInterfaceInfo& info) {
    return !info.name.empty() ? info.name : info.native_id;
}

bool has_usable_ip(const platform::PlatformInterfaceInfo& info) noexcept {
    return !info.ipv4_addrs.empty() || !info.ipv6_addrs.empty();
}

bool is_link_local_ipv6(std::string_view addr) noexcept {
    if (addr.size() < 5u) {
        return false;
    }
    auto lower_ch = [](char c) {
        return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    };
    return lower_ch(addr[0]) == 'f' && lower_ch(addr[1]) == 'e' &&
           lower_ch(addr[2]) == '8' && lower_ch(addr[3]) == '0' &&
           addr[4] == ':';
}

std::optional<std::string> select_source_ip(
    const platform::PlatformInterfaceInfo& info,
    platform::AddressFamily target_family) {
    auto pick_v4 = [&]() -> std::optional<std::string> {
        if (!info.ipv4_addrs.empty()) {
            return info.ipv4_addrs.front().address;
        }
        return std::nullopt;
    };
    auto pick_v6 = [&]() -> std::optional<std::string> {
        for (const auto& ip : info.ipv6_addrs) {
            if (!is_link_local_ipv6(ip.address)) {
                return ip.address;
            }
        }
        if (!info.ipv6_addrs.empty()) {
            return info.ipv6_addrs.front().address;
        }
        return std::nullopt;
    };

    if (target_family == platform::AddressFamily::IPv4) {
        return pick_v4();
    }
    if (target_family == platform::AddressFamily::IPv6) {
        return pick_v6();
    }
    if (auto v4 = pick_v4()) {
        return v4;
    }
    return pick_v6();
}

struct ProbeJob {
    std::string key{};
    std::string ifname{};
    std::string native_id{};
    uint32_t ifindex = 0;
    uint32_t fwmark = 0;
    platform::PlatformInterfaceInfo info{};
    std::size_t target_cursor = 0;
    std::vector<platform::ProbeTarget> targets{};
    std::chrono::milliseconds timeout{1500};
};

struct ProbeJobResult {
    std::string key{};
    bool round_success = false;
    double rtt_ms = 0.0;
    int last_err_no = 0;
    std::string last_error{};
    std::size_t next_cursor = 0;
    std::chrono::steady_clock::time_point timestamp{};
};

ProbeJobResult execute_probe_job(
    const std::shared_ptr<platform::IProbeTransport>& transport,
    const ProbeJob& job) {
    ProbeJobResult out{};
    out.key = job.key;
    out.next_cursor = job.target_cursor;
    out.timestamp = std::chrono::steady_clock::now();

    if (job.targets.empty()) {
        out.last_err_no = static_cast<int>(std::errc::invalid_argument);
        out.last_error = "no valid probe targets configured";
        return out;
    }

    bool any_family_matched = false;
    const std::size_t n = job.targets.size();
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t idx = (job.target_cursor + i) % n;
        const auto& target = job.targets[idx];

        const auto src_ip = select_source_ip(job.info, target.family);
        if (!src_ip.has_value()) {
            continue;
        }
        any_family_matched = true;

        const auto res = transport->probe(target, job.native_id, job.fwmark,
                                          job.timeout, *src_ip);
        if (res.has_value()) {
            const auto& sample = res.value();
            if (sample.success) {
                out.round_success = true;
                out.rtt_ms = sample.rtt_ms;
                out.next_cursor = idx;
                out.timestamp = sample.timestamp.time_since_epoch().count() != 0
                                    ? sample.timestamp
                                    : std::chrono::steady_clock::now();
                return out;
            }
            out.last_err_no = sample.err_no;
            out.last_error = sample.error_message;
            out.timestamp = sample.timestamp.time_since_epoch().count() != 0
                                ? sample.timestamp
                                : std::chrono::steady_clock::now();
        } else {
            out.last_err_no = res.error().err_no;
            out.last_error = res.error().message;
        }
    }

    if (!any_family_matched) {
        out.last_err_no =
            static_cast<int>(std::errc::address_family_not_supported);
        out.last_error =
            "no interface IP address matching configured probe targets";
    }
    return out;
}

}  // namespace

HealthMonitor::HealthMonitor(
    std::shared_ptr<platform::IProbeTransport> transport,
    std::shared_ptr<config::ConfigManager> config_mgr,
    diag::Logger* logger,
    diag::AlertRingBuffer* alerts,
    HealthMonitorOptions options,
    std::shared_ptr<platform::INetDiscovery> discovery)
    : transport_(std::move(transport)),
      config_mgr_(std::move(config_mgr)),
      logger_(logger),
      alerts_(alerts),
      options_(std::move(options)),
      discovery_(std::move(discovery)) {
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (config_mgr_) {
            cached_config_ = config_mgr_->snapshot();
            last_seen_config_gen_ = config_mgr_->generation();
        }
        rebuild_targets_locked();
    }
    if (config_mgr_) {
        config_sub_id_ = config_mgr_->subscribe(
            [this](const config::ConfigChangeEvent& ev) {
                handle_config_event(ev);
            });
    }
}

HealthMonitor::~HealthMonitor() {
    stop();
    if (config_mgr_ && config_sub_id_ != 0u) {
        config_mgr_->unsubscribe(config_sub_id_);
        config_sub_id_ = 0;
    }
}

common::Result<std::unique_ptr<HealthMonitor>> HealthMonitor::create(
    std::shared_ptr<config::ConfigManager> config_mgr,
    diag::Logger* logger,
    diag::AlertRingBuffer* alerts,
    HealthMonitorOptions options) {
    auto transport_res = platform::create_probe_transport();
    if (!transport_res) {
        return common::Result<std::unique_ptr<HealthMonitor>>::err(
            transport_res.error());
    }
    std::shared_ptr<platform::IProbeTransport> shared_transport(
        std::move(transport_res.value()));
    return common::Result<std::unique_ptr<HealthMonitor>>::ok(
        std::make_unique<HealthMonitor>(std::move(shared_transport),
                                        std::move(config_mgr), logger, alerts,
                                        std::move(options)));
}

common::Result<void> HealthMonitor::start() {
    std::lock_guard<std::mutex> lc_lock(lifecycle_mutex_);
    if (running_) {
        return common::Result<void>::ok();
    }
    if (!transport_) {
        return common::Result<void>::err(
            std::errc::invalid_argument,
            "HealthMonitor requires a non-null IProbeTransport");
    }

    if (config_mgr_) {
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            cached_config_ = config_mgr_->snapshot();
            last_seen_config_gen_ = config_mgr_->generation();
            rebuild_targets_locked();
        }
        if (config_sub_id_ == 0u) {
            config_sub_id_ = config_mgr_->subscribe(
                [this](const config::ConfigChangeEvent& ev) {
                    handle_config_event(ev);
                });
        }
    }

    if (discovery_) {
        auto enum_res = discovery_->enumerate_interfaces();
        if (enum_res) {
            on_interfaces_updated(enum_res.value());
        }
    }

    stop_requested_.store(false, std::memory_order_release);
    running_ = true;
    probe_thread_ = std::thread([this]() { probe_loop(); });

    if (logger_) {
        logger_->info("health_mon", "Health monitor started");
    }
    return common::Result<void>::ok();
}

void HealthMonitor::stop() {
    std::lock_guard<std::mutex> lc_lock(lifecycle_mutex_);
    if (!running_) {
        return;
    }

    stop_requested_.store(true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lk(wake_mutex_);
        wake_cv_.notify_all();
    }

    if (probe_thread_.joinable()) {
        probe_thread_.join();
    }

    running_ = false;
    if (logger_) {
        logger_->info("health_mon", "Health monitor stopped");
    }
}

void HealthMonitor::on_interfaces_updated(
    const std::vector<platform::PlatformInterfaceInfo>& interfaces) {
    PendingOutputs out;
    EmitScope emit_scope{*this, false};
    const auto now = std::chrono::steady_clock::now();

    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        std::map<std::string, InterfaceTrack> next_tracks;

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
            const std::string pkey = policy_lookup_key(info);
            config::InterfacePolicyConfig policy{};
            if (const auto pit = cached_config_.interfaces.find(pkey);
                pit != cached_config_.interfaces.end()) {
                policy = pit->second;
            }

            auto old_it = tracks_.find(key);
            InterfaceTrack track{};
            if (old_it != tracks_.end()) {
                track = std::move(old_it->second);
            } else {
                track.health.state = policy.enabled
                                         ? common::WanState::DOWN
                                         : common::WanState::DISABLED_BY_USER;
                track.health.state_changed_at = now;
            }

            const bool ifindex_changed =
                (old_it != tracks_.end()) &&
                (track.info.ifindex != info.ifindex);

            track.info = info;
            track.policy = policy;
            track.health.ifname =
                !info.name.empty() ? info.name : info.native_id;
            track.health.native_id = key;
            track.health.ifindex = info.ifindex;

            if (ifindex_changed &&
                common::is_active_wan_state(track.health.state)) {
                track.has_had_outage = true;
                track.health.consecutive_successes = 0;
                track.health.consecutive_failures = 0;
                track.health.consecutive_degraded = 0;
                record_transition(track, common::WanState::DOWN,
                                  "interface_recreated", now,
                                  diag::AlertSeverity::Warning,
                                  "interface_recreated",
                                  "Interface index changed; reset to DOWN", out);
            }

            if (!policy.enabled) {
                if (track.health.state != common::WanState::DISABLED_BY_USER) {
                    if (common::is_active_wan_state(track.health.state)) {
                        track.has_had_outage = true;
                    }
                    track.health.consecutive_successes = 0;
                    track.health.consecutive_failures = 0;
                    track.health.consecutive_degraded = 0;
                    record_transition(track, common::WanState::DISABLED_BY_USER,
                                      "disabled_by_user", now,
                                      diag::AlertSeverity::Info,
                                      "interface_disabled",
                                      "Interface disabled by user policy", out);
                }
            } else {
                if (track.health.state == common::WanState::DISABLED_BY_USER) {
                    record_transition(track, common::WanState::DOWN,
                                      "enabled_by_user", now,
                                      diag::AlertSeverity::Info,
                                      "interface_enabled",
                                      "Interface enabled by user policy", out);
                }
                const bool link_usable =
                    info.admin_up && info.carrier_up && has_usable_ip(info);
                if (!link_usable &&
                    track.health.state != common::WanState::DOWN) {
                    if (common::is_active_wan_state(track.health.state)) {
                        track.has_had_outage = true;
                        ++track.health.flap_count;
                        track.health.stability_score = std::max(
                            0.1, track.health.stability_score * 0.7 - 0.05);
                    }
                    track.health.consecutive_successes = 0;
                    track.health.consecutive_failures = 0;
                    track.health.consecutive_degraded = 0;
                    record_transition(track, common::WanState::DOWN,
                                      "link_unavailable", now,
                                      diag::AlertSeverity::Error, "link_down",
                                      "Interface link or IP address unavailable",
                                      out);
                }
            }

            next_tracks.emplace(key, std::move(track));
        }

        tracks_ = std::move(next_tracks);
        if (!out.transitions.empty()) {
            begin_emit_outputs_locked();
            emit_scope.active = true;
        } else if (emitting_threads_.empty()) {
            sync_published_healths_locked();
        }
    }

    emit_outputs(out);
}

common::Result<void> HealthMonitor::probe_once() {
    std::lock_guard<std::mutex> probe_lock(probe_mutex_);
    if (!transport_) {
        return common::Result<void>::err(
            std::errc::invalid_argument,
            "HealthMonitor requires a non-null IProbeTransport");
    }

    if (discovery_) {
        auto enum_res = discovery_->enumerate_interfaces();
        if (enum_res) {
            on_interfaces_updated(enum_res.value());
        }
    }

    const platform::PlatformCapabilities caps =
        options_.capabilities_override.has_value()
            ? *options_.capabilities_override
            : platform::platform_capabilities();

    std::vector<ProbeJob> jobs;
    config::HealthConfig health_cfg{};
    config::SchedulerConfig sched_cfg{};

    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        health_cfg = cached_config_.health;
        sched_cfg = cached_config_.scheduler;

        for (const auto& [key, track] : tracks_) {
            if (!track.policy.enabled) {
                continue;
            }
            if (track.info.type == platform::PlatformInterfaceType::Loopback) {
                continue;
            }
            if (!track.info.admin_up || !track.info.carrier_up ||
                !has_usable_ip(track.info)) {
                continue;
            }

            uint32_t fwmark = 0;
            if (caps.fwmark_supported && caps.has_elevation &&
                options_.use_fwmark_when_elevated) {
                if (track.policy.fwmark.has_value() &&
                    *track.policy.fwmark != 0u) {
                    fwmark = *track.policy.fwmark;
                } else if (track.info.ifindex > 0u) {
                    fwmark = common::mark_for_ifindex(
                                 static_cast<int>(track.info.ifindex))
                                 .value_or(0u);
                }
            }

            ProbeJob job{};
            job.key = key;
            job.ifname = track.health.ifname;
            job.native_id = track.health.native_id;
            job.ifindex = track.info.ifindex;
            job.fwmark = fwmark;
            job.info = track.info;
            job.target_cursor = track.target_cursor;
            job.targets = parsed_targets_;
            job.timeout =
                std::chrono::milliseconds(health_cfg.probe_timeout_ms);
            jobs.push_back(std::move(job));
        }
    }

    if (jobs.empty()) {
        return common::Result<void>::ok();
    }

    std::vector<ProbeJobResult> results(jobs.size());
    if (jobs.size() == 1u) {
        results[0] = execute_probe_job(transport_, jobs[0]);
    } else {
        std::vector<std::future<ProbeJobResult>> futures;
        futures.reserve(jobs.size() - 1u);
        for (std::size_t i = 1; i < jobs.size(); ++i) {
            futures.push_back(std::async(
                std::launch::async,
                [this, &job = jobs[i]]() {
                    return execute_probe_job(transport_, job);
                }));
        }
        results[0] = execute_probe_job(transport_, jobs[0]);
        for (std::size_t i = 1; i < jobs.size(); ++i) {
            results[i] = futures[i - 1u].get();
        }
    }

    PendingOutputs out;
    EmitScope emit_scope{*this, false};
    const auto now = std::chrono::steady_clock::now();
    const double rtt_alpha = std::clamp(options_.rtt_ewma_alpha, 0.05, 1.0);
    const double loss_alpha = std::clamp(options_.loss_ewma_alpha, 0.05, 1.0);

    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        health_cfg = cached_config_.health;
        sched_cfg = cached_config_.scheduler;

        const auto warmup_dur =
            options_.warmup_duration_override_ms.has_value()
                ? std::chrono::milliseconds(
                      *options_.warmup_duration_override_ms)
                : std::chrono::milliseconds(
                      static_cast<uint64_t>(sched_cfg.warmup_duration_sec) *
                      1000ULL);

        for (const auto& res : results) {
            auto it = tracks_.find(res.key);
            if (it == tracks_.end()) {
                continue;
            }
            InterfaceTrack& track = it->second;
            // Re-verify interface wasn't disabled or downed while probe ran.
            if (!track.policy.enabled ||
                track.health.state == common::WanState::DISABLED_BY_USER ||
                !track.info.admin_up || !track.info.carrier_up ||
                !has_usable_ip(track.info)) {
                continue;
            }

            ++track.health.total_probes;
            track.health.last_probe_at = res.timestamp;
            track.target_cursor = res.next_cursor;

            if (!res.round_success) {
                ++track.health.total_failures;
                ++track.health.consecutive_failures;
                track.health.consecutive_successes = 0;
                track.health.last_err_no = res.last_err_no;
                track.health.last_error = res.last_error;
                track.health.ewma_loss =
                    loss_alpha * 1.0 +
                    (1.0 - loss_alpha) * track.health.ewma_loss;

                if (track.health.consecutive_failures >=
                    health_cfg.down_failures) {
                    track.health.consecutive_degraded = 0;
                    if (track.health.state != common::WanState::DOWN) {
                        track.has_had_outage = true;
                        ++track.health.flap_count;
                        track.health.stability_score = std::max(
                            0.1, track.health.stability_score * 0.7 - 0.05);
                        record_transition(
                            track, common::WanState::DOWN,
                            "consecutive_probe_failures", now,
                            diag::AlertSeverity::Error, "wan_down",
                            "WAN failed consecutive reachability probes", out);
                    }
                } else if (track.health.state != common::WanState::DOWN &&
                           track.health.ewma_loss > health_cfg.degraded_loss) {
                    ++track.health.consecutive_degraded;
                    if (track.health.consecutive_degraded >=
                            options_.degraded_hysteresis_samples &&
                        track.health.state != common::WanState::DEGRADED) {
                        ++track.health.flap_count;
                        track.health.stability_score = std::max(
                            0.1, track.health.stability_score * 0.85 - 0.03);
                        record_transition(
                            track, common::WanState::DEGRADED,
                            "packet_loss_degraded", now,
                            diag::AlertSeverity::Warning, "wan_degraded",
                            "WAN packet loss exceeded degraded threshold", out);
                    }
                }
                continue;
            }

            // Probe round succeeded.
            ++track.health.consecutive_successes;
            track.health.consecutive_failures = 0;
            track.health.last_err_no = 0;
            track.health.last_error.clear();
            track.health.last_rtt_ms = res.rtt_ms;

            if (!track.has_rtt_sample) {
                track.health.ewma_rtt_ms = res.rtt_ms;
                track.health.ewma_jitter_ms = 0.0;
                track.has_rtt_sample = true;
            } else {
                const double diff =
                    std::abs(res.rtt_ms - track.health.ewma_rtt_ms);
                track.health.ewma_jitter_ms =
                    0.75 * track.health.ewma_jitter_ms + 0.25 * diff;
                track.health.ewma_rtt_ms =
                    rtt_alpha * res.rtt_ms +
                    (1.0 - rtt_alpha) * track.health.ewma_rtt_ms;
            }
            track.health.ewma_loss = (1.0 - loss_alpha) * track.health.ewma_loss;

            const bool metrics_degraded =
                (track.health.ewma_rtt_ms >
                 static_cast<double>(health_cfg.degraded_rtt_ms)) ||
                (track.health.ewma_loss > health_cfg.degraded_loss);
            const bool metrics_recovered =
                (track.health.ewma_rtt_ms <=
                 static_cast<double>(health_cfg.degraded_rtt_ms) * 0.85) &&
                (track.health.ewma_loss <= health_cfg.degraded_loss * 0.85);

            switch (track.health.state) {
                case common::WanState::DOWN: {
                    if (track.health.consecutive_successes >=
                        health_cfg.recovery_successes) {
                        if (track.has_had_outage && warmup_dur.count() > 0) {
                            track.health.warmup_until = now + warmup_dur;
                            track.health.consecutive_degraded = 0;
                            track.health.ewma_loss = 0.0;
                            record_transition(
                                track, common::WanState::WARMUP,
                                "outage_recovery_warmup", now,
                                diag::AlertSeverity::Info, "wan_warmup",
                                "WAN entered recovery warmup", out);
                        } else if (metrics_degraded) {
                            track.health.consecutive_degraded =
                                options_.degraded_hysteresis_samples;
                            record_transition(
                                track, common::WanState::DEGRADED,
                                "initial_metrics_degraded", now,
                                diag::AlertSeverity::Warning, "wan_degraded",
                                "WAN reachable with degraded metrics", out);
                        } else {
                            track.health.consecutive_degraded = 0;
                            track.health.ewma_loss = 0.0;
                            record_transition(
                                track, common::WanState::UP_HEALTHY,
                                "initial_healthy", now,
                                diag::AlertSeverity::Info, "wan_up_healthy",
                                "WAN reachability verified healthy", out);
                        }
                    }
                    break;
                }
                case common::WanState::WARMUP: {
                    if (metrics_degraded) {
                        ++track.health.consecutive_degraded;
                        if (track.health.consecutive_degraded >=
                            options_.degraded_hysteresis_samples) {
                            ++track.health.flap_count;
                            track.health.stability_score = std::max(
                                0.1, track.health.stability_score * 0.85 - 0.03);
                            record_transition(
                                track, common::WanState::DEGRADED,
                                "warmup_degraded", now,
                                diag::AlertSeverity::Warning, "wan_degraded",
                                "WAN degraded during warmup", out);
                        }
                    } else {
                        track.health.consecutive_degraded = 0;
                        if (now >= track.health.warmup_until) {
                            record_transition(
                                track, common::WanState::UP_HEALTHY,
                                "warmup_complete", now,
                                diag::AlertSeverity::Info, "wan_up_healthy",
                                "WAN warmup completed; now UP_HEALTHY", out);
                        }
                    }
                    break;
                }
                case common::WanState::UP_HEALTHY: {
                    if (metrics_degraded) {
                        ++track.health.consecutive_degraded;
                        if (track.health.consecutive_degraded >=
                            options_.degraded_hysteresis_samples) {
                            ++track.health.flap_count;
                            track.health.stability_score = std::max(
                                0.1, track.health.stability_score * 0.85 - 0.03);
                            record_transition(
                                track, common::WanState::DEGRADED,
                                "rtt_or_loss_degraded", now,
                                diag::AlertSeverity::Warning, "wan_degraded",
                                "WAN RTT or packet loss exceeded degraded threshold",
                                out);
                        }
                    } else {
                        track.health.consecutive_degraded = 0;
                        track.health.stability_score =
                            std::min(1.0, track.health.stability_score + 0.02);
                    }
                    break;
                }
                case common::WanState::DEGRADED: {
                    if (metrics_recovered &&
                        track.health.consecutive_successes >=
                            health_cfg.recovery_successes) {
                        track.health.consecutive_degraded = 0;
                        track.health.stability_score =
                            std::min(1.0, track.health.stability_score + 0.02);
                        record_transition(
                            track, common::WanState::UP_HEALTHY,
                            "metrics_recovered", now,
                            diag::AlertSeverity::Info, "wan_recovered",
                            "WAN metrics recovered to UP_HEALTHY", out);
                    }
                    break;
                }
                case common::WanState::DISABLED_BY_USER:
                    break;
            }
        }
        if (!out.transitions.empty()) {
            begin_emit_outputs_locked();
            emit_scope.active = true;
        } else if (emitting_threads_.empty()) {
            sync_published_healths_locked();
        }
    }

    emit_outputs(out);
    return common::Result<void>::ok();
}

std::vector<InterfaceHealth> HealthMonitor::snapshot() const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    std::vector<InterfaceHealth> out;
    if (emitting_threads_.empty() || is_emitting_on_this_thread_locked()) {
        out.reserve(tracks_.size());
        for (const auto& [key, track] : tracks_) {
            (void)key;
            out.push_back(track.health);
        }
    } else {
        out.reserve(published_healths_.size());
        for (const auto& [key, health] : published_healths_) {
            (void)key;
            out.push_back(health);
        }
    }
    return out;
}

std::optional<InterfaceHealth> HealthMonitor::interface_health(
    std::string_view ifname_or_native_id) const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    const std::string key(ifname_or_native_id);
    if (emitting_threads_.empty() || is_emitting_on_this_thread_locked()) {
        if (const auto it = tracks_.find(key); it != tracks_.end()) {
            return it->second.health;
        }
        for (const auto& [k, track] : tracks_) {
            (void)k;
            if (track.health.ifname == ifname_or_native_id ||
                track.health.native_id == ifname_or_native_id) {
                return track.health;
            }
        }
    } else {
        if (const auto it = published_healths_.find(key);
            it != published_healths_.end()) {
            return it->second;
        }
        for (const auto& [k, health] : published_healths_) {
            (void)k;
            if (health.ifname == ifname_or_native_id ||
                health.native_id == ifname_or_native_id) {
                return health;
            }
        }
    }
    return std::nullopt;
}

IHealthMonitor::SubscriptionId HealthMonitor::subscribe(
    HealthTransitionCallback cb) {
    if (!cb) {
        return 0;
    }
    std::lock_guard<std::mutex> lock(sub_mutex_);
    const SubscriptionId id = next_sub_id_++;
    simple_subs_.emplace(id, std::move(cb));
    return id;
}

IHealthMonitor::SubscriptionId HealthMonitor::subscribe_detailed(
    DetailedHealthCallback cb) {
    if (!cb) {
        return 0;
    }
    std::lock_guard<std::mutex> lock(sub_mutex_);
    const SubscriptionId id = next_sub_id_++;
    detailed_subs_.emplace(id, std::move(cb));
    return id;
}

void HealthMonitor::unsubscribe(SubscriptionId id) {
    if (id == 0u) {
        return;
    }
    std::lock_guard<std::mutex> lock(sub_mutex_);
    simple_subs_.erase(id);
    detailed_subs_.erase(id);
}

void HealthMonitor::handle_config_event(const config::ConfigChangeEvent& ev) {
    PendingOutputs out;
    EmitScope emit_scope{*this, false};
    const auto now = std::chrono::steady_clock::now();

    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (ev.generation <= last_seen_config_gen_) {
            return;
        }
        last_seen_config_gen_ = ev.generation;
        cached_config_ = ev.config;
        rebuild_targets_locked();

        for (auto& [key, track] : tracks_) {
            (void)key;
            const std::string pkey = policy_lookup_key(track.info);
            config::InterfacePolicyConfig next_policy{};
            if (const auto pit = cached_config_.interfaces.find(pkey);
                pit != cached_config_.interfaces.end()) {
                next_policy = pit->second;
            }
            track.policy = next_policy;

            if (!next_policy.enabled &&
                track.health.state != common::WanState::DISABLED_BY_USER) {
                if (common::is_active_wan_state(track.health.state)) {
                    track.has_had_outage = true;
                }
                track.health.consecutive_successes = 0;
                track.health.consecutive_failures = 0;
                track.health.consecutive_degraded = 0;
                record_transition(track, common::WanState::DISABLED_BY_USER,
                                  "disabled_by_user", now,
                                  diag::AlertSeverity::Info,
                                  "interface_disabled",
                                  "Interface disabled by user policy", out);
            } else if (next_policy.enabled &&
                       track.health.state ==
                           common::WanState::DISABLED_BY_USER) {
                record_transition(track, common::WanState::DOWN,
                                  "enabled_by_user", now,
                                  diag::AlertSeverity::Info,
                                  "interface_enabled",
                                  "Interface enabled by user policy", out);
            }
        }
        if (!out.transitions.empty()) {
            begin_emit_outputs_locked();
            emit_scope.active = true;
        } else if (emitting_threads_.empty()) {
            sync_published_healths_locked();
        }
    }

    emit_outputs(out);
}

void HealthMonitor::probe_loop() {
    bool first_iter = true;
    while (!stop_requested_.load(std::memory_order_acquire)) {
        if (!first_iter || options_.run_initial_probe_on_start) {
            (void)probe_once();
        }
        first_iter = false;

        uint32_t interval_ms = 2000;
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            interval_ms =
                std::max<uint32_t>(50u, cached_config_.health.probe_interval_ms);
        }

        std::unique_lock<std::mutex> lk(wake_mutex_);
        wake_cv_.wait_for(
            lk, std::chrono::milliseconds(interval_ms), [this]() {
                return stop_requested_.load(std::memory_order_acquire);
            });
    }
}

void HealthMonitor::rebuild_targets_locked() {
    parsed_targets_.clear();
    for (const auto& spec : cached_config_.health.probe_targets) {
        const auto res = parse_probe_target_spec(spec);
        if (res.has_value()) {
            parsed_targets_.push_back(res.value());
        } else if (logger_) {
            logger_->warn("health_mon", "Ignoring invalid probe target spec",
                          {{"spec", spec}, {"error", res.error().message}});
        }
    }
}

void HealthMonitor::record_transition(
    InterfaceTrack& track,
    common::WanState next_state,
    std::string reason,
    std::chrono::steady_clock::time_point now,
    diag::AlertSeverity alert_severity,
    std::string alert_code,
    std::string alert_msg,
    PendingOutputs& out) {
    const common::WanState old_state = track.health.state;
    if (old_state == next_state) {
        return;
    }
    track.health.state = next_state;
    track.health.state_changed_at = now;

    HealthTransitionEvent ev{};
    ev.ifname = track.health.ifname;
    ev.native_id = track.health.native_id;
    ev.old_state = old_state;
    ev.new_state = next_state;
    ev.reason = std::move(reason);
    ev.health = track.health;
    ev.timestamp = now;
    out.transitions.push_back(std::move(ev));

    out.alerts.push_back(PendingAlert{
        alert_severity,
        std::move(alert_code),
        std::move(alert_msg),
        track.health.ifname,
    });
}

void HealthMonitor::emit_outputs(const PendingOutputs& out) {
    if (out.transitions.empty() && out.alerts.empty()) {
        return;
    }

    if (alerts_) {
        for (const auto& a : out.alerts) {
            alerts_->push_alert(a.severity, "health_mon", a.code, a.message,
                                a.ifname);
        }
    }

    if (logger_) {
        for (const auto& ev : out.transitions) {
            logger_->info(
                "health_mon", "WAN health state transition",
                {{"ifname", ev.ifname},
                 {"old_state", std::string(common::to_string(ev.old_state))},
                 {"new_state", std::string(common::to_string(ev.new_state))},
                 {"reason", ev.reason}});
        }
    }

    std::vector<HealthTransitionCallback> simple_cbs;
    std::vector<DetailedHealthCallback> detailed_cbs;
    {
        std::lock_guard<std::mutex> lock(sub_mutex_);
        simple_cbs.reserve(simple_subs_.size());
        for (const auto& [id, cb] : simple_subs_) {
            (void)id;
            if (cb) {
                simple_cbs.push_back(cb);
            }
        }
        detailed_cbs.reserve(detailed_subs_.size());
        for (const auto& [id, cb] : detailed_subs_) {
            (void)id;
            if (cb) {
                detailed_cbs.push_back(cb);
            }
        }
    }

    for (const auto& ev : out.transitions) {
        for (const auto& cb : simple_cbs) {
            cb(ev.ifname, ev.old_state, ev.new_state);
        }
        for (const auto& cb : detailed_cbs) {
            cb(ev);
        }
    }
}

void HealthMonitor::sync_published_healths_locked() {
    published_healths_.clear();
    for (const auto& [key, track] : tracks_) {
        published_healths_.emplace(key, track.health);
    }
}

bool HealthMonitor::is_emitting_on_this_thread_locked() const {
    const auto tid = std::this_thread::get_id();
    return std::find(emitting_threads_.begin(), emitting_threads_.end(),
                     tid) != emitting_threads_.end();
}

void HealthMonitor::begin_emit_outputs_locked() {
    emitting_threads_.push_back(std::this_thread::get_id());
}

void HealthMonitor::end_emit_outputs() {
    std::lock_guard<std::mutex> lock(state_mutex_);
    const auto tid = std::this_thread::get_id();
    for (auto it = emitting_threads_.rbegin(); it != emitting_threads_.rend();
         ++it) {
        if (*it == tid) {
            emitting_threads_.erase(std::next(it).base());
            break;
        }
    }
    if (emitting_threads_.empty()) {
        sync_published_healths_locked();
    }
}

}  // namespace jumpup::health_mon
