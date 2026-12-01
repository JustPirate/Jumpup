#include "jumpup/verifier/verifier.hpp"

#include <algorithm>

namespace jumpup::verifier {

std::string_view to_string(TorrentHashProtocol proto) noexcept {
    switch (proto) {
        case TorrentHashProtocol::V1Sha1:
            return "v1_sha1";
        case TorrentHashProtocol::V2Sha256:
            return "v2_sha256";
        case TorrentHashProtocol::Hybrid:
            return "hybrid";
    }
    return "v1_sha1";
}

Verifier::Verifier(diag::AlertRingBuffer* alerts,
                   diag::Logger* logger,
                   IQuarantineEnforcer* enforcer,
                   VerifierOptions options)
    : alerts_(alerts),
      logger_(logger),
      enforcer_(enforcer),
      options_(options) {}

uint64_t Verifier::piece_byte_size(const TorrentVerifySpec& spec,
                                   int32_t piece_index) noexcept {
    if (piece_index < 0 || piece_index >= spec.num_pieces) {
        return 0u;
    }
    const auto idx = static_cast<std::size_t>(piece_index);
    if (idx < spec.piece_sizes.size()) {
        return spec.piece_sizes[idx];
    }
    if (spec.piece_length == 0u) {
        return 0u;
    }
    if (piece_index + 1 < spec.num_pieces) {
        return spec.piece_length;
    }
    const uint64_t full_preceding =
        static_cast<uint64_t>(piece_index) * static_cast<uint64_t>(spec.piece_length);
    if (spec.total_payload_bytes <= full_preceding) {
        return 0u;
    }
    return std::min<uint64_t>(spec.piece_length,
                              spec.total_payload_bytes - full_preceding);
}

void Verifier::recompute_verified_locked(TorrentEntry& entry) {
    uint64_t raw_sum = 0;
    uint32_t count = 0;
    const int32_t limit = std::min<int32_t>(
        entry.spec.num_pieces,
        static_cast<int32_t>(entry.verified_pieces.size()));
    for (int32_t i = 0; i < limit; ++i) {
        if (entry.verified_pieces[static_cast<std::size_t>(i)]) {
            ++count;
            raw_sum += piece_byte_size(entry.spec, i);
        }
    }
    entry.verified_piece_count = count;
    const uint64_t clamped =
        std::min(entry.spec.total_payload_bytes, raw_sum);
    entry.high_water_verified_bytes =
        std::max(entry.high_water_verified_bytes, clamped);
}

void Verifier::evict_peer_if_needed_locked(std::string_view incoming_ip) {
    const std::string key(incoming_ip);
    if (peers_.find(key) != peers_.end()) {
        return;
    }
    const std::size_t cap = std::max<std::size_t>(1u, options_.max_quarantined_ips);
    if (peers_.size() < cap) {
        return;
    }
    // Prefer evicting oldest non-quarantined entry; otherwise oldest entry.
    auto oldest_non_q = peers_.end();
    auto oldest_any = peers_.begin();
    for (auto it = peers_.begin(); it != peers_.end(); ++it) {
        if (it->second.last_strike_at < oldest_any->second.last_strike_at) {
            oldest_any = it;
        }
        if (!it->second.quarantined) {
            if (oldest_non_q == peers_.end() ||
                it->second.last_strike_at < oldest_non_q->second.last_strike_at) {
                oldest_non_q = it;
            }
        }
    }
    if (oldest_non_q != peers_.end()) {
        peers_.erase(oldest_non_q);
    } else if (oldest_any != peers_.end()) {
        peers_.erase(oldest_any);
    }
}

void Verifier::emit_outputs(const PendingOutputs& out) {
    if (enforcer_ != nullptr) {
        for (const auto& q : out.quarantines) {
            enforcer_->block_peer_ip(q.remote_ip, q.reason);
            enforcer_->disconnect_peer_ip(q.remote_ip, q.reason);
        }
    }
    if (alerts_ != nullptr) {
        for (const auto& al : out.alerts) {
            (void)alerts_->push_alert(al.severity, "verifier", al.code,
                                      al.message);
        }
    }
    if (logger_ != nullptr) {
        for (const auto& al : out.alerts) {
            const auto lvl = (al.severity == diag::AlertSeverity::Error ||
                              al.severity == diag::AlertSeverity::Critical)
                                 ? diag::LogLevel::Error
                                 : diag::LogLevel::Warn;
            logger_->log(lvl, "verifier", al.message, {{"code", al.code}});
        }
    }
}

void Verifier::register_torrent(const TorrentVerifySpec& spec) {
    if (spec.torrent_id.empty()) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    auto& entry = torrents_[spec.torrent_id];
    entry.spec = spec;
    if (spec.num_pieces > 0) {
        entry.verified_pieces.resize(static_cast<std::size_t>(spec.num_pieces),
                                     false);
    } else {
        entry.verified_pieces.clear();
    }
    recompute_verified_locked(entry);
}

void Verifier::remove_torrent(std::string_view torrent_id) {
    if (torrent_id.empty()) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    torrents_.erase(std::string(torrent_id));
}

void Verifier::set_torrent_paused(std::string_view torrent_id, bool paused) {
    if (torrent_id.empty()) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (const auto it = torrents_.find(std::string(torrent_id));
        it != torrents_.end()) {
        it->second.paused = paused;
    }
}

void Verifier::on_piece_finished(std::string_view torrent_id,
                                 int32_t piece_index) {
    if (torrent_id.empty() || piece_index < 0) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = torrents_.find(std::string(torrent_id));
    if (it == torrents_.end()) {
        return;
    }
    TorrentEntry& entry = it->second;
    if (piece_index >= entry.spec.num_pieces ||
        static_cast<std::size_t>(piece_index) >= entry.verified_pieces.size()) {
        return;
    }
    if (!entry.verified_pieces[static_cast<std::size_t>(piece_index)]) {
        entry.verified_pieces[static_cast<std::size_t>(piece_index)] = true;
        recompute_verified_locked(entry);
    }
}

void Verifier::sync_verified_pieces(std::string_view torrent_id,
                                    const std::vector<bool>& have_pieces) {
    if (torrent_id.empty()) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = torrents_.find(std::string(torrent_id));
    if (it == torrents_.end()) {
        return;
    }
    TorrentEntry& entry = it->second;
    const std::size_t n =
        std::min(entry.verified_pieces.size(), have_pieces.size());
    for (std::size_t i = 0; i < n; ++i) {
        if (have_pieces[i]) {
            entry.verified_pieces[i] = true;
        }
    }
    recompute_verified_locked(entry);
}

void Verifier::on_hash_failed(std::string_view torrent_id,
                              int32_t piece_index) {
    PendingOutputs out;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (const auto it = torrents_.find(std::string(torrent_id));
            it != torrents_.end()) {
            ++it->second.hash_fail_count;
        }
        out.alerts.push_back(PendingAlert{
            diag::AlertSeverity::Warning,
            "hash_failed",
            "Piece hash verification failed for torrent " +
                std::string(torrent_id) + " piece " +
                std::to_string(piece_index),
        });
    }
    emit_outputs(out);
}

void Verifier::on_piece_failed_from_peer(std::string_view torrent_id,
                                         int32_t piece_index,
                                         std::string_view remote_ip) {
    if (remote_ip.empty()) {
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    const uint32_t threshold =
        std::max<uint32_t>(1u, options_.quarantine_strike_threshold);

    PendingOutputs out;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        evict_peer_if_needed_locked(remote_ip);
        auto& rec = peers_[std::string(remote_ip)];
        rec.remote_ip = std::string(remote_ip);
        ++rec.strike_count;
        rec.last_strike_at = now;

        if (rec.strike_count >= threshold && !rec.quarantined) {
            rec.quarantined = true;
            const std::string reason =
                "corrupt_piece_threshold_exceeded (torrent=" +
                std::string(torrent_id) + ", piece=" +
                std::to_string(piece_index) + ", strikes=" +
                std::to_string(rec.strike_count) + ")";
            out.quarantines.push_back(
                PendingQuarantine{rec.remote_ip, reason});
            out.alerts.push_back(PendingAlert{
                diag::AlertSeverity::Error,
                "peer_quarantined",
                "Quarantined corrupt peer " + rec.remote_ip + ": " + reason,
            });
        }
    }
    emit_outputs(out);
}

void Verifier::on_peer_ban(std::string_view torrent_id,
                           std::string_view remote_ip) {
    if (remote_ip.empty()) {
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    PendingOutputs out;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        evict_peer_if_needed_locked(remote_ip);
        auto& rec = peers_[std::string(remote_ip)];
        rec.remote_ip = std::string(remote_ip);
        ++rec.ban_count;
        rec.last_strike_at = now;

        out.alerts.push_back(PendingAlert{
            diag::AlertSeverity::Warning,
            "peer_ban",
            "Peer banned by engine for corrupt data: " + rec.remote_ip +
                " (torrent=" + std::string(torrent_id) + ")",
        });

        if (!rec.quarantined) {
            rec.quarantined = true;
            const std::string reason =
                "peer_ban_alert (torrent=" + std::string(torrent_id) + ")";
            out.quarantines.push_back(
                PendingQuarantine{rec.remote_ip, reason});
            out.alerts.push_back(PendingAlert{
                diag::AlertSeverity::Error,
                "peer_quarantined",
                "Quarantined banned peer " + rec.remote_ip + ": " + reason,
            });
        }
    }
    emit_outputs(out);
}

std::optional<TorrentVerifyStatus> Verifier::torrent_status(
    std::string_view torrent_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = torrents_.find(std::string(torrent_id));
    if (it == torrents_.end()) {
        return std::nullopt;
    }
    const auto& e = it->second;
    return TorrentVerifyStatus{
        e.spec.torrent_id,
        e.spec.name,
        e.spec.protocol,
        e.spec.total_payload_bytes,
        e.high_water_verified_bytes,
        e.verified_piece_count,
        e.spec.num_pieces,
        e.hash_fail_count,
        e.paused,
    };
}

std::vector<TorrentVerifyStatus> Verifier::all_torrent_statuses() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<TorrentVerifyStatus> out;
    out.reserve(torrents_.size());
    for (const auto& [id, e] : torrents_) {
        (void)id;
        out.push_back(TorrentVerifyStatus{
            e.spec.torrent_id,
            e.spec.name,
            e.spec.protocol,
            e.spec.total_payload_bytes,
            e.high_water_verified_bytes,
            e.verified_piece_count,
            e.spec.num_pieces,
            e.hash_fail_count,
            e.paused,
        });
    }
    return out;
}

uint64_t Verifier::total_verified_bytes() const {
    std::lock_guard<std::mutex> lock(mutex_);
    uint64_t total = 0;
    for (const auto& [id, e] : torrents_) {
        (void)id;
        total += e.high_water_verified_bytes;
    }
    return total;
}

bool Verifier::is_ip_quarantined(std::string_view remote_ip) const {
    if (remote_ip.empty()) {
        return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = peers_.find(std::string(remote_ip));
    return (it != peers_.end()) && it->second.quarantined;
}

std::vector<PeerStrikeRecord> Verifier::peer_strikes() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<PeerStrikeRecord> out;
    out.reserve(peers_.size());
    for (const auto& [ip, rec] : peers_) {
        (void)ip;
        out.push_back(rec);
    }
    return out;
}

std::vector<std::string> Verifier::quarantined_ips() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> out;
    for (const auto& [ip, rec] : peers_) {
        if (rec.quarantined) {
            out.push_back(ip);
        }
    }
    return out;
}

}  // namespace jumpup::verifier
