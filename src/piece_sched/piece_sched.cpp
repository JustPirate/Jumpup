#include "jumpup/piece_sched/piece_sched.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace jumpup::piece_sched {

PieceScheduler::PieceScheduler(PieceSchedulerConfig cfg, diag::Logger* logger)
    : cfg_(cfg), logger_(logger) {}

void PieceScheduler::update_config(const PieceSchedulerConfig& cfg) {
    std::lock_guard<std::mutex> lock(mutex_);
    cfg_ = cfg;
}

PieceSchedulerConfig PieceScheduler::config() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return cfg_;
}

PieceScheduler::WanTrack& PieceScheduler::ensure_wan_locked(std::string_view ifname) {
    const std::string key(ifname);
    auto [it, inserted] = wans_.try_emplace(key);
    if (inserted) {
        it->second.stats.ifname = key;
        it->second.stats.ewma_block_latency_ms = cfg_.initial_block_latency_ms;
        it->second.stats.healthy = true;
    }
    return it->second;
}

void PieceScheduler::update_wan_ewma_locked(WanTrack& wt, double latency_ms) {
    const double clamped = std::max(0.1, latency_ms);
    const double alpha = std::clamp(cfg_.ewma_alpha, 0.05, 1.0);
    if (!wt.has_latency_sample) {
        wt.stats.ewma_block_latency_ms = clamped;
        wt.has_latency_sample = true;
    } else {
        wt.stats.ewma_block_latency_ms =
            alpha * clamped + (1.0 - alpha) * wt.stats.ewma_block_latency_ms;
    }
}

void PieceScheduler::remove_pending_block_locked(const BlockKey& key) {
    const auto pit = pending_blocks_.find(key);
    if (pit == pending_blocks_.end()) {
        return;
    }
    if (!pit->second.ifname.empty()) {
        if (const auto wit = wans_.find(pit->second.ifname); wit != wans_.end()) {
            if (wit->second.stats.pending_blocks > 0u) {
                --wit->second.stats.pending_blocks;
            }
        }
    }
    pending_blocks_.erase(pit);
}

void PieceScheduler::record_block_requested(
    std::string_view torrent_id,
    int32_t piece_index,
    int32_t block_index,
    std::string_view ifname,
    std::chrono::steady_clock::time_point now) {
    if (torrent_id.empty() || piece_index < 0 || block_index < 0) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const BlockKey key{std::string(torrent_id), piece_index, block_index};
    const auto existing = pending_blocks_.find(key);
    if (existing != pending_blocks_.end()) {
        if (existing->second.ifname == ifname) {
            return;
        }
        remove_pending_block_locked(key);
    }

    std::string wan_name(ifname);
    if (!wan_name.empty()) {
        auto& wt = ensure_wan_locked(wan_name);
        ++wt.stats.pending_blocks;
    }
    pending_blocks_.emplace(key, PendingBlockInfo{std::move(wan_name), now});
}

void PieceScheduler::record_block_finished(
    std::string_view torrent_id,
    int32_t piece_index,
    int32_t block_index,
    std::string_view ifname,
    std::chrono::steady_clock::time_point now) {
    if (torrent_id.empty() || piece_index < 0 || block_index < 0) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const BlockKey key{std::string(torrent_id), piece_index, block_index};
    std::string resolved_ifname(ifname);
    double measured_ms = -1.0;

    if (const auto pit = pending_blocks_.find(key); pit != pending_blocks_.end()) {
        if (resolved_ifname.empty()) {
            resolved_ifname = pit->second.ifname;
        }
        if (now >= pit->second.requested_at) {
            measured_ms =
                std::chrono::duration<double, std::milli>(now - pit->second.requested_at)
                    .count();
        }
        remove_pending_block_locked(key);
    }

    if (!resolved_ifname.empty()) {
        auto& wt = ensure_wan_locked(resolved_ifname);
        ++wt.stats.completed_blocks;
        if (measured_ms >= 0.0) {
            update_wan_ewma_locked(wt, measured_ms);
        }
    }
}

void PieceScheduler::record_block_finished_rtt(std::string_view ifname,
                                               double latency_ms) {
    if (ifname.empty() || latency_ms < 0.0) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    auto& wt = ensure_wan_locked(ifname);
    ++wt.stats.completed_blocks;
    update_wan_ewma_locked(wt, latency_ms);
}

void PieceScheduler::record_block_timeout(
    std::string_view torrent_id,
    int32_t piece_index,
    int32_t block_index,
    std::string_view ifname,
    std::chrono::steady_clock::time_point now) {
    if (torrent_id.empty() || piece_index < 0 || block_index < 0) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const BlockKey key{std::string(torrent_id), piece_index, block_index};
    std::string resolved_ifname(ifname);
    double elapsed_ms = static_cast<double>(cfg_.max_stall_ms);

    if (const auto pit = pending_blocks_.find(key); pit != pending_blocks_.end()) {
        if (resolved_ifname.empty()) {
            resolved_ifname = pit->second.ifname;
        }
        if (now >= pit->second.requested_at) {
            elapsed_ms = std::max(
                elapsed_ms,
                std::chrono::duration<double, std::milli>(now - pit->second.requested_at)
                    .count());
        }
        remove_pending_block_locked(key);
    }

    if (!resolved_ifname.empty()) {
        auto& wt = ensure_wan_locked(resolved_ifname);
        ++wt.stats.timed_out_blocks;
        update_wan_ewma_locked(wt, elapsed_ms);
    }
}

void PieceScheduler::record_block_dropped(std::string_view torrent_id,
                                          int32_t piece_index,
                                          int32_t block_index) {
    if (torrent_id.empty() || piece_index < 0 || block_index < 0) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    remove_pending_block_locked(
        BlockKey{std::string(torrent_id), piece_index, block_index});
}

void PieceScheduler::on_piece_finished(std::string_view torrent_id,
                                       int32_t piece_index) {
    if (torrent_id.empty() || piece_index < 0) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto it = pending_blocks_.begin(); it != pending_blocks_.end();) {
        if (it->first.torrent_id == torrent_id &&
            it->first.piece_index == piece_index) {
            if (!it->second.ifname.empty()) {
                if (const auto wit = wans_.find(it->second.ifname);
                    wit != wans_.end() && wit->second.stats.pending_blocks > 0u) {
                    --wit->second.stats.pending_blocks;
                }
            }
            it = pending_blocks_.erase(it);
        } else {
            ++it;
        }
    }
    rescued_pieces_.erase(PieceKey{std::string(torrent_id), piece_index});
}

void PieceScheduler::on_piece_hash_failed(std::string_view torrent_id,
                                          int32_t piece_index) {
    on_piece_finished(torrent_id, piece_index);
}

void PieceScheduler::on_wan_state_changed(std::string_view ifname,
                                          common::WanState state) {
    if (ifname.empty()) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    auto& wt = ensure_wan_locked(ifname);
    wt.stats.healthy = common::is_schedulable_wan_state(state);
}

void PieceScheduler::clear_torrent(std::string_view torrent_id) {
    if (torrent_id.empty()) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto it = pending_blocks_.begin(); it != pending_blocks_.end();) {
        if (it->first.torrent_id == torrent_id) {
            if (!it->second.ifname.empty()) {
                if (const auto wit = wans_.find(it->second.ifname);
                    wit != wans_.end() && wit->second.stats.pending_blocks > 0u) {
                    --wit->second.stats.pending_blocks;
                }
            }
            it = pending_blocks_.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = rescued_pieces_.begin(); it != rescued_pieces_.end();) {
        if (it->first.torrent_id == torrent_id) {
            it = rescued_pieces_.erase(it);
        } else {
            ++it;
        }
    }
}

std::vector<PieceRescueAction> PieceScheduler::evaluate_endgame(
    std::string_view torrent_id,
    int32_t num_pieces,
    int32_t pieces_done,
    const std::vector<PartialPieceSnapshot>& download_queue,
    const std::vector<PeerSnapshot>& peers,
    std::chrono::steady_clock::time_point now) {
    if (torrent_id.empty() || num_pieces <= 0 || pieces_done >= num_pieces) {
        return {};
    }

    std::vector<PieceRescueAction> actions;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const int32_t remaining_pieces = num_pieces - pieces_done;
        const int32_t endgame_limit = std::max<int32_t>(
            1,
            std::min<int32_t>(cfg_.endgame_piece_threshold,
                              std::max<int32_t>(1, num_pieces / 10)));

        bool any_peer_endgame = false;
        std::map<std::string, const PeerSnapshot*> peer_by_ep;
        std::set<std::string> healthy_active_wans;

        for (const auto& p : peers) {
            if (!p.remote_endpoint.empty()) {
                peer_by_ep[p.remote_endpoint] = &p;
            }
            if (p.endgame_mode) {
                any_peer_endgame = true;
            }
            if (!p.snubbed && !p.wan_ifname.empty()) {
                const auto wit = wans_.find(p.wan_ifname);
                const bool is_healthy = (wit == wans_.end()) || wit->second.stats.healthy;
                if (is_healthy) {
                    healthy_active_wans.insert(p.wan_ifname);
                }
            }
        }

        const bool is_endgame =
            any_peer_endgame ||
            (remaining_pieces <= endgame_limit) ||
            (!download_queue.empty() &&
             static_cast<int32_t>(download_queue.size()) >= remaining_pieces);

        double fastest_latency_ms = std::numeric_limits<double>::infinity();
        for (const auto& wname : healthy_active_wans) {
            const auto wit = wans_.find(wname);
            const double lat = (wit != wans_.end())
                                   ? wit->second.stats.ewma_block_latency_ms
                                   : cfg_.initial_block_latency_ms;
            if (lat < fastest_latency_ms) {
                fastest_latency_ms = lat;
            }
        }
        if (!std::isfinite(fastest_latency_ms)) {
            for (const auto& [wname, wt] : wans_) {
                (void)wname;
                if (wt.stats.healthy && wt.stats.ewma_block_latency_ms < fastest_latency_ms) {
                    fastest_latency_ms = wt.stats.ewma_block_latency_ms;
                }
            }
        }
        if (!std::isfinite(fastest_latency_ms)) {
            fastest_latency_ms = cfg_.initial_block_latency_ms;
        }

        const double stall_ms = std::clamp(
            fastest_latency_ms * std::max(1.0, cfg_.slow_wan_ratio),
            static_cast<double>(cfg_.min_stall_ms),
            static_cast<double>(cfg_.max_stall_ms));
        const bool has_faster_healthy_wan = !healthy_active_wans.empty();

        const auto cooldown = std::chrono::milliseconds(cfg_.rescue_cooldown_ms);

        for (const auto& piece : download_queue) {
            if (piece.piece_index < 0) {
                continue;
            }

            bool needs_rescue = false;

            for (const auto& blk : piece.blocks) {
                if (blk.block_index < 0) {
                    continue;
                }
                const BlockKey bkey{std::string(torrent_id), piece.piece_index, blk.block_index};

                if (blk.state != BlockState::Requested) {
                    remove_pending_block_locked(bkey);
                    continue;
                }

                std::string wan = blk.wan_ifname;
                bool peer_snubbed = false;
                if (!blk.peer_endpoint.empty()) {
                    if (const auto pit = peer_by_ep.find(blk.peer_endpoint);
                        pit != peer_by_ep.end()) {
                        peer_snubbed = pit->second->snubbed;
                        if (wan.empty()) {
                            wan = pit->second->wan_ifname;
                        }
                    }
                }

                auto pb_it = pending_blocks_.find(bkey);
                if (pb_it == pending_blocks_.end()) {
                    if (!wan.empty()) {
                        auto& wt = ensure_wan_locked(wan);
                        ++wt.stats.pending_blocks;
                    }
                    pb_it = pending_blocks_
                                .emplace(bkey, PendingBlockInfo{wan, now})
                                .first;
                } else if (wan.empty()) {
                    wan = pb_it->second.ifname;
                }

                const double pending_age_ms =
                    (now >= pb_it->second.requested_at)
                        ? std::chrono::duration<double, std::milli>(
                              now - pb_it->second.requested_at)
                              .count()
                        : 0.0;

                bool wan_unhealthy = false;
                double wan_latency_ms = cfg_.initial_block_latency_ms;
                if (!wan.empty()) {
                    if (const auto wit = wans_.find(wan); wit != wans_.end()) {
                        wan_unhealthy = !wit->second.stats.healthy;
                        wan_latency_ms = wit->second.stats.ewma_block_latency_ms;
                    }
                }

                const bool stalled = (pending_age_ms >= stall_ms);
                const bool endgame_slow_wan =
                    is_endgame && !wan.empty() && has_faster_healthy_wan &&
                    (wan_latency_ms > fastest_latency_ms * std::max(1.0, cfg_.slow_wan_ratio));

                if (wan_unhealthy || peer_snubbed || stalled || endgame_slow_wan) {
                    needs_rescue = true;
                }
            }

            const PieceKey pkey{std::string(torrent_id), piece.piece_index};
            const auto rit = rescued_pieces_.find(pkey);

            if (needs_rescue) {
                const bool on_cooldown =
                    (rit != rescued_pieces_.end()) &&
                    (now >= rit->second) &&
                    ((now - rit->second) < cooldown);
                if (!on_cooldown) {
                    rescued_pieces_[pkey] = now;
                    actions.push_back(PieceRescueAction{
                        PieceRescueAction::Kind::SetDeadline,
                        std::string(torrent_id),
                        piece.piece_index,
                        0,
                    });
                }
            } else if (rit != rescued_pieces_.end() && !is_endgame) {
                rescued_pieces_.erase(rit);
                actions.push_back(PieceRescueAction{
                    PieceRescueAction::Kind::ResetDeadline,
                    std::string(torrent_id),
                    piece.piece_index,
                    0,
                });
            }
        }
    }

    if (logger_ != nullptr && !actions.empty()) {
        logger_->debug("piece_sched", "Evaluated endgame rescue actions",
                       {{"torrent_id", std::string(torrent_id)},
                        {"actions", std::to_string(actions.size())}});
    }

    return actions;
}

std::vector<WanBlockLatencyStats> PieceScheduler::wan_stats() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<WanBlockLatencyStats> out;
    out.reserve(wans_.size());
    for (const auto& [name, wt] : wans_) {
        (void)name;
        out.push_back(wt.stats);
    }
    return out;
}

std::optional<WanBlockLatencyStats> PieceScheduler::wan_stat(
    std::string_view ifname) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = wans_.find(std::string(ifname));
    if (it == wans_.end()) {
        return std::nullopt;
    }
    return it->second.stats;
}

}  // namespace jumpup::piece_sched
