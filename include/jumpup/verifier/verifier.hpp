#pragma once

#include "jumpup/diag/alerts.hpp"
#include "jumpup/diag/logger.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace jumpup::verifier {

enum class TorrentHashProtocol : uint8_t {
    V1Sha1 = 0,
    V2Sha256 = 1,
    Hybrid = 2
};

[[nodiscard]] std::string_view to_string(TorrentHashProtocol proto) noexcept;

struct VerifierOptions {
    uint32_t quarantine_strike_threshold = 2;
    std::size_t max_quarantined_ips = 4096;
};

struct TorrentVerifySpec {
    std::string torrent_id{};
    std::string name{};
    TorrentHashProtocol protocol = TorrentHashProtocol::V1Sha1;
    uint64_t total_payload_bytes = 0;
    uint32_t piece_length = 0;
    int32_t num_pieces = 0;
    std::vector<uint32_t> piece_sizes{};

    bool operator==(const TorrentVerifySpec&) const = default;
};

struct TorrentVerifyStatus {
    std::string torrent_id{};
    std::string name{};
    TorrentHashProtocol protocol = TorrentHashProtocol::V1Sha1;
    uint64_t total_payload_bytes = 0;
    uint64_t verified_bytes = 0;
    uint32_t verified_piece_count = 0;
    int32_t num_pieces = 0;
    uint64_t hash_fail_count = 0;
    bool paused = false;

    bool operator==(const TorrentVerifyStatus&) const = default;
};

struct PeerStrikeRecord {
    std::string remote_ip{};
    uint32_t strike_count = 0;
    uint32_t ban_count = 0;
    bool quarantined = false;
    std::chrono::steady_clock::time_point last_strike_at{};

    bool operator==(const PeerStrikeRecord&) const = default;
};

class IQuarantineEnforcer {
public:
    virtual ~IQuarantineEnforcer() = default;

    virtual void block_peer_ip(std::string_view remote_ip,
                               std::string_view reason) = 0;
    virtual void disconnect_peer_ip(std::string_view remote_ip,
                                    std::string_view reason) = 0;
};

class Verifier {
public:
    explicit Verifier(diag::AlertRingBuffer* alerts = nullptr,
                      diag::Logger* logger = nullptr,
                      IQuarantineEnforcer* enforcer = nullptr,
                      VerifierOptions options = {});

    void register_torrent(const TorrentVerifySpec& spec);
    void remove_torrent(std::string_view torrent_id);
    void set_torrent_paused(std::string_view torrent_id, bool paused);

    void on_piece_finished(std::string_view torrent_id, int32_t piece_index);
    void on_hash_failed(std::string_view torrent_id, int32_t piece_index);
    void on_piece_failed_from_peer(std::string_view torrent_id,
                                   int32_t piece_index,
                                   std::string_view remote_ip);
    void on_peer_ban(std::string_view torrent_id, std::string_view remote_ip);
    void sync_verified_pieces(std::string_view torrent_id,
                              const std::vector<bool>& have_pieces);

    [[nodiscard]] std::optional<TorrentVerifyStatus> torrent_status(
        std::string_view torrent_id) const;
    [[nodiscard]] std::vector<TorrentVerifyStatus> all_torrent_statuses() const;
    [[nodiscard]] uint64_t total_verified_bytes() const;

    [[nodiscard]] bool is_ip_quarantined(std::string_view remote_ip) const;
    [[nodiscard]] std::vector<PeerStrikeRecord> peer_strikes() const;
    [[nodiscard]] std::vector<std::string> quarantined_ips() const;

private:
    struct TorrentEntry {
        TorrentVerifySpec spec{};
        std::vector<bool> verified_pieces{};
        uint32_t verified_piece_count = 0;
        uint64_t high_water_verified_bytes = 0;
        uint64_t hash_fail_count = 0;
        bool paused = false;
    };

    struct PendingAlert {
        diag::AlertSeverity severity = diag::AlertSeverity::Info;
        std::string code{};
        std::string message{};
    };

    struct PendingQuarantine {
        std::string remote_ip{};
        std::string reason{};
    };

    struct PendingOutputs {
        std::vector<PendingQuarantine> quarantines{};
        std::vector<PendingAlert> alerts{};
    };

    static uint64_t piece_byte_size(const TorrentVerifySpec& spec,
                                    int32_t piece_index) noexcept;
    static void recompute_verified_locked(TorrentEntry& entry);
    void evict_peer_if_needed_locked(std::string_view incoming_ip);
    void emit_outputs(const PendingOutputs& out);

    diag::AlertRingBuffer* alerts_;
    diag::Logger* logger_;
    IQuarantineEnforcer* enforcer_;
    VerifierOptions options_;

    mutable std::mutex mutex_{};
    std::map<std::string, TorrentEntry> torrents_{};
    std::map<std::string, PeerStrikeRecord> peers_{};
};

}  // namespace jumpup::verifier
