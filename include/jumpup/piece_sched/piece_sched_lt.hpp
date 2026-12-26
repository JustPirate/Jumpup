#pragma once

#include "jumpup/piece_sched/piece_sched.hpp"

#include <libtorrent/alert_types.hpp>
#include <libtorrent/peer_info.hpp>
#include <libtorrent/torrent_handle.hpp>
#include <libtorrent/version.hpp>

#include <chrono>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace jumpup::piece_sched {

using PeerWanResolver = std::function<std::string(
    const lt::tcp::endpoint& remote,
    const lt::tcp::endpoint& local)>;

[[nodiscard]] std::string format_lt_endpoint(const lt::tcp::endpoint& ep);

[[nodiscard]] std::vector<PartialPieceSnapshot> convert_lt_download_queue(
    const std::vector<lt::partial_piece_info>& queue,
    const PeerWanResolver& resolver = {});

[[nodiscard]] std::vector<PeerSnapshot> convert_lt_peers(
    const std::vector<lt::peer_info>& peers,
    const PeerWanResolver& resolver = {});

bool process_piece_alert(
    PieceScheduler& sched,
    const lt::alert* alert,
    std::string_view torrent_id,
    const PeerWanResolver& resolver = {},
    std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

#if LIBTORRENT_VERSION_NUM >= 20009
std::vector<PieceRescueAction> evaluate_endgame_from_alert(
    PieceScheduler& sched,
    std::string_view torrent_id,
    const lt::piece_info_alert& alert,
    int32_t num_pieces,
    int32_t pieces_done,
    const PeerWanResolver& resolver = {},
    std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
#endif

std::vector<PieceRescueAction> evaluate_endgame_lt(
    PieceScheduler& sched,
    std::string_view torrent_id,
    lt::torrent_handle& th,
    const PeerWanResolver& resolver = {},
    std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

}  // namespace jumpup::piece_sched
