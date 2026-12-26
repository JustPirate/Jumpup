#include "jumpup/piece_sched/piece_sched_lt.hpp"
#include "jumpup/common/lt_compat.hpp"

#include <libtorrent/torrent_info.hpp>
#include <libtorrent/torrent_status.hpp>

namespace jumpup::piece_sched {

namespace {

BlockState to_block_state(lt::block_info::block_state_t s) noexcept {
    switch (s) {
        case lt::block_info::none:
            return BlockState::None;
        case lt::block_info::requested:
            return BlockState::Requested;
        case lt::block_info::writing:
            return BlockState::Writing;
        case lt::block_info::finished:
            return BlockState::Finished;
    }
    return BlockState::None;
}

std::string resolve_wan_from_peer_alert(const lt::peer_alert* pa,
                                        const PeerWanResolver& resolver) {
    if (pa == nullptr || !resolver) {
        return {};
    }
    if (const auto tcp_ep = lt_compat::peer_alert_tcp_endpoint(pa)) {
        return resolver(*tcp_ep, lt::tcp::endpoint{});
    }
    return {};
}

void apply_rescue_actions(lt::torrent_handle& th,
                          const std::vector<PieceRescueAction>& actions) {
    if (!th.is_valid()) {
        return;
    }
    for (const auto& act : actions) {
        const lt::piece_index_t idx{act.piece_index};
        if (act.kind == PieceRescueAction::Kind::SetDeadline) {
            th.set_piece_deadline(idx, act.deadline_ms);
        } else {
            th.reset_piece_deadline(idx);
        }
    }
}

}  // namespace

std::string format_lt_endpoint(const lt::tcp::endpoint& ep) {
    if (ep.address().is_unspecified() && ep.port() == 0) {
        return {};
    }
    const std::string addr = ep.address().to_string();
    if (addr.empty()) {
        return {};
    }
    if (ep.address().is_v6()) {
        return "[" + addr + "]:" + std::to_string(ep.port());
    }
    return addr + ":" + std::to_string(ep.port());
}

std::vector<PartialPieceSnapshot> convert_lt_download_queue(
    const std::vector<lt::partial_piece_info>& queue,
    const PeerWanResolver& resolver) {
    std::vector<PartialPieceSnapshot> out;
    out.reserve(queue.size());
    for (const auto& p : queue) {
        PartialPieceSnapshot ps{};
        ps.piece_index = static_cast<int32_t>(p.piece_index);
        ps.blocks_in_piece = p.blocks_in_piece;
        ps.finished = p.finished;
        ps.writing = p.writing;
        ps.requested = p.requested;
        if (p.blocks != nullptr && p.blocks_in_piece > 0) {
            ps.blocks.reserve(static_cast<std::size_t>(p.blocks_in_piece));
            for (int i = 0; i < p.blocks_in_piece; ++i) {
                const auto& b = p.blocks[i];
                PartialBlockSnapshot bs{};
                bs.block_index = i;
                bs.state = to_block_state(
                    static_cast<lt::block_info::block_state_t>(b.state));
                const lt::tcp::endpoint pep = b.peer();
                bs.peer_endpoint = format_lt_endpoint(pep);
                if (resolver && !pep.address().is_unspecified()) {
                    bs.wan_ifname = resolver(pep, lt::tcp::endpoint{});
                }
                bs.num_peers = b.num_peers;
                ps.blocks.push_back(std::move(bs));
            }
        }
        out.push_back(std::move(ps));
    }
    return out;
}

std::vector<PeerSnapshot> convert_lt_peers(
    const std::vector<lt::peer_info>& peers,
    const PeerWanResolver& resolver) {
    std::vector<PeerSnapshot> out;
    out.reserve(peers.size());
    for (const auto& p : peers) {
        PeerSnapshot ps{};
        const lt::tcp::endpoint rem = lt_compat::peer_remote_endpoint(p);
        const lt::tcp::endpoint loc = lt_compat::peer_local_endpoint(p);
        ps.remote_endpoint = format_lt_endpoint(rem);
        ps.local_endpoint = format_lt_endpoint(loc);
        if (resolver) {
            ps.wan_ifname = resolver(rem, loc);
        }
        ps.endgame_mode = static_cast<bool>(p.flags & lt::peer_info::endgame_mode);
        ps.snubbed = static_cast<bool>(p.flags & lt::peer_info::snubbed);
        ps.down_speed_bps = p.down_speed;
        ps.rtt_ms = p.rtt;
        ps.download_queue_length = p.download_queue_length;
        out.push_back(std::move(ps));
    }
    return out;
}

bool process_piece_alert(
    PieceScheduler& sched,
    const lt::alert* alert,
    std::string_view torrent_id,
    const PeerWanResolver& resolver,
    std::chrono::steady_clock::time_point now) {
    if (alert == nullptr || torrent_id.empty()) {
        return false;
    }

    if (const auto* bd = lt::alert_cast<lt::block_downloading_alert>(alert)) {
        const std::string wan = resolve_wan_from_peer_alert(bd, resolver);
        sched.record_block_requested(torrent_id,
                                     static_cast<int32_t>(bd->piece_index),
                                     bd->block_index,
                                     wan,
                                     now);
        return true;
    }

    if (const auto* bf = lt::alert_cast<lt::block_finished_alert>(alert)) {
        const std::string wan = resolve_wan_from_peer_alert(bf, resolver);
        sched.record_block_finished(torrent_id,
                                    static_cast<int32_t>(bf->piece_index),
                                    bf->block_index,
                                    wan,
                                    now);
        return true;
    }

    if (const auto* bt = lt::alert_cast<lt::block_timeout_alert>(alert)) {
        const std::string wan = resolve_wan_from_peer_alert(bt, resolver);
        sched.record_block_timeout(torrent_id,
                                   static_cast<int32_t>(bt->piece_index),
                                   bt->block_index,
                                   wan,
                                   now);
        return true;
    }

    if (const auto* rd = lt::alert_cast<lt::request_dropped_alert>(alert)) {
        sched.record_block_dropped(torrent_id,
                                   static_cast<int32_t>(rd->piece_index),
                                   rd->block_index);
        return true;
    }

    if (const auto* pf = lt::alert_cast<lt::piece_finished_alert>(alert)) {
        sched.on_piece_finished(torrent_id,
                                static_cast<int32_t>(pf->piece_index));
        return true;
    }

    if (const auto* hf = lt::alert_cast<lt::hash_failed_alert>(alert)) {
        sched.on_piece_hash_failed(torrent_id,
                                   static_cast<int32_t>(hf->piece_index));
        return true;
    }

    return false;
}

#if LIBTORRENT_VERSION_NUM >= 20009
std::vector<PieceRescueAction> evaluate_endgame_from_alert(
    PieceScheduler& sched,
    std::string_view torrent_id,
    const lt::piece_info_alert& alert,
    int32_t num_pieces,
    int32_t pieces_done,
    const PeerWanResolver& resolver,
    std::chrono::steady_clock::time_point now) {
    std::vector<lt::peer_info> lt_peers;
    lt::torrent_handle th = alert.handle;
    if (th.is_valid()) {
        th.get_peer_info(lt_peers);
    }
    const auto queue_snaps = convert_lt_download_queue(alert.piece_info, resolver);
    const auto peer_snaps = convert_lt_peers(lt_peers, resolver);
    auto actions = sched.evaluate_endgame(
        torrent_id, num_pieces, pieces_done, queue_snaps, peer_snaps, now);
    apply_rescue_actions(th, actions);
    return actions;
}
#endif

std::vector<PieceRescueAction> evaluate_endgame_lt(
    PieceScheduler& sched,
    std::string_view torrent_id,
    lt::torrent_handle& th,
    const PeerWanResolver& resolver,
    std::chrono::steady_clock::time_point now) {
    if (!th.is_valid()) {
        return {};
    }
    const lt::torrent_status st = th.status(lt::torrent_handle::query_torrent_file);
    const auto ti = st.torrent_file.lock();
    if (!ti || !ti->is_valid()) {
        return {};
    }
    const int32_t num_pieces = ti->num_pieces();
    const int32_t pieces_done = st.num_pieces;

    std::vector<lt::partial_piece_info> lt_queue;
    th.get_download_queue(lt_queue);

    std::vector<lt::peer_info> lt_peers;
    th.get_peer_info(lt_peers);

    const auto queue_snaps = convert_lt_download_queue(lt_queue, resolver);
    const auto peer_snaps = convert_lt_peers(lt_peers, resolver);

    auto actions = sched.evaluate_endgame(
        torrent_id, num_pieces, pieces_done, queue_snaps, peer_snaps, now);
    apply_rescue_actions(th, actions);
    return actions;
}

}  // namespace jumpup::piece_sched
