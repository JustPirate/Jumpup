#include "jumpup/verifier/verifier_lt.hpp"

#include <libtorrent/error_code.hpp>

#include <variant>

namespace jumpup::verifier {

namespace {

template <typename Bytes>
std::string bytes_to_hex(const Bytes& b) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(b.size() * 2);
    for (const auto byte : b) {
        const auto v = static_cast<unsigned char>(byte);
        out.push_back(kHex[(v >> 4) & 0x0Fu]);
        out.push_back(kHex[v & 0x0Fu]);
    }
    return out;
}

}  // namespace

std::string info_hash_hex(const lt::info_hash_t& ih) {
    if (ih.has_v2()) {
        return bytes_to_hex(ih.v2);
    }
    if (ih.has_v1()) {
        return bytes_to_hex(ih.v1);
    }
    return {};
}

TorrentVerifySpec make_verify_spec_from_torrent_info(
    std::string_view torrent_id,
    const lt::torrent_info& ti) {
    TorrentVerifySpec spec{};
    spec.torrent_id = !torrent_id.empty() ? std::string(torrent_id)
                                          : info_hash_hex(ti.info_hashes());
    spec.name = ti.name();
    if (ti.v1() && ti.v2()) {
        spec.protocol = TorrentHashProtocol::Hybrid;
    } else if (ti.v2()) {
        spec.protocol = TorrentHashProtocol::V2Sha256;
    } else {
        spec.protocol = TorrentHashProtocol::V1Sha1;
    }
    spec.total_payload_bytes = static_cast<uint64_t>(
        std::max<std::int64_t>(0, ti.size_on_disk()));
    spec.piece_length = static_cast<uint32_t>(std::max(0, ti.piece_length()));
    spec.num_pieces = ti.num_pieces();

    if (spec.num_pieces > 0) {
        spec.piece_sizes.reserve(static_cast<std::size_t>(spec.num_pieces));
        for (int32_t i = 0; i < spec.num_pieces; ++i) {
            const lt::piece_index_t idx{i};
            const int sz = ti.v2() ? ti.layout().piece_size2(idx)
                                   : ti.piece_size(idx);
            spec.piece_sizes.push_back(
                static_cast<uint32_t>(std::max(0, sz)));
        }
    }
    return spec;
}

LtQuarantineEnforcer::LtQuarantineEnforcer(lt::session& session,
                                           DisconnectPeerFn disconnect_fn)
    : session_(session), disconnect_fn_(std::move(disconnect_fn)) {}

void LtQuarantineEnforcer::set_disconnect_callback(
    DisconnectPeerFn disconnect_fn) {
    std::lock_guard<std::mutex> lock(mutex_);
    disconnect_fn_ = std::move(disconnect_fn);
}

void LtQuarantineEnforcer::block_peer_ip(std::string_view remote_ip,
                                         std::string_view) {
    if (remote_ip.empty()) {
        return;
    }
    lt::error_code ec;
    const lt::address addr = lt::make_address(std::string(remote_ip), ec);
    if (ec) {
        return;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    filter_.add_rule(addr, addr, lt::ip_filter::blocked);
    lt::ip_filter copy = filter_;
    session_.set_ip_filter(std::move(copy));
}

void LtQuarantineEnforcer::disconnect_peer_ip(std::string_view remote_ip,
                                              std::string_view reason) {
    DisconnectPeerFn fn;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        fn = disconnect_fn_;
    }
    if (fn) {
        fn(remote_ip, reason);
    }
}

lt::ip_filter LtQuarantineEnforcer::current_filter() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return filter_;
}

LtVerifierAlertBridge::LtVerifierAlertBridge(Verifier& verifier)
    : verifier_(verifier) {}

bool LtVerifierAlertBridge::process_alert(const lt::alert* alert) {
    if (alert == nullptr) {
        return false;
    }

    if (const auto* pf = lt::alert_cast<lt::piece_finished_alert>(alert)) {
        if (!pf->handle.is_valid()) {
            return true;
        }
        const std::string tid = info_hash_hex(pf->handle.info_hashes());
        verifier_.on_piece_finished(tid, static_cast<int32_t>(pf->piece_index));
        return true;
    }

    if (const auto* hf = lt::alert_cast<lt::hash_failed_alert>(alert)) {
        if (!hf->handle.is_valid()) {
            return true;
        }
        const std::string tid = info_hash_hex(hf->handle.info_hashes());
        verifier_.on_hash_failed(tid, static_cast<int32_t>(hf->piece_index));
        return true;
    }

    if (const auto* pb = lt::alert_cast<lt::peer_ban_alert>(alert)) {
        if (!pb->handle.is_valid()) {
            return true;
        }
        const std::string tid = info_hash_hex(pb->handle.info_hashes());
        if (const auto* ep =
                std::get_if<lt::aux::noexcept_movable<lt::tcp::endpoint>>(&pb->ep)) {
            const std::string ip = ep->address().to_string();
            if (!ip.empty()) {
                verifier_.on_peer_ban(tid, ip);
            }
        }
        return true;
    }

    if (const auto* mr = lt::alert_cast<lt::metadata_received_alert>(alert)) {
        if (!mr->handle.is_valid()) {
            return true;
        }
        const auto ti = mr->handle.torrent_file();
        if (ti && ti->is_valid()) {
            const std::string tid = info_hash_hex(mr->handle.info_hashes());
            verifier_.register_torrent(
                make_verify_spec_from_torrent_info(tid, *ti));
        }
        return true;
    }

    if (const auto* tr = lt::alert_cast<lt::torrent_removed_alert>(alert)) {
        verifier_.remove_torrent(info_hash_hex(tr->info_hashes));
        return true;
    }

    return false;
}

LtVerifierPeerPlugin::LtVerifierPeerPlugin(Verifier& verifier,
                                           std::string torrent_id,
                                           lt::peer_connection_handle pc)
    : verifier_(verifier),
      torrent_id_(std::move(torrent_id)),
      pc_(std::move(pc)) {
    const lt::address addr = pc_.remote().address();
    if (!addr.is_unspecified()) {
        const std::string ip = addr.to_string();
        if (!ip.empty()) {
            remote_ip_ = ip;
        }
    }
}

void LtVerifierPeerPlugin::on_piece_failed(lt::piece_index_t index) {
    if (remote_ip_.empty()) {
        return;
    }
    verifier_.on_piece_failed_from_peer(
        torrent_id_, static_cast<int32_t>(index), remote_ip_);
    if (!pc_.is_disconnecting() && verifier_.is_ip_quarantined(remote_ip_)) {
        pc_.disconnect(
            lt::error_code(lt::errors::too_many_corrupt_pieces),
            lt::operation_t::bittorrent);
    }
}

void LtVerifierPeerPlugin::tick() {
    if (!remote_ip_.empty() && !pc_.is_disconnecting() &&
        verifier_.is_ip_quarantined(remote_ip_)) {
        pc_.disconnect(
            lt::error_code(lt::errors::banned_by_ip_filter),
            lt::operation_t::bittorrent);
    }
}

}  // namespace jumpup::verifier
