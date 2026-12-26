#include "session_plugin.hpp"

#include <algorithm>
#include <utility>

namespace jumpup::engine {

JumpUpPeerPlugin::JumpUpPeerPlugin(JumpUpSessionPlugin& session,
                                   std::string torrent_id,
                                   lt::peer_connection_handle pc)
    : session_(session),
      torrent_id_(std::move(torrent_id)),
      pc_(std::move(pc)) {
    if (session_.verifier() != nullptr && !torrent_id_.empty()) {
        verifier_plugin_ = std::make_unique<verifier::LtVerifierPeerPlugin>(
            *session_.verifier(), torrent_id_, pc_);
    }
    if (pc_.native_handle() && !pc_.is_disconnecting() &&
        pc_.associated_torrent().is_valid()) {
        const lt::tcp::endpoint rem = pc_.remote();
        if (!rem.address().is_unspecified()) {
            cached_remote_ep_ = piece_sched::format_lt_endpoint(rem);
        }
    }
    refresh_wan();
    sync_peer_sched(false);
}

JumpUpPeerPlugin::~JumpUpPeerPlugin() {
    if (!sched_closed_ && tracked_conn_id_ != 0u &&
        session_.peer_sched() != nullptr) {
        session_.peer_sched()->on_peer_closed(tracked_conn_id_);
        sched_closed_ = true;
    }
}

lt::string_view JumpUpPeerPlugin::type() const {
    return "jumpup_peer";
}

void JumpUpPeerPlugin::refresh_wan() {
    if (sched_closed_ || sched_state_ == SchedState::Closed ||
        !pc_.native_handle() || pc_.is_disconnecting() ||
        !pc_.associated_torrent().is_valid()) {
        return;
    }
    const lt::tcp::endpoint rem = pc_.remote();
    if (cached_remote_ep_.empty() && !rem.address().is_unspecified()) {
        cached_remote_ep_ = piece_sched::format_lt_endpoint(rem);
    }
    if (cached_wan_ifname_.empty() && session_.wan_lookup()) {
        const std::string wan = session_.wan_lookup()(pc_.local_endpoint(), rem);
        if (!wan.empty()) {
            cached_wan_ifname_ = wan;
            if (session_.peer_wan_cache() && !cached_remote_ep_.empty()) {
                session_.peer_wan_cache()(cached_remote_ep_, cached_wan_ifname_);
            }
        }
    }
}

void JumpUpPeerPlugin::sync_peer_sched(bool from_on_connected) {
    if (sched_closed_ || sched_state_ == SchedState::Closed ||
        sched_state_ == SchedState::Established) {
        return;
    }
    if (!pc_.native_handle() || pc_.is_disconnecting() ||
        !pc_.associated_torrent().is_valid()) {
        return;
    }

    auto* peer_sched = session_.peer_sched();
    const auto& claim_fn = session_.steered_claim();
    const bool connecting = pc_.is_connecting();

    if (claim_fn) {
        // On Linux with SteerPolicyBridge, PeerScheduler already tracks outgoing
        // connecting sockets under sockfd_key. Wait until connected (or incoming)
        // before claiming or allocating a synthetic ID.
        if (connecting && !from_on_connected) {
            return;
        }
        if (tracked_conn_id_ == 0u && !cached_remote_ep_.empty()) {
            if (auto claimed = claim_fn(cached_remote_ep_)) {
                tracked_conn_id_ = claimed->first;
                if (!claimed->second.empty()) {
                    cached_wan_ifname_ = claimed->second;
                    if (session_.peer_wan_cache()) {
                        session_.peer_wan_cache()(cached_remote_ep_,
                                                  cached_wan_ifname_);
                    }
                }
            }
        }
        if (tracked_conn_id_ == 0u) {
            tracked_conn_id_ = session_.allocate_synthetic_conn_id();
        }
        if (cached_wan_ifname_.empty()) {
            refresh_wan();
        }
        if (peer_sched != nullptr && !cached_wan_ifname_.empty() &&
            cached_wan_ifname_ != "mptcp") {
            peer_sched->on_peer_connected(tracked_conn_id_, cached_wan_ifname_);
            sched_state_ = SchedState::Established;
        } else if (cached_wan_ifname_ == "mptcp") {
            sched_state_ = SchedState::Established;
        }
        return;
    }

    if (connecting && !from_on_connected) {
        if (sched_state_ == SchedState::None && !cached_wan_ifname_.empty() &&
            cached_wan_ifname_ != "mptcp") {
            if (tracked_conn_id_ == 0u) {
                tracked_conn_id_ = session_.allocate_synthetic_conn_id();
            }
            if (peer_sched != nullptr) {
                peer_sched->on_peer_connecting(tracked_conn_id_,
                                               cached_wan_ifname_);
            }
            sched_state_ = SchedState::Connecting;
        }
        return;
    }

    if (tracked_conn_id_ == 0u) {
        tracked_conn_id_ = session_.allocate_synthetic_conn_id();
    }
    if (peer_sched != nullptr && !cached_wan_ifname_.empty() &&
        cached_wan_ifname_ != "mptcp") {
        peer_sched->on_peer_connected(tracked_conn_id_, cached_wan_ifname_);
        sched_state_ = SchedState::Established;
    }
}

void JumpUpPeerPlugin::flush_bw_deltas() {
    if (sched_closed_ || sched_state_ == SchedState::Closed ||
        !pc_.native_handle() || pc_.is_disconnecting() ||
        !pc_.associated_torrent().is_valid()) {
        return;
    }
    refresh_wan();
    if (cached_wan_ifname_.empty() || session_.bw_meter() == nullptr) {
        return;
    }

    lt::peer_info pi;
    pc_.get_peer_info(pi);

    const int64_t rx_delta =
        (pi.total_download > last_rx_) ? (pi.total_download - last_rx_) : 0;
    const int64_t tx_delta =
        (pi.total_upload > last_tx_) ? (pi.total_upload - last_tx_) : 0;
    if (pi.total_download > last_rx_) {
        last_rx_ = pi.total_download;
    }
    if (pi.total_upload > last_tx_) {
        last_tx_ = pi.total_upload;
    }

    if (rx_delta > 0 || tx_delta > 0) {
        if (cached_wan_ifname_ != "mptcp") {
            session_.bw_meter()->record_torrent_bytes(
                cached_wan_ifname_,
                static_cast<uint64_t>(rx_delta),
                static_cast<uint64_t>(tx_delta));
        }
    }
}

void JumpUpPeerPlugin::on_connected() {
    if (sched_closed_ || sched_state_ == SchedState::Closed ||
        !pc_.native_handle() || pc_.is_disconnecting() ||
        !pc_.associated_torrent().is_valid()) {
        return;
    }
    refresh_wan();
    sync_peer_sched(true);
    flush_bw_deltas();
}

void JumpUpPeerPlugin::on_disconnect(lt::error_code const&) {
    if (sched_closed_ || sched_state_ == SchedState::Closed) {
        return;
    }
    if (pc_.native_handle() && !pc_.is_disconnecting() &&
        pc_.associated_torrent().is_valid()) {
        flush_bw_deltas();
    }
    if (tracked_conn_id_ != 0u && session_.peer_sched() != nullptr) {
        session_.peer_sched()->on_peer_closed(tracked_conn_id_);
    }
    session_.record_peer_disconnect();
    sched_closed_ = true;
    sched_state_ = SchedState::Closed;
}

void JumpUpPeerPlugin::on_piece_failed(lt::piece_index_t index) {
    if (sched_closed_ || sched_state_ == SchedState::Closed) {
        return;
    }
    if (verifier_plugin_) {
        verifier_plugin_->on_piece_failed(index);
    }
}

void JumpUpPeerPlugin::tick() {
    if (sched_closed_ || sched_state_ == SchedState::Closed ||
        !pc_.native_handle() || pc_.is_disconnecting() ||
        !pc_.associated_torrent().is_valid()) {
        return;
    }
    refresh_wan();
    sync_peer_sched(false);
    flush_bw_deltas();
    if (verifier_plugin_) {
        verifier_plugin_->tick();
    }
}

JumpUpTorrentPlugin::JumpUpTorrentPlugin(JumpUpSessionPlugin& session,
                                         std::string torrent_id)
    : session_(session), torrent_id_(std::move(torrent_id)) {}

std::shared_ptr<lt::peer_plugin> JumpUpTorrentPlugin::new_connection(
    lt::peer_connection_handle const& pc) {
    auto peer = std::make_shared<JumpUpPeerPlugin>(session_, torrent_id_, pc);
    session_.register_peer(peer);
    return peer;
}

void JumpUpTorrentPlugin::tick() {
    session_.process_pending_ops();
}

JumpUpSessionPlugin::JumpUpSessionPlugin(verifier::Verifier* verifier,
                                         bw_meter::IBwMeter* bw_meter,
                                         peer_sched::PeerScheduler* peer_sched,
                                         WanLookupFn wan_lookup,
                                         PeerWanCacheFn peer_wan_cache,
                                         SteeredClaimFn steered_claim)
    : verifier_(verifier),
      bw_meter_(bw_meter),
      peer_sched_(peer_sched),
      wan_lookup_(std::move(wan_lookup)),
      peer_wan_cache_(std::move(peer_wan_cache)),
      steered_claim_(std::move(steered_claim)) {}

std::shared_ptr<lt::torrent_plugin> JumpUpSessionPlugin::new_torrent(
    lt::torrent_handle const& th,
    lt::client_data_t) {
    std::string tid;
    if (th.is_valid()) {
        tid = verifier::info_hash_hex(th.info_hashes());
    }
    return std::make_shared<JumpUpTorrentPlugin>(*this, std::move(tid));
}

void JumpUpSessionPlugin::on_tick() {
    process_pending_ops();
}

void JumpUpSessionPlugin::abort() {
    {
        std::lock_guard<std::mutex> lock(pending_ops_mutex_);
        pending_wan_disconnects_.clear();
        pending_ip_disconnects_.clear();
    }
    flush_bw_requested_.store(false, std::memory_order_release);
    std::lock_guard<std::mutex> lock(peers_mutex_);
    peers_.clear();
}

void JumpUpSessionPlugin::enqueue_disconnect_peers_on_wan(
    std::string ifname,
    std::vector<std::string> local_ips,
    RemoteOnWanFn is_remote_on_wan) {
    std::lock_guard<std::mutex> lock(pending_ops_mutex_);
    pending_wan_disconnects_.push_back(PendingWanDisconnect{
        std::move(ifname),
        std::move(local_ips),
        std::move(is_remote_on_wan),
    });
}

void JumpUpSessionPlugin::enqueue_disconnect_peers_by_ip(std::string remote_ip) {
    if (remote_ip.empty()) {
        return;
    }
    std::lock_guard<std::mutex> lock(pending_ops_mutex_);
    pending_ip_disconnects_.push_back(std::move(remote_ip));
}

void JumpUpSessionPlugin::request_flush_bw_deltas() {
    flush_bw_requested_.store(true, std::memory_order_release);
}

void JumpUpSessionPlugin::process_pending_ops() {
    std::deque<PendingWanDisconnect> wan_ops;
    std::deque<std::string> ip_ops;
    {
        std::lock_guard<std::mutex> lock(pending_ops_mutex_);
        wan_ops.swap(pending_wan_disconnects_);
        ip_ops.swap(pending_ip_disconnects_);
    }
    for (auto& op : wan_ops) {
        disconnect_peers_on_wan(op.ifname, op.local_ips, op.is_remote_on_wan);
    }
    for (const auto& ip : ip_ops) {
        disconnect_peers_by_ip(ip);
    }
    if (flush_bw_requested_.exchange(false, std::memory_order_acq_rel)) {
        flush_all_bw_deltas();
    }
}

void JumpUpSessionPlugin::register_peer(
    const std::shared_ptr<JumpUpPeerPlugin>& peer) {
    if (!peer) {
        return;
    }
    std::lock_guard<std::mutex> lock(peers_mutex_);
    peers_.push_back(peer);
}

uint64_t JumpUpSessionPlugin::allocate_synthetic_conn_id() noexcept {
    return (1ULL << 63) |
           next_synthetic_id_.fetch_add(1, std::memory_order_relaxed);
}

void JumpUpSessionPlugin::record_peer_disconnect() noexcept {
    peer_disconnect_count_.fetch_add(1, std::memory_order_relaxed);
}

uint64_t JumpUpSessionPlugin::peer_disconnect_count() const noexcept {
    return peer_disconnect_count_.load(std::memory_order_acquire);
}

std::vector<std::shared_ptr<JumpUpPeerPlugin>>
JumpUpSessionPlugin::snapshot_live_peers() {
    std::vector<std::shared_ptr<JumpUpPeerPlugin>> live;
    std::lock_guard<std::mutex> lock(peers_mutex_);
    live.reserve(peers_.size());
    for (auto it = peers_.begin(); it != peers_.end();) {
        if (auto locked = it->lock()) {
            const lt::peer_connection_handle pc = locked->peer_handle();
            if (!pc.native_handle() || pc.is_disconnecting() ||
                !pc.associated_torrent().is_valid()) {
                it = peers_.erase(it);
                continue;
            }
            live.push_back(std::move(locked));
            ++it;
        } else {
            it = peers_.erase(it);
        }
    }
    return live;
}

void JumpUpSessionPlugin::disconnect_peers_on_wan(
    std::string_view ifname,
    const std::vector<std::string>& local_ips,
    const RemoteOnWanFn& is_remote_on_wan) {
    const auto live = snapshot_live_peers();
    for (const auto& peer : live) {
        peer->flush_bw_deltas();

        lt::peer_connection_handle pc = peer->peer_handle();
        if (!pc.native_handle() || pc.is_disconnecting() ||
            !pc.associated_torrent().is_valid()) {
            continue;
        }

        bool matches = false;
        const lt::tcp::endpoint local = pc.local_endpoint();
        const lt::tcp::endpoint remote = pc.remote();

        if (!local.address().is_unspecified() && !local_ips.empty()) {
            const std::string local_ip = local.address().to_string();
            if (std::find(local_ips.begin(), local_ips.end(), local_ip) !=
                local_ips.end()) {
                matches = true;
            }
        }

        if (!matches && pc.is_connecting() && is_remote_on_wan &&
            is_remote_on_wan(remote)) {
            matches = true;
        }

        if (!matches && !ifname.empty()) {
            if (peer->cached_wan_ifname() == ifname) {
                matches = true;
            } else if (wan_lookup_ &&
                       wan_lookup_(local, remote) == ifname) {
                matches = true;
            }
        }

        if (matches) {
            pc.disconnect(
                lt::error_code(boost::asio::error::connection_reset),
                lt::operation_t::bittorrent,
                lt::peer_connection_interface::failure);
        }
    }
}

void JumpUpSessionPlugin::disconnect_peers_by_ip(std::string_view remote_ip) {
    if (remote_ip.empty()) {
        return;
    }
    const auto live = snapshot_live_peers();
    for (const auto& peer : live) {
        lt::peer_connection_handle pc = peer->peer_handle();
        if (!pc.native_handle() || pc.is_disconnecting() ||
            !pc.associated_torrent().is_valid()) {
            continue;
        }
        const lt::address addr = pc.remote().address();
        if (!addr.is_unspecified() && addr.to_string() == remote_ip) {
            pc.disconnect(
                lt::error_code(lt::errors::banned_by_ip_filter),
                lt::operation_t::bittorrent);
        }
    }
}

void JumpUpSessionPlugin::flush_all_bw_deltas() {
    const auto live = snapshot_live_peers();
    for (const auto& peer : live) {
        const lt::peer_connection_handle pc = peer->peer_handle();
        if (!pc.native_handle() || pc.is_disconnecting() ||
            !pc.associated_torrent().is_valid()) {
            continue;
        }
        peer->flush_bw_deltas();
    }
}

}  // namespace jumpup::engine
