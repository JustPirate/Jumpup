#include "jumpup/piece_sched/piece_sched.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <vector>

namespace {

using namespace jumpup;
using namespace jumpup::piece_sched;

TEST(PieceSchedTest, TracksPerWanEwmaLatencyAndTimeouts) {
    PieceSchedulerConfig cfg{};
    cfg.ewma_alpha = 0.5;
    cfg.initial_block_latency_ms = 100.0;
    PieceScheduler sched(cfg);

    const auto t0 = std::chrono::steady_clock::now();
    sched.record_block_requested("t1", 0, 0, "wan0", t0);
    sched.record_block_requested("t1", 0, 1, "wan0", t0);
    auto st0 = sched.wan_stat("wan0");
    ASSERT_TRUE(st0.has_value());
    EXPECT_EQ(st0->pending_blocks, 2u);

    // Block 0 completes in 20ms -> first sample sets EWMA = 20.0
    sched.record_block_finished("t1", 0, 0, "wan0", t0 + std::chrono::milliseconds(20));
    st0 = sched.wan_stat("wan0");
    ASSERT_TRUE(st0.has_value());
    EXPECT_EQ(st0->pending_blocks, 1u);
    EXPECT_EQ(st0->completed_blocks, 1u);
    EXPECT_NEAR(st0->ewma_block_latency_ms, 20.0, 1e-6);

    // Block 1 completes in 60ms -> EWMA = 0.5*60 + 0.5*20 = 40.0
    sched.record_block_finished("t1", 0, 1, "wan0", t0 + std::chrono::milliseconds(60));
    st0 = sched.wan_stat("wan0");
    ASSERT_TRUE(st0.has_value());
    EXPECT_EQ(st0->pending_blocks, 0u);
    EXPECT_EQ(st0->completed_blocks, 2u);
    EXPECT_NEAR(st0->ewma_block_latency_ms, 40.0, 1e-6);

    // Timeout increments timed_out_blocks and raises EWMA
    sched.record_block_requested("t1", 1, 0, "wan1", t0);
    sched.record_block_timeout("t1", 1, 0, "wan1", t0 + std::chrono::milliseconds(2500));
    const auto st1 = sched.wan_stat("wan1");
    ASSERT_TRUE(st1.has_value());
    EXPECT_EQ(st1->timed_out_blocks, 1u);
    EXPECT_EQ(st1->pending_blocks, 0u);
    EXPECT_GE(st1->ewma_block_latency_ms, 2000.0);
}

TEST(PieceSchedTest, RescuesSlowWanInEndgameAndRespectsCooldown) {
    PieceSchedulerConfig cfg{};
    cfg.slow_wan_ratio = 3.0;
    cfg.min_stall_ms = 500;
    cfg.max_stall_ms = 2000;
    cfg.rescue_cooldown_ms = 1000;
    cfg.endgame_piece_threshold = 4;
    PieceScheduler sched(cfg);

    // wan0 is fast (15ms), wan1 is slow (200ms > 3 * 15ms)
    sched.record_block_finished_rtt("wan0", 15.0);
    sched.record_block_finished_rtt("wan1", 200.0);

    const auto t0 = std::chrono::steady_clock::now();
    std::vector<PeerSnapshot> peers{
        PeerSnapshot{"198.51.100.10:6881", "10.201.0.2:50000", "wan0", true, false, 500000, 15, 2},
        PeerSnapshot{"198.51.100.11:6881", "10.202.0.2:50001", "wan1", true, false, 10000, 200, 1},
    };
    std::vector<PartialPieceSnapshot> queue{
        PartialPieceSnapshot{
            5, 2, 1, 0, 1,
            {
                PartialBlockSnapshot{0, BlockState::Finished, "198.51.100.10:6881", "wan0", 1},
                PartialBlockSnapshot{1, BlockState::Requested, "198.51.100.11:6881", "wan1", 1},
            },
        },
    };

    const auto act1 = sched.evaluate_endgame("t1", 20, 18, queue, peers, t0);
    ASSERT_EQ(act1.size(), 1u);
    EXPECT_EQ(act1[0].kind, PieceRescueAction::Kind::SetDeadline);
    EXPECT_EQ(act1[0].piece_index, 5);
    EXPECT_EQ(act1[0].deadline_ms, 0);

    // Within cooldown -> suppressed
    const auto act2 = sched.evaluate_endgame(
        "t1", 20, 18, queue, peers, t0 + std::chrono::milliseconds(400));
    EXPECT_TRUE(act2.empty());

    // After cooldown -> allowed again if still stalled on slow WAN
    const auto act3 = sched.evaluate_endgame(
        "t1", 20, 18, queue, peers, t0 + std::chrono::milliseconds(1100));
    ASSERT_EQ(act3.size(), 1u);
    EXPECT_EQ(act3[0].kind, PieceRescueAction::Kind::SetDeadline);

    // Finishing piece clears rescue tracking
    sched.on_piece_finished("t1", 5);
}

TEST(PieceSchedTest, RescuesUnhealthyWanSnubbedPeerAndStalledBlocks) {
    PieceSchedulerConfig cfg{};
    cfg.min_stall_ms = 500;
    cfg.max_stall_ms = 1000;
    cfg.rescue_cooldown_ms = 500;
    PieceScheduler sched(cfg);

    sched.record_block_finished_rtt("wan0", 20.0);
    sched.record_block_finished_rtt("wan1", 25.0);

    const auto t0 = std::chrono::steady_clock::now();
    std::vector<PeerSnapshot> peers{
        PeerSnapshot{"198.51.100.10:6881", "10.201.0.2:1", "wan0", false, false, 100000, 20, 1},
        PeerSnapshot{"198.51.100.11:6881", "10.202.0.2:2", "wan1", false, false, 100000, 25, 1},
    };

    // Outside endgame (200 pieces, 10 done) and healthy fast WANs: no rescue initially
    std::vector<PartialPieceSnapshot> queue{
        PartialPieceSnapshot{
            12, 2, 0, 0, 2,
            {
                PartialBlockSnapshot{0, BlockState::Requested, "198.51.100.10:6881", "wan0", 1},
                PartialBlockSnapshot{1, BlockState::Requested, "198.51.100.11:6881", "wan1", 1},
            },
        },
    };
    EXPECT_TRUE(sched.evaluate_endgame("t1", 200, 10, queue, peers, t0).empty());

    // Mark wan1 DOWN -> immediate rescue outside endgame
    sched.on_wan_state_changed("wan1", common::WanState::DOWN);
    const auto act_down = sched.evaluate_endgame(
        "t1", 200, 10, queue, peers, t0 + std::chrono::milliseconds(50));
    ASSERT_EQ(act_down.size(), 1u);
    EXPECT_EQ(act_down[0].kind, PieceRescueAction::Kind::SetDeadline);

    // Recover wan1 and evaluate after cooldown with only healthy non-stalled block -> ResetDeadline
    sched.on_wan_state_changed("wan1", common::WanState::UP_HEALTHY);
    sched.record_block_finished("t1", 12, 0, "wan0", t0 + std::chrono::milliseconds(600));
    sched.record_block_finished("t1", 12, 1, "wan1", t0 + std::chrono::milliseconds(600));
    std::vector<PartialPieceSnapshot> clean_queue{
        PartialPieceSnapshot{
            12, 2, 1, 0, 1,
            {
                PartialBlockSnapshot{0, BlockState::Finished, "198.51.100.10:6881", "wan0", 1},
                PartialBlockSnapshot{1, BlockState::Requested, "198.51.100.10:6881", "wan0", 1},
            },
        },
    };
    const auto act_reset = sched.evaluate_endgame(
        "t1", 200, 10, clean_queue, peers, t0 + std::chrono::milliseconds(700));
    ASSERT_EQ(act_reset.size(), 1u);
    EXPECT_EQ(act_reset[0].kind, PieceRescueAction::Kind::ResetDeadline);

    // Snubbed peer triggers rescue even if WAN is fast
    peers[0].snubbed = true;
    const auto act_snub = sched.evaluate_endgame(
        "t1", 200, 10, clean_queue, peers, t0 + std::chrono::milliseconds(1300));
    ASSERT_EQ(act_snub.size(), 1u);
    EXPECT_EQ(act_snub[0].kind, PieceRescueAction::Kind::SetDeadline);
}

TEST(PieceSchedTest, HandlesSinglePieceUnalignedAndPauseClearEdgeCases) {
    PieceScheduler sched;
    sched.record_block_finished_rtt("wan0", 10.0);
    sched.record_block_finished_rtt("wan1", 100.0);

    const auto t0 = std::chrono::steady_clock::now();
    std::vector<PeerSnapshot> peers{
        PeerSnapshot{"198.51.100.10:6881", "10.201.0.2:1", "wan0", false, false, 100000, 10, 1},
        PeerSnapshot{"198.51.100.11:6881", "10.202.0.2:2", "wan1", false, false, 10000, 100, 1},
    };
    // 1-piece torrent (e.g. 32 KiB = 2 blocks) immediately enters endgame
    std::vector<PartialPieceSnapshot> single_piece{
        PartialPieceSnapshot{
            0, 2, 1, 0, 1,
            {
                PartialBlockSnapshot{0, BlockState::Finished, "198.51.100.10:6881", "wan0", 1},
                PartialBlockSnapshot{1, BlockState::Requested, "198.51.100.11:6881", "wan1", 1},
            },
        },
    };
    const auto actions = sched.evaluate_endgame("single", 1, 0, single_piece, peers, t0);
    ASSERT_EQ(actions.size(), 1u);
    EXPECT_EQ(actions[0].piece_index, 0);

    // clear_torrent removes pending blocks and cooldown state on pause/remove (T2-F19-05)
    sched.clear_torrent("single");
    EXPECT_EQ(sched.wan_stat("wan1")->pending_blocks, 0u);
    const auto after_clear = sched.evaluate_endgame(
        "single", 1, 0, single_piece, peers, t0 + std::chrono::milliseconds(10));
    ASSERT_EQ(after_clear.size(), 1u);
}

TEST(PieceSchedTest, CleansUpPendingBlocksOnNoneAndWritingStates) {
    PieceScheduler sched;
    const auto t0 = std::chrono::steady_clock::now();
    std::vector<PeerSnapshot> peers{
        PeerSnapshot{"198.51.100.10:6881", "10.201.0.2:1", "wan0", false, false, 100000, 15, 1},
        PeerSnapshot{"198.51.100.11:6881", "10.202.0.2:2", "wan1", false, false, 100000, 20, 1},
    };
    std::vector<PartialPieceSnapshot> req_queue{
        PartialPieceSnapshot{
            2, 2, 0, 0, 2,
            {
                PartialBlockSnapshot{0, BlockState::Requested, "198.51.100.10:6881", "wan0", 1},
                PartialBlockSnapshot{1, BlockState::Requested, "198.51.100.11:6881", "wan1", 1},
            },
        },
    };
    (void)sched.evaluate_endgame("t1", 10, 0, req_queue, peers, t0);
    ASSERT_EQ(sched.wan_stat("wan0")->pending_blocks, 1u);
    ASSERT_EQ(sched.wan_stat("wan1")->pending_blocks, 1u);

    // Block 0 drops back to None; Block 1 transitions to Writing -> both must clean up pending_blocks_
    std::vector<PartialPieceSnapshot> next_queue{
        PartialPieceSnapshot{
            2, 2, 0, 1, 0,
            {
                PartialBlockSnapshot{0, BlockState::None, "", "", 0},
                PartialBlockSnapshot{1, BlockState::Writing, "198.51.100.11:6881", "wan1", 1},
            },
        },
    };
    (void)sched.evaluate_endgame(
        "t1", 10, 0, next_queue, peers, t0 + std::chrono::milliseconds(20));
    EXPECT_EQ(sched.wan_stat("wan0")->pending_blocks, 0u);
    EXPECT_EQ(sched.wan_stat("wan1")->pending_blocks, 0u);
}

TEST(PieceSchedTest, ReassignsPendingBlockWanOnRecordBlockRequested) {
    PieceScheduler sched;
    const auto t0 = std::chrono::steady_clock::now();

    sched.record_block_requested("t1", 3, 0, "wan0", t0);
    ASSERT_EQ(sched.wan_stat("wan0")->pending_blocks, 1u);

    // Duplicate same-WAN request is idempotent
    sched.record_block_requested("t1", 3, 0, "wan0", t0 + std::chrono::milliseconds(5));
    EXPECT_EQ(sched.wan_stat("wan0")->pending_blocks, 1u);

    // Reassigning same block to wan1 moves pending count cleanly
    sched.record_block_requested("t1", 3, 0, "wan1", t0 + std::chrono::milliseconds(10));
    EXPECT_EQ(sched.wan_stat("wan0")->pending_blocks, 0u);
    ASSERT_TRUE(sched.wan_stat("wan1").has_value());
    EXPECT_EQ(sched.wan_stat("wan1")->pending_blocks, 1u);

    // Dropping block clears pending without incrementing completed or timed_out
    sched.record_block_dropped("t1", 3, 0);
    EXPECT_EQ(sched.wan_stat("wan1")->pending_blocks, 0u);
    EXPECT_EQ(sched.wan_stat("wan1")->completed_blocks, 0u);
    EXPECT_EQ(sched.wan_stat("wan1")->timed_out_blocks, 0u);
}

}  // namespace
