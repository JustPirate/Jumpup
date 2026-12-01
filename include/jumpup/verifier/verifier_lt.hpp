#pragma once

#include "jumpup/verifier/verifier.hpp"

#include <libtorrent/alert_types.hpp>
#include <libtorrent/extensions.hpp>
#include <libtorrent/info_hash.hpp>
#include <libtorrent/ip_filter.hpp>
#include <libtorrent/peer_connection_handle.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/torrent_info.hpp>

#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>

namespace jumpup::verifier {

[[nodiscard]] std::string info_hash_hex(const lt::info_hash_t& ih);

[[nodiscard]] TorrentVerifySpec make_verify_spec_from_torrent_info(
    std::string_view torrent_id,
    const lt::torrent_info& ti);

class LtQuarantineEnforcer final : public IQuarantineEnforcer {
public:
    using DisconnectPeerFn = std::function<void(std::string_view remote_ip,
                                                std::string_view reason)>;

    explicit LtQuarantineEnforcer(lt::session& session,
                                  DisconnectPeerFn disconnect_fn = {});

    void set_disconnect_callback(DisconnectPeerFn disconnect_fn);

    void block_peer_ip(std::string_view remote_ip,
                       std::string_view reason) override;
    void disconnect_peer_ip(std::string_view remote_ip,
                            std::string_view reason) override;

    [[nodiscard]] lt::ip_filter current_filter() const;

private:
    lt::session& session_;
    mutable std::mutex mutex_{};
    lt::ip_filter filter_{};
    DisconnectPeerFn disconnect_fn_{};
};

class LtVerifierAlertBridge {
public:
    explicit LtVerifierAlertBridge(Verifier& verifier);

    bool process_alert(const lt::alert* alert);

private:
    Verifier& verifier_;
};

class LtVerifierPeerPlugin final : public lt::peer_plugin {
public:
    LtVerifierPeerPlugin(Verifier& verifier,
                         std::string torrent_id,
                         lt::peer_connection_handle pc);

    void on_piece_failed(lt::piece_index_t index) override;
    void tick() override;

private:
    Verifier& verifier_;
    std::string torrent_id_;
    lt::peer_connection_handle pc_;
    std::string remote_ip_;
};

}  // namespace jumpup::verifier
