#include "jumpup/verifier/verifier.hpp"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace {

using namespace jumpup;
using namespace jumpup::verifier;

class MockQuarantineEnforcer final : public IQuarantineEnforcer {
public:
    explicit MockQuarantineEnforcer(const Verifier* v = nullptr)
        : verifier_(v) {}

    void block_peer_ip(std::string_view remote_ip,
                       std::string_view reason) override {
        if (verifier_ != nullptr) {
            // Must NOT deadlock when called from inside Verifier!
            observed_quarantined_during_callback =
                verifier_->is_ip_quarantined(remote_ip);
        }
        blocked.emplace_back(std::string(remote_ip), std::string(reason));
    }

    void disconnect_peer_ip(std::string_view remote_ip,
                            std::string_view reason) override {
        disconnected.emplace_back(std::string(remote_ip), std::string(reason));
    }

    const Verifier* verifier_;
    bool observed_quarantined_during_callback = false;
    std::vector<std::pair<std::string, std::string>> blocked{};
    std::vector<std::pair<std::string, std::string>> disconnected{};
};

TEST(VerifierTest, TracksBep3Bep52HybridAndMonotonicVerifiedBytes) {
    diag::AlertRingBuffer alerts(32);
    Verifier v(&alerts);

    // Hybrid / V2 torrent with non-pad per-piece payload sizes summing to 40000
    TorrentVerifySpec spec{};
    spec.torrent_id = "hybrid1";
    spec.name = "linux.iso";
    spec.protocol = TorrentHashProtocol::Hybrid;
    spec.total_payload_bytes = 40000;
    spec.piece_length = 16384;
    spec.num_pieces = 3;
    spec.piece_sizes = {16384, 16384, 7232};
    v.register_torrent(spec);

    // Out-of-order pieces + out-of-bounds ignored + duplicate ignored
    v.on_piece_finished("hybrid1", -1);
    v.on_piece_finished("hybrid1", 3);
    v.on_piece_finished("hybrid1", 2);
    EXPECT_EQ(v.torrent_status("hybrid1")->verified_bytes, 7232u);

    v.on_piece_finished("hybrid1", 2);  // duplicate
    EXPECT_EQ(v.torrent_status("hybrid1")->verified_bytes, 7232u);

    // Pause/resume must NEVER regress verified_bytes (T2-F21-04)
    v.set_torrent_paused("hybrid1", true);
    EXPECT_EQ(v.torrent_status("hybrid1")->verified_bytes, 7232u);
    EXPECT_TRUE(v.torrent_status("hybrid1")->paused);
    v.sync_verified_pieces("hybrid1", {false, false, false});
    EXPECT_EQ(v.torrent_status("hybrid1")->verified_bytes, 7232u);
    v.set_torrent_paused("hybrid1", false);

    v.on_piece_finished("hybrid1", 0);
    v.on_piece_finished("hybrid1", 1);
    const auto st = v.torrent_status("hybrid1");
    ASSERT_TRUE(st.has_value());
    EXPECT_EQ(st->verified_bytes, 40000u);
    EXPECT_EQ(st->verified_piece_count, 3u);
    EXPECT_EQ(v.total_verified_bytes(), 40000u);
}

TEST(VerifierTest, QuarantinesRepeatCorruptPeerWithoutDeadlockAndPreservesAcrossTorrents) {
    diag::AlertRingBuffer alerts(32);
    // Construct with enforcer pointing to verifier to prove callbacks run outside mutex_!
    std::unique_ptr<MockQuarantineEnforcer> enforcer;
    VerifierOptions opts{};
    opts.quarantine_strike_threshold = 2;

    struct Holder {
        Verifier* v = nullptr;
    } holder;

    class ReentrantEnforcer final : public IQuarantineEnforcer {
    public:
        explicit ReentrantEnforcer(Holder& h) : holder_(h) {}
        void block_peer_ip(std::string_view ip, std::string_view r) override {
            if (holder_.v != nullptr) {
                EXPECT_TRUE(holder_.v->is_ip_quarantined(ip));
            }
            blocked.emplace_back(std::string(ip), std::string(r));
        }
        void disconnect_peer_ip(std::string_view ip, std::string_view r) override {
            disconnected.emplace_back(std::string(ip), std::string(r));
        }
        Holder& holder_;
        std::vector<std::pair<std::string, std::string>> blocked{};
        std::vector<std::pair<std::string, std::string>> disconnected{};
    };

    ReentrantEnforcer reenforcer(holder);
    Verifier v(&alerts, nullptr, &reenforcer, opts);
    holder.v = &v;

    TorrentVerifySpec t1{"t1", "a", TorrentHashProtocol::V1Sha1, 32768, 16384, 2, {}};
    TorrentVerifySpec t2{"t2", "b", TorrentHashProtocol::V2Sha256, 32768, 16384, 2, {}};
    v.register_torrent(t1);
    v.register_torrent(t2);

    // Strike 1 from 198.51.100.11 -> not yet quarantined
    v.on_hash_failed("t1", 0);
    v.on_piece_failed_from_peer("t1", 0, "198.51.100.11");
    EXPECT_FALSE(v.is_ip_quarantined("198.51.100.11"));
    EXPECT_TRUE(reenforcer.blocked.empty());
    EXPECT_EQ(v.torrent_status("t1")->hash_fail_count, 1u);

    // Strike 2 -> quarantined, blocked, disconnected, alert emitted
    v.on_hash_failed("t1", 1);
    v.on_piece_failed_from_peer("t1", 1, "198.51.100.11");
    EXPECT_TRUE(v.is_ip_quarantined("198.51.100.11"));
    EXPECT_FALSE(v.is_ip_quarantined("198.51.100.10"));
    ASSERT_EQ(reenforcer.blocked.size(), 1u);
    ASSERT_EQ(reenforcer.disconnected.size(), 1u);
    EXPECT_EQ(reenforcer.blocked[0].first, "198.51.100.11");

    // Additional strike on second torrent does not duplicate quarantine action; stays banned
    v.on_piece_failed_from_peer("t2", 0, "198.51.100.11");
    EXPECT_EQ(reenforcer.blocked.size(), 1u);
    EXPECT_TRUE(v.is_ip_quarantined("198.51.100.11"));

    // peer_ban alert on another peer quarantines immediately
    v.on_peer_ban("t2", "198.51.100.99");
    EXPECT_TRUE(v.is_ip_quarantined("198.51.100.99"));
    EXPECT_EQ(reenforcer.blocked.size(), 2u);

    const auto recent = alerts.recent_alerts();
    EXPECT_GE(recent.size(), 4u);
    bool saw_hash_fail = false;
    bool saw_quarantine = false;
    bool saw_peer_ban = false;
    for (const auto& al : recent) {
        if (al.code == "hash_failed") {
            saw_hash_fail = true;
        } else if (al.code == "peer_quarantined") {
            saw_quarantine = true;
        } else if (al.code == "peer_ban") {
            saw_peer_ban = true;
        }
    }
    EXPECT_TRUE(saw_hash_fail && saw_quarantine && saw_peer_ban);
}

TEST(VerifierTest, EnforcesMaxQuarantinedIpsBoundAndRemoveTorrent) {
    VerifierOptions opts{};
    opts.quarantine_strike_threshold = 1;
    opts.max_quarantined_ips = 2;
    Verifier v(nullptr, nullptr, nullptr, opts);

    v.register_torrent({"t1", "x", TorrentHashProtocol::V1Sha1, 16384, 16384, 1, {}});
    v.on_piece_finished("t1", 0);
    EXPECT_EQ(v.total_verified_bytes(), 16384u);

    v.on_piece_failed_from_peer("t1", 0, "198.51.100.1");
    v.on_piece_failed_from_peer("t1", 0, "198.51.100.2");
    v.on_piece_failed_from_peer("t1", 0, "198.51.100.3");
    EXPECT_LE(v.peer_strikes().size(), 2u);

    v.remove_torrent("t1");
    EXPECT_FALSE(v.torrent_status("t1").has_value());
    EXPECT_EQ(v.total_verified_bytes(), 0u);
}

}  // namespace
