#pragma once

#include "jumpup/bw_meter/bw_meter.hpp"
#include "jumpup/peer_sched/peer_sched.hpp"
#include "jumpup/piece_sched/piece_sched_lt.hpp"
#include "jumpup/verifier/verifier.hpp"
#include "jumpup/verifier/verifier_lt.hpp"

#include <libtorrent/error_code.hpp>
#include <libtorrent/extensions.hpp>
#include <libtorrent/peer_connection_handle.hpp>
#include <libtorrent/socket.hpp>
#include <libtorrent/torrent_handle.hpp>

#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace jumpup::engine {

using WanLookupFn = std::function<std::string(
    const lt::tcp::endpoint& local,
    const lt::tcp::endpoint& remote)>;

using PeerWanCacheFn = std::function<void(
    std::string_view remote_ep,
    std::string_view wan_ifname)>;

using SteeredClaimFn = std::function<
    std::optional<std::pair<uint64_t, std::string>>(std::string_view remote_ep)>;

using RemoteOnWanFn = std::function<bool(const lt::tcp::endpoint& remote)>;

class JumpUpSessionPlugin;

class JumpUpPeerPlugin final : public lt::peer_plugin {
public:
    JumpUpPeerPlugin(JumpUpSessionPlugin& session,
                     std::string torrent_id,
                     lt::peer_connection_handle pc);
    ~JumpUpPeerPlugin() override;

    JumpUpPeerPlugin(const JumpUpPeerPlugin&) = delete;
    JumpUpPeerPlugin& operator=(const JumpUpPeerPlugin&) = delete;

    lt::string_view type() const override;
    void on_connected() override;
    void on_disconnect(lt::error_code const& ec) override;
    void on_piece_failed(lt::piece_index_t index) override;
    void tick() override;

    void flush_bw_deltas();

    [[nodiscard]] const lt::peer_connection_handle& peer_handle() const noexcept {
        return pc_;
    }
    [[nodiscard]] const std::string& cached_wan_ifname() const noexcept {
        return cached_wan_ifname_;
    }

private:
    enum class SchedState : uint8_t {
        None = 0,
        Connecting = 1,
        Established = 2,
        Closed = 3
    };

    void refresh_wan();
    void sync_peer_sched(bool from_on_connected);

    JumpUpSessionPlugin& session_;
    std::string torrent_id_;
    lt::peer_connection_handle pc_;
    std::unique_ptr<verifier::LtVerifierPeerPlugin> verifier_plugin_{};
    std::string cached_wan_ifname_{};
    std::string cached_remote_ep_{};
    int64_t last_rx_ = 0;
    int64_t last_tx_ = 0;
    uint64_t tracked_conn_id_ = 0;
    SchedState sched_state_ = SchedState::None;
    bool sched_closed_ = false;
};

class JumpUpTorrentPlugin final : public lt::torrent_plugin {
public:
    JumpUpTorrentPlugin(JumpUpSessionPlugin& session,
                        std::string torrent_id);
    ~JumpUpTorrentPlugin() override = default;

    std::shared_ptr<lt::peer_plugin> new_connection(
        lt::peer_connection_handle const& pc) override;
    void tick() override;

private:
    JumpUpSessionPlugin& session_;
    std::string torrent_id_;
};

class JumpUpSessionPlugin final : public lt::plugin {
public:
    JumpUpSessionPlugin(verifier::Verifier* verifier,
                        bw_meter::IBwMeter* bw_meter,
                        peer_sched::PeerScheduler* peer_sched,
                        WanLookupFn wan_lookup,
                        PeerWanCacheFn peer_wan_cache,
                        SteeredClaimFn steered_claim = {});
    ~JumpUpSessionPlugin() override = default;

    lt::feature_flags_t implemented_features() override {
        return lt::plugin::tick_feature;
    }
    void on_tick() override;

    std::shared_ptr<lt::torrent_plugin> new_torrent(
        lt::torrent_handle const& th,
        lt::client_data_t userdata) override;
    void abort() override;

    void enqueue_disconnect_peers_on_wan(
        std::string ifname,
        std::vector<std::string> local_ips,
        RemoteOnWanFn is_remote_on_wan);
    void enqueue_disconnect_peers_by_ip(std::string remote_ip);
    void request_flush_bw_deltas();

    void disconnect_peers_on_wan(
        std::string_view ifname,
        const std::vector<std::string>& local_ips,
        const RemoteOnWanFn& is_remote_on_wan);
    void disconnect_peers_by_ip(std::string_view remote_ip);
    void flush_all_bw_deltas();
    void process_pending_ops();

    void register_peer(const std::shared_ptr<JumpUpPeerPlugin>& peer);
    void record_peer_disconnect() noexcept;
    [[nodiscard]] uint64_t peer_disconnect_count() const noexcept;
    [[nodiscard]] uint64_t allocate_synthetic_conn_id() noexcept;

    [[nodiscard]] verifier::Verifier* verifier() const noexcept { return verifier_; }
    [[nodiscard]] bw_meter::IBwMeter* bw_meter() const noexcept { return bw_meter_; }
    [[nodiscard]] peer_sched::PeerScheduler* peer_sched() const noexcept { return peer_sched_; }
    [[nodiscard]] const WanLookupFn& wan_lookup() const noexcept { return wan_lookup_; }
    [[nodiscard]] const PeerWanCacheFn& peer_wan_cache() const noexcept { return peer_wan_cache_; }
    [[nodiscard]] const SteeredClaimFn& steered_claim() const noexcept { return steered_claim_; }

private:
    struct PendingWanDisconnect {
        std::string ifname{};
        std::vector<std::string> local_ips{};
        RemoteOnWanFn is_remote_on_wan{};
    };

    [[nodiscard]] std::vector<std::shared_ptr<JumpUpPeerPlugin>> snapshot_live_peers();

    verifier::Verifier* verifier_;
    bw_meter::IBwMeter* bw_meter_;
    peer_sched::PeerScheduler* peer_sched_;
    WanLookupFn wan_lookup_;
    PeerWanCacheFn peer_wan_cache_;
    SteeredClaimFn steered_claim_;

    std::atomic<uint64_t> next_synthetic_id_{1};
    std::atomic<uint64_t> peer_disconnect_count_{0};
    std::atomic<bool> flush_bw_requested_{false};
    std::mutex pending_ops_mutex_{};
    std::deque<PendingWanDisconnect> pending_wan_disconnects_{};
    std::deque<std::string> pending_ip_disconnects_{};
    std::mutex peers_mutex_{};
    std::vector<std::weak_ptr<JumpUpPeerPlugin>> peers_{};
};

}  // namespace jumpup::engine
