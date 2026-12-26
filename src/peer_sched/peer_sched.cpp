#include "jumpup/peer_sched/peer_sched.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <tuple>

namespace jumpup::peer_sched {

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

std::string first_usable_v4(const platform::PlatformInterfaceInfo& info) {
    for (const auto& p : info.ipv4_addrs) {
        if (!p.address.empty()) {
            return p.address;
        }
    }
    return {};
}

std::string first_usable_v6(const platform::PlatformInterfaceInfo& info) {
    for (const auto& p : info.ipv6_addrs) {
        if (!p.address.empty() && !is_link_local_v6(p.address) && p.address != "::1") {
            return p.address;
        }
    }
    return {};
}

std::string canonical_wan_key(std::string_view ifname, std::string_view native_id) {
    if (!ifname.empty()) {
        return std::string(ifname);
    }
    return std::string(native_id);
}

}  // namespace

PeerScheduler::PeerScheduler(std::shared_ptr<config::ConfigManager> config_mgr,
                             diag::Logger* logger,
                             PeerSchedulerOptions options)
    : config_mgr_(std::move(config_mgr)),
      logger_(logger),
      options_(std::move(options)),
      warmup_factor_provider_(options_.warmup_factor_provider),
      rng_(options_.rng_seed != 0u ? options_.rng_seed : std::random_device{}()) {
    if (config_mgr_) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            cached_config_ = config_mgr_->snapshot();
            last_seen_config_gen_ = config_mgr_->generation();
        }
        config_sub_id_ = config_mgr_->subscribe(
            [this](const config::ConfigChangeEvent& ev) {
                std::lock_guard<std::mutex> lock(mutex_);
                if (ev.generation <= last_seen_config_gen_) {
                    return;
                }
                last_seen_config_gen_ = ev.generation;
                apply_config_locked(ev.config);
            });
    }
}

PeerScheduler::~PeerScheduler() {
    if (config_mgr_ && config_sub_id_ != 0u) {
        config_mgr_->unsubscribe(config_sub_id_);
        config_sub_id_ = 0;
    }
}

void PeerScheduler::set_warmup_factor_provider(
    PeerSchedulerOptions::WarmupFactorProvider provider) {
    std::lock_guard<std::mutex> lock(mutex_);
    warmup_factor_provider_ = std::move(provider);
}

std::string PeerScheduler::resolve_key_locked(std::string_view ifname_or_id) const {
    if (ifname_or_id.empty()) {
        return {};
    }
    const std::string s(ifname_or_id);
    if (wans_.find(s) != wans_.end()) {
        return s;
    }
    for (const auto& [k, entry] : wans_) {
        if (entry.ifname == ifname_or_id || entry.native_id == ifname_or_id) {
            return k;
        }
    }
    return {};
}

config::InterfacePolicyConfig PeerScheduler::resolve_policy_locked(
    std::string_view ifname,
    std::string_view native_id) const {
    if (!ifname.empty()) {
        if (const auto it = cached_config_.interfaces.find(std::string(ifname));
            it != cached_config_.interfaces.end()) {
            return it->second;
        }
    }
    if (!native_id.empty()) {
        if (const auto it = cached_config_.interfaces.find(std::string(native_id));
            it != cached_config_.interfaces.end()) {
            return it->second;
        }
    }
    return config::InterfacePolicyConfig{};
}

void PeerScheduler::prune_stale_connecting_locked(
    std::chrono::steady_clock::time_point now) {
    if (options_.connecting_ttl.count() <= 0) {
        return;
    }
    for (auto it = conns_.begin(); it != conns_.end();) {
        if (it->second.state == PeerConnState::Connecting &&
            now > it->second.created_at &&
            (now - it->second.created_at) >= options_.connecting_ttl) {
            if (const auto wit = wans_.find(it->second.key); wit != wans_.end()) {
                if (wit->second.connecting_peers > 0u) {
                    --wit->second.connecting_peers;
                }
            }
            it = conns_.erase(it);
        } else {
            ++it;
        }
    }
}

double PeerScheduler::compute_base_score_locked(
    const WanEntry& entry) const {
    const uint32_t active_peers = entry.connecting_peers + entry.established_peers;
    const double fallback_cap =
        std::max(0.01, cached_config_.scheduler.initial_capacity_mbps);
    const double bg_dl_mbps = std::max(0.0, entry.bw.background_rx_bps) / 1.0e6;
    const double avail_mbps =
        (entry.has_bw_sample && entry.bw.ewma_dl_capacity_mbps > 0.0)
            ? std::max(0.05, entry.bw.ewma_dl_capacity_mbps - bg_dl_mbps)
            : 0.0;
    const double dl_cap_mbps = (avail_mbps > 0.0) ? avail_mbps : fallback_cap;

    const double loss_clamped = std::clamp(entry.health.ewma_loss, 0.0, 1.0);
    const double loss_factor = std::max(0.05, 1.0 - 5.0 * loss_clamped);
    const double latency_factor =
        1.0 / (1.0 + (std::max(0.0, entry.health.ewma_rtt_ms) / 100.0));
    const double stability = std::clamp(entry.health.stability_score, 0.0, 1.0);
    const double ul_util = std::clamp(entry.bw.ul_utilization, 0.0, 1.0);
    const double ul_headroom = std::max(0.1, 1.0 - ul_util);
    const double denom_target =
        static_cast<double>(std::max<uint32_t>(1u, entry.policy.target_peers));
    const double concurrency_penalty =
        1.0 / (1.0 + (static_cast<double>(active_peers) / denom_target));
    const double cost_weight = std::max(1.0, entry.policy.cost_weight);

    return std::max(0.0, (dl_cap_mbps * loss_factor * latency_factor *
                          stability * ul_headroom * concurrency_penalty) /
                             cost_weight);
}

double PeerScheduler::compute_raw_score_locked(
    const WanEntry& entry,
    std::optional<double> external_warmup_factor) const {
    const uint32_t active_peers = entry.connecting_peers + entry.established_peers;
    if (!entry.policy.enabled ||
        !entry.is_eligible_wan ||
        !common::is_schedulable_wan_state(entry.health.state) ||
        (entry.policy.is_metered && entry.bw.metered_cap_reached) ||
        entry.policy.max_peers == 0u ||
        active_peers >= entry.policy.max_peers) {
        return 0.0;
    }

    double raw = compute_base_score_locked(entry);

    if (external_warmup_factor.has_value() && *external_warmup_factor < 1.0) {
        raw *= std::clamp(*external_warmup_factor, 0.0, 1.0);
    } else if (entry.health.state == common::WanState::WARMUP) {
        raw *= 0.25;
    }

    return std::max(0.0, raw);
}

double PeerScheduler::compute_degraded_fallback_score_locked(
    const WanEntry& entry) const {
    const uint32_t active_peers = entry.connecting_peers + entry.established_peers;
    if (!entry.policy.enabled ||
        !entry.is_eligible_wan ||
        entry.health.state != common::WanState::DEGRADED ||
        (entry.policy.is_metered && entry.bw.metered_cap_reached) ||
        entry.policy.max_peers == 0u ||
        active_peers >= entry.policy.max_peers) {
        return 0.0;
    }
    return std::max(0.0, 0.15 * compute_base_score_locked(entry));
}

void PeerScheduler::refresh_entry_immediate_locked(
    WanEntry& entry,
    std::optional<double> external_warmup_factor,
    bool force_seed_if_warmup) {
    entry.raw_score = compute_raw_score_locked(entry, external_warmup_factor);
    if (entry.raw_score <= 0.0) {
        entry.smoothed_score = 0.0;
        entry.has_score_sample = false;
        return;
    }
    if (!entry.has_score_sample || force_seed_if_warmup) {
        entry.smoothed_score = entry.raw_score;
        entry.has_score_sample = true;
    }
}

void PeerScheduler::refresh_all_immediate_locked(
    const std::map<std::string, double>& warmup_factors) {
    for (auto& [key, entry] : wans_) {
        (void)key;
        std::optional<double> wf;
        if (const auto it = warmup_factors.find(entry.ifname);
            it != warmup_factors.end()) {
            wf = it->second;
        }
        refresh_entry_immediate_locked(entry, wf, false);
    }
}

std::map<std::string, double> PeerScheduler::query_warmup_factors(
    std::chrono::steady_clock::time_point now) const {
    PeerSchedulerOptions::WarmupFactorProvider provider;
    std::vector<std::string> names;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        provider = warmup_factor_provider_;
        if (!provider) {
            return {};
        }
        names.reserve(wans_.size());
        for (const auto& [k, entry] : wans_) {
            (void)k;
            names.push_back(entry.ifname);
        }
    }

    std::map<std::string, double> out;
    for (const auto& name : names) {
        if (const auto factor = provider(name, now); factor.has_value()) {
            out.emplace(name, *factor);
        }
    }
    return out;
}

bool PeerScheduler::supports_family_locked(const WanEntry& entry,
                                           platform::AddressFamily family,
                                           std::string& chosen_bind_ip) const {
    if (family == platform::AddressFamily::IPv4) {
        if (entry.ipv4_addr.empty()) {
            return false;
        }
        chosen_bind_ip = entry.ipv4_addr;
        return true;
    }
    if (family == platform::AddressFamily::IPv6) {
        if (entry.ipv6_addr.empty()) {
            return false;
        }
        chosen_bind_ip = entry.ipv6_addr;
        return true;
    }
    if (!entry.ipv4_addr.empty()) {
        chosen_bind_ip = entry.ipv4_addr;
        return true;
    }
    if (!entry.ipv6_addr.empty()) {
        chosen_bind_ip = entry.ipv6_addr;
        return true;
    }
    return false;
}

SelectedWan PeerScheduler::build_selected_wan_locked(
    const WanEntry& entry,
    platform::AddressFamily family) const {
    SelectedWan sel{};
    sel.ifname = entry.ifname;
    sel.native_id = entry.native_id;
    sel.ifindex = entry.ifindex;
    sel.fwmark = entry.fwmark;
    (void)supports_family_locked(entry, family, sel.bind_ip);
    sel.ipv4_addr = entry.ipv4_addr;
    sel.ipv6_addr = entry.ipv6_addr;
    sel.score = entry.smoothed_score;
    sel.state = entry.health.state;
    sel.is_metered = entry.policy.is_metered;
    sel.outbound_only = entry.policy.outbound_only;
    return sel;
}

void PeerScheduler::on_interfaces_updated(
    const std::vector<net_discover::DiscoveredInterface>& interfaces) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::map<std::string, WanEntry> next_wans;

    for (const auto& di : interfaces) {
        if (di.platform_info.type == platform::PlatformInterfaceType::Loopback) {
            continue;
        }
        const std::string ifname = !di.platform_info.name.empty()
                                       ? di.platform_info.name
                                       : di.platform_info.native_id;
        const std::string native_id = !di.platform_info.native_id.empty()
                                          ? di.platform_info.native_id
                                          : ifname;
        const std::string key = canonical_wan_key(ifname, native_id);
        if (key.empty()) {
            continue;
        }

        WanEntry entry{};
        if (const auto old_it = wans_.find(key); old_it != wans_.end()) {
            entry = std::move(old_it->second);
        } else {
            entry.key = key;
            entry.health.ifname = ifname;
            entry.health.native_id = native_id;
            entry.health.ifindex = di.platform_info.ifindex;
        }

        entry.key = key;
        entry.ifname = ifname;
        entry.native_id = native_id;
        entry.ifindex = di.platform_info.ifindex;
        entry.fwmark = di.effective_fwmark;
        if (entry.fwmark == 0u && entry.ifindex > 0u) {
            entry.fwmark = common::mark_for_ifindex(static_cast<int>(entry.ifindex))
                               .value_or(0u);
        }
        entry.ipv4_addr = first_usable_v4(di.platform_info);
        entry.ipv6_addr = first_usable_v6(di.platform_info);
        entry.is_eligible_wan = di.is_eligible_wan;
        entry.policy = di.policy;
        if (cached_config_.interfaces.contains(ifname) ||
            cached_config_.interfaces.contains(native_id)) {
            entry.policy = resolve_policy_locked(ifname, native_id);
        }
        entry.bw.is_metered = entry.policy.is_metered;
        entry.bw.metered_limit_bytes = entry.policy.metered_limit_bytes;
        if (!entry.policy.is_metered) {
            entry.bw.metered_cap_reached = false;
        }

        refresh_entry_immediate_locked(entry, std::nullopt, false);
        next_wans.emplace(key, std::move(entry));
    }

    // Recompute peer counts only for surviving interfaces; prune connections of removed WANs.
    for (auto cit = conns_.begin(); cit != conns_.end();) {
        if (next_wans.find(cit->second.key) == next_wans.end()) {
            cit = conns_.erase(cit);
        } else {
            ++cit;
        }
    }

    wans_ = std::move(next_wans);
}

void PeerScheduler::on_health_updated(
    const std::vector<health_mon::InterfaceHealth>& healths) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& h : healths) {
        std::string key = resolve_key_locked(h.ifname);
        if (key.empty()) {
            key = resolve_key_locked(h.native_id);
        }
        if (key.empty()) {
            continue;
        }
        auto it = wans_.find(key);
        if (it == wans_.end()) {
            continue;
        }
        const auto old_state = it->second.health.state;
        it->second.health = h;
        const bool entered_warmup =
            (old_state != common::WanState::WARMUP &&
             h.state == common::WanState::WARMUP);
        refresh_entry_immediate_locked(it->second, std::nullopt, entered_warmup);
    }
}

void PeerScheduler::on_health_transition(
    const health_mon::HealthTransitionEvent& ev) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        std::string key = resolve_key_locked(ev.ifname);
        if (key.empty()) {
            key = resolve_key_locked(ev.native_id);
        }
        if (key.empty()) {
            return;
        }
        auto it = wans_.find(key);
        if (it == wans_.end()) {
            return;
        }
        it->second.health = ev.health;
        it->second.health.state = ev.new_state;
        const bool entered_warmup =
            (ev.old_state != common::WanState::WARMUP &&
             ev.new_state == common::WanState::WARMUP);
        refresh_entry_immediate_locked(it->second, std::nullopt, entered_warmup);
    }
    if (logger_ != nullptr) {
        logger_->debug("peer_sched", "Health transition applied",
                       {{"ifname", ev.ifname},
                        {"old_state", std::string(common::to_string(ev.old_state))},
                        {"new_state", std::string(common::to_string(ev.new_state))}});
    }
}

void PeerScheduler::on_bandwidth_updated(
    const std::vector<bw_meter::InterfaceBandwidth>& bws) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& b : bws) {
        std::string key = resolve_key_locked(b.ifname);
        if (key.empty()) {
            key = resolve_key_locked(b.native_id);
        }
        if (key.empty()) {
            continue;
        }
        auto it = wans_.find(key);
        if (it == wans_.end()) {
            continue;
        }
        const bool first_bw = !it->second.has_bw_sample;
        it->second.bw = b;
        it->second.has_bw_sample = true;
        refresh_entry_immediate_locked(it->second, std::nullopt, first_bw);
    }
}

void PeerScheduler::apply_config_locked(const config::JumpUpConfig& cfg) {
    cached_config_ = cfg;
    for (auto& [key, entry] : wans_) {
        (void)key;
        entry.policy = resolve_policy_locked(entry.ifname, entry.native_id);
        entry.bw.is_metered = entry.policy.is_metered;
        entry.bw.metered_limit_bytes = entry.policy.metered_limit_bytes;
        if (!entry.policy.is_metered || entry.policy.metered_limit_bytes == 0u) {
            entry.bw.metered_cap_reached = false;
        } else {
            entry.bw.metered_cap_reached =
                entry.bw.metered_bytes_used >= entry.policy.metered_limit_bytes;
        }
    }
    refresh_all_immediate_locked({});
}

void PeerScheduler::on_config_updated(const config::JumpUpConfig& cfg) {
    std::lock_guard<std::mutex> lock(mutex_);
    apply_config_locked(cfg);
}

void PeerScheduler::tick(std::chrono::steady_clock::time_point now) {
    const auto warmup_factors = query_warmup_factors(now);

    std::lock_guard<std::mutex> lock(mutex_);
    prune_stale_connecting_locked(now);

    const double alpha =
        std::clamp(cached_config_.scheduler.ewma_alpha, 0.05, 1.0);

    for (auto& [key, entry] : wans_) {
        (void)key;
        std::optional<double> wf;
        if (const auto it = warmup_factors.find(entry.ifname);
            it != warmup_factors.end()) {
            wf = it->second;
        }

        const double raw = compute_raw_score_locked(entry, wf);
        entry.raw_score = raw;
        if (raw <= 0.0) {
            entry.smoothed_score = 0.0;
            entry.has_score_sample = false;
        } else if (!entry.has_score_sample) {
            entry.smoothed_score = raw;
            entry.has_score_sample = true;
        } else {
            entry.smoothed_score =
                alpha * raw + (1.0 - alpha) * entry.smoothed_score;
        }
    }
}

double PeerScheduler::score_interface(std::string_view ifname_or_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const std::string key = resolve_key_locked(ifname_or_id);
    if (key.empty()) {
        return 0.0;
    }
    const auto it = wans_.find(key);
    return (it != wans_.end()) ? it->second.smoothed_score : 0.0;
}

std::optional<SelectedWan> PeerScheduler::select_interface_for_new_peer(
    const PeerTarget& target,
    std::chrono::steady_clock::time_point now) {
    if (target.is_tracker_or_dht) {
        return select_interface_for_tracker_or_dht(target.family);
    }

    const auto warmup_factors = query_warmup_factors(now);

    std::lock_guard<std::mutex> lock(mutex_);
    return select_interface_for_new_peer_locked(target, warmup_factors, now);
}

std::optional<SelectedWan> PeerScheduler::select_interface_for_new_peer_locked(
    const PeerTarget& target,
    const std::map<std::string, double>& warmup_factors,
    std::chrono::steady_clock::time_point now,
    std::string* out_selected_key) {
    prune_stale_connecting_locked(now);

    struct Candidate {
        const WanEntry* entry = nullptr;
        double score = 0.0;
    };

    std::vector<Candidate> eligible;
    eligible.reserve(wans_.size());
    double total = 0.0;

    for (auto& [key, entry] : wans_) {
        (void)key;
        std::optional<double> wf;
        if (const auto it = warmup_factors.find(entry.ifname);
            it != warmup_factors.end()) {
            wf = it->second;
        }
        // Keep raw/gate freshness consistent when warmup factor or peer count changed.
        const double raw = compute_raw_score_locked(entry, wf);
        entry.raw_score = raw;
        if (raw <= 0.0) {
            entry.smoothed_score = 0.0;
            entry.has_score_sample = false;
            continue;
        }
        if (!entry.has_score_sample) {
            entry.smoothed_score = raw;
            entry.has_score_sample = true;
        } else if (wf.has_value() && *wf < 1.0) {
            // Reflect progressive warmup ramp immediately without double-multiplying.
            entry.smoothed_score = raw;
        }

        std::string bind_ip;
        if (!supports_family_locked(entry, target.family, bind_ip)) {
            continue;
        }
        if (entry.smoothed_score > 0.0) {
            eligible.push_back(Candidate{&entry, entry.smoothed_score});
            total += entry.smoothed_score;
        }
    }

    if (eligible.empty() || total <= 0.0) {
        // Fallback: if NO UP_HEALTHY or WARMUP WAN can serve target.family,
        // allow active DEGRADED WANs so single-WAN high-RTT links do not stall.
        for (const auto& [key, entry] : wans_) {
            (void)key;
            std::string bind_ip;
            if (!supports_family_locked(entry, target.family, bind_ip)) {
                continue;
            }
            const double deg_score =
                compute_degraded_fallback_score_locked(entry);
            if (deg_score > 0.0) {
                eligible.push_back(Candidate{&entry, deg_score});
                total += deg_score;
            }
        }
        if (eligible.empty() || total <= 0.0) {
            return std::nullopt;
        }
    }

    double max_score = 0.0;
    double min_cost_weight = std::numeric_limits<double>::infinity();
    bool any_used = false;
    bool any_established = false;
    for (const auto& c : eligible) {
        max_score = std::max(max_score, c.score);
        min_cost_weight = std::min(min_cost_weight,
                                   std::max(1.0, c.entry->policy.cost_weight));
        if ((c.entry->connecting_peers + c.entry->established_peers) > 0u) {
            any_used = true;
        }
        if (c.entry->established_peers > 0u) {
            any_established = true;
        }
    }

    const std::vector<Candidate>* pool = &eligible;
    double pool_total = total;
    std::vector<Candidate> unused_comparable;
    if (any_used) {
        double unused_total = 0.0;
        for (const auto& c : eligible) {
            const double cw = std::max(1.0, c.entry->policy.cost_weight);
            if ((c.entry->connecting_peers + c.entry->established_peers) == 0u &&
                c.entry->health.state == common::WanState::UP_HEALTHY &&
                cw <= min_cost_weight * 1.5 &&
                c.score >= 0.05 * max_score) {
                unused_comparable.push_back(c);
                unused_total += c.score;
            }
        }
        if (!unused_comparable.empty() && unused_total > 0.0) {
            pool = &unused_comparable;
            pool_total = unused_total;
        }
    }

    std::vector<Candidate> unestablished_healthy;
    if (pool == &eligible && any_established) {
        double unestablished_total = 0.0;
        for (const auto& c : eligible) {
            const double cw = std::max(1.0, c.entry->policy.cost_weight);
            if (c.entry->established_peers == 0u &&
                c.entry->health.state == common::WanState::UP_HEALTHY &&
                cw <= min_cost_weight * 1.5 &&
                c.score >= 0.05 * max_score) {
                const double w =
                    c.score / (1.0 + static_cast<double>(c.entry->connecting_peers));
                unestablished_healthy.push_back(Candidate{c.entry, w});
                unestablished_total += w;
            }
        }
        if (!unestablished_healthy.empty() && unestablished_total > 0.0) {
            pool = &unestablished_healthy;
            pool_total = unestablished_total;
        }
    }

    std::uniform_real_distribution<double> dist(0.0, pool_total);
    const double pick = dist(rng_);
    double cumulative = 0.0;
    const WanEntry* chosen = pool->back().entry;
    for (const auto& c : *pool) {
        cumulative += c.score;
        if (pick <= cumulative) {
            chosen = c.entry;
            break;
        }
    }
    if (out_selected_key != nullptr) {
        *out_selected_key = chosen->key;
    }
    return build_selected_wan_locked(*chosen, target.family);
}

std::optional<SelectedWan> PeerScheduler::select_interface_for_tracker_or_dht(
    platform::AddressFamily family) const {
    std::lock_guard<std::mutex> lock(mutex_);

    auto pick_tier = [&](bool allow_warmup, bool allow_degraded,
                         bool allow_metered) -> std::optional<SelectedWan> {
        const WanEntry* best = nullptr;
        std::tuple<double, double, double> best_rank{-1.0, -1.0, -1.0};

        for (const auto& [key, entry] : wans_) {
            (void)key;
            if (!entry.policy.enabled || !entry.is_eligible_wan ||
                (entry.policy.is_metered && entry.bw.metered_cap_reached)) {
                continue;
            }
            if (allow_degraded) {
                if (entry.health.state != common::WanState::DEGRADED) {
                    continue;
                }
            } else if (entry.health.state != common::WanState::UP_HEALTHY &&
                       !(allow_warmup &&
                         entry.health.state == common::WanState::WARMUP)) {
                continue;
            }
            if (!allow_metered && entry.policy.is_metered) {
                continue;
            }
            std::string bind_ip;
            if (!supports_family_locked(entry, family, bind_ip)) {
                continue;
            }
            const double effective_score =
                allow_degraded
                    ? compute_degraded_fallback_score_locked(entry)
                    : ((entry.smoothed_score > 0.0)
                           ? entry.smoothed_score
                           : compute_raw_score_locked(entry, std::nullopt));
            if (effective_score <= 0.0) {
                continue;
            }
            const auto rank = std::make_tuple(
                effective_score,
                entry.health.stability_score,
                -entry.health.ewma_rtt_ms);
            if (best == nullptr || rank > best_rank) {
                best = &entry;
                best_rank = rank;
            }
        }
        if (best != nullptr) {
            return build_selected_wan_locked(*best, family);
        }
        return std::nullopt;
    };

    // Tier 1: UP_HEALTHY & non-metered
    if (auto res = pick_tier(/*allow_warmup=*/false, /*allow_degraded=*/false,
                             /*allow_metered=*/false)) {
        return res;
    }
    // Tier 2: WARMUP & non-metered
    if (auto res = pick_tier(/*allow_warmup=*/true, /*allow_degraded=*/false,
                             /*allow_metered=*/false)) {
        return res;
    }
    // Tier 3: UP_HEALTHY metered
    if (auto res = pick_tier(/*allow_warmup=*/false, /*allow_degraded=*/false,
                             /*allow_metered=*/true)) {
        return res;
    }
    // Tier 4: WARMUP metered
    if (auto res = pick_tier(/*allow_warmup=*/true, /*allow_degraded=*/false,
                             /*allow_metered=*/true)) {
        return res;
    }
    // Tier 5: DEGRADED & non-metered (fallback when no UP_HEALTHY/WARMUP WAN exists)
    if (auto res = pick_tier(/*allow_warmup=*/false, /*allow_degraded=*/true,
                             /*allow_metered=*/false)) {
        return res;
    }
    // Tier 6: DEGRADED metered (last resort)
    return pick_tier(/*allow_warmup=*/false, /*allow_degraded=*/true,
                     /*allow_metered=*/true);
}

bool PeerScheduler::record_peer_connecting_locked(
    uint64_t conn_id,
    const std::string& key,
    std::chrono::steady_clock::time_point now,
    std::optional<double> external_warmup_factor) {
    if (conns_.find(conn_id) != conns_.end()) {
        return true;  // Already pinned; never switch mid-connection.
    }
    auto it = wans_.find(key);
    if (it == wans_.end()) {
        return false;
    }
    const uint32_t active =
        it->second.connecting_peers + it->second.established_peers;
    if (it->second.policy.max_peers == 0u || active >= it->second.policy.max_peers) {
        return false;
    }
    ++it->second.connecting_peers;
    conns_.emplace(conn_id,
                   PeerConnEntry{key, it->second.ifname, PeerConnState::Connecting, now});
    refresh_entry_immediate_locked(it->second, external_warmup_factor, false);
    return true;
}

void PeerScheduler::erase_conn_locked(
    std::map<uint64_t, PeerConnEntry>::iterator cit) {
    if (const auto wit = wans_.find(cit->second.key); wit != wans_.end()) {
        if (cit->second.state == PeerConnState::Connecting) {
            if (wit->second.connecting_peers > 0u) {
                --wit->second.connecting_peers;
            }
        } else {
            if (wit->second.established_peers > 0u) {
                --wit->second.established_peers;
            }
        }
        refresh_entry_immediate_locked(wit->second, std::nullopt, false);
    }
    conns_.erase(cit);
}

bool PeerScheduler::on_peer_connecting(
    uint64_t conn_id,
    std::string_view ifname_or_id,
    std::chrono::steady_clock::time_point now) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (conns_.find(conn_id) != conns_.end()) {
        return true;  // Already pinned; never switch mid-connection.
    }
    const std::string key = resolve_key_locked(ifname_or_id);
    if (key.empty()) {
        return false;
    }
    return record_peer_connecting_locked(conn_id, key, now, std::nullopt);
}

void PeerScheduler::on_peer_connected(uint64_t conn_id,
                                      std::string_view ifname_or_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (const auto cit = conns_.find(conn_id); cit != conns_.end()) {
        if (cit->second.state == PeerConnState::Connecting) {
            cit->second.state = PeerConnState::Established;
            if (const auto wit = wans_.find(cit->second.key); wit != wans_.end()) {
                if (wit->second.connecting_peers > 0u) {
                    --wit->second.connecting_peers;
                }
                ++wit->second.established_peers;
                refresh_entry_immediate_locked(wit->second, std::nullopt, false);
            }
        }
        return;  // Keep original pinned interface; never switch mid-connection.
    }

    const std::string key = resolve_key_locked(ifname_or_id);
    if (key.empty()) {
        return;
    }
    auto wit = wans_.find(key);
    if (wit == wans_.end()) {
        return;
    }
    ++wit->second.established_peers;
    conns_.emplace(conn_id,
                   PeerConnEntry{key,
                                 wit->second.ifname,
                                 PeerConnState::Established,
                                 std::chrono::steady_clock::now()});
    refresh_entry_immediate_locked(wit->second, std::nullopt, false);
}

void PeerScheduler::on_peer_closed(uint64_t conn_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto cit = conns_.find(conn_id);
    if (cit == conns_.end()) {
        return;
    }
    erase_conn_locked(cit);
}

void PeerScheduler::clear_wan_peers(std::string_view ifname_or_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    const std::string key = resolve_key_locked(ifname_or_id);
    if (key.empty()) {
        return;
    }
    for (auto it = conns_.begin(); it != conns_.end();) {
        if (it->second.key == key) {
            it = conns_.erase(it);
        } else {
            ++it;
        }
    }
    if (const auto wit = wans_.find(key); wit != wans_.end()) {
        wit->second.connecting_peers = 0;
        wit->second.established_peers = 0;
        refresh_entry_immediate_locked(wit->second, std::nullopt, false);
    }
}

std::optional<std::string> PeerScheduler::pinned_interface(uint64_t conn_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = conns_.find(conn_id);
    if (it == conns_.end()) {
        return std::nullopt;
    }
    return it->second.ifname;
}

std::vector<WanSchedulerSnapshot> PeerScheduler::snapshots() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<WanSchedulerSnapshot> out;
    out.reserve(wans_.size());
    for (const auto& [k, e] : wans_) {
        (void)k;
        WanSchedulerSnapshot s{};
        s.ifname = e.ifname;
        s.native_id = e.native_id;
        s.ifindex = e.ifindex;
        s.fwmark = e.fwmark;
        s.state = e.health.state;
        s.enabled = e.policy.enabled;
        s.is_eligible_wan = e.is_eligible_wan;
        s.is_metered = e.policy.is_metered;
        s.metered_cap_reached = e.policy.is_metered && e.bw.metered_cap_reached;
        s.outbound_only = e.policy.outbound_only;
        s.raw_score = e.raw_score;
        s.score = e.smoothed_score;
        const double bg_dl_mbps = std::max(0.0, e.bw.background_rx_bps) / 1.0e6;
        s.ewma_dl_capacity_mbps =
            (e.has_bw_sample && e.bw.ewma_dl_capacity_mbps > 0.0)
                ? std::max(0.05, e.bw.ewma_dl_capacity_mbps - bg_dl_mbps)
                : cached_config_.scheduler.initial_capacity_mbps;
        s.ewma_rtt_ms = e.health.ewma_rtt_ms;
        s.ewma_loss = e.health.ewma_loss;
        s.stability_score = e.health.stability_score;
        s.ul_utilization = e.bw.ul_utilization;
        s.cost_weight = e.policy.cost_weight;
        s.max_peers = e.policy.max_peers;
        s.target_peers = e.policy.target_peers;
        s.connecting_peers = e.connecting_peers;
        s.established_peers = e.established_peers;
        s.active_peers = e.connecting_peers + e.established_peers;
        out.push_back(std::move(s));
    }
    return out;
}

std::optional<WanSchedulerSnapshot> PeerScheduler::interface_snapshot(
    std::string_view ifname_or_id) const {
    const auto all = snapshots();
    for (const auto& s : all) {
        if (s.ifname == ifname_or_id || s.native_id == ifname_or_id) {
            return s;
        }
    }
    return std::nullopt;
}

#if defined(__linux__)
steer::SteerPolicyBridge::PolicyResolver PeerScheduler::make_steer_resolver() {
    return [this](const steer::SteerRequest& req)
               -> std::optional<steer::BridgeDecision> {
        if (req.hook == steer::HookKind::Close) {
            if (req.sockfd_key != 0u) {
                on_peer_closed(req.sockfd_key);
            }
            return std::nullopt;
        }
        if (req.hook != steer::HookKind::Connect) {
            return std::nullopt;
        }

        platform::AddressFamily fam = platform::AddressFamily::Any;
        if (req.family == steer::AddressFamily::IPv4) {
            fam = platform::AddressFamily::IPv4;
        } else if (req.family == steer::AddressFamily::IPv6) {
            fam = platform::AddressFamily::IPv6;
        }

        const auto now = std::chrono::steady_clock::now();
        const auto warmup_factors = query_warmup_factors(now);

        std::lock_guard<std::mutex> lock(mutex_);
        prune_stale_connecting_locked(now);

        if (req.sockfd_key != 0u) {
            if (const auto cit = conns_.find(req.sockfd_key); cit != conns_.end()) {
                if (const auto wit = wans_.find(cit->second.key); wit != wans_.end()) {
                    const auto& e = wit->second;
                    std::string bind_ip;
                    if (e.policy.enabled && e.is_eligible_wan &&
                        common::is_schedulable_wan_state(e.health.state) &&
                        !(e.policy.is_metered && e.bw.metered_cap_reached) &&
                        e.policy.max_peers > 0u &&
                        supports_family_locked(e, fam, bind_ip)) {
                        return steer::BridgeDecision{
                            .allow = true,
                            .bypass = false,
                            .mark = e.fwmark,
                            .bind_ip = std::move(bind_ip),
                            .ifname = e.ifname,
                        };
                    }
                }
                // Stale pinned entry (WAN removed or no longer schedulable/eligible):
                // evict and decrement its slot before selecting a replacement WAN.
                erase_conn_locked(cit);
            }
        }

        std::string selected_key;
        const auto sel = select_interface_for_new_peer_locked(
            PeerTarget{req.addr_str, req.port, fam, false},
            warmup_factors,
            now,
            &selected_key);
        if (!sel.has_value()) {
            return std::nullopt;
        }

        if (options_.auto_track_steer_connects && req.sockfd_key != 0u) {
            std::optional<double> wf;
            if (const auto wfit = warmup_factors.find(sel->ifname);
                wfit != warmup_factors.end()) {
                wf = wfit->second;
            }
            if (!record_peer_connecting_locked(req.sockfd_key, selected_key, now, wf)) {
                return std::nullopt;
            }
        }

        return steer::BridgeDecision{
            .allow = true,
            .bypass = false,
            .mark = sel->fwmark,
            .bind_ip = sel->bind_ip,
            .ifname = sel->ifname,
        };
    };
}
#endif

}  // namespace jumpup::peer_sched
