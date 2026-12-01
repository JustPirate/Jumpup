#pragma once

#include "jumpup/common/types.hpp"
#include "jumpup/diag/logger.hpp"

#include <chrono>
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace jumpup::piece_sched {

enum class BlockState : uint8_t {
    None = 0,
    Requested = 1,
    Writing = 2,
    Finished = 3
};

struct PartialBlockSnapshot {
    int32_t block_index = 0;
    BlockState state = BlockState::None;
    std::string peer_endpoint{};
    std::string wan_ifname{};
    uint16_t num_peers = 0;

    bool operator==(const PartialBlockSnapshot&) const = default;
};

struct PartialPieceSnapshot {
    int32_t piece_index = 0;
    int32_t blocks_in_piece = 0;
    int32_t finished = 0;
    int32_t writing = 0;
    int32_t requested = 0;
    std::vector<PartialBlockSnapshot> blocks{};

    bool operator==(const PartialPieceSnapshot&) const = default;
};

struct PeerSnapshot {
    std::string remote_endpoint{};
    std::string local_endpoint{};
    std::string wan_ifname{};
    bool endgame_mode = false;
    bool snubbed = false;
    int down_speed_bps = 0;
    int rtt_ms = 0;
    int download_queue_length = 0;

    bool operator==(const PeerSnapshot&) const = default;
};

struct PieceSchedulerConfig {
    double ewma_alpha = 0.3;
    double initial_block_latency_ms = 100.0;
    double slow_wan_ratio = 3.0;
    uint32_t min_stall_ms = 500;
    uint32_t max_stall_ms = 2000;
    uint32_t rescue_cooldown_ms = 1000;
    int32_t endgame_piece_threshold = 8;

    bool operator==(const PieceSchedulerConfig&) const = default;
};

struct WanBlockLatencyStats {
    std::string ifname{};
    double ewma_block_latency_ms = 100.0;
    uint64_t completed_blocks = 0;
    uint64_t timed_out_blocks = 0;
    uint32_t pending_blocks = 0;
    bool healthy = true;

    bool operator==(const WanBlockLatencyStats&) const = default;
};

struct PieceRescueAction {
    enum class Kind : uint8_t {
        SetDeadline = 0,
        ResetDeadline = 1
    };

    Kind kind = Kind::SetDeadline;
    std::string torrent_id{};
    int32_t piece_index = 0;
    int32_t deadline_ms = 0;

    bool operator==(const PieceRescueAction&) const = default;
};

class PieceScheduler {
public:
    explicit PieceScheduler(PieceSchedulerConfig cfg = {},
                            diag::Logger* logger = nullptr);

    void update_config(const PieceSchedulerConfig& cfg);
    [[nodiscard]] PieceSchedulerConfig config() const;

    void record_block_requested(
        std::string_view torrent_id,
        int32_t piece_index,
        int32_t block_index,
        std::string_view ifname,
        std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

    void record_block_finished(
        std::string_view torrent_id,
        int32_t piece_index,
        int32_t block_index,
        std::string_view ifname,
        std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

    void record_block_finished_rtt(std::string_view ifname, double latency_ms);

    void record_block_timeout(
        std::string_view torrent_id,
        int32_t piece_index,
        int32_t block_index,
        std::string_view ifname,
        std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

    void record_block_dropped(std::string_view torrent_id,
                              int32_t piece_index,
                              int32_t block_index);

    void on_piece_finished(std::string_view torrent_id, int32_t piece_index);
    void on_piece_hash_failed(std::string_view torrent_id, int32_t piece_index);
    void on_wan_state_changed(std::string_view ifname, common::WanState state);
    void clear_torrent(std::string_view torrent_id);

    [[nodiscard]] std::vector<PieceRescueAction> evaluate_endgame(
        std::string_view torrent_id,
        int32_t num_pieces,
        int32_t pieces_done,
        const std::vector<PartialPieceSnapshot>& download_queue,
        const std::vector<PeerSnapshot>& peers,
        std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

    [[nodiscard]] std::vector<WanBlockLatencyStats> wan_stats() const;
    [[nodiscard]] std::optional<WanBlockLatencyStats> wan_stat(
        std::string_view ifname) const;

private:
    struct BlockKey {
        std::string torrent_id{};
        int32_t piece_index = 0;
        int32_t block_index = 0;

        auto operator<=>(const BlockKey&) const = default;
    };

    struct PendingBlockInfo {
        std::string ifname{};
        std::chrono::steady_clock::time_point requested_at{};
    };

    struct PieceKey {
        std::string torrent_id{};
        int32_t piece_index = 0;

        auto operator<=>(const PieceKey&) const = default;
    };

    struct WanTrack {
        WanBlockLatencyStats stats{};
        bool has_latency_sample = false;
    };

    WanTrack& ensure_wan_locked(std::string_view ifname);
    void update_wan_ewma_locked(WanTrack& wt, double latency_ms);
    void remove_pending_block_locked(const BlockKey& key);

    mutable std::mutex mutex_{};
    PieceSchedulerConfig cfg_{};
    diag::Logger* logger_;
    std::map<std::string, WanTrack> wans_{};
    std::map<BlockKey, PendingBlockInfo> pending_blocks_{};
    std::map<PieceKey, std::chrono::steady_clock::time_point> rescued_pieces_{};
};

}  // namespace jumpup::piece_sched
