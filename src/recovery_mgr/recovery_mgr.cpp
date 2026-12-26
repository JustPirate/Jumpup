#include "jumpup/recovery_mgr/recovery_mgr.hpp"

#include <algorithm>
#include <cctype>

namespace jumpup::recovery_mgr {

namespace {

bool is_link_local_v6(std::string_view addr) noexcept {
    if (addr.size() < 4) {
        return false;
    }
    auto lower = [](char c) -> char {
        return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    };
    return lower(addr[0]) == 'f' && lower(addr[1]) == 'e' &&
           (lower(addr[2]) == '8' || lower(addr[2]) == '9' ||
            lower(addr[2]) == 'a' || lower(addr[2]) == 'b');
}

std::vector<std::string> extract_ips(const net_discover::DiscoveredInterface& di) {
    std::vector<std::string> ips;
    for (const auto& p : di.platform_info.ipv4_addrs) {
        if (!p.address.empty()) {
            ips.push_back(p.address);
        }
    }
    for (const auto& p : di.platform_info.ipv6_addrs) {
        if (!p.address.empty() && !is_link_local_v6(p.address) && p.address != "::1") {
            ips.push_back(p.address);
        }
    }
    return ips;
}

}  // namespace

RecoveryManager::RecoveryManager(
    EngineControl* engine_ctrl,
    std::shared_ptr<config::ConfigManager> config_mgr,
    health_mon::IHealthMonitor* health_mon,
    net_discover::INetDiscoveryService* net_discover,
    diag::Logger* logger,
    diag::AlertRingBuffer* alerts,
    RecoveryManagerOptions options)
    : engine_ctrl_(engine_ctrl),
      config_mgr_(std::move(config_mgr)),
      health_mon_(health_mon),
      net_discover_(net_discover),
      logger_(logger),
      alerts_(alerts),
      options_(options),
      warmup_duration_sec_(options.default_warmup_duration_sec) {
    if (config_mgr_) {
        const auto snap = config_mgr_->snapshot();
        std::lock_guard<std::mutex> lock(mutex_);
        last_config_gen_ = config_mgr_->generation();
        warmup_duration_sec_ = snap.scheduler.warmup_duration_sec;
    }
}

RecoveryManager::~RecoveryManager() {
    stop();
}

void RecoveryManager::start() {
    std::lock_guard<std::mutex> lc_lock(lifecycle_mutex_);
    if (running_) {
        return;
    }

    if (config_mgr_) {
        const auto cfg = config_mgr_->snapshot();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            last_config_gen_ = config_mgr_->generation();
            warmup_duration_sec_ = cfg.scheduler.warmup_duration_sec;
        }
        config_sub_id_ = config_mgr_->subscribe(
            [this](const config::ConfigChangeEvent& ev) {
                on_config_event(ev);
            });
    }

    if (net_discover_) {
        seed_interfaces(net_discover_->snapshot());
        discover_sub_id_ = net_discover_->subscribe(
            [this](const net_discover::NetDiscoveryEvent& ev) {
                on_discovery_event(ev);
            });
    }

    if (health_mon_) {
        seed_health(health_mon_->snapshot());
        health_sub_id_ = health_mon_->subscribe_detailed(
            [this](const health_mon::HealthTransitionEvent& ev) {
                on_health_transition(ev);
            });
    }

    running_ = true;
}

void RecoveryManager::stop() {
    std::lock_guard<std::mutex> lc_lock(lifecycle_mutex_);
    if (health_mon_ && health_sub_id_ != 0u) {
        health_mon_->unsubscribe(health_sub_id_);
        health_sub_id_ = 0;
    }
    if (net_discover_ && discover_sub_id_ != 0u) {
        net_discover_->unsubscribe(discover_sub_id_);
        discover_sub_id_ = 0;
    }
    if (config_mgr_ && config_sub_id_ != 0u) {
        config_mgr_->unsubscribe(config_sub_id_);
        config_sub_id_ = 0;
    }
    running_ = false;
}

bool RecoveryManager::is_wan_active(const WanRecoveryEntry& e) noexcept {
    return e.present && e.config_enabled && !e.metered_cap_reached &&
           common::is_active_wan_state(e.health_state);
}

bool RecoveryManager::is_wan_schedulable(const WanRecoveryEntry& e) noexcept {
    return e.present && e.config_enabled && !e.metered_cap_reached &&
           common::is_schedulable_wan_state(e.health_state);
}

double RecoveryManager::compute_warmup_factor_locked(
    const WanRecoveryEntry& e,
    double min_weight,
    std::chrono::steady_clock::time_point now) noexcept {
    if (!is_wan_schedulable(e)) {
        return 0.0;
    }
    const double base_w = std::clamp(min_weight, 0.05, 1.0);
    if (!e.in_warmup && e.health_state != common::WanState::WARMUP) {
        return 1.0;
    }
    if (e.warmup_until <= e.warmup_started_at) {
        return (e.health_state == common::WanState::WARMUP) ? base_w : 1.0;
    }
    if (now <= e.warmup_started_at) {
        return base_w;
    }
    if (now >= e.warmup_until) {
        return 1.0;
    }
    const double total =
        std::chrono::duration<double>(e.warmup_until - e.warmup_started_at).count();
    const double elapsed =
        std::chrono::duration<double>(now - e.warmup_started_at).count();
    const double ratio = std::clamp(elapsed / total, 0.0, 1.0);
    return std::clamp(base_w + (1.0 - base_w) * ratio, base_w, 1.0);
}

std::string RecoveryManager::resolve_key_locked(
    std::string_view ifname_or_id) const {
    if (ifname_or_id.empty()) {
        return {};
    }
    const std::string s(ifname_or_id);
    if (entries_.find(s) != entries_.end()) {
        return s;
    }
    for (const auto& [k, e] : entries_) {
        if (e.ifname == ifname_or_id || e.native_id == ifname_or_id) {
            return k;
        }
    }
    return {};
}

RecoveryManager::WanRecoveryEntry& RecoveryManager::ensure_entry_locked(
    std::string_view ifname,
    std::string_view native_id) {
    std::string key = resolve_key_locked(ifname);
    if (key.empty()) {
        key = resolve_key_locked(native_id);
    }
    if (key.empty()) {
        key = !ifname.empty() ? std::string(ifname) : std::string(native_id);
    }
    auto& entry = entries_[key];
    entry.key = key;
    if (!ifname.empty()) {
        entry.ifname = std::string(ifname);
    } else if (entry.ifname.empty()) {
        entry.ifname = key;
    }
    if (!native_id.empty()) {
        entry.native_id = std::string(native_id);
    } else if (entry.native_id.empty()) {
        entry.native_id = key;
    }
    return entry;
}

std::pair<std::size_t, std::size_t>
RecoveryManager::count_active_and_schedulable_locked() const {
    std::size_t active = 0;
    std::size_t schedulable = 0;
    for (const auto& [k, e] : entries_) {
        (void)k;
        if (is_wan_active(e)) {
            ++active;
        }
        if (is_wan_schedulable(e)) {
            ++schedulable;
        }
    }
    return {active, schedulable};
}

void RecoveryManager::handle_loss_of_wan_locked(
    WanRecoveryEntry& entry,
    bool was_active,
    std::string_view alert_code,
    std::string_view alert_msg,
    const std::vector<std::string>& cached_ips,
    PendingActions& out) {
    entry.has_had_outage = true;
    entry.in_warmup = false;

    const auto [active_count, schedulable_count] =
        count_active_and_schedulable_locked();

    if (!was_active) {
        if (active_count == 0u && !all_wans_down_paused_) {
            all_wans_down_paused_ = true;
            out.sync_policy = true;
            out.set_paused = true;
        }
        return;
    }

    out.sync_policy = true;
    out.disconnects.push_back(DisconnectRequest{entry.ifname, cached_ips});
    out.alerts.push_back(AlertRequest{
        diag::AlertSeverity::Warning,
        std::string(alert_code),
        std::string(alert_msg),
        entry.ifname,
    });

    if (active_count == 0u) {
        if (!all_wans_down_paused_) {
            all_wans_down_paused_ = true;
            out.set_paused = true;
        }
    } else if (schedulable_count > 0u) {
        out.reannounce = true;
    }
}

void RecoveryManager::execute_actions(const PendingActions& actions) {
    {
        std::lock_guard<std::mutex> act_lock(actions_mutex_);
        if (engine_ctrl_ != nullptr) {
            if (actions.sync_policy) {
                engine_ctrl_->sync_wan_network_policy();
            }
            for (const auto& dc : actions.disconnects) {
                engine_ctrl_->disconnect_peers_on_wan(dc.ifname, dc.local_ips);
            }
            if (actions.set_paused.has_value()) {
                bool current_paused = false;
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    current_paused = all_wans_down_paused_;
                }
                if (!last_executed_pause_.has_value() ||
                    *last_executed_pause_ != current_paused) {
                    last_executed_pause_ = current_paused;
                    engine_ctrl_->set_all_wans_down_pause(current_paused);
                }
            }
            if (actions.reannounce) {
                engine_ctrl_->reannounce_healthy_wans();
            }
        }
    }

    if (alerts_ != nullptr) {
        for (const auto& al : actions.alerts) {
            (void)alerts_->push_alert(al.severity, "recovery_mgr", al.code,
                                      al.message, al.ifname);
        }
    }
    if (logger_ != nullptr) {
        for (const auto& al : actions.alerts) {
            const auto lvl = (al.severity == diag::AlertSeverity::Warning)
                                 ? diag::LogLevel::Warn
                                 : diag::LogLevel::Info;
            logger_->log(lvl, "recovery_mgr", al.message,
                         {{"code", al.code}, {"ifname", al.ifname}});
        }
    }
}

void RecoveryManager::seed_interfaces(
    const std::vector<net_discover::DiscoveredInterface>& interfaces) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& di : interfaces) {
        if (di.platform_info.type == platform::PlatformInterfaceType::Loopback) {
            continue;
        }
        const std::string ifname = !di.platform_info.name.empty()
                                       ? di.platform_info.name
                                       : di.platform_info.native_id;
        if (ifname.empty() && di.platform_info.native_id.empty()) {
            continue;
        }
        auto& entry = ensure_entry_locked(ifname, di.platform_info.native_id);
        entry.present = true;
        entry.config_enabled = di.policy.enabled;
        entry.known_ips = extract_ips(di);
    }
}

void RecoveryManager::seed_health(
    const std::vector<health_mon::InterfaceHealth>& healths) {
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& h : healths) {
        if (h.ifname.empty() && h.native_id.empty()) {
            continue;
        }
        auto& entry = ensure_entry_locked(h.ifname, h.native_id);
        entry.health_state = h.state;
        if (h.state == common::WanState::WARMUP) {
            entry.in_warmup = true;
            entry.warmup_started_at = now;
            entry.warmup_until =
                (h.warmup_until > now)
                    ? h.warmup_until
                    : (now + std::chrono::seconds(warmup_duration_sec_));
        } else {
            entry.in_warmup = false;
        }
    }
}

void RecoveryManager::on_health_transition(
    const health_mon::HealthTransitionEvent& ev,
    std::chrono::steady_clock::time_point now) {
    if (ev.ifname.empty() && ev.native_id.empty()) {
        return;
    }

    PendingActions actions;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto& entry = ensure_entry_locked(ev.ifname, ev.native_id);
        const bool was_active = is_wan_active(entry);
        entry.health_state = ev.new_state;

        switch (ev.new_state) {
            case common::WanState::DOWN: {
                handle_loss_of_wan_locked(
                    entry, was_active, "wan_failover",
                    "WAN transitioned to DOWN; aborted active sockets",
                    entry.known_ips, actions);
                break;
            }
            case common::WanState::DISABLED_BY_USER: {
                handle_loss_of_wan_locked(
                    entry, was_active, "wan_disabled_abort",
                    "WAN disabled by user; aborted active sockets",
                    entry.known_ips, actions);
                break;
            }
            case common::WanState::DEGRADED: {
                entry.in_warmup = false;
                // Do NOT disconnect existing sockets or pause if only WAN!
                if (all_wans_down_paused_ && is_wan_active(entry)) {
                    all_wans_down_paused_ = false;
                    actions.set_paused = false;
                }
                actions.sync_policy = true;
                break;
            }
            case common::WanState::WARMUP: {
                entry.in_warmup = true;
                entry.warmup_started_at = now;
                const auto dur = std::chrono::seconds(warmup_duration_sec_);
                entry.warmup_until =
                    (ev.health.warmup_until > now) ? ev.health.warmup_until
                                                   : (now + dur);
                if (all_wans_down_paused_ && is_wan_active(entry)) {
                    all_wans_down_paused_ = false;
                    actions.set_paused = false;
                }
                actions.sync_policy = true;
                if (is_wan_schedulable(entry)) {
                    actions.reannounce = true;
                }
                actions.alerts.push_back(AlertRequest{
                    diag::AlertSeverity::Info,
                    "wan_warmup_recovery",
                    "WAN entered recovery warmup",
                    entry.ifname,
                });
                break;
            }
            case common::WanState::UP_HEALTHY: {
                const bool from_outage =
                    (ev.old_state == common::WanState::DOWN ||
                     ev.old_state == common::WanState::DISABLED_BY_USER);
                if (from_outage && entry.has_had_outage &&
                    warmup_duration_sec_ > 0u) {
                    entry.in_warmup = true;
                    entry.warmup_started_at = now;
                    entry.warmup_until =
                        now + std::chrono::seconds(warmup_duration_sec_);
                    actions.alerts.push_back(AlertRequest{
                        diag::AlertSeverity::Info,
                        "wan_warmup_recovery",
                        "WAN entered recovery warmup",
                        entry.ifname,
                    });
                } else {
                    entry.in_warmup = false;
                }
                if (all_wans_down_paused_ && is_wan_active(entry)) {
                    all_wans_down_paused_ = false;
                    actions.set_paused = false;
                }
                actions.sync_policy = true;
                if (from_outage && is_wan_schedulable(entry)) {
                    actions.reannounce = true;
                }
                break;
            }
        }
    }

    execute_actions(actions);
}

void RecoveryManager::on_discovery_event(
    const net_discover::NetDiscoveryEvent& ev,
    std::chrono::steady_clock::time_point) {
    PendingActions actions;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (ev.kind == net_discover::DiscoveryEventKind::InterfaceRemoved) {
            std::string ifname;
            std::vector<std::string> fallback_ips;
            if (ev.interface.has_value()) {
                if (ev.interface->platform_info.type ==
                    platform::PlatformInterfaceType::Loopback) {
                    return;
                }
                ifname = !ev.interface->platform_info.name.empty()
                             ? ev.interface->platform_info.name
                             : ev.interface->platform_info.native_id;
                fallback_ips = extract_ips(*ev.interface);
            }
            std::string key = resolve_key_locked(ifname);
            if (key.empty()) {
                key = resolve_key_locked(ev.native_id);
            }
            if (key.empty() && ifname.empty() && ev.native_id.empty()) {
                return;
            }
            auto& entry = ensure_entry_locked(ifname, ev.native_id);
            const bool was_active = is_wan_active(entry);
            std::vector<std::string> ips =
                !entry.known_ips.empty() ? entry.known_ips : fallback_ips;
            entry.present = false;
            entry.health_state = common::WanState::DOWN;
            handle_loss_of_wan_locked(
                entry, was_active, "wan_removed",
                "WAN interface removed; aborted active sockets", ips, actions);
        } else if (ev.interface.has_value()) {
            const auto& di = *ev.interface;
            if (di.platform_info.type == platform::PlatformInterfaceType::Loopback) {
                return;
            }
            const std::string ifname = !di.platform_info.name.empty()
                                           ? di.platform_info.name
                                           : di.platform_info.native_id;
            auto& entry = ensure_entry_locked(ifname, di.platform_info.native_id);
            const bool was_active = is_wan_active(entry);
            const bool prev_enabled = entry.config_enabled;
            entry.present = true;
            entry.config_enabled = di.policy.enabled;
            const auto next_ips = extract_ips(di);
            const bool ips_changed = (next_ips != entry.known_ips);
            entry.known_ips = next_ips;

            if (prev_enabled && !entry.config_enabled) {
                handle_loss_of_wan_locked(
                    entry, was_active, "wan_disabled_abort",
                    "WAN disabled in configuration; aborted active sockets",
                    entry.known_ips, actions);
            } else if (!prev_enabled && entry.config_enabled &&
                       is_wan_active(entry)) {
                if (all_wans_down_paused_) {
                    all_wans_down_paused_ = false;
                    actions.set_paused = false;
                }
                actions.sync_policy = true;
                if (is_wan_schedulable(entry)) {
                    actions.reannounce = true;
                }
            } else if (was_active &&
                       (ips_changed ||
                        ev.kind == net_discover::DiscoveryEventKind::AddressChanged ||
                        ev.kind == net_discover::DiscoveryEventKind::RouteChanged ||
                        ev.kind == net_discover::DiscoveryEventKind::PolicyUpdated)) {
                actions.sync_policy = true;
            }
        } else if (ev.kind == net_discover::DiscoveryEventKind::InitialSync) {
            for (const auto& di : ev.snapshot) {
                if (di.platform_info.type ==
                    platform::PlatformInterfaceType::Loopback) {
                    continue;
                }
                const std::string ifname = !di.platform_info.name.empty()
                                               ? di.platform_info.name
                                               : di.platform_info.native_id;
                const bool pre_existing =
                    !resolve_key_locked(ifname).empty() ||
                    !resolve_key_locked(di.platform_info.native_id).empty();
                auto& entry =
                    ensure_entry_locked(ifname, di.platform_info.native_id);
                const bool was_active = pre_existing && is_wan_active(entry);
                const bool prev_enabled =
                    pre_existing ? entry.config_enabled : di.policy.enabled;
                entry.present = true;
                entry.config_enabled = di.policy.enabled;
                const auto next_ips = extract_ips(di);
                const bool ips_changed =
                    pre_existing && (next_ips != entry.known_ips);
                entry.known_ips = next_ips;

                if (pre_existing) {
                    if (prev_enabled && !entry.config_enabled) {
                        handle_loss_of_wan_locked(
                            entry, was_active, "wan_disabled_abort",
                            "WAN disabled in configuration; aborted active sockets",
                            entry.known_ips, actions);
                    } else if (!prev_enabled && entry.config_enabled &&
                               is_wan_active(entry)) {
                        if (all_wans_down_paused_) {
                            all_wans_down_paused_ = false;
                            actions.set_paused = false;
                        }
                        actions.sync_policy = true;
                        if (is_wan_schedulable(entry)) {
                            actions.reannounce = true;
                        }
                    } else if (was_active && ips_changed) {
                        actions.sync_policy = true;
                    }
                }
            }
        }
    }

    execute_actions(actions);
}

void RecoveryManager::on_config_event(
    const config::ConfigChangeEvent& ev,
    std::chrono::steady_clock::time_point) {
    PendingActions actions;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (ev.generation != 0u && ev.generation <= last_config_gen_) {
            return;
        }
        if (ev.generation != 0u) {
            last_config_gen_ = ev.generation;
        }
        warmup_duration_sec_ = ev.config.scheduler.warmup_duration_sec;

        for (auto& [k, entry] : entries_) {
            (void)k;
            bool next_enabled = true;
            if (const auto it = ev.config.interfaces.find(entry.ifname);
                it != ev.config.interfaces.end()) {
                next_enabled = it->second.enabled;
            } else if (const auto nit = ev.config.interfaces.find(entry.native_id);
                       nit != ev.config.interfaces.end()) {
                next_enabled = nit->second.enabled;
            }

            const bool was_active = is_wan_active(entry);
            const bool prev_enabled = entry.config_enabled;
            entry.config_enabled = next_enabled;

            if (prev_enabled && !next_enabled) {
                handle_loss_of_wan_locked(
                    entry, was_active, "wan_disabled_abort",
                    "WAN disabled in configuration; aborted active sockets",
                    entry.known_ips, actions);
            } else if (!prev_enabled && next_enabled) {
                if (is_wan_active(entry)) {
                    if (all_wans_down_paused_) {
                        all_wans_down_paused_ = false;
                        actions.set_paused = false;
                    }
                    actions.sync_policy = true;
                    if (is_wan_schedulable(entry)) {
                        actions.reannounce = true;
                    }
                }
            } else if (ev.changed_interface.has_value() &&
                       (*ev.changed_interface == entry.ifname ||
                        *ev.changed_interface == entry.native_id) &&
                       was_active) {
                actions.sync_policy = true;
            }
        }
    }

    execute_actions(actions);
}

void RecoveryManager::on_bandwidth_snapshot(
    const std::vector<bw_meter::InterfaceBandwidth>& bws,
    std::chrono::steady_clock::time_point) {
    PendingActions actions;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& bw : bws) {
            std::string key = resolve_key_locked(bw.ifname);
            if (key.empty()) {
                key = resolve_key_locked(bw.native_id);
            }
            if (key.empty()) {
                continue;
            }
            auto& entry = entries_.at(key);
            const bool was_active = is_wan_active(entry);
            const bool prev_cap = entry.metered_cap_reached;
            entry.metered_cap_reached = bw.metered_cap_reached;

            if (!prev_cap && bw.metered_cap_reached) {
                handle_loss_of_wan_locked(
                    entry, was_active, "metered_cap_failover",
                    "WAN metered data cap reached; aborted active sockets",
                    entry.known_ips, actions);
            } else if (prev_cap && !bw.metered_cap_reached) {
                if (is_wan_active(entry)) {
                    if (all_wans_down_paused_) {
                        all_wans_down_paused_ = false;
                        actions.set_paused = false;
                    }
                    actions.sync_policy = true;
                    if (is_wan_schedulable(entry)) {
                        actions.reannounce = true;
                    }
                }
            }
        }
    }

    execute_actions(actions);
}

double RecoveryManager::warmup_weight_factor(
    std::string_view ifname_or_id,
    std::chrono::steady_clock::time_point now) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const std::string key = resolve_key_locked(ifname_or_id);
    if (key.empty()) {
        return 1.0;
    }
    return compute_warmup_factor_locked(entries_.at(key),
                                        options_.warmup_min_weight, now);
}

bool RecoveryManager::is_in_warmup(
    std::string_view ifname_or_id,
    std::chrono::steady_clock::time_point now) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const std::string key = resolve_key_locked(ifname_or_id);
    if (key.empty()) {
        return false;
    }
    const auto& e = entries_.at(key);
    if (!is_wan_schedulable(e)) {
        return false;
    }
    if (e.health_state == common::WanState::WARMUP) {
        return true;
    }
    return e.in_warmup && (now < e.warmup_until);
}

bool RecoveryManager::all_wans_down_paused() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return all_wans_down_paused_;
}

std::optional<WanRecoverySnapshot> RecoveryManager::interface_snapshot(
    std::string_view ifname_or_id) const {
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(mutex_);
    const std::string key = resolve_key_locked(ifname_or_id);
    if (key.empty()) {
        return std::nullopt;
    }
    const auto& e = entries_.at(key);
    return WanRecoverySnapshot{
        e.ifname,
        e.native_id,
        e.health_state,
        e.present,
        e.config_enabled,
        e.metered_cap_reached,
        e.has_had_outage,
        (e.health_state == common::WanState::WARMUP) ||
            (e.in_warmup && now < e.warmup_until),
        compute_warmup_factor_locked(e, options_.warmup_min_weight, now),
        e.known_ips,
    };
}

std::vector<WanRecoverySnapshot> RecoveryManager::snapshots() const {
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<WanRecoverySnapshot> out;
    out.reserve(entries_.size());
    for (const auto& [k, e] : entries_) {
        (void)k;
        out.push_back(WanRecoverySnapshot{
            e.ifname,
            e.native_id,
            e.health_state,
            e.present,
            e.config_enabled,
            e.metered_cap_reached,
            e.has_had_outage,
            (e.health_state == common::WanState::WARMUP) ||
                (e.in_warmup && now < e.warmup_until),
            compute_warmup_factor_locked(e, options_.warmup_min_weight, now),
            e.known_ips,
        });
    }
    return out;
}

}  // namespace jumpup::recovery_mgr
