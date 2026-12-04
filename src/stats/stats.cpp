#include "jumpup/stats/stats.hpp"

#include "jumpup/platform/platform.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace jumpup::stats {

namespace {

double sanitize_non_negative(double value) noexcept {
    if (!std::isfinite(value) || value < 0.0) {
        return 0.0;
    }
    return value;
}

double sanitize_unit_interval(double value) noexcept {
    if (!std::isfinite(value)) {
        return 0.0;
    }
    return std::clamp(value, 0.0, 1.0);
}

std::string canonical_iface_key(std::string_view native_id,
                                std::string_view ifname) {
    if (!native_id.empty()) {
        return std::string(native_id);
    }
    return std::string(ifname);
}

std::string resolve_platform_name(const platform::PlatformCapabilities& caps) {
    if (!caps.os_name.empty()) {
        return caps.os_name;
    }
    return std::string(platform::to_string(caps.os));
}

MptcpStatusSnapshot build_mptcp_snapshot(
    const platform::PlatformCapabilities& caps,
    const config::JumpUpConfig& cfg,
    IMptcpStatusProvider* mptcp_provider) {
    if (mptcp_provider != nullptr) {
        return mptcp_provider->mptcp_status();
    }
    MptcpStatusSnapshot out{};
    out.supported = caps.mptcp_supported;
    out.enabled = cfg.mptcp.enabled;
    out.tunnel_active = false;
    out.vps_host = cfg.mptcp.vps_host;
    out.vps_port = cfg.mptcp.vps_port;
    out.path_manager = cfg.mptcp.path_manager;
    out.fwmark = cfg.mptcp.fwmark;
    return out;
}

template <typename T>
class IndexedLookup {
public:
    void insert(std::string_view native_id,
                std::string_view ifname,
                const T* ptr) {
        if (ptr == nullptr) {
            return;
        }
        if (!native_id.empty()) {
            by_native_.emplace(std::string(native_id), ptr);
        }
        if (!ifname.empty()) {
            by_ifname_.emplace(std::string(ifname), ptr);
        }
    }

    [[nodiscard]] const T* find(std::string_view key,
                                std::string_view native_id,
                                std::string_view ifname) const {
        if (!native_id.empty()) {
            if (const auto it = by_native_.find(std::string(native_id));
                it != by_native_.end()) {
                return it->second;
            }
        }
        if (!ifname.empty()) {
            if (const auto it = by_ifname_.find(std::string(ifname));
                it != by_ifname_.end()) {
                return it->second;
            }
        }
        if (!key.empty()) {
            const std::string key_str(key);
            if (const auto it = by_native_.find(key_str);
                it != by_native_.end()) {
                return it->second;
            }
            if (const auto it = by_ifname_.find(key_str);
                it != by_ifname_.end()) {
                return it->second;
            }
        }
        return nullptr;
    }

private:
    std::map<std::string, const T*> by_native_{};
    std::map<std::string, const T*> by_ifname_{};
};

config::InterfacePolicyConfig resolve_policy(
    const config::JumpUpConfig& cfg,
    bool has_config_mgr,
    std::string_view ifname,
    std::string_view native_id,
    const net_discover::DiscoveredInterface* disc) {
    if (has_config_mgr) {
        if (!ifname.empty()) {
            if (const auto it = cfg.interfaces.find(std::string(ifname));
                it != cfg.interfaces.end()) {
                return it->second;
            }
        }
        if (!native_id.empty()) {
            if (const auto it = cfg.interfaces.find(std::string(native_id));
                it != cfg.interfaces.end()) {
                return it->second;
            }
        }
    }
    if (disc != nullptr) {
        return disc->policy;
    }
    if (!ifname.empty()) {
        if (const auto it = cfg.interfaces.find(std::string(ifname));
            it != cfg.interfaces.end()) {
            return it->second;
        }
    }
    if (!native_id.empty()) {
        if (const auto it = cfg.interfaces.find(std::string(native_id));
            it != cfg.interfaces.end()) {
            return it->second;
        }
    }
    return config::InterfacePolicyConfig{};
}

}  // namespace

StatsAggregator::StatsAggregator(StatsDependencies deps,
                                 StatsAggregatorOptions options)
    : deps_(std::move(deps)), options_(std::move(options)) {
    const platform::PlatformCapabilities caps =
        options_.capabilities_override.has_value()
            ? *options_.capabilities_override
            : platform::platform_capabilities();
    const config::JumpUpConfig cfg =
        deps_.config_mgr != nullptr ? deps_.config_mgr->snapshot()
                                    : config::JumpUpConfig{};

    current_.timestamp = std::chrono::system_clock::now();
    current_.status.capabilities = caps;
    current_.status.platform = resolve_platform_name(caps);
    current_.mptcp = build_mptcp_snapshot(caps, cfg, deps_.mptcp_provider);
    current_.status.mptcp = current_.mptcp;
    if (deps_.recovery_mgr != nullptr) {
        current_.status.all_wans_down_paused =
            deps_.recovery_mgr->all_wans_down_paused();
    }
    if (deps_.verifier != nullptr) {
        current_.status.verified_bytes = deps_.verifier->total_verified_bytes();
    }
}

void StatsAggregator::set_engine_provider(IEngineStatsProvider* provider) {
    std::lock_guard<std::mutex> lock(providers_mutex_);
    deps_.engine_provider = provider;
}

void StatsAggregator::set_mptcp_provider(IMptcpStatusProvider* provider) {
    std::lock_guard<std::mutex> lock(providers_mutex_);
    deps_.mptcp_provider = provider;
}

void StatsAggregator::tick() {
    std::lock_guard<std::mutex> tick_lock(tick_mutex_);
    StatsDependencies deps_copy{};
    {
        std::lock_guard<std::mutex> lock(providers_mutex_);
        deps_copy = deps_;
    }

    const platform::PlatformCapabilities caps =
        options_.capabilities_override.has_value()
            ? *options_.capabilities_override
            : platform::platform_capabilities();

    const bool has_config_mgr = deps_copy.config_mgr != nullptr;
    const config::JumpUpConfig cfg =
        has_config_mgr ? deps_copy.config_mgr->snapshot()
                       : config::JumpUpConfig{};

    const std::vector<net_discover::DiscoveredInterface> discovered =
        deps_copy.net_discover != nullptr ? deps_copy.net_discover->snapshot()
                                          : std::vector<net_discover::DiscoveredInterface>{};
    const std::vector<health_mon::InterfaceHealth> healths =
        deps_copy.health_mon != nullptr ? deps_copy.health_mon->snapshot()
                                        : std::vector<health_mon::InterfaceHealth>{};
    const std::vector<bw_meter::InterfaceBandwidth> bws =
        deps_copy.bw_meter != nullptr ? deps_copy.bw_meter->snapshot()
                                      : std::vector<bw_meter::InterfaceBandwidth>{};
    const std::vector<peer_sched::WanSchedulerSnapshot> scheds =
        deps_copy.peer_sched != nullptr ? deps_copy.peer_sched->snapshots()
                                        : std::vector<peer_sched::WanSchedulerSnapshot>{};
    const std::vector<piece_sched::WanBlockLatencyStats> block_stats =
        deps_copy.piece_sched != nullptr ? deps_copy.piece_sched->wan_stats()
                                         : std::vector<piece_sched::WanBlockLatencyStats>{};
    const bool all_wans_down_paused =
        deps_copy.recovery_mgr != nullptr
            ? deps_copy.recovery_mgr->all_wans_down_paused()
            : false;

    const std::vector<verifier::TorrentVerifyStatus> verify_statuses =
        deps_copy.verifier != nullptr ? deps_copy.verifier->all_torrent_statuses()
                                      : std::vector<verifier::TorrentVerifyStatus>{};
    std::vector<TorrentTelemetrySnapshot> torrents =
        deps_copy.engine_provider != nullptr
            ? deps_copy.engine_provider->torrents_snapshot()
            : std::vector<TorrentTelemetrySnapshot>{};

    const MptcpStatusSnapshot mptcp =
        build_mptcp_snapshot(caps, cfg, deps_copy.mptcp_provider);

    const std::vector<diag::AlertEntry> alerts =
        deps_copy.alerts != nullptr
            ? deps_copy.alerts->recent_alerts(options_.alert_limit)
            : std::vector<diag::AlertEntry>{};

    // Reconcile torrents against Verifier so verified_bytes never regresses.
    std::map<std::string, const verifier::TorrentVerifyStatus*> verify_by_id;
    for (const auto& vs : verify_statuses) {
        if (!vs.torrent_id.empty()) {
            verify_by_id.emplace(vs.torrent_id, &vs);
        }
    }

    for (auto& t : torrents) {
        if (t.infohash.empty()) {
            t.infohash = t.id;
        }
        if (t.id.empty()) {
            t.id = t.infohash;
        }

        const verifier::TorrentVerifyStatus* vst = nullptr;
        if (const auto it = verify_by_id.find(t.id); it != verify_by_id.end()) {
            vst = it->second;
        } else if (const auto it2 = verify_by_id.find(t.infohash);
                   it2 != verify_by_id.end()) {
            vst = it2->second;
        }

        if (vst != nullptr) {
            t.verified_bytes = std::max(t.verified_bytes, vst->verified_bytes);
            t.hash_fail_count = std::max(t.hash_fail_count, vst->hash_fail_count);
            if (t.total_bytes == 0u) {
                t.total_bytes = vst->total_payload_bytes;
            }
            if (t.name.empty()) {
                t.name = vst->name;
            }
        }

        t.progress = sanitize_unit_interval(t.progress);
        t.dl_rate = sanitize_non_negative(t.dl_rate);
        t.ul_rate = sanitize_non_negative(t.ul_rate);

        if (t.active_peers == 0u && !t.peers_by_wan.empty()) {
            uint32_t sum_peers = 0;
            for (const auto& [wan, cnt] : t.peers_by_wan) {
                (void)wan;
                sum_peers += cnt;
            }
            t.active_peers = sum_peers;
        }
    }

    // Build interface lookup tables.
    IndexedLookup<net_discover::DiscoveredInterface> disc_lookup;
    for (const auto& d : discovered) {
        disc_lookup.insert(d.platform_info.native_id, d.platform_info.name, &d);
    }

    IndexedLookup<health_mon::InterfaceHealth> health_lookup;
    for (const auto& h : healths) {
        health_lookup.insert(h.native_id, h.ifname, &h);
    }

    IndexedLookup<bw_meter::InterfaceBandwidth> bw_lookup;
    for (const auto& b : bws) {
        bw_lookup.insert(b.native_id, b.ifname, &b);
    }

    IndexedLookup<peer_sched::WanSchedulerSnapshot> sched_lookup;
    for (const auto& s : scheds) {
        sched_lookup.insert(s.native_id, s.ifname, &s);
    }

    std::map<std::string, const piece_sched::WanBlockLatencyStats*> blk_by_ifname;
    for (const auto& bs : block_stats) {
        if (!bs.ifname.empty()) {
            blk_by_ifname.emplace(bs.ifname, &bs);
        }
    }

    struct KeyInfo {
        std::string key{};
        std::string native_id{};
        std::string ifname{};
    };
    std::vector<KeyInfo> ordered_keys;
    if (deps_copy.net_discover != nullptr) {
        ordered_keys.reserve(discovered.size());
        for (const auto& d : discovered) {
            ordered_keys.push_back(KeyInfo{
                canonical_iface_key(d.platform_info.native_id,
                                    d.platform_info.name),
                d.platform_info.native_id,
                d.platform_info.name,
            });
        }
    } else {
        struct Entry {
            KeyInfo info{};
            bool active = true;
        };
        std::vector<Entry> entries;
        std::map<std::string, std::size_t> by_native;
        std::map<std::string, std::size_t> by_ifname;

        auto find_idx = [&](std::string_view id) -> std::optional<std::size_t> {
            if (id.empty()) {
                return std::nullopt;
            }
            const std::string id_str(id);
            if (const auto it = by_native.find(id_str);
                it != by_native.end()) {
                return it->second;
            }
            if (const auto it = by_ifname.find(id_str);
                it != by_ifname.end()) {
                return it->second;
            }
            return std::nullopt;
        };

        auto add_key = [&](std::string_view native_id, std::string_view ifname) {
            if (native_id.empty() && ifname.empty()) {
                return;
            }
            const std::optional<std::size_t> idx_n = find_idx(native_id);
            const std::optional<std::size_t> idx_i = find_idx(ifname);

            std::size_t target = 0;
            if (idx_n.has_value() && idx_i.has_value()) {
                target = std::min(*idx_n, *idx_i);
                const std::size_t other = std::max(*idx_n, *idx_i);
                if (target != other && entries[other].active) {
                    if (entries[target].info.native_id.empty() &&
                        !entries[other].info.native_id.empty()) {
                        entries[target].info.native_id =
                            entries[other].info.native_id;
                    }
                    if (entries[target].info.ifname.empty() &&
                        !entries[other].info.ifname.empty()) {
                        entries[target].info.ifname = entries[other].info.ifname;
                    }
                    entries[other].active = false;
                    for (auto& [k, v] : by_native) {
                        (void)k;
                        if (v == other) {
                            v = target;
                        }
                    }
                    for (auto& [k, v] : by_ifname) {
                        (void)k;
                        if (v == other) {
                            v = target;
                        }
                    }
                }
            } else if (idx_n.has_value()) {
                target = *idx_n;
            } else if (idx_i.has_value()) {
                target = *idx_i;
            } else {
                target = entries.size();
                entries.push_back(Entry{
                    KeyInfo{canonical_iface_key(native_id, ifname),
                            std::string(native_id), std::string(ifname)},
                    true});
            }

            auto& info = entries[target].info;
            if (info.native_id.empty() && !native_id.empty()) {
                info.native_id = std::string(native_id);
            }
            if (info.ifname.empty() && !ifname.empty()) {
                info.ifname = std::string(ifname);
            }
            info.key = canonical_iface_key(info.native_id, info.ifname);
            if (!info.native_id.empty()) {
                by_native[info.native_id] = target;
            }
            if (!info.ifname.empty()) {
                by_ifname[info.ifname] = target;
            }
        };

        for (const auto& h : healths) add_key(h.native_id, h.ifname);
        for (const auto& b : bws) add_key(b.native_id, b.ifname);
        for (const auto& s : scheds) add_key(s.native_id, s.ifname);

        ordered_keys.reserve(entries.size());
        for (auto& entry : entries) {
            if (entry.active) {
                ordered_keys.push_back(std::move(entry.info));
            }
        }
        std::sort(ordered_keys.begin(), ordered_keys.end(),
                  [](const KeyInfo& a, const KeyInfo& b) {
                      return a.key < b.key;
                  });
    }

    std::vector<InterfaceTelemetrySnapshot> interfaces;
    interfaces.reserve(ordered_keys.size());

    for (const auto& ki : ordered_keys) {
        const auto* disc = disc_lookup.find(ki.key, ki.native_id, ki.ifname);
        const auto* health = health_lookup.find(ki.key, ki.native_id, ki.ifname);
        const auto* bw = bw_lookup.find(ki.key, ki.native_id, ki.ifname);
        const auto* sched = sched_lookup.find(ki.key, ki.native_id, ki.ifname);

        InterfaceTelemetrySnapshot iface{};
        if (disc != nullptr) {
            const auto& pi = disc->platform_info;
            iface.ifname = pi.name;
            iface.native_id = pi.native_id;
            iface.ifindex = pi.ifindex;
            iface.type = pi.type;
            iface.mac_addr = pi.mac_addr;
            iface.gateway_v4 = pi.gateway_v4.value_or("");
            iface.gateway_v6 = pi.gateway_v6.value_or("");
            iface.ipv4_addrs.reserve(pi.ipv4_addrs.size());
            for (const auto& addr : pi.ipv4_addrs) {
                iface.ipv4_addrs.push_back(addr.address);
            }
            iface.ipv6_addrs.reserve(pi.ipv6_addrs.size());
            for (const auto& addr : pi.ipv6_addrs) {
                iface.ipv6_addrs.push_back(addr.address);
            }
            iface.admin_up = pi.admin_up;
            iface.carrier_up = pi.carrier_up;
            iface.mtu = pi.mtu;
        } else {
            iface.ifname = ki.ifname;
            iface.native_id = ki.native_id;
        }

        if (iface.ifname.empty()) {
            if (health != nullptr && !health->ifname.empty()) {
                iface.ifname = health->ifname;
            } else if (bw != nullptr && !bw->ifname.empty()) {
                iface.ifname = bw->ifname;
            } else if (sched != nullptr && !sched->ifname.empty()) {
                iface.ifname = sched->ifname;
            } else {
                iface.ifname = iface.native_id;
            }
        }
        if (iface.native_id.empty()) {
            if (health != nullptr && !health->native_id.empty()) {
                iface.native_id = health->native_id;
            } else if (bw != nullptr && !bw->native_id.empty()) {
                iface.native_id = bw->native_id;
            } else if (sched != nullptr && !sched->native_id.empty()) {
                iface.native_id = sched->native_id;
            } else {
                iface.native_id = iface.ifname;
            }
        }
        if (iface.ifindex == 0u) {
            if (health != nullptr && health->ifindex != 0u) {
                iface.ifindex = health->ifindex;
            } else if (bw != nullptr && bw->ifindex != 0u) {
                iface.ifindex = bw->ifindex;
            } else if (sched != nullptr && sched->ifindex != 0u) {
                iface.ifindex = sched->ifindex;
            }
        }

        const config::InterfacePolicyConfig policy = resolve_policy(
            cfg, has_config_mgr, iface.ifname, iface.native_id, disc);

        iface.enabled = policy.enabled;
        iface.metered = policy.is_metered;
        iface.metered_limit_bytes = policy.metered_limit_bytes;
        iface.metered_cap_mb = policy.metered_cap_mb();
        iface.cost_weight = policy.cost_weight;
        iface.max_peers = policy.max_peers;
        iface.target_peers = policy.target_peers;
        iface.outbound_only = policy.outbound_only;

        if (disc != nullptr) {
            iface.is_eligible_wan = net_discover::is_interface_eligible_wan(
                disc->platform_info, policy);
        } else if (sched != nullptr) {
            iface.is_eligible_wan = sched->is_eligible_wan && iface.enabled;
        }

        if (!iface.enabled) {
            iface.state = common::WanState::DISABLED_BY_USER;
        } else if (health != nullptr) {
            iface.state = health->state;
        } else if (sched != nullptr) {
            iface.state = sched->state;
        } else {
            iface.state = common::WanState::DOWN;
        }

        if (health != nullptr) {
            iface.ewma_rtt_ms = sanitize_non_negative(health->ewma_rtt_ms);
            iface.ewma_jitter_ms = sanitize_non_negative(health->ewma_jitter_ms);
            iface.ewma_loss = sanitize_unit_interval(health->ewma_loss);
            iface.stability_score =
                sanitize_unit_interval(health->stability_score);
        } else if (sched != nullptr) {
            iface.ewma_rtt_ms = sanitize_non_negative(sched->ewma_rtt_ms);
            iface.ewma_loss = sanitize_unit_interval(sched->ewma_loss);
            iface.stability_score =
                sanitize_unit_interval(sched->stability_score);
        }

        if (bw != nullptr) {
            iface.rx_bps = sanitize_non_negative(bw->rx_bps);
            iface.tx_bps = sanitize_non_negative(bw->tx_bps);
            iface.total_rx_bytes = bw->total_rx_bytes;
            iface.total_tx_bytes = bw->total_tx_bytes;
            iface.torrent_rx_bytes = bw->torrent_rx_bytes;
            iface.torrent_tx_bytes = bw->torrent_tx_bytes;
            iface.torrent_rx_bps = sanitize_non_negative(bw->torrent_rx_bps);
            iface.torrent_tx_bps = sanitize_non_negative(bw->torrent_tx_bps);
            iface.background_rx_bps =
                sanitize_non_negative(bw->background_rx_bps);
            iface.background_tx_bps =
                sanitize_non_negative(bw->background_tx_bps);
            iface.ewma_dl_capacity_mbps =
                sanitize_non_negative(bw->ewma_dl_capacity_mbps);
            iface.ewma_ul_capacity_mbps =
                sanitize_non_negative(bw->ewma_ul_capacity_mbps);
            iface.dl_utilization = sanitize_unit_interval(bw->dl_utilization);
            iface.ul_utilization = sanitize_unit_interval(bw->ul_utilization);
            iface.metered_bytes_used = bw->metered_bytes_used;
        } else if (sched != nullptr) {
            iface.ewma_dl_capacity_mbps =
                sanitize_non_negative(sched->ewma_dl_capacity_mbps);
            iface.ewma_ul_capacity_mbps =
                sanitize_non_negative(cfg.scheduler.initial_capacity_mbps);
            iface.ul_utilization = sanitize_unit_interval(sched->ul_utilization);
        } else {
            iface.ewma_dl_capacity_mbps =
                sanitize_non_negative(cfg.scheduler.initial_capacity_mbps);
            iface.ewma_ul_capacity_mbps =
                sanitize_non_negative(cfg.scheduler.initial_capacity_mbps);
        }

        iface.metered_cap_reached =
            iface.metered && (iface.metered_limit_bytes > 0u) &&
            (iface.metered_bytes_used >= iface.metered_limit_bytes);

        if (sched != nullptr) {
            iface.active_peers = sched->active_peers;
            iface.connecting_peers = sched->connecting_peers;
            iface.established_peers = sched->established_peers;
            iface.score = sanitize_non_negative(sched->score);
        } else {
            uint32_t wan_peers = 0;
            for (const auto& t : torrents) {
                if (const auto pit = t.peers_by_wan.find(iface.ifname);
                    pit != t.peers_by_wan.end()) {
                    wan_peers += pit->second;
                }
            }
            iface.active_peers = wan_peers;
        }

        const piece_sched::WanBlockLatencyStats* blk = nullptr;
        if (const auto bit = blk_by_ifname.find(iface.ifname);
            bit != blk_by_ifname.end()) {
            blk = bit->second;
        } else if (!iface.native_id.empty()) {
            if (const auto bit2 = blk_by_ifname.find(iface.native_id);
                bit2 != blk_by_ifname.end()) {
                blk = bit2->second;
            }
        }
        if (blk != nullptr) {
            iface.ewma_block_latency_ms =
                sanitize_non_negative(blk->ewma_block_latency_ms);
        }

        if (policy.fwmark.has_value() && *policy.fwmark != 0u) {
            iface.fwmark = *policy.fwmark;
        } else if (sched != nullptr && sched->fwmark != 0u) {
            iface.fwmark = sched->fwmark;
        } else if (disc != nullptr && disc->effective_fwmark != 0u) {
            iface.fwmark = disc->effective_fwmark;
        } else if (iface.ifindex > 0u &&
                   iface.ifindex <=
                       static_cast<uint32_t>(common::kMaxMarkIfindex)) {
            const auto mark_res =
                common::mark_for_ifindex(static_cast<int>(iface.ifindex));
            if (mark_res) {
                iface.fwmark = mark_res.value();
            }
        }

        if (policy.table_id.has_value() && *policy.table_id != 0u) {
            iface.table_id = *policy.table_id;
        } else if (disc != nullptr && disc->effective_table_id != 0u) {
            iface.table_id = disc->effective_table_id;
        } else if (iface.ifindex > 0u &&
                   iface.ifindex <=
                       static_cast<uint32_t>(common::kMaxMarkIfindex)) {
            const auto tbl_res =
                common::table_for_ifindex(static_cast<int>(iface.ifindex));
            if (tbl_res) {
                iface.table_id = tbl_res.value();
            }
        }

        interfaces.push_back(std::move(iface));
    }

    GlobalStatusSnapshot status{};
    status.platform = resolve_platform_name(caps);
    status.capabilities = caps;
    status.total_torrents = static_cast<uint32_t>(torrents.size());
    for (const auto& t : torrents) {
        if (!t.paused) {
            ++status.active_torrents;
        }
        status.active_peers += t.active_peers;
        status.dl_rate += t.dl_rate;
        status.ul_rate += t.ul_rate;
        status.verified_bytes += t.verified_bytes;
    }
    if (deps_copy.engine_provider == nullptr && deps_copy.verifier != nullptr &&
        torrents.empty()) {
        status.verified_bytes = deps_copy.verifier->total_verified_bytes();
    }
    for (const auto& iface : interfaces) {
        status.total_rx_bytes += iface.total_rx_bytes;
        status.total_tx_bytes += iface.total_tx_bytes;
    }
    status.all_wans_down_paused = all_wans_down_paused;
    status.mptcp = mptcp;

    SystemSnapshot next{};
    next.timestamp = std::chrono::system_clock::now();
    next.status = std::move(status);
    next.interfaces = std::move(interfaces);
    next.torrents = std::move(torrents);
    next.alerts = alerts;
    next.mptcp = mptcp;

    std::unique_lock<std::shared_mutex> write_lock(snapshot_mutex_);
    next.sequence = next_sequence_++;
    current_ = std::move(next);
}

SystemSnapshot StatsAggregator::snapshot() const {
    std::shared_lock<std::shared_mutex> lock(snapshot_mutex_);
    return current_;
}

GlobalStatusSnapshot StatsAggregator::status_snapshot() const {
    std::shared_lock<std::shared_mutex> lock(snapshot_mutex_);
    return current_.status;
}

std::vector<InterfaceTelemetrySnapshot>
StatsAggregator::interfaces_snapshot() const {
    std::shared_lock<std::shared_mutex> lock(snapshot_mutex_);
    return current_.interfaces;
}

std::optional<InterfaceTelemetrySnapshot> StatsAggregator::interface_snapshot(
    std::string_view ifname_or_native_id) const {
    std::shared_lock<std::shared_mutex> lock(snapshot_mutex_);
    for (const auto& iface : current_.interfaces) {
        if (iface.ifname == ifname_or_native_id ||
            iface.native_id == ifname_or_native_id) {
            return iface;
        }
    }
    return std::nullopt;
}

std::vector<TorrentTelemetrySnapshot> StatsAggregator::torrents_snapshot() const {
    std::shared_lock<std::shared_mutex> lock(snapshot_mutex_);
    return current_.torrents;
}

std::optional<TorrentTelemetrySnapshot> StatsAggregator::torrent_snapshot(
    std::string_view id_or_infohash) const {
    std::shared_lock<std::shared_mutex> lock(snapshot_mutex_);
    for (const auto& t : current_.torrents) {
        if (t.id == id_or_infohash || t.infohash == id_or_infohash) {
            return t;
        }
    }
    return std::nullopt;
}

std::optional<TorrentDetailsSnapshot> StatsAggregator::torrent_details(
    std::string_view id_or_infohash) const {
    IEngineStatsProvider* engine_provider = nullptr;
    verifier::Verifier* verifier = nullptr;
    {
        std::lock_guard<std::mutex> lock(providers_mutex_);
        engine_provider = deps_.engine_provider;
        verifier = deps_.verifier;
    }

    if (engine_provider == nullptr) {
        return std::nullopt;
    }

    auto details = engine_provider->torrent_details(id_or_infohash);
    if (!details.has_value()) {
        return std::nullopt;
    }

    auto& t = details->summary;
    if (t.infohash.empty()) {
        t.infohash = t.id;
    }
    if (t.id.empty()) {
        t.id = t.infohash;
    }

    if (verifier != nullptr) {
        std::optional<verifier::TorrentVerifyStatus> vst;
        if (!t.id.empty()) {
            vst = verifier->torrent_status(t.id);
        }
        if (!vst.has_value() && !t.infohash.empty() && t.infohash != t.id) {
            vst = verifier->torrent_status(t.infohash);
        }
        if (vst.has_value()) {
            t.verified_bytes = std::max(t.verified_bytes, vst->verified_bytes);
            t.hash_fail_count =
                std::max(t.hash_fail_count, vst->hash_fail_count);
            if (t.total_bytes == 0u) {
                t.total_bytes = vst->total_payload_bytes;
            }
            if (t.name.empty()) {
                t.name = vst->name;
            }
        }
    }

    t.progress = sanitize_unit_interval(t.progress);
    t.dl_rate = sanitize_non_negative(t.dl_rate);
    t.ul_rate = sanitize_non_negative(t.ul_rate);
    if (t.active_peers == 0u) {
        if (!t.peers_by_wan.empty()) {
            uint32_t sum_peers = 0;
            for (const auto& [wan, cnt] : t.peers_by_wan) {
                (void)wan;
                sum_peers += cnt;
            }
            t.active_peers = sum_peers;
        } else {
            t.active_peers = static_cast<uint32_t>(details->peers.size());
        }
    }

    for (auto& p : details->peers) {
        p.dl_rate = sanitize_non_negative(p.dl_rate);
        p.ul_rate = sanitize_non_negative(p.ul_rate);
        p.progress = sanitize_unit_interval(p.progress);
    }
    for (auto& f : details->files) {
        f.progress = sanitize_unit_interval(f.progress);
    }

    return details;
}

std::vector<diag::AlertEntry> StatsAggregator::alerts_snapshot(
    std::size_t limit) const {
    diag::AlertRingBuffer* alerts_ptr = nullptr;
    {
        std::lock_guard<std::mutex> lock(providers_mutex_);
        alerts_ptr = deps_.alerts;
    }

    if (alerts_ptr != nullptr) {
        const std::size_t effective_limit =
            limit > 0u ? limit : options_.alert_limit;
        return alerts_ptr->recent_alerts(effective_limit);
    }

    std::shared_lock<std::shared_mutex> lock(snapshot_mutex_);
    if (limit == 0u || limit >= current_.alerts.size()) {
        return current_.alerts;
    }
    return std::vector<diag::AlertEntry>(
        current_.alerts.begin(),
        current_.alerts.begin() + static_cast<std::ptrdiff_t>(limit));
}

MptcpStatusSnapshot StatsAggregator::mptcp_snapshot() const {
    std::shared_lock<std::shared_mutex> lock(snapshot_mutex_);
    return current_.mptcp;
}

DiagnosticsTelemetrySnapshot StatsAggregator::diagnostics_snapshot(
    const diag::DiagnosticOptions& opts) const {
    StatsDependencies deps_copy{};
    {
        std::lock_guard<std::mutex> lock(providers_mutex_);
        deps_copy = deps_;
    }

    DiagnosticsTelemetrySnapshot out{};
    out.libtorrent_version = options_.engine_unavailable_version;

    if (deps_copy.diag_collector != nullptr) {
        auto diag_res = deps_copy.diag_collector->collect_snapshot(opts);
        if (diag_res) {
            out.system = std::move(diag_res.value());
        } else {
            out.system.timestamp = std::chrono::system_clock::now();
            out.system.warnings.push_back(diag_res.error().message);
            if (opts.include_alerts && deps_copy.alerts != nullptr) {
                out.system.recent_alerts =
                    deps_copy.alerts->recent_alerts(opts.alert_limit);
            }
        }
    } else {
        out.system.timestamp = std::chrono::system_clock::now();
        if (opts.include_alerts && deps_copy.alerts != nullptr) {
            out.system.recent_alerts =
                deps_copy.alerts->recent_alerts(opts.alert_limit);
        }
    }

    if (deps_copy.engine_provider != nullptr) {
        const std::string ver = deps_copy.engine_provider->libtorrent_version();
        out.libtorrent_version =
            ver.empty() ? options_.engine_unavailable_version : ver;
        if (opts.include_sockets && out.system.sockets.empty()) {
            out.system.sockets = deps_copy.engine_provider->active_peer_sockets();
        }
    }

    if (deps_copy.verifier != nullptr) {
        out.quarantined_ips = deps_copy.verifier->quarantined_ips();
        out.peer_strikes = deps_copy.verifier->peer_strikes();
    }
    if (deps_copy.piece_sched != nullptr) {
        out.wan_block_latency = deps_copy.piece_sched->wan_stats();
    }
    if (deps_copy.recovery_mgr != nullptr) {
        out.wan_recovery = deps_copy.recovery_mgr->snapshots();
    }
    if (deps_copy.peer_sched != nullptr) {
        out.scheduler_wans = deps_copy.peer_sched->snapshots();
    }

    return out;
}

}  // namespace jumpup::stats
