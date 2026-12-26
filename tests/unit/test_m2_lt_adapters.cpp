#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#endif

#include "jumpup/piece_sched/piece_sched_lt.hpp"
#include "jumpup/verifier/verifier_lt.hpp"

#include <gtest/gtest.h>
#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/alert_types.hpp>
#include <libtorrent/create_torrent.hpp>
#include <libtorrent/error_code.hpp>
#include <libtorrent/extensions.hpp>
#include <libtorrent/load_torrent.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/settings_pack.hpp>

#if !defined(_WIN32)
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <numeric>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace jumpup;

class ScopedDir {
public:
    explicit ScopedDir(std::filesystem::path p) : path_(std::move(p)) {
        std::filesystem::remove_all(path_);
        std::filesystem::create_directories(path_);
    }
    ~ScopedDir() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }
    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

decltype(lt::add_torrent_params::ti) build_test_torrent(
    lt::create_flags_t flags,
    int piece_size,
    const std::vector<std::pair<std::string, std::int64_t>>& files) {
    ScopedDir scratch(std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR));
    for (const auto& [rel, sz] : files) {
        const auto full = scratch.path() / rel;
        std::filesystem::create_directories(full.parent_path());
        std::ofstream os(full, std::ios::binary);
        std::vector<char> data(static_cast<std::size_t>(sz), 'J');
        os.write(data.data(), static_cast<std::streamsize>(data.size()));
    }

    auto fs_entries = lt::list_files(scratch.path().string());
    lt::create_torrent ct(std::move(fs_entries), piece_size, flags);
    lt::set_piece_hashes(ct, scratch.path().parent_path().string());
    const std::vector<char> buf = ct.generate_buf();
    return lt::load_torrent_buffer(buf).ti;
}

TEST(M2LtAdapterTest, VerifierSpecMatchesSizeOnDiskForV1V2AndHybrid) {
    // V1 multi-file torrent
    const auto ti_v1 = build_test_torrent(
        lt::create_torrent::v1_only, 16384,
        {{"lt_payload/a.bin", 20000}, {"lt_payload/b.bin", 15000}});
    const auto s_v1 = verifier::make_verify_spec_from_torrent_info("v1", *ti_v1);
    EXPECT_EQ(s_v1.protocol, verifier::TorrentHashProtocol::V1Sha1);
    EXPECT_EQ(s_v1.total_payload_bytes, 35000u);
    EXPECT_EQ(std::accumulate(s_v1.piece_sizes.begin(), s_v1.piece_sizes.end(), 0ULL),
              s_v1.total_payload_bytes);

    // V2-only multi-file torrent (non-aligned file sizes)
    const auto ti_v2 = build_test_torrent(
        lt::create_torrent::v2_only, 16384,
        {{"lt_payload/a.bin", 20000}, {"lt_payload/b.bin", 15000}});
    const auto s_v2 = verifier::make_verify_spec_from_torrent_info("v2", *ti_v2);
    EXPECT_EQ(s_v2.protocol, verifier::TorrentHashProtocol::V2Sha256);
    EXPECT_EQ(s_v2.total_payload_bytes,
              static_cast<uint64_t>(ti_v2->size_on_disk()));
    EXPECT_EQ(std::accumulate(s_v2.piece_sizes.begin(), s_v2.piece_sizes.end(), 0ULL),
              s_v2.total_payload_bytes);

    // Hybrid BEP 3 + BEP 52 multi-file torrent (pad files excluded via piece_size2)
    const auto ti_hyb = build_test_torrent(
        {}, 16384,
        {{"lt_payload/a.bin", 20000}, {"lt_payload/b.bin", 15000}});
    const auto s_hyb = verifier::make_verify_spec_from_torrent_info("hyb", *ti_hyb);
    EXPECT_EQ(s_hyb.protocol, verifier::TorrentHashProtocol::Hybrid);
    EXPECT_EQ(s_hyb.total_payload_bytes,
              static_cast<uint64_t>(ti_hyb->size_on_disk()));
    EXPECT_EQ(std::accumulate(s_hyb.piece_sizes.begin(), s_hyb.piece_sizes.end(), 0ULL),
              s_hyb.total_payload_bytes);
}

TEST(M2LtAdapterTest, LtQuarantineEnforcerAndPieceSchedLtSessionIntegration) {
    lt::settings_pack sp;
    sp.set_str(lt::settings_pack::listen_interfaces, "127.0.0.1:0");
    sp.set_bool(lt::settings_pack::enable_dht, false);
    sp.set_bool(lt::settings_pack::enable_lsd, false);
    sp.set_bool(lt::settings_pack::enable_upnp, false);
    sp.set_bool(lt::settings_pack::enable_natpmp, false);
    lt::session ses(sp);

    std::vector<std::string> disconnected;
    verifier::LtQuarantineEnforcer enforcer(
        ses, [&](std::string_view ip, std::string_view) {
            disconnected.emplace_back(ip);
        });
    diag::AlertRingBuffer alerts(16);
    verifier::Verifier ver(&alerts, nullptr, &enforcer,
                           verifier::VerifierOptions{2, 64});
    verifier::LtVerifierAlertBridge bridge(ver);
    EXPECT_FALSE(bridge.process_alert(nullptr));

    auto ti = build_test_torrent(
        lt::create_torrent::v1_only, 16384, {{"dir/a.bin", 32768}});
    const std::string tid = verifier::info_hash_hex(ti->info_hashes());
    ver.register_torrent(verifier::make_verify_spec_from_torrent_info(tid, *ti));

    ver.on_piece_failed_from_peer(tid, 0, "198.51.100.11");
    ver.on_piece_failed_from_peer(tid, 1, "198.51.100.11");
    EXPECT_TRUE(ver.is_ip_quarantined("198.51.100.11"));
    ASSERT_EQ(disconnected.size(), 1u);
    EXPECT_EQ(disconnected[0], "198.51.100.11");

    const auto filter = enforcer.current_filter();
    lt::error_code ec;
    const auto addr = lt::make_address("198.51.100.11", ec);
    ASSERT_FALSE(ec);
    EXPECT_EQ(filter.access(addr), static_cast<std::uint32_t>(lt::ip_filter::blocked));

    // Verify piece_sched_lt evaluates cleanly on a real lt::torrent_handle
    lt::add_torrent_params atp;
    atp.ti = ti;
    atp.save_path = ".";
    atp.flags |= lt::torrent_flags::paused;
    atp.flags &= ~lt::torrent_flags::auto_managed;
    lt::torrent_handle th = ses.add_torrent(atp);
    ASSERT_TRUE(th.is_valid());

    piece_sched::PieceScheduler ps;
    const auto actions = piece_sched::evaluate_endgame_lt(ps, tid, th);
    EXPECT_TRUE(actions.empty());
    EXPECT_FALSE(piece_sched::process_piece_alert(ps, nullptr, tid));
    ses.remove_torrent(th);
}

TEST(M2LtAdapterTest, FormatEndpointConvertQueuePeersAndEndgameFromAlert) {
    // 1. format_lt_endpoint IPv4, IPv6, and unspecified
    lt::error_code ec;
    const lt::tcp::endpoint ep4(lt::make_address("198.51.100.10", ec), 6881);
    ASSERT_FALSE(ec);
    EXPECT_EQ(piece_sched::format_lt_endpoint(ep4), "198.51.100.10:6881");

    const lt::tcp::endpoint ep6(lt::make_address("fd00:201::2", ec), 16881);
    ASSERT_FALSE(ec);
    EXPECT_EQ(piece_sched::format_lt_endpoint(ep6), "[fd00:201::2]:16881");

    EXPECT_TRUE(piece_sched::format_lt_endpoint(lt::tcp::endpoint{}).empty());

    // 2. convert_lt_download_queue with all block states and PeerWanResolver
    std::vector<lt::block_info> blocks(4);
    blocks[0].state = lt::block_info::none;
    blocks[0].num_peers = 0;
    blocks[1].state = lt::block_info::requested;
    blocks[1].set_peer(ep4);
    blocks[1].num_peers = 1;
    blocks[2].state = lt::block_info::writing;
    blocks[2].set_peer(ep6);
    blocks[2].num_peers = 1;
    blocks[3].state = lt::block_info::finished;
    blocks[3].set_peer(ep4);
    blocks[3].num_peers = 2;

    lt::partial_piece_info ppi{};
    ppi.piece_index = lt::piece_index_t{3};
    ppi.blocks_in_piece = 4;
    ppi.finished = 1;
    ppi.writing = 1;
    ppi.requested = 1;
    ppi.blocks = blocks.data();

    auto resolver = [&](const lt::tcp::endpoint& rem,
                        const lt::tcp::endpoint&) -> std::string {
        if (rem.address() == ep4.address()) {
            return "wan0";
        }
        if (rem.address() == ep6.address()) {
            return "wan1";
        }
        return {};
    };

    const auto q_snaps = piece_sched::convert_lt_download_queue({ppi}, resolver);
    ASSERT_EQ(q_snaps.size(), 1u);
    EXPECT_EQ(q_snaps[0].piece_index, 3);
    ASSERT_EQ(q_snaps[0].blocks.size(), 4u);
    EXPECT_EQ(q_snaps[0].blocks[0].state, piece_sched::BlockState::None);
    EXPECT_EQ(q_snaps[0].blocks[1].state, piece_sched::BlockState::Requested);
    EXPECT_EQ(q_snaps[0].blocks[1].wan_ifname, "wan0");
    EXPECT_EQ(q_snaps[0].blocks[1].peer_endpoint, "198.51.100.10:6881");
    EXPECT_EQ(q_snaps[0].blocks[2].state, piece_sched::BlockState::Writing);
    EXPECT_EQ(q_snaps[0].blocks[2].wan_ifname, "wan1");
    EXPECT_EQ(q_snaps[0].blocks[3].state, piece_sched::BlockState::Finished);

    // 3. Real loopback seeder + downloader session for convert_lt_peers,
    //    piece_finished_alert, and evaluate_endgame_from_alert (piece_info_alert)
    const std::filesystem::path base_dir =
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "loopback_xfer";
    ScopedDir seed_root(base_dir / "seed");
    ScopedDir dl_root(base_dir / "dl");
    {
        const auto pdir = seed_root.path() / "payload";
        std::filesystem::create_directories(pdir);
        std::ofstream os(pdir / "data.bin", std::ios::binary);
        // 64 pieces x 16384 = 1 MiB so peers remain connected while get_peer_info runs
        std::vector<char> buf(1048576, 'J');
        os.write(buf.data(), static_cast<std::streamsize>(buf.size()));
    }
    auto fs_entries = lt::list_files((seed_root.path() / "payload").string());
    lt::create_torrent ct(std::move(fs_entries), 16384, lt::create_torrent::v1_only);
    lt::set_piece_hashes(ct, seed_root.path().string());
    const std::vector<char> tbuf = ct.generate_buf();
    auto ti = lt::load_torrent_buffer(tbuf).ti;
    const std::string tid = verifier::info_hash_hex(ti->info_hashes());
    const uint64_t expected_bytes = static_cast<uint64_t>(ti->size_on_disk());

    lt::settings_pack sp_seed;
    sp_seed.set_str(lt::settings_pack::listen_interfaces, "127.0.0.1:0");
    sp_seed.set_bool(lt::settings_pack::enable_dht, false);
    sp_seed.set_bool(lt::settings_pack::enable_lsd, false);
    sp_seed.set_bool(lt::settings_pack::enable_upnp, false);
    sp_seed.set_bool(lt::settings_pack::enable_natpmp, false);
    sp_seed.set_bool(lt::settings_pack::enable_incoming_utp, false);
    sp_seed.set_bool(lt::settings_pack::enable_outgoing_utp, false);
    sp_seed.set_bool(lt::settings_pack::allow_multiple_connections_per_ip, true);
    lt::session seed_ses(sp_seed);

    lt::add_torrent_params atp_seed;
    atp_seed.ti = ti;
    atp_seed.save_path = seed_root.path().string();
    atp_seed.flags |= lt::torrent_flags::seed_mode;
    atp_seed.flags &= ~lt::torrent_flags::auto_managed;
    lt::torrent_handle seed_th = seed_ses.add_torrent(atp_seed);
    seed_th.set_upload_limit(32768);
    seed_th.resume();

    lt::settings_pack sp_dl;
    sp_dl.set_str(lt::settings_pack::listen_interfaces, "127.0.0.1:0");
    sp_dl.set_bool(lt::settings_pack::enable_dht, false);
    sp_dl.set_bool(lt::settings_pack::enable_lsd, false);
    sp_dl.set_bool(lt::settings_pack::enable_upnp, false);
    sp_dl.set_bool(lt::settings_pack::enable_natpmp, false);
    sp_dl.set_bool(lt::settings_pack::enable_incoming_utp, false);
    sp_dl.set_bool(lt::settings_pack::enable_outgoing_utp, false);
    sp_dl.set_bool(lt::settings_pack::allow_multiple_connections_per_ip, true);
    sp_dl.set_int(
        lt::settings_pack::alert_mask,
        static_cast<int>(static_cast<unsigned int>(
            lt::alert_category::error | lt::alert_category::status |
            lt::alert_category::piece_progress |
            lt::alert_category::block_progress | lt::alert_category::peer)));
    lt::session dl_ses(sp_dl);

    lt::add_torrent_params atp_dl;
    atp_dl.ti = ti;
    atp_dl.save_path = dl_root.path().string();
    atp_dl.flags &= ~lt::torrent_flags::auto_managed;
    lt::torrent_handle dl_th = dl_ses.add_torrent(atp_dl);
    dl_th.set_download_limit(32768);
    dl_th.resume();

    const lt::tcp::endpoint seed_ep(lt::make_address("127.0.0.1", ec),
                                    seed_ses.listen_port());
    ASSERT_GT(seed_ep.port(), 0);
    dl_th.connect_peer(seed_ep);

    diag::AlertRingBuffer alerts(64);
    verifier::Verifier ver(&alerts);
    ver.register_torrent(verifier::make_verify_spec_from_torrent_info(tid, *ti));
    verifier::LtVerifierAlertBridge ver_bridge(ver);
    piece_sched::PieceScheduler ps;

    bool saw_piece_info = false;
    bool saw_peers = false;
    bool unthrottled = false;
    std::vector<piece_sched::PeerSnapshot> converted_peers;
    std::string dl_trace;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < deadline &&
           (ver.torrent_status(tid)->verified_bytes < expected_bytes ||
            !saw_piece_info || !saw_peers)) {
        if (!saw_piece_info) {
#if LIBTORRENT_VERSION_NUM >= 20009
            dl_th.post_download_queue();
#else
            std::vector<lt::partial_piece_info> lt_q;
            dl_th.get_download_queue(lt_q);
            if (!lt_q.empty()) {
                saw_piece_info = true;
                (void)piece_sched::evaluate_endgame_lt(
                    ps, tid, dl_th,
                    [](const lt::tcp::endpoint&, const lt::tcp::endpoint&) {
                        return std::string("wan0");
                    });
            }
#endif
        }
        std::vector<lt::peer_info> raw_peers;
        dl_th.get_peer_info(raw_peers);
        if (!raw_peers.empty() && !saw_peers) {
            converted_peers = piece_sched::convert_lt_peers(
                raw_peers,
                [](const lt::tcp::endpoint&, const lt::tcp::endpoint&) {
                    return std::string("wan0");
                });
            saw_peers = !converted_peers.empty();
        }
        if (saw_peers && saw_piece_info && !unthrottled) {
            seed_th.set_upload_limit(-1);
            dl_th.set_download_limit(-1);
            unthrottled = true;
        }

        std::vector<lt::alert*> popped;
        dl_ses.pop_alerts(&popped);
        for (const lt::alert* al : popped) {
            dl_trace += al->what();
            dl_trace += ": ";
            dl_trace += al->message();
            dl_trace += "\n";
            (void)ver_bridge.process_alert(al);
            (void)piece_sched::process_piece_alert(ps, al, tid);
#if LIBTORRENT_VERSION_NUM >= 20009
            if (const auto* pia = lt::alert_cast<lt::piece_info_alert>(al)) {
                saw_piece_info = true;
                (void)piece_sched::evaluate_endgame_from_alert(
                    ps, tid, *pia, ti->num_pieces(), 0,
                    [](const lt::tcp::endpoint&, const lt::tcp::endpoint&) {
                        return std::string("wan0");
                    });
            }
#endif
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    EXPECT_TRUE(saw_piece_info) << dl_trace;
    EXPECT_TRUE(saw_peers) << dl_trace;
    ASSERT_FALSE(converted_peers.empty()) << dl_trace;
    EXPECT_EQ(converted_peers[0].wan_ifname, "wan0");
    EXPECT_FALSE(converted_peers[0].remote_endpoint.empty());
    EXPECT_EQ(ver.torrent_status(tid)->verified_bytes, expected_bytes);
    EXPECT_EQ(ver.torrent_status(tid)->verified_piece_count, 64u);
}

#if defined(_WIN32)
using SocketHandle = SOCKET;
constexpr SocketHandle kInvalidSocketHandle = INVALID_SOCKET;

inline void close_socket_handle(SocketHandle s) noexcept {
    if (s != INVALID_SOCKET) {
        ::closesocket(s);
    }
}

inline void ensure_wsa_started() {
    static std::once_flag once;
    std::call_once(once, []() {
        WSADATA wsa{};
        (void)::WSAStartup(MAKEWORD(2, 2), &wsa);
    });
}
#else
using SocketHandle = int;
constexpr SocketHandle kInvalidSocketHandle = -1;

inline void close_socket_handle(SocketHandle s) noexcept {
    if (s >= 0) {
        ::close(s);
    }
}
#endif

// Minimal BEP 3 loopback peer that sends corrupt PIECE payloads for pieces in bitfield_byte.
struct CorruptPeerServer {
    SocketHandle listen_fd = kInvalidSocketHandle;
    uint16_t port = 0;
    std::atomic<bool> stop{false};
    std::thread worker;

    static bool write_all(SocketHandle fd, const void* data, std::size_t n) {
        const auto* p = static_cast<const uint8_t*>(data);
        std::size_t off = 0;
        while (off < n) {
#if defined(_WIN32)
            const int w = ::send(fd, reinterpret_cast<const char*>(p + off),
                                 static_cast<int>(n - off), 0);
#else
#if defined(MSG_NOSIGNAL)
            const int send_flags = MSG_NOSIGNAL;
#else
            const int send_flags = 0;
#endif
            const ssize_t w = ::send(fd, p + off, n - off, send_flags);
#endif
            if (w <= 0) {
                return false;
            }
            off += static_cast<std::size_t>(w);
        }
        return true;
    }

    static bool read_exact(SocketHandle fd, void* data, std::size_t n,
                           const std::atomic<bool>& stop_flag) {
        auto* p = static_cast<uint8_t*>(data);
        std::size_t off = 0;
        while (off < n && !stop_flag.load()) {
#if defined(_WIN32)
            WSAPOLLFD pfd{};
            pfd.fd = fd;
            pfd.events = POLLIN;
            const int pr = ::WSAPoll(&pfd, 1, 50);
#else
            pollfd pfd{fd, POLLIN, 0};
            const int pr = ::poll(&pfd, 1, 50);
#endif
            if (pr < 0) {
                return false;
            }
            if (pr == 0) {
                continue;
            }
#if defined(_WIN32)
            const int r = ::recv(fd, reinterpret_cast<char*>(p + off),
                                 static_cast<int>(n - off), 0);
#else
            const ssize_t r = ::recv(fd, p + off, n - off, 0);
#endif
            if (r <= 0) {
                return false;
            }
            off += static_cast<std::size_t>(r);
        }
        return off == n;
    }

    void start(const lt::sha1_hash& info_hash, uint8_t bitfield_byte,
               const char* bind_ip = "127.0.0.1", int reply_delay_ms = 0,
               const char* peer_id = "-JU0001-012345678902") {
#if defined(_WIN32)
        ensure_wsa_started();
#endif
        if (!try_start_on_ip(bind_ip)) {
            FAIL() << "CorruptPeerServer failed to bind " << bind_ip;
            return;
        }

        worker = std::thread([this, info_hash, bitfield_byte, reply_delay_ms,
                              pid = std::string(peer_id)]() {
            while (!stop.load()) {
#if defined(_WIN32)
                WSAPOLLFD pfd{};
                pfd.fd = listen_fd;
                pfd.events = POLLIN;
                if (::WSAPoll(&pfd, 1, 50) <= 0) {
                    continue;
                }
                const SocketHandle cfd = ::accept(listen_fd, nullptr, nullptr);
                if (cfd == kInvalidSocketHandle) {
                    continue;
                }
#else
                pollfd pfd{listen_fd, POLLIN, 0};
                if (::poll(&pfd, 1, 50) <= 0) {
                    continue;
                }
                const SocketHandle cfd = ::accept(listen_fd, nullptr, nullptr);
                if (cfd < 0) {
                    continue;
                }
#if defined(SO_NOSIGPIPE)
                int nosig = 1;
                (void)::setsockopt(cfd, SOL_SOCKET, SO_NOSIGPIPE, &nosig, sizeof(nosig));
#endif
#endif

                uint8_t hs_in[68]{};
                if (!read_exact(cfd, hs_in, sizeof(hs_in), stop)) {
                    close_socket_handle(cfd);
                    continue;
                }

                uint8_t hs_out[68]{};
                hs_out[0] = 19;
                std::memcpy(hs_out + 1, "BitTorrent protocol", 19);
                std::memcpy(hs_out + 28, info_hash.data(), 20);
                std::memcpy(hs_out + 48, pid.data(), std::min<std::size_t>(20, pid.size()));
                if (!write_all(cfd, hs_out, sizeof(hs_out))) {
                    close_socket_handle(cfd);
                    continue;
                }

                const uint8_t bf_msg[6] = {0, 0, 0, 2, 5, bitfield_byte};
                const uint8_t unchoke[5] = {0, 0, 0, 1, 1};
                if (!write_all(cfd, bf_msg, sizeof(bf_msg)) ||
                    !write_all(cfd, unchoke, sizeof(unchoke))) {
                    close_socket_handle(cfd);
                    continue;
                }

                while (!stop.load()) {
                    uint8_t len_buf[4]{};
                    if (!read_exact(cfd, len_buf, 4, stop)) {
                        break;
                    }
                    const uint32_t msg_len =
                        (uint32_t(len_buf[0]) << 24) |
                        (uint32_t(len_buf[1]) << 16) |
                        (uint32_t(len_buf[2]) << 8) |
                        uint32_t(len_buf[3]);
                    if (msg_len == 0u) {
                        continue;
                    }
                    if (msg_len > 65536u) {
                        break;
                    }
                    std::vector<uint8_t> payload(msg_len);
                    if (!read_exact(cfd, payload.data(), msg_len, stop)) {
                        break;
                    }
                    if (payload[0] == 6u && payload.size() == 13u) {  // REQUEST
                        if (reply_delay_ms > 0) {
                            std::this_thread::sleep_for(
                                std::chrono::milliseconds(reply_delay_ms));
                        }
                        const uint32_t piece =
                            (uint32_t(payload[1]) << 24) |
                            (uint32_t(payload[2]) << 16) |
                            (uint32_t(payload[3]) << 8) |
                            uint32_t(payload[4]);
                        const uint32_t begin =
                            (uint32_t(payload[5]) << 24) |
                            (uint32_t(payload[6]) << 16) |
                            (uint32_t(payload[7]) << 8) |
                            uint32_t(payload[8]);
                        const uint32_t req_len =
                            (uint32_t(payload[9]) << 24) |
                            (uint32_t(payload[10]) << 16) |
                            (uint32_t(payload[11]) << 8) |
                            uint32_t(payload[12]);
                        const uint32_t out_len = 9u + req_len;
                        std::vector<uint8_t> piece_msg(4u + out_len, 'X');
                        piece_msg[0] = static_cast<uint8_t>((out_len >> 24) & 0xFFu);
                        piece_msg[1] = static_cast<uint8_t>((out_len >> 16) & 0xFFu);
                        piece_msg[2] = static_cast<uint8_t>((out_len >> 8) & 0xFFu);
                        piece_msg[3] = static_cast<uint8_t>(out_len & 0xFFu);
                        piece_msg[4] = 7u;  // PIECE
                        piece_msg[5] = static_cast<uint8_t>((piece >> 24) & 0xFFu);
                        piece_msg[6] = static_cast<uint8_t>((piece >> 16) & 0xFFu);
                        piece_msg[7] = static_cast<uint8_t>((piece >> 8) & 0xFFu);
                        piece_msg[8] = static_cast<uint8_t>(piece & 0xFFu);
                        piece_msg[9] = static_cast<uint8_t>((begin >> 24) & 0xFFu);
                        piece_msg[10] = static_cast<uint8_t>((begin >> 16) & 0xFFu);
                        piece_msg[11] = static_cast<uint8_t>((begin >> 8) & 0xFFu);
                        piece_msg[12] = static_cast<uint8_t>(begin & 0xFFu);
                        if (!write_all(cfd, piece_msg.data(), piece_msg.size())) {
                            break;
                        }
                    }
                }
                close_socket_handle(cfd);
            }
        });
    }

    ~CorruptPeerServer() {
        stop.store(true);
        if (worker.joinable()) {
            worker.join();
        }
        close_socket_handle(listen_fd);
        listen_fd = kInvalidSocketHandle;
    }

    static bool is_loopback_bindable(const char* ip) {
#if defined(_WIN32)
        ensure_wsa_started();
#endif
        const bool is_v6 = (std::strchr(ip, ':') != nullptr);
        const SocketHandle fd = ::socket(is_v6 ? AF_INET6 : AF_INET, SOCK_STREAM, 0);
#if defined(_WIN32)
        if (fd == kInvalidSocketHandle) {
            return false;
        }
#else
        if (fd < 0) {
            return false;
        }
#endif
        bool ok = false;
        if (is_v6) {
            sockaddr_in6 sin6{};
            sin6.sin6_family = AF_INET6;
            if (::inet_pton(AF_INET6, ip, &sin6.sin6_addr) == 1) {
                sin6.sin6_port = 0;
                ok = (::bind(fd, reinterpret_cast<sockaddr*>(&sin6), sizeof(sin6)) == 0);
            }
        } else {
            sockaddr_in sin{};
            sin.sin_family = AF_INET;
            if (::inet_pton(AF_INET, ip, &sin.sin_addr) == 1) {
                sin.sin_port = 0;
                ok = (::bind(fd, reinterpret_cast<sockaddr*>(&sin), sizeof(sin)) == 0);
            }
        }
        close_socket_handle(fd);
        return ok;
    }

    bool try_start_on_ip(const char* bind_ip) {
        const bool is_v6 = (std::strchr(bind_ip, ':') != nullptr);
        listen_fd = ::socket(is_v6 ? AF_INET6 : AF_INET, SOCK_STREAM, 0);
#if defined(_WIN32)
        if (listen_fd == kInvalidSocketHandle) {
            return false;
        }
#else
        if (listen_fd < 0) {
            return false;
        }
#endif
        int yes = 1;
        ::setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR,
                     reinterpret_cast<const char*>(&yes), sizeof(yes));
        if (is_v6) {
            sockaddr_in6 sin6{};
            sin6.sin6_family = AF_INET6;
            if (::inet_pton(AF_INET6, bind_ip, &sin6.sin6_addr) != 1) {
                close_socket_handle(listen_fd);
                listen_fd = kInvalidSocketHandle;
                return false;
            }
            sin6.sin6_port = 0;
            if (::bind(listen_fd, reinterpret_cast<sockaddr*>(&sin6), sizeof(sin6)) != 0 ||
                ::listen(listen_fd, 4) != 0) {
                close_socket_handle(listen_fd);
                listen_fd = kInvalidSocketHandle;
                return false;
            }
            socklen_t slen = sizeof(sin6);
            if (::getsockname(listen_fd, reinterpret_cast<sockaddr*>(&sin6), &slen) != 0) {
                close_socket_handle(listen_fd);
                listen_fd = kInvalidSocketHandle;
                return false;
            }
            port = ntohs(sin6.sin6_port);
            return true;
        }
        sockaddr_in sin{};
        sin.sin_family = AF_INET;
        if (::inet_pton(AF_INET, bind_ip, &sin.sin_addr) != 1) {
            close_socket_handle(listen_fd);
            listen_fd = kInvalidSocketHandle;
            return false;
        }
        sin.sin_port = 0;
        if (::bind(listen_fd, reinterpret_cast<sockaddr*>(&sin), sizeof(sin)) != 0 ||
            ::listen(listen_fd, 4) != 0) {
            close_socket_handle(listen_fd);
            listen_fd = kInvalidSocketHandle;
            return false;
        }
        socklen_t slen = sizeof(sin);
        if (::getsockname(listen_fd, reinterpret_cast<sockaddr*>(&sin), &slen) != 0) {
            close_socket_handle(listen_fd);
            listen_fd = kInvalidSocketHandle;
            return false;
        }
        port = ntohs(sin.sin_port);
        return true;
    }
};

std::string select_secondary_loopback_ip() {
    if (CorruptPeerServer::is_loopback_bindable("127.0.0.2")) {
        return "127.0.0.2";
    }
    if (CorruptPeerServer::is_loopback_bindable("::1")) {
        return "::1";
    }
    return "127.0.0.1";
}

TEST(M2LtAdapterTest, HandlesHashFailedAndPeerBanAlertsFromCorruptPeer) {
    const std::filesystem::path base_dir =
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "bad_peer_alerts";
    ScopedDir dl_root(base_dir / "dl");
    ScopedDir src_root(base_dir / "src");
    {
        const auto pdir = src_root.path() / "payload";
        std::filesystem::create_directories(pdir);
        std::ofstream os(pdir / "data.bin", std::ios::binary);
        // 4 pieces x 16384 = 65536 bytes
        std::vector<char> buf(65536, 'J');
        os.write(buf.data(), static_cast<std::streamsize>(buf.size()));
    }
    auto fs_entries = lt::list_files((src_root.path() / "payload").string());
    lt::create_torrent ct(std::move(fs_entries), 16384, lt::create_torrent::v1_only);
    lt::set_piece_hashes(ct, src_root.path().string());
    const std::vector<char> tbuf = ct.generate_buf();
    auto ti = lt::load_torrent_buffer(tbuf).ti;
    const std::string tid = verifier::info_hash_hex(ti->info_hashes());
    const auto ih_v1 = ti->info_hashes().v1;

    CorruptPeerServer corrupt_peer;
    corrupt_peer.start(ih_v1, 0xE0u /* pieces 0..2 */);

    lt::settings_pack sp;
    sp.set_str(lt::settings_pack::listen_interfaces, "127.0.0.1:0");
    sp.set_bool(lt::settings_pack::enable_dht, false);
    sp.set_bool(lt::settings_pack::enable_lsd, false);
    sp.set_bool(lt::settings_pack::enable_upnp, false);
    sp.set_bool(lt::settings_pack::enable_natpmp, false);
    sp.set_bool(lt::settings_pack::enable_incoming_utp, false);
    sp.set_bool(lt::settings_pack::enable_outgoing_utp, false);
    sp.set_bool(lt::settings_pack::allow_multiple_connections_per_ip, true);
    sp.set_int(lt::settings_pack::in_enc_policy, lt::settings_pack::pe_disabled);
    sp.set_int(lt::settings_pack::out_enc_policy, lt::settings_pack::pe_disabled);
    sp.set_int(
        lt::settings_pack::alert_mask,
        static_cast<int>(static_cast<unsigned int>(
            lt::alert_category::error | lt::alert_category::status |
            lt::alert_category::piece_progress |
            lt::alert_category::block_progress | lt::alert_category::peer)));
    lt::session ses(sp);

    lt::add_torrent_params atp;
    atp.ti = ti;
    atp.save_path = dl_root.path().string();
    atp.flags &= ~lt::torrent_flags::auto_managed;
    lt::torrent_handle th = ses.add_torrent(atp);
    th.resume();

    lt::error_code ec;
    const auto lo_addr = lt::make_address("127.0.0.1", ec);
    ASSERT_FALSE(ec);
    th.connect_peer(lt::tcp::endpoint(lo_addr, corrupt_peer.port));

    diag::AlertRingBuffer alerts(64);
    verifier::Verifier ver(&alerts);
    ver.register_torrent(verifier::make_verify_spec_from_torrent_info(tid, *ti));
    verifier::LtVerifierAlertBridge ver_bridge(ver);
    piece_sched::PieceScheduler ps;
    // Pre-seed pending block for piece 0 block 0 so hash_failed_alert clears it
    ps.record_block_requested(tid, 0, 0, "wan0");

    bool saw_hash_failed = false;
    bool saw_peer_ban = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < deadline &&
           (!saw_hash_failed || !saw_peer_ban)) {
        std::vector<lt::alert*> popped;
        ses.pop_alerts(&popped);
        for (const lt::alert* al : popped) {
            if (lt::alert_cast<lt::hash_failed_alert>(al) != nullptr) {
                saw_hash_failed = true;
                EXPECT_TRUE(piece_sched::process_piece_alert(ps, al, tid));
                EXPECT_TRUE(ver_bridge.process_alert(al));
            } else if (lt::alert_cast<lt::peer_ban_alert>(al) != nullptr) {
                saw_peer_ban = true;
                EXPECT_TRUE(ver_bridge.process_alert(al));
            } else {
                (void)piece_sched::process_piece_alert(ps, al, tid);
                (void)ver_bridge.process_alert(al);
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    EXPECT_TRUE(saw_hash_failed);
    EXPECT_TRUE(saw_peer_ban);
    EXPECT_EQ(ps.wan_stat("wan0")->pending_blocks, 0u);
    EXPECT_GE(ver.torrent_status(tid)->hash_fail_count, 1u);
    EXPECT_TRUE(ver.is_ip_quarantined("127.0.0.1"));
}

TEST(M2LtAdapterTest, LtVerifierPeerPluginQuarantinesOnTwoStrikesWithoutPeerBanAlert) {
    const std::filesystem::path base_dir =
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "peer_plugin_quarantine";
    ScopedDir dl_root(base_dir / "dl");
    ScopedDir src_root(base_dir / "src");
    {
        const auto pdir = src_root.path() / "payload";
        std::filesystem::create_directories(pdir);
        std::ofstream os(pdir / "data.bin", std::ios::binary);
        // 2 pieces x 262144 (16 blocks per piece) = 524288 bytes; peers share piece 0 blocks
        std::vector<char> buf(524288, 'J');
        os.write(buf.data(), static_cast<std::streamsize>(buf.size()));
    }
    auto fs_entries = lt::list_files((src_root.path() / "payload").string());
    lt::create_torrent ct(std::move(fs_entries), 262144, lt::create_torrent::v1_only);
    lt::set_piece_hashes(ct, src_root.path().string());
    const std::vector<char> tbuf = ct.generate_buf();
    auto ti = lt::load_torrent_buffer(tbuf).ti;
    const std::string tid = verifier::info_hash_hex(ti->info_hashes());
    const auto ih_v1 = ti->info_hashes().v1;

    // Two corrupt peers (127.0.0.1 and secondary loopback) both advertise pieces 0 and 1 (0xC0)
    // with 16 blocks per piece so both participate in each failed piece without triggering
    // libtorrent's sole-downloader ban before our 2-strike LtVerifierPeerPlugin fires.
    const std::string peer_b_ip = select_secondary_loopback_ip();
    const std::string listen_if =
        (peer_b_ip.find(':') != std::string::npos) ? "127.0.0.1:0,[::1]:0"
                                                   : "127.0.0.1:0";
    CorruptPeerServer corrupt_peer_a;
    corrupt_peer_a.start(ih_v1, 0xC0u /* pieces 0..1 */, "127.0.0.1", 5,
                         "-JU0001-01234567890A");
    CorruptPeerServer corrupt_peer_b;
    corrupt_peer_b.start(ih_v1, 0xC0u /* pieces 0..1 */, peer_b_ip.c_str(), 5,
                         "-JU0001-01234567890B");

    lt::settings_pack sp;
    sp.set_str(lt::settings_pack::listen_interfaces, listen_if);
    sp.set_bool(lt::settings_pack::enable_dht, false);
    sp.set_bool(lt::settings_pack::enable_lsd, false);
    sp.set_bool(lt::settings_pack::enable_upnp, false);
    sp.set_bool(lt::settings_pack::enable_natpmp, false);
    sp.set_bool(lt::settings_pack::enable_incoming_utp, false);
    sp.set_bool(lt::settings_pack::enable_outgoing_utp, false);
    sp.set_bool(lt::settings_pack::allow_multiple_connections_per_ip, true);
    sp.set_bool(lt::settings_pack::use_parole_mode, false);
    sp.set_int(lt::settings_pack::max_out_request_queue, 1);
    sp.set_int(lt::settings_pack::whole_pieces_threshold, 0);
    sp.set_int(lt::settings_pack::in_enc_policy, lt::settings_pack::pe_disabled);
    sp.set_int(lt::settings_pack::out_enc_policy, lt::settings_pack::pe_disabled);
    sp.set_int(
        lt::settings_pack::alert_mask,
        static_cast<int>(static_cast<unsigned int>(
            lt::alert_category::error | lt::alert_category::status |
            lt::alert_category::connect | lt::alert_category::piece_progress |
            lt::alert_category::block_progress | lt::alert_category::peer)));
    lt::session ses(sp);

    std::vector<std::string> disconnected_ips;
    verifier::LtQuarantineEnforcer enforcer(
        ses, [&](std::string_view ip, std::string_view) {
            disconnected_ips.emplace_back(ip);
        });
    diag::AlertRingBuffer alerts(64);
    verifier::Verifier ver(&alerts, nullptr, &enforcer,
                           verifier::VerifierOptions{2, 64});
    ver.register_torrent(verifier::make_verify_spec_from_torrent_info(tid, *ti));
    verifier::LtVerifierAlertBridge ver_bridge(ver);

    struct TestTorrentPlugin final : lt::torrent_plugin {
        TestTorrentPlugin(verifier::Verifier& v, std::string id)
            : verifier(v), torrent_id(std::move(id)) {}
        std::shared_ptr<lt::peer_plugin> new_connection(
            lt::peer_connection_handle const& pc) override {
            return std::make_shared<verifier::LtVerifierPeerPlugin>(
                verifier, torrent_id, pc);
        }
        verifier::Verifier& verifier;
        std::string torrent_id;
    };

    struct TestSessionPlugin final : lt::plugin {
        explicit TestSessionPlugin(verifier::Verifier& v) : verifier(v) {}
        std::shared_ptr<lt::torrent_plugin> new_torrent(
            lt::torrent_handle const& th, lt::client_data_t) override {
            const std::string id =
                th.is_valid() ? verifier::info_hash_hex(th.info_hashes()) : std::string{};
            return std::make_shared<TestTorrentPlugin>(verifier, id);
        }
        verifier::Verifier& verifier;
    };

    ses.add_extension(std::make_shared<TestSessionPlugin>(ver));

    lt::add_torrent_params atp;
    atp.ti = ti;
    atp.save_path = dl_root.path().string();
    atp.flags &= ~lt::torrent_flags::auto_managed;
    lt::torrent_handle th = ses.add_torrent(atp);
    th.resume();

    lt::error_code ec;
    const auto addr_a = lt::make_address("127.0.0.1", ec);
    ASSERT_FALSE(ec);
    const auto addr_b = lt::make_address(peer_b_ip, ec);
    ASSERT_FALSE(ec);
    th.connect_peer(lt::tcp::endpoint(addr_a, corrupt_peer_a.port));
    th.connect_peer(lt::tcp::endpoint(addr_b, corrupt_peer_b.port));

    bool saw_peer_ban = false;
    bool saw_corrupt_disconnect = false;
    bool saw_quarantine_alert = false;
    std::string trace;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < deadline &&
           (!ver.is_ip_quarantined("127.0.0.1") ||
            !ver.is_ip_quarantined(peer_b_ip) ||
            !saw_corrupt_disconnect || !saw_quarantine_alert)) {
        std::vector<lt::alert*> popped;
        ses.pop_alerts(&popped);
        for (const lt::alert* al : popped) {
            trace += al->what();
            trace += ": ";
            trace += al->message();
            trace += "\n";
            if (lt::alert_cast<lt::peer_ban_alert>(al) != nullptr) {
                saw_peer_ban = true;
            } else {
                // Process hash_failed/piece_finished/etc. without feeding peer_ban_alert
                (void)ver_bridge.process_alert(al);
            }
            if (const auto* pda = lt::alert_cast<lt::peer_disconnected_alert>(al)) {
                if (pda->error == lt::errors::too_many_corrupt_pieces ||
                    pda->error == lt::errors::banned_by_ip_filter) {
                    saw_corrupt_disconnect = true;
                }
            }
        }
        for (const auto& entry : alerts.recent_alerts()) {
            if (entry.code == "peer_quarantined") {
                saw_quarantine_alert = true;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    const auto strikes = ver.peer_strikes();
    std::string strike_trace = trace + "strikes.size=" + std::to_string(strikes.size());
    for (const auto& st : strikes) {
        strike_trace += " [" + st.remote_ip + " strikes=" + std::to_string(st.strike_count) +
                        " bans=" + std::to_string(st.ban_count) +
                        " q=" + std::to_string(st.quarantined ? 1 : 0) + "]";
    }

    EXPECT_FALSE(saw_peer_ban) << strike_trace;
    EXPECT_TRUE(ver.is_ip_quarantined("127.0.0.1")) << strike_trace;
    EXPECT_TRUE(ver.is_ip_quarantined(peer_b_ip)) << strike_trace;
    EXPECT_TRUE(saw_corrupt_disconnect) << strike_trace;
    EXPECT_TRUE(saw_quarantine_alert) << strike_trace;
    ASSERT_GE(disconnected_ips.size(), 1u) << strike_trace;

    const std::size_t expected_ip_count = (peer_b_ip == "127.0.0.1") ? 1u : 2u;
    ASSERT_EQ(strikes.size(), expected_ip_count) << strike_trace;
    for (const auto& st : strikes) {
        EXPECT_GE(st.strike_count, 2u);
        EXPECT_EQ(st.ban_count, 0u);
        EXPECT_TRUE(st.quarantined);
    }

    const auto filter = enforcer.current_filter();
    EXPECT_EQ(filter.access(addr_a),
              static_cast<std::uint32_t>(lt::ip_filter::blocked));
    EXPECT_EQ(filter.access(addr_b),
              static_cast<std::uint32_t>(lt::ip_filter::blocked));
}

TEST(M2LtAdapterTest, LtVerifierPeerPluginDisconnectsWithTooManyCorruptPieces) {
    const std::filesystem::path base_dir =
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "peer_plugin_disconnect";
    ScopedDir dl_root(base_dir / "dl");
    ScopedDir src_root(base_dir / "src");
    {
        const auto pdir = src_root.path() / "payload";
        std::filesystem::create_directories(pdir);
        std::ofstream os(pdir / "data.bin", std::ios::binary);
        std::vector<char> buf(524288, 'J');
        os.write(buf.data(), static_cast<std::streamsize>(buf.size()));
    }
    auto fs_entries = lt::list_files((src_root.path() / "payload").string());
    lt::create_torrent ct(std::move(fs_entries), 262144, lt::create_torrent::v1_only);
    lt::set_piece_hashes(ct, src_root.path().string());
    const std::vector<char> tbuf = ct.generate_buf();
    auto ti = lt::load_torrent_buffer(tbuf).ti;
    const std::string tid = verifier::info_hash_hex(ti->info_hashes());
    const auto ih_v1 = ti->info_hashes().v1;

    const std::string peer_b_ip = select_secondary_loopback_ip();
    const std::string listen_if =
        (peer_b_ip.find(':') != std::string::npos) ? "127.0.0.1:0,[::1]:0"
                                                   : "127.0.0.1:0";
    CorruptPeerServer corrupt_peer_a;
    corrupt_peer_a.start(ih_v1, 0xC0u /* pieces 0..1 */, "127.0.0.1", 5,
                         "-JU0001-01234567890C");
    CorruptPeerServer corrupt_peer_b;
    corrupt_peer_b.start(ih_v1, 0xC0u /* pieces 0..1 */, peer_b_ip.c_str(), 5,
                         "-JU0001-01234567890D");

    lt::settings_pack sp;
    sp.set_str(lt::settings_pack::listen_interfaces, listen_if);
    sp.set_bool(lt::settings_pack::enable_dht, false);
    sp.set_bool(lt::settings_pack::enable_lsd, false);
    sp.set_bool(lt::settings_pack::enable_upnp, false);
    sp.set_bool(lt::settings_pack::enable_natpmp, false);
    sp.set_bool(lt::settings_pack::enable_incoming_utp, false);
    sp.set_bool(lt::settings_pack::enable_outgoing_utp, false);
    sp.set_bool(lt::settings_pack::allow_multiple_connections_per_ip, true);
    sp.set_bool(lt::settings_pack::use_parole_mode, false);
    sp.set_int(lt::settings_pack::max_out_request_queue, 1);
    sp.set_int(lt::settings_pack::whole_pieces_threshold, 0);
    sp.set_int(lt::settings_pack::in_enc_policy, lt::settings_pack::pe_disabled);
    sp.set_int(lt::settings_pack::out_enc_policy, lt::settings_pack::pe_disabled);
    sp.set_int(
        lt::settings_pack::alert_mask,
        static_cast<int>(static_cast<unsigned int>(
            lt::alert_category::error | lt::alert_category::status |
            lt::alert_category::connect | lt::alert_category::piece_progress |
            lt::alert_category::block_progress | lt::alert_category::peer)));
    lt::session ses(sp);

    diag::AlertRingBuffer alerts(64);
    verifier::Verifier ver(&alerts, nullptr, nullptr,
                           verifier::VerifierOptions{2, 64});
    ver.register_torrent(verifier::make_verify_spec_from_torrent_info(tid, *ti));
    verifier::LtVerifierAlertBridge ver_bridge(ver);

    struct TestTorrentPlugin final : lt::torrent_plugin {
        TestTorrentPlugin(verifier::Verifier& v, std::string id)
            : verifier(v), torrent_id(std::move(id)) {}
        std::shared_ptr<lt::peer_plugin> new_connection(
            lt::peer_connection_handle const& pc) override {
            return std::make_shared<verifier::LtVerifierPeerPlugin>(
                verifier, torrent_id, pc);
        }
        verifier::Verifier& verifier;
        std::string torrent_id;
    };

    struct TestSessionPlugin final : lt::plugin {
        explicit TestSessionPlugin(verifier::Verifier& v) : verifier(v) {}
        std::shared_ptr<lt::torrent_plugin> new_torrent(
            lt::torrent_handle const& th, lt::client_data_t) override {
            const std::string id =
                th.is_valid() ? verifier::info_hash_hex(th.info_hashes()) : std::string{};
            return std::make_shared<TestTorrentPlugin>(verifier, id);
        }
        verifier::Verifier& verifier;
    };

    ses.add_extension(std::make_shared<TestSessionPlugin>(ver));

    lt::add_torrent_params atp;
    atp.ti = ti;
    atp.save_path = dl_root.path().string();
    atp.flags &= ~lt::torrent_flags::auto_managed;
    lt::torrent_handle th = ses.add_torrent(atp);
    th.resume();

    lt::error_code ec;
    const auto addr_a = lt::make_address("127.0.0.1", ec);
    ASSERT_FALSE(ec);
    const auto addr_b = lt::make_address(peer_b_ip, ec);
    ASSERT_FALSE(ec);
    th.connect_peer(lt::tcp::endpoint(addr_a, corrupt_peer_a.port));
    th.connect_peer(lt::tcp::endpoint(addr_b, corrupt_peer_b.port));

    bool saw_peer_ban = false;
    bool saw_corrupt_disconnect = false;
    bool saw_quarantine_alert = false;
    std::string trace;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < deadline &&
           (!ver.is_ip_quarantined("127.0.0.1") ||
            !ver.is_ip_quarantined(peer_b_ip) ||
            !saw_corrupt_disconnect || !saw_quarantine_alert)) {
        std::vector<lt::alert*> popped;
        ses.pop_alerts(&popped);
        for (const lt::alert* al : popped) {
            trace += al->what();
            trace += ": ";
            trace += al->message();
            trace += "\n";
            if (lt::alert_cast<lt::peer_ban_alert>(al) != nullptr) {
                saw_peer_ban = true;
            } else {
                (void)ver_bridge.process_alert(al);
            }
            if (const auto* pda = lt::alert_cast<lt::peer_disconnected_alert>(al)) {
                if (pda->error == lt::errors::too_many_corrupt_pieces) {
                    saw_corrupt_disconnect = true;
                }
            }
        }
        for (const auto& entry : alerts.recent_alerts()) {
            if (entry.code == "peer_quarantined") {
                saw_quarantine_alert = true;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    EXPECT_FALSE(saw_peer_ban) << trace;
    EXPECT_TRUE(ver.is_ip_quarantined("127.0.0.1")) << trace;
    EXPECT_TRUE(ver.is_ip_quarantined(peer_b_ip)) << trace;
    EXPECT_TRUE(saw_corrupt_disconnect) << trace;
    EXPECT_TRUE(saw_quarantine_alert) << trace;
}

}  // namespace
