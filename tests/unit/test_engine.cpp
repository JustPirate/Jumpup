#include "jumpup/engine/engine.hpp"

#include "jumpup/bw_meter/bw_meter.hpp"
#include "jumpup/common/types.hpp"
#include "jumpup/config/config.hpp"
#include "jumpup/config/config_manager.hpp"
#include "jumpup/diag/alerts.hpp"
#include "jumpup/diag/diagnostics.hpp"
#include "jumpup/diag/logger.hpp"
#include "jumpup/health_mon/health_mon.hpp"
#include "jumpup/net_discover/net_discover.hpp"
#include "jumpup/peer_sched/peer_sched.hpp"
#include "jumpup/piece_sched/piece_sched.hpp"
#include "jumpup/platform/interfaces.hpp"
#include "jumpup/platform/types.hpp"
#include "jumpup/recovery_mgr/recovery_mgr.hpp"
#include "jumpup/stats/stats.hpp"
#include "jumpup/verifier/verifier.hpp"
#include "jumpup/verifier/verifier_lt.hpp"
#if defined(__linux__)
#include "jumpup/steer/steer_policy_bridge.hpp"
#endif

#include <boost/asio/steady_timer.hpp>
#include <gtest/gtest.h>
#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/address.hpp>
#include <libtorrent/alert_types.hpp>
#include <libtorrent/create_torrent.hpp>
#include <libtorrent/error_code.hpp>
#include <libtorrent/io_context.hpp>
#include <libtorrent/ip_filter.hpp>
#include <libtorrent/load_torrent.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/settings_pack.hpp>
#include <libtorrent/socket.hpp>
#include <libtorrent/torrent_handle.hpp>
#include <libtorrent/version.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

using namespace jumpup;
using namespace jumpup::engine;

class ScopedDir {
public:
    explicit ScopedDir(std::filesystem::path p) : path_(std::move(p)) {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
        std::filesystem::create_directories(path_, ec);
    }

    ~ScopedDir() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }

    ScopedDir(const ScopedDir&) = delete;
    ScopedDir& operator=(const ScopedDir&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const noexcept {
        return path_;
    }

private:
    std::filesystem::path path_;
};

std::string base64_encode(const std::vector<char>& input) {
    static constexpr char kAlphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((input.size() + 2u) / 3u) * 4u);
    std::size_t i = 0;
    while (i + 3u <= input.size()) {
        const uint32_t v =
            (static_cast<uint32_t>(static_cast<uint8_t>(input[i])) << 16) |
            (static_cast<uint32_t>(static_cast<uint8_t>(input[i + 1u])) << 8) |
            static_cast<uint32_t>(static_cast<uint8_t>(input[i + 2u]));
        out.push_back(kAlphabet[(v >> 18) & 0x3Fu]);
        out.push_back(kAlphabet[(v >> 12) & 0x3Fu]);
        out.push_back(kAlphabet[(v >> 6) & 0x3Fu]);
        out.push_back(kAlphabet[v & 0x3Fu]);
        i += 3u;
    }
    const std::size_t rem = input.size() - i;
    if (rem == 1u) {
        const uint32_t v =
            static_cast<uint32_t>(static_cast<uint8_t>(input[i])) << 16;
        out.push_back(kAlphabet[(v >> 18) & 0x3Fu]);
        out.push_back(kAlphabet[(v >> 12) & 0x3Fu]);
        out.push_back('=');
        out.push_back('=');
    } else if (rem == 2u) {
        const uint32_t v =
            (static_cast<uint32_t>(static_cast<uint8_t>(input[i])) << 16) |
            (static_cast<uint32_t>(static_cast<uint8_t>(input[i + 1u])) << 8);
        out.push_back(kAlphabet[(v >> 18) & 0x3Fu]);
        out.push_back(kAlphabet[(v >> 12) & 0x3Fu]);
        out.push_back(kAlphabet[(v >> 6) & 0x3Fu]);
        out.push_back('=');
    }
    return out;
}

struct GeneratedTorrent {
    decltype(lt::add_torrent_params::ti) ti{};
    std::vector<char> torrent_bytes{};
    std::string base64{};
    std::string magnet_uri{};
    std::string canonical_id{};
    uint64_t expected_bytes = 0;
    std::vector<char> payload{};
    std::filesystem::path relative_file_path{};
};

GeneratedTorrent build_test_torrent_payload(
    const std::filesystem::path& seed_root,
    const std::string& folder_name,
    const std::string& file_name,
    std::size_t payload_size,
    int piece_size,
    const std::string& announce_url = {},
    lt::create_flags_t flags = lt::create_torrent::v1_only,
    const std::vector<std::pair<std::string, int>>& dht_nodes = {}) {
    GeneratedTorrent out;
    out.relative_file_path = std::filesystem::path(folder_name) / file_name;
    const auto full_file = seed_root / out.relative_file_path;
    std::filesystem::create_directories(full_file.parent_path());

    out.payload.resize(payload_size);
    for (std::size_t i = 0; i < payload_size; ++i) {
        out.payload[i] = static_cast<char>('A' + (i % 26u));
    }
    {
        std::ofstream os(full_file, std::ios::binary);
        os.write(out.payload.data(),
                 static_cast<std::streamsize>(out.payload.size()));
    }

    auto fs_entries = lt::list_files((seed_root / folder_name).string());
    lt::create_torrent ct(std::move(fs_entries), piece_size, flags);
    if (!announce_url.empty()) {
        ct.add_tracker(announce_url, 0);
    }
    for (const auto& node : dht_nodes) {
        ct.add_node(node);
    }
    lt::set_piece_hashes(ct, seed_root.string());
    out.torrent_bytes = ct.generate_buf();
    out.base64 = base64_encode(out.torrent_bytes);
    const auto atp = lt::load_torrent_buffer(out.torrent_bytes);
    out.ti = atp.ti;
    out.canonical_id = verifier::info_hash_hex(out.ti->info_hashes());
    out.expected_bytes = static_cast<uint64_t>(out.ti->size_on_disk());
    out.magnet_uri = lt::make_magnet_uri(atp);
    return out;
}

struct SeederHandle {
    std::unique_ptr<lt::session> session{};
    lt::torrent_handle handle{};
    uint16_t port = 0;
};

SeederHandle start_loopback_seeder(const GeneratedTorrent& gt,
                                   const std::filesystem::path& seed_root,
                                   int upload_limit = -1) {
    lt::settings_pack sp;
    sp.set_str(lt::settings_pack::listen_interfaces, "127.0.0.1:0");
    sp.set_bool(lt::settings_pack::enable_dht, false);
    sp.set_bool(lt::settings_pack::enable_lsd, false);
    sp.set_bool(lt::settings_pack::enable_upnp, false);
    sp.set_bool(lt::settings_pack::enable_natpmp, false);
    sp.set_bool(lt::settings_pack::enable_incoming_utp, false);
    sp.set_bool(lt::settings_pack::enable_outgoing_utp, false);
    sp.set_bool(lt::settings_pack::allow_multiple_connections_per_ip, true);

    SeederHandle sh;
    sh.session = std::make_unique<lt::session>(sp);

    lt::add_torrent_params atp;
    atp.ti = gt.ti;
    atp.save_path = seed_root.string();
    atp.flags |= lt::torrent_flags::seed_mode;
    atp.flags &= ~lt::torrent_flags::auto_managed;
    sh.handle = sh.session->add_torrent(atp);
    if (upload_limit > 0) {
        sh.handle.set_upload_limit(upload_limit);
    }
    sh.handle.resume();
    const auto port_deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while ((sh.port = sh.session->listen_port()) == 0u &&
           std::chrono::steady_clock::now() < port_deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return sh;
}

platform::PlatformInterfaceInfo make_eth_iface(std::string name,
                                              uint32_t ifindex,
                                              std::string ipv4,
                                              std::string gw4 = "127.0.0.1") {
    platform::PlatformInterfaceInfo info{};
    info.name = std::move(name);
    info.native_id = info.name;
    info.ifindex = ifindex;
    info.type = platform::PlatformInterfaceType::Ethernet;
    info.admin_up = true;
    info.carrier_up = true;
    info.mtu = 1500;
    info.mac_addr = "02:00:00:00:00:01";
    if (!ipv4.empty()) {
        info.ipv4_addrs.push_back({std::move(ipv4), 24});
    }
    if (!gw4.empty()) {
        info.gateway_v4 = std::move(gw4);
    }
    return info;
}

struct SharedNetDiscoveryState {
    std::mutex mutex{};
    std::vector<platform::PlatformInterfaceInfo> interfaces{};
    platform::INetDiscovery::WatchCallback watch_cb{};

    void set_interfaces(std::vector<platform::PlatformInterfaceInfo> next) {
        std::lock_guard<std::mutex> lock(mutex);
        interfaces = std::move(next);
    }

    std::vector<platform::PlatformInterfaceInfo> get_interfaces() {
        std::lock_guard<std::mutex> lock(mutex);
        return interfaces;
    }

    void emit_resync() {
        platform::INetDiscovery::WatchCallback cb;
        std::vector<platform::PlatformInterfaceInfo> snap;
        {
            std::lock_guard<std::mutex> lock(mutex);
            cb = watch_cb;
            snap = interfaces;
        }
        if (cb) {
            platform::NetworkChangeEvent ev{};
            ev.kind = platform::NetworkEventKind::Resync;
            ev.snapshot = std::move(snap);
            cb(ev);
        }
    }
};

class FakeNetDiscoveryProxy final : public platform::INetDiscovery {
public:
    explicit FakeNetDiscoveryProxy(std::shared_ptr<SharedNetDiscoveryState> state)
        : state_(std::move(state)) {}

    common::Result<std::vector<platform::PlatformInterfaceInfo>>
    enumerate_interfaces() override {
        return common::Result<std::vector<platform::PlatformInterfaceInfo>>::ok(
            state_->get_interfaces());
    }

    common::Result<void> start_watch(WatchCallback on_change) override {
        std::lock_guard<std::mutex> lock(state_->mutex);
        state_->watch_cb = std::move(on_change);
        return common::Result<void>::ok();
    }

    void stop_watch() override {
        std::lock_guard<std::mutex> lock(state_->mutex);
        state_->watch_cb = nullptr;
    }

private:
    std::shared_ptr<SharedNetDiscoveryState> state_;
};

class FakeProbeTransport final : public platform::IProbeTransport {
public:
    common::Result<platform::ProbeSample> probe(
        const platform::ProbeTarget&,
        std::string_view iface_native_id,
        uint32_t,
        std::chrono::milliseconds,
        std::string_view) override {
        std::lock_guard<std::mutex> lock(mutex_);
        platform::ProbeSample sample{};
        sample.timestamp = std::chrono::steady_clock::now();
        if (const auto it = behaviors_.find(std::string(iface_native_id));
            it != behaviors_.end()) {
            sample.success = it->second.first;
            sample.rtt_ms = it->second.second;
        } else {
            sample.success = true;
            sample.rtt_ms = 10.0;
        }
        if (!sample.success) {
            sample.err_no = 110;
            sample.error_message = "simulated probe failure";
        }
        return common::Result<platform::ProbeSample>::ok(std::move(sample));
    }

    void set_behavior(std::string iface, bool success, double rtt_ms) {
        std::lock_guard<std::mutex> lock(mutex_);
        behaviors_[std::move(iface)] = {success, rtt_ms};
    }

private:
    std::mutex mutex_{};
    std::map<std::string, std::pair<bool, double>> behaviors_{};
};

class FakeBwCounters final : public platform::IBwCounters {
public:
    common::Result<platform::InterfaceCounters> read_counters(
        std::string_view iface_native_id) override {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& c : counters_) {
            if (c.native_id == iface_native_id) {
                return common::Result<platform::InterfaceCounters>::ok(c);
            }
        }
        return common::Result<platform::InterfaceCounters>::err(
            std::errc::no_such_device, "counter not found");
    }

    common::Result<std::vector<platform::InterfaceCounters>>
    read_all_counters() override {
        std::lock_guard<std::mutex> lock(mutex_);
        return common::Result<std::vector<platform::InterfaceCounters>>::ok(
            counters_);
    }

    void set_counters(std::vector<platform::InterfaceCounters> next) {
        std::lock_guard<std::mutex> lock(mutex_);
        counters_ = std::move(next);
    }

private:
    std::mutex mutex_{};
    std::vector<platform::InterfaceCounters> counters_{};
};

class MockRouteController final : public platform::IRouteController {
public:
    common::Result<platform::WanRouteStatus> apply_wan_route(
        const platform::WanRouteSpec& spec,
        std::vector<std::string>*) override {
        std::lock_guard<std::mutex> lock(mutex_);
        applied[spec.native_id] = spec;
        ++apply_calls;
        platform::WanRouteStatus st{};
        st.native_id = spec.native_id;
        st.ifindex = spec.ifindex;
        st.active = true;
        st.link_up = true;
        st.fwmark = spec.fwmark.value_or(0);
        st.table_id = spec.table_id.value_or(0);
        return common::Result<platform::WanRouteStatus>::ok(st);
    }

    common::Result<void> remove_wan_route(std::string_view iface_native_id,
                                          uint32_t) override {
        std::lock_guard<std::mutex> lock(mutex_);
        applied.erase(std::string(iface_native_id));
        removed.push_back(std::string(iface_native_id));
        return common::Result<void>::ok();
    }

    common::Result<void> teardown() override {
        std::lock_guard<std::mutex> lock(mutex_);
        applied.clear();
        return common::Result<void>::ok();
    }

    common::Result<std::vector<platform::WanRouteStatus>> status() override {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<platform::WanRouteStatus> out;
        for (const auto& [id, spec] : applied) {
            platform::WanRouteStatus st{};
            st.native_id = id;
            st.ifindex = spec.ifindex;
            st.active = true;
            st.link_up = true;
            st.fwmark = spec.fwmark.value_or(0);
            st.table_id = spec.table_id.value_or(0);
            out.push_back(std::move(st));
        }
        return common::Result<std::vector<platform::WanRouteStatus>>::ok(
            std::move(out));
    }

    bool has_applied(const std::string& id) {
        std::lock_guard<std::mutex> lock(mutex_);
        return applied.find(id) != applied.end();
    }

    std::mutex mutex_{};
    std::map<std::string, platform::WanRouteSpec> applied{};
    std::vector<std::string> removed{};
    int apply_calls = 0;
};

class MockAntiLeakController final : public platform::IAntiLeakController {
public:
    common::Result<platform::AntileakStatus> sync_antileak(
        const platform::AntileakPolicy& policy) override {
        std::lock_guard<std::mutex> lock(mutex_);
        last_policy = policy;
        ++sync_calls;
        platform::AntileakStatus st{};
        st.active = true;
        st.enforced = true;
        st.backend_name = "mock";
        st.policy = policy;
        return common::Result<platform::AntileakStatus>::ok(st);
    }

    common::Result<void> disable_interface(
        std::string_view iface_native_id) override {
        std::lock_guard<std::mutex> lock(mutex_);
        disabled.push_back(std::string(iface_native_id));
        return common::Result<void>::ok();
    }

    common::Result<void> teardown() override {
        std::lock_guard<std::mutex> lock(mutex_);
        last_policy = {};
        return common::Result<void>::ok();
    }

    common::Result<platform::AntileakStatus> status() override {
        std::lock_guard<std::mutex> lock(mutex_);
        platform::AntileakStatus st{};
        st.active = true;
        st.enforced = true;
        st.backend_name = "mock";
        st.policy = last_policy;
        return common::Result<platform::AntileakStatus>::ok(st);
    }

    bool allows_wan(const std::string& id) {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& b : last_policy.allowed_wans) {
            if (b.native_id == id || b.display_name == id) {
                return true;
            }
        }
        return false;
    }

    bool allows_extra(const std::string& id) {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& b : last_policy.extra_bindings) {
            if (b.native_id == id || b.display_name == id) {
                return true;
            }
        }
        return false;
    }

    bool denies_wan(const std::string& id) {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& d : last_policy.denied_native_ids) {
            if (d == id) {
                return true;
            }
        }
        return false;
    }

    std::mutex mutex_{};
    platform::AntileakPolicy last_policy{};
    std::vector<std::string> disabled{};
    int sync_calls = 0;
};

// Cross-platform Boost.Asio BEP 3 peer that responds to every REQUEST with
// corrupt PIECE bytes so libtorrent/Verifier detects hash failure and quarantines it.
class BoostCorruptPeerServer {
public:
    BoostCorruptPeerServer() : acceptor_(io_ctx_) {}

    ~BoostCorruptPeerServer() {
        stop();
    }

    BoostCorruptPeerServer(const BoostCorruptPeerServer&) = delete;
    BoostCorruptPeerServer& operator=(const BoostCorruptPeerServer&) = delete;

    void start(const lt::sha1_hash& info_hash,
               uint8_t bitfield_byte,
               std::string_view bind_ip = "127.0.0.1",
               std::string_view peer_id = "-JU0001-012345678902") {
        info_hash_ = info_hash;
        bitfield_byte_ = bitfield_byte;
        peer_id_ = std::string(peer_id);

        lt::error_code ec;
        const boost::asio::ip::tcp::endpoint ep(
            lt::make_address(std::string(bind_ip), ec), 0);
        ASSERT_FALSE(ec);
        acceptor_.open(ep.protocol(), ec);
        ASSERT_FALSE(ec);
        acceptor_.set_option(
            boost::asio::ip::tcp::acceptor::reuse_address(true), ec);
        ASSERT_FALSE(ec);
        acceptor_.bind(ep, ec);
        ASSERT_FALSE(ec);
        acceptor_.listen(8, ec);
        ASSERT_FALSE(ec);
        port_ = acceptor_.local_endpoint().port();

        do_accept();
        worker_ = std::thread([this]() { io_ctx_.run(); });
    }

    void stop() {
        if (stopped_.exchange(true)) {
            return;
        }
        boost::asio::post(io_ctx_, [this]() {
            boost::system::error_code ec;
            acceptor_.close(ec);
            for (const auto& wp : sessions_) {
                if (auto sp = wp.lock()) {
                    sp->close();
                }
            }
        });
        if (worker_.joinable()) {
            worker_.join();
        }
    }

    [[nodiscard]] uint16_t port() const noexcept { return port_; }

private:
    struct PeerSession : public std::enable_shared_from_this<PeerSession> {
        PeerSession(boost::asio::ip::tcp::socket sock,
                    lt::sha1_hash ih,
                    uint8_t bf,
                    std::string pid)
            : sock_(std::move(sock)),
              info_hash_(ih),
              bitfield_byte_(bf),
              peer_id_(std::move(pid)) {}

        void start() {
            auto self = shared_from_this();
            boost::asio::async_read(
                sock_, boost::asio::buffer(hs_prefix_),
                [self](const boost::system::error_code& ec, std::size_t) {
                    if (ec) {
                        self->close();
                        return;
                    }
                    // Reject non-BEP3 (e.g., MSE/PE encrypted handshake) immediately so
                    // libtorrent falls back to plaintext BEP 3 on retry.
                    if (self->hs_prefix_[0] != 19u ||
                        std::memcmp(self->hs_prefix_.data() + 1,
                                    "BitTorrent protocol", 19) != 0) {
                        self->close();
                        return;
                    }
                    boost::asio::async_read(
                        self->sock_, boost::asio::buffer(self->hs_rest_),
                        [self](const boost::system::error_code& ec2,
                               std::size_t) {
                            if (ec2) {
                                self->close();
                                return;
                            }
                            self->send_handshake_and_unchoke();
                        });
                });
        }

        void close() {
            boost::system::error_code ec;
            sock_.close(ec);
        }

        void send_handshake_and_unchoke() {
            out_buf_.assign(68u + 6u + 5u, 0u);
            out_buf_[0] = 19u;
            std::memcpy(out_buf_.data() + 1, "BitTorrent protocol", 19);
            std::memcpy(out_buf_.data() + 28, info_hash_.data(), 20);
            std::memcpy(out_buf_.data() + 48, peer_id_.data(),
                        std::min<std::size_t>(20u, peer_id_.size()));
            // BITFIELD (len=2, id=5, bitfield_byte_)
            out_buf_[68 + 3] = 2u;
            out_buf_[68 + 4] = 5u;
            out_buf_[68 + 5] = bitfield_byte_;
            // UNCHOKE (len=1, id=1)
            out_buf_[74 + 3] = 1u;
            out_buf_[74 + 4] = 1u;

            auto self = shared_from_this();
            boost::asio::async_write(
                sock_, boost::asio::buffer(out_buf_),
                [self](const boost::system::error_code& ec, std::size_t) {
                    if (ec) {
                        self->close();
                        return;
                    }
                    self->read_msg_len();
                });
        }

        void read_msg_len() {
            auto self = shared_from_this();
            boost::asio::async_read(
                sock_, boost::asio::buffer(len_buf_),
                [self](const boost::system::error_code& ec, std::size_t) {
                    if (ec) {
                        self->close();
                        return;
                    }
                    const uint32_t msg_len =
                        (static_cast<uint32_t>(self->len_buf_[0]) << 24) |
                        (static_cast<uint32_t>(self->len_buf_[1]) << 16) |
                        (static_cast<uint32_t>(self->len_buf_[2]) << 8) |
                        static_cast<uint32_t>(self->len_buf_[3]);
                    if (msg_len == 0u) {
                        self->read_msg_len();
                        return;
                    }
                    if (msg_len > 65536u) {
                        self->close();
                        return;
                    }
                    self->in_buf_.resize(msg_len);
                    boost::asio::async_read(
                        self->sock_, boost::asio::buffer(self->in_buf_),
                        [self](const boost::system::error_code& ec2,
                               std::size_t) {
                            if (ec2) {
                                self->close();
                                return;
                            }
                            self->handle_message();
                        });
                });
        }

        void handle_message() {
            if (in_buf_.size() == 13u && in_buf_[0] == 6u) {
                const uint32_t piece =
                    (static_cast<uint32_t>(in_buf_[1]) << 24) |
                    (static_cast<uint32_t>(in_buf_[2]) << 16) |
                    (static_cast<uint32_t>(in_buf_[3]) << 8) |
                    static_cast<uint32_t>(in_buf_[4]);
                const uint32_t begin =
                    (static_cast<uint32_t>(in_buf_[5]) << 24) |
                    (static_cast<uint32_t>(in_buf_[6]) << 16) |
                    (static_cast<uint32_t>(in_buf_[7]) << 8) |
                    static_cast<uint32_t>(in_buf_[8]);
                const uint32_t req_len =
                    (static_cast<uint32_t>(in_buf_[9]) << 24) |
                    (static_cast<uint32_t>(in_buf_[10]) << 16) |
                    (static_cast<uint32_t>(in_buf_[11]) << 8) |
                    static_cast<uint32_t>(in_buf_[12]);

                const uint32_t out_len = 9u + req_len;
                piece_buf_.assign(4u + out_len, static_cast<uint8_t>('X'));
                piece_buf_[0] = static_cast<uint8_t>((out_len >> 24) & 0xFFu);
                piece_buf_[1] = static_cast<uint8_t>((out_len >> 16) & 0xFFu);
                piece_buf_[2] = static_cast<uint8_t>((out_len >> 8) & 0xFFu);
                piece_buf_[3] = static_cast<uint8_t>(out_len & 0xFFu);
                piece_buf_[4] = 7u;
                piece_buf_[5] = static_cast<uint8_t>((piece >> 24) & 0xFFu);
                piece_buf_[6] = static_cast<uint8_t>((piece >> 16) & 0xFFu);
                piece_buf_[7] = static_cast<uint8_t>((piece >> 8) & 0xFFu);
                piece_buf_[8] = static_cast<uint8_t>(piece & 0xFFu);
                piece_buf_[9] = static_cast<uint8_t>((begin >> 24) & 0xFFu);
                piece_buf_[10] = static_cast<uint8_t>((begin >> 16) & 0xFFu);
                piece_buf_[11] = static_cast<uint8_t>((begin >> 8) & 0xFFu);
                piece_buf_[12] = static_cast<uint8_t>(begin & 0xFFu);

                auto self = shared_from_this();
                boost::asio::async_write(
                    sock_, boost::asio::buffer(piece_buf_),
                    [self](const boost::system::error_code& ec, std::size_t) {
                        if (ec) {
                            self->close();
                            return;
                        }
                        self->read_msg_len();
                    });
                return;
            }
            read_msg_len();
        }

        boost::asio::ip::tcp::socket sock_;
        lt::sha1_hash info_hash_;
        uint8_t bitfield_byte_;
        std::string peer_id_;
        std::array<uint8_t, 20> hs_prefix_{};
        std::array<uint8_t, 48> hs_rest_{};
        std::array<uint8_t, 4> len_buf_{};
        std::vector<uint8_t> in_buf_{};
        std::vector<uint8_t> out_buf_{};
        std::vector<uint8_t> piece_buf_{};
    };

    void do_accept() {
        acceptor_.async_accept(
            [this](const boost::system::error_code& ec,
                   boost::asio::ip::tcp::socket sock) {
                if (ec || stopped_.load()) {
                    return;
                }
                auto sess = std::make_shared<PeerSession>(
                    std::move(sock), info_hash_, bitfield_byte_, peer_id_);
                sessions_.push_back(sess);
                sess->start();
                do_accept();
            });
    }

    lt::io_context io_ctx_{};
    boost::asio::ip::tcp::acceptor acceptor_;
    lt::sha1_hash info_hash_{};
    uint8_t bitfield_byte_ = 0;
    std::string peer_id_{};
    uint16_t port_ = 0;
    std::atomic<bool> stopped_{false};
    std::vector<std::weak_ptr<PeerSession>> sessions_{};
    std::thread worker_{};
};

template <typename Pred>
bool wait_until(Pred&& pred,
                std::chrono::milliseconds timeout = std::chrono::seconds(8),
                std::chrono::milliseconds step = std::chrono::milliseconds(10)) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (pred()) {
            return true;
        }
        std::this_thread::sleep_for(step);
    }
    return pred();
}

config::JumpUpConfig make_test_config(const std::filesystem::path& save_dir,
                                      uint16_t listen_port = 0) {
    config::JumpUpConfig cfg;
    cfg.general.save_dir = save_dir.string();
    cfg.general.listen_port = listen_port;
    cfg.general.enable_dht = false;
    cfg.general.enable_tcp = true;
    cfg.general.enable_utp = false;
    cfg.health.probe_targets = {"127.0.0.1:80"};
    cfg.health.probe_interval_ms = 60000;
    cfg.health.probe_timeout_ms = 500;
    cfg.health.down_failures = 1;
    cfg.health.recovery_successes = 1;
    return cfg;
}

// -----------------------------------------------------------------------------
// 1. LifecycleStartStopIsIdempotentAndReportsVersion
// -----------------------------------------------------------------------------
TEST(EngineTest, LifecycleStartStopIsIdempotentAndReportsVersion) {
    const ScopedDir dir(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "lifecycle");
    auto cfg_mgr = std::make_shared<config::ConfigManager>(
        make_test_config(dir.path(), 0));

    EngineOptions opts;
    opts.listen_interfaces_override = "127.0.0.1:0";
    opts.outgoing_interfaces_override = "127.0.0.1";
    opts.disable_disk_io = true;

    EngineDependencies deps;
    deps.config_mgr = cfg_mgr;

    TorrentEngine engine(deps, opts);
    EXPECT_FALSE(engine.is_running());
    EXPECT_EQ(engine.libtorrent_version(), lt::version());

    ASSERT_TRUE(engine.start().has_value());
    EXPECT_TRUE(engine.is_running());
    // Double start is idempotent
    ASSERT_TRUE(engine.start().has_value());
    EXPECT_TRUE(engine.is_running());

    EXPECT_TRUE(engine.is_listening());
    EXPECT_GT(engine.listen_port(), 0u);
    EXPECT_EQ(engine.libtorrent_version(), lt::version());

    engine.stop();
    EXPECT_FALSE(engine.is_running());
    // Double stop is idempotent
    engine.stop();
    EXPECT_FALSE(engine.is_running());
}

// -----------------------------------------------------------------------------
// 2. AddTorrentBase64DownloadsAndVerifiesRealPayload
// -----------------------------------------------------------------------------
TEST(EngineTest, AddTorrentBase64DownloadsAndVerifiesRealPayload) {
    const ScopedDir root(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "add_base64");
    const auto seed_dir = root.path() / "seed";
    const auto dl_dir = root.path() / "dl";
    std::filesystem::create_directories(seed_dir);
    std::filesystem::create_directories(dl_dir);

    const auto gt = build_test_torrent_payload(
        seed_dir, "payload", "sample.bin", 65536u, 16384);
    auto seeder = start_loopback_seeder(gt, seed_dir);
    ASSERT_GT(seeder.port, 0u);

    auto cfg_mgr = std::make_shared<config::ConfigManager>(
        make_test_config(dl_dir, 0));
    diag::AlertRingBuffer alerts(64);
    auto net_state = std::make_shared<SharedNetDiscoveryState>();
    net_state->set_interfaces({make_eth_iface("wan0", 2, "127.0.0.1")});

    net_discover::NetDiscoveryOptions nd_opts;
    nd_opts.poll_interval_ms = 0;
    nd_opts.detect_host_manager = false;
    net_discover::NetDiscover net_discover(
        std::make_unique<FakeNetDiscoveryProxy>(net_state), cfg_mgr, nullptr,
        &alerts, nullptr, nd_opts);
    ASSERT_TRUE(net_discover.start().has_value());

    auto probe_tx = std::make_shared<FakeProbeTransport>();
    probe_tx->set_behavior("wan0", true, 5.0);
    health_mon::HealthMonitorOptions hm_opts;
    hm_opts.run_initial_probe_on_start = false;
    hm_opts.warmup_duration_override_ms = 0;
    health_mon::HealthMonitor health_mon(
        probe_tx, cfg_mgr, nullptr, &alerts, hm_opts,
        std::make_shared<FakeNetDiscoveryProxy>(net_state));
    ASSERT_TRUE(health_mon.start().has_value());
    ASSERT_TRUE(health_mon.probe_once().has_value());

    auto counters = std::make_shared<FakeBwCounters>();
    bw_meter::BwMeterOptions bw_opts;
    bw_opts.sample_interval_ms = 50;
    bw_meter::BwMeter bw_meter(counters, cfg_mgr, nullptr, &alerts, bw_opts);
    ASSERT_TRUE(bw_meter.start().has_value());

    verifier::Verifier verifier(&alerts);
    EngineDependencies deps;
    deps.config_mgr = cfg_mgr;
    deps.net_discover = &net_discover;
    deps.health_mon = &health_mon;
    deps.bw_meter = &bw_meter;
    deps.verifier = &verifier;
    deps.alerts = &alerts;

    EngineOptions opts;
    opts.alert_poll_interval = std::chrono::milliseconds(15);
    opts.stats_poll_interval = std::chrono::milliseconds(50);
    opts.listen_interfaces_override = "127.0.0.1:0";
    opts.outgoing_interfaces_override = "127.0.0.1";

    TorrentEngine engine(deps, opts);
    ASSERT_TRUE(engine.start().has_value());

    const auto add_res = engine.add_torrent_base64(gt.base64);
    ASSERT_TRUE(add_res.has_value()) << add_res.error().message;
    EXPECT_EQ(add_res.value().id, gt.canonical_id);
    EXPECT_EQ(add_res.value().infohash, gt.canonical_id);
    EXPECT_FALSE(add_res.value().already_existed);
    EXPECT_TRUE(engine.has_torrent(gt.canonical_id));
    EXPECT_EQ(engine.torrent_count(), 1u);

    // Duplicate add returns already_existed = true
    const auto dup_res = engine.add_torrent_base64(gt.base64);
    ASSERT_TRUE(dup_res.has_value());
    EXPECT_TRUE(dup_res.value().already_existed);
    EXPECT_EQ(engine.torrent_count(), 1u);

    ASSERT_TRUE(
        engine.connect_peer(gt.canonical_id, "127.0.0.1", seeder.port).has_value());

    const auto downloaded_file = dl_dir / gt.relative_file_path;
    ASSERT_TRUE(wait_until([&]() {
        const auto st = verifier.torrent_status(gt.canonical_id);
        const auto bw = bw_meter.interface_snapshot("wan0");
        std::error_code fec;
        return st.has_value() && st->verified_bytes == gt.expected_bytes &&
               bw.has_value() && bw->torrent_rx_bytes > 0u &&
               std::filesystem::exists(downloaded_file, fec) &&
               std::filesystem::file_size(downloaded_file, fec) ==
                   gt.expected_bytes;
    }));

    ASSERT_TRUE(std::filesystem::exists(downloaded_file));
    std::ifstream is(downloaded_file, std::ios::binary);
    std::vector<char> actual_bytes(gt.payload.size());
    is.read(actual_bytes.data(),
            static_cast<std::streamsize>(actual_bytes.size()));
    EXPECT_EQ(actual_bytes, gt.payload);

    engine.stop();
    bw_meter.stop();
    health_mon.stop();
    net_discover.stop();
}

// -----------------------------------------------------------------------------
// 3. AddMagnetUriFetchesMetadataAndDownloads
// -----------------------------------------------------------------------------
TEST(EngineTest, AddMagnetUriFetchesMetadataAndDownloads) {
    const ScopedDir root(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "add_magnet");
    const auto seed_dir = root.path() / "seed";
    const auto dl_dir = root.path() / "dl";
    std::filesystem::create_directories(seed_dir);
    std::filesystem::create_directories(dl_dir);

    const auto gt = build_test_torrent_payload(
        seed_dir, "mag_payload", "data.bin", 32768u, 16384);
    auto seeder = start_loopback_seeder(gt, seed_dir);
    ASSERT_GT(seeder.port, 0u);

    auto cfg_mgr = std::make_shared<config::ConfigManager>(
        make_test_config(dl_dir, 0));
    diag::AlertRingBuffer alerts(64);
    verifier::Verifier verifier(&alerts);

    EngineDependencies deps;
    deps.config_mgr = cfg_mgr;
    deps.verifier = &verifier;
    deps.alerts = &alerts;

    EngineOptions opts;
    opts.alert_poll_interval = std::chrono::milliseconds(15);
    opts.listen_interfaces_override = "127.0.0.1:0";
    opts.outgoing_interfaces_override = "127.0.0.1";

    TorrentEngine engine(deps, opts);
    ASSERT_TRUE(engine.start().has_value());

    const auto add_res = engine.add_magnet(gt.magnet_uri);
    ASSERT_TRUE(add_res.has_value()) << add_res.error().message;
    EXPECT_EQ(add_res.value().id, gt.canonical_id);
    EXPECT_FALSE(add_res.value().already_existed);
    EXPECT_TRUE(verifier.torrent_status(gt.canonical_id).has_value());

    ASSERT_TRUE(
        engine.connect_peer(gt.canonical_id, "127.0.0.1", seeder.port).has_value());

    ASSERT_TRUE(wait_until([&]() {
        const auto st = verifier.torrent_status(gt.canonical_id);
        return st.has_value() && st->verified_bytes == gt.expected_bytes &&
               st->total_payload_bytes == gt.expected_bytes;
    }));

    const auto snaps = engine.torrents_snapshot();
    ASSERT_EQ(snaps.size(), 1u);
    EXPECT_EQ(snaps[0].name, "mag_payload");
    EXPECT_EQ(snaps[0].verified_bytes, gt.expected_bytes);

    engine.stop();
}

// -----------------------------------------------------------------------------
// 4. PauseResumeRemoveAndErrorCases
// -----------------------------------------------------------------------------
TEST(EngineTest, PauseResumeRemoveAndErrorCases) {
    const ScopedDir root(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "pause_remove");
    const auto seed_dir = root.path() / "seed";
    const auto dl_dir = root.path() / "dl";
    std::filesystem::create_directories(seed_dir);
    std::filesystem::create_directories(dl_dir);

    const auto gt1 = build_test_torrent_payload(
        seed_dir, "tor1", "file1.bin", 16384u, 16384);
    const auto gt2 = build_test_torrent_payload(
        seed_dir, "tor2", "file2.bin", 16384u, 16384);
    auto seeder1 = start_loopback_seeder(gt1, seed_dir);
    auto seeder2 = start_loopback_seeder(gt2, seed_dir);

    auto cfg_mgr = std::make_shared<config::ConfigManager>(
        make_test_config(dl_dir, 0));
    verifier::Verifier verifier;

    EngineDependencies deps;
    deps.config_mgr = cfg_mgr;
    deps.verifier = &verifier;

    EngineOptions opts;
    opts.alert_poll_interval = std::chrono::milliseconds(15);
    opts.listen_interfaces_override = "127.0.0.1:0";
    opts.outgoing_interfaces_override = "127.0.0.1";

    TorrentEngine engine(deps, opts);
    ASSERT_TRUE(engine.start().has_value());

    // Error cases
    EXPECT_FALSE(engine.add_torrent_base64("not!valid@base64===").has_value());
    EXPECT_FALSE(engine.add_torrent_base64("abc").has_value());
    EXPECT_FALSE(engine.add_torrent_base64("AAAA").has_value());
    EXPECT_FALSE(engine.add_magnet("not-a-magnet-uri").has_value());
    EXPECT_FALSE(engine.pause_torrent("missing_id").has_value());
    EXPECT_FALSE(engine.resume_torrent("missing_id").has_value());
    EXPECT_FALSE(engine.remove_torrent("missing_id", false).has_value());
    EXPECT_FALSE(
        engine.connect_peer("missing_id", "127.0.0.1", 6881).has_value());

    // Download both torrents so files exist on disk before remove tests
    ASSERT_TRUE(engine.add_torrent_base64(gt1.base64).has_value());
    ASSERT_TRUE(engine.add_torrent_base64(gt2.base64).has_value());
    ASSERT_TRUE(
        engine.connect_peer(gt1.canonical_id, "127.0.0.1", seeder1.port).has_value());
    ASSERT_TRUE(
        engine.connect_peer(gt2.canonical_id, "127.0.0.1", seeder2.port).has_value());

    const auto file1 = dl_dir / gt1.relative_file_path;
    const auto file2 = dl_dir / gt2.relative_file_path;
    ASSERT_TRUE(wait_until([&]() {
        const auto s1 = verifier.torrent_status(gt1.canonical_id);
        const auto s2 = verifier.torrent_status(gt2.canonical_id);
        std::error_code fec;
        return s1.has_value() && s1->verified_bytes == gt1.expected_bytes &&
               s2.has_value() && s2->verified_bytes == gt2.expected_bytes &&
               std::filesystem::exists(file1, fec) &&
               std::filesystem::exists(file2, fec);
    }));

    ASSERT_TRUE(std::filesystem::exists(file1));
    ASSERT_TRUE(std::filesystem::exists(file2));

    // User-pause t1 while leaving t2 active
    ASSERT_TRUE(engine.pause_torrent(gt1.canonical_id).has_value());

    auto find_snap = [&](const std::string& id)
        -> std::optional<stats::TorrentTelemetrySnapshot> {
        for (const auto& s : engine.torrents_snapshot()) {
            if (s.id == id) {
                return s;
            }
        }
        return std::nullopt;
    };

    ASSERT_TRUE(wait_until([&]() {
        const auto s1 = find_snap(gt1.canonical_id);
        const auto s2 = find_snap(gt2.canonical_id);
        return s1.has_value() && s1->paused && s2.has_value() && !s2->paused;
    }));

    // Duplicate add while user_paused MUST NOT reset user_paused
    const auto dup = engine.add_torrent_base64(gt1.base64);
    ASSERT_TRUE(dup.has_value());
    EXPECT_TRUE(dup.value().already_existed);
    EXPECT_TRUE(find_snap(gt1.canonical_id)->paused);

    // All-WANs-down pause / recovery preserves user_paused on t1
    engine.set_all_wans_down_pause(true);
    EXPECT_TRUE(engine.all_wans_down_paused());
    ASSERT_TRUE(wait_until([&]() {
        const auto s1 = find_snap(gt1.canonical_id);
        const auto s2 = find_snap(gt2.canonical_id);
        return s1.has_value() && s1->paused && s2.has_value() && s2->paused;
    }));

    engine.set_all_wans_down_pause(false);
    EXPECT_FALSE(engine.all_wans_down_paused());
    ASSERT_TRUE(wait_until([&]() {
        const auto s1 = find_snap(gt1.canonical_id);
        const auto s2 = find_snap(gt2.canonical_id);
        return s1.has_value() && s1->paused && s2.has_value() && !s2->paused;
    }));

    // remove_torrent(id, false) keeps file; remove_torrent(id, true) deletes file
    ASSERT_TRUE(engine.remove_torrent(gt1.canonical_id, false).has_value());
    EXPECT_FALSE(engine.has_torrent(gt1.canonical_id));
    EXPECT_TRUE(std::filesystem::exists(file1));

    ASSERT_TRUE(engine.remove_torrent(gt2.canonical_id, true).has_value());
    EXPECT_FALSE(engine.has_torrent(gt2.canonical_id));
    EXPECT_TRUE(wait_until([&]() { return !std::filesystem::exists(file2); }));
    EXPECT_EQ(engine.torrent_count(), 0u);

    engine.stop();
}

// -----------------------------------------------------------------------------
// 5. QuarantineEnforcerDisconnectsAndBlocksCorruptPeer
// -----------------------------------------------------------------------------
TEST(EngineTest, QuarantineEnforcerDisconnectsAndBlocksCorruptPeer) {
    const ScopedDir root(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "quarantine");
    const auto src_dir = root.path() / "src";
    const auto dl_dir = root.path() / "dl";
    std::filesystem::create_directories(src_dir);
    std::filesystem::create_directories(dl_dir);

    const auto gt = build_test_torrent_payload(
        src_dir, "corrupt_payload", "data.bin", 65536u, 16384);

    BoostCorruptPeerServer corrupt_peer;
    corrupt_peer.start(gt.ti->info_hashes().v1, 0xF0u /* pieces 0..3 */);

    auto cfg_mgr = std::make_shared<config::ConfigManager>(
        make_test_config(dl_dir, 0));
    diag::AlertRingBuffer alerts(64);
    DelegatingQuarantineEnforcer quarantine_proxy;
    verifier::Verifier verifier(
        &alerts, nullptr, &quarantine_proxy, verifier::VerifierOptions{2, 64});

    EngineDependencies deps;
    deps.config_mgr = cfg_mgr;
    deps.verifier = &verifier;
    deps.quarantine_proxy = &quarantine_proxy;
    deps.alerts = &alerts;

    EngineOptions opts;
    opts.alert_poll_interval = std::chrono::milliseconds(15);
    opts.listen_interfaces_override = "127.0.0.1:0";
    opts.outgoing_interfaces_override = "127.0.0.1";

    TorrentEngine engine(deps, opts);
    ASSERT_TRUE(engine.start().has_value());
    ASSERT_NE(engine.quarantine_enforcer(), nullptr);
    EXPECT_EQ(quarantine_proxy.target(), engine.quarantine_enforcer());

    ASSERT_TRUE(engine.add_torrent_base64(gt.base64).has_value());
    ASSERT_TRUE(
        engine.connect_peer(gt.canonical_id, "127.0.0.1", corrupt_peer.port())
            .has_value());

    ASSERT_TRUE(wait_until([&]() {
        if (!verifier.is_ip_quarantined("127.0.0.1")) {
            return false;
        }
        const auto st = verifier.torrent_status(gt.canonical_id);
        if (!st.has_value() || st->hash_fail_count < 1u) {
            return false;
        }
        lt::error_code ec;
        const auto addr = lt::make_address("127.0.0.1", ec);
        if (ec) {
            return false;
        }
        const auto* enf = engine.quarantine_enforcer();
        if (enf == nullptr ||
            enf->current_filter().access(addr) !=
                static_cast<std::uint32_t>(lt::ip_filter::blocked)) {
            return false;
        }
        return engine.active_peer_sockets().empty();
    }));

    const auto status = verifier.torrent_status(gt.canonical_id);
    ASSERT_TRUE(status.has_value());
    EXPECT_GE(status->hash_fail_count, 1u);

    engine.stop();
    EXPECT_EQ(quarantine_proxy.target(), nullptr);
}

// -----------------------------------------------------------------------------
// 6. RecoveryManagerEngineControlIntegration
// -----------------------------------------------------------------------------
TEST(EngineTest, RecoveryManagerEngineControlIntegration) {
    const ScopedDir root(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "recovery_ctrl");
    const auto seed_dir = root.path() / "seed";
    const auto dl_dir = root.path() / "dl";
    std::filesystem::create_directories(seed_dir);
    std::filesystem::create_directories(dl_dir);

    const auto gt1 = build_test_torrent_payload(
        seed_dir, "rec1", "a.bin", 16384u, 16384);
    const auto gt2 = build_test_torrent_payload(
        seed_dir, "rec2", "b.bin", 16384u, 16384);

    auto cfg_mgr = std::make_shared<config::ConfigManager>(
        make_test_config(dl_dir, 0));
    diag::AlertRingBuffer alerts(64);

    auto net_state = std::make_shared<SharedNetDiscoveryState>();
    net_state->set_interfaces({
        make_eth_iface("wan0", 2, "127.0.0.1"),
        make_eth_iface("wan1", 3, "127.0.0.2"),
    });

    net_discover::NetDiscoveryOptions nd_opts;
    nd_opts.poll_interval_ms = 0;
    nd_opts.detect_host_manager = false;
    net_discover::NetDiscover net_discover(
        std::make_unique<FakeNetDiscoveryProxy>(net_state), cfg_mgr, nullptr,
        &alerts, nullptr, nd_opts);
    ASSERT_TRUE(net_discover.start().has_value());

    auto probe_tx = std::make_shared<FakeProbeTransport>();
    probe_tx->set_behavior("wan0", true, 5.0);
    probe_tx->set_behavior("wan1", true, 10.0);
    health_mon::HealthMonitorOptions hm_opts;
    hm_opts.run_initial_probe_on_start = false;
    hm_opts.warmup_duration_override_ms = 500;
    health_mon::HealthMonitor health_mon(
        probe_tx, cfg_mgr, nullptr, &alerts, hm_opts,
        std::make_shared<FakeNetDiscoveryProxy>(net_state));
    ASSERT_TRUE(health_mon.start().has_value());
    ASSERT_TRUE(health_mon.probe_once().has_value());

    MockRouteController route_ctrl;
    MockAntiLeakController antileak_ctrl;
    verifier::Verifier verifier(&alerts);

    EngineDependencies deps;
    deps.config_mgr = cfg_mgr;
    deps.net_discover = &net_discover;
    deps.health_mon = &health_mon;
    deps.verifier = &verifier;
    deps.route_ctrl = &route_ctrl;
    deps.antileak_ctrl = &antileak_ctrl;
    deps.alerts = &alerts;

    EngineOptions opts;
    opts.alert_poll_interval = std::chrono::milliseconds(15);
    opts.listen_interfaces_override = "127.0.0.1:0";
    opts.outgoing_interfaces_override = "127.0.0.1";

    TorrentEngine engine(deps, opts);
    recovery_mgr::RecoveryManager recovery_mgr(
        &engine, cfg_mgr, &health_mon, &net_discover, nullptr, &alerts);
    recovery_mgr.start();
    ASSERT_TRUE(engine.start().has_value());

    EXPECT_TRUE(route_ctrl.has_applied("wan0"));
    EXPECT_TRUE(route_ctrl.has_applied("wan1"));
    EXPECT_TRUE(antileak_ctrl.allows_wan("wan0"));
    EXPECT_TRUE(antileak_ctrl.allows_wan("wan1"));

    ASSERT_TRUE(engine.add_torrent_base64(gt1.base64).has_value());
    ASSERT_TRUE(engine.add_torrent_base64(gt2.base64).has_value());
    ASSERT_TRUE(engine.pause_torrent(gt1.canonical_id).has_value());

    auto is_paused = [&](const std::string& id) {
        for (const auto& s : engine.torrents_snapshot()) {
            if (s.id == id) {
                return s.paused;
            }
        }
        return false;
    };

    ASSERT_TRUE(wait_until([&]() {
        return is_paused(gt1.canonical_id) && !is_paused(gt2.canonical_id);
    }));

    // Bring wan0 DOWN -> wan1 remains active, policy synced, not paused;
    // wan0 keeps PBR route & extra_binding for health probe routing while excluded from allowed_wans
    probe_tx->set_behavior("wan0", false, 0.0);
    ASSERT_TRUE(health_mon.probe_once().has_value());

    EXPECT_TRUE(route_ctrl.has_applied("wan0"));
    EXPECT_TRUE(route_ctrl.has_applied("wan1"));
    EXPECT_FALSE(antileak_ctrl.allows_wan("wan0"));
    EXPECT_FALSE(antileak_ctrl.denies_wan("wan0"));
#if defined(__linux__)
    EXPECT_TRUE(antileak_ctrl.allows_extra("wan0"));
#endif
    EXPECT_TRUE(antileak_ctrl.allows_wan("wan1"));
    EXPECT_FALSE(engine.all_wans_down_paused());
    EXPECT_FALSE(is_paused(gt2.canonical_id));

    // Bring wan1 DOWN -> 0 active WANs -> all_wans_down_paused(true)
    probe_tx->set_behavior("wan1", false, 0.0);
    ASSERT_TRUE(health_mon.probe_once().has_value());

    EXPECT_TRUE(engine.all_wans_down_paused());
    EXPECT_TRUE(route_ctrl.has_applied("wan1"));
    EXPECT_FALSE(antileak_ctrl.allows_wan("wan1"));
    EXPECT_FALSE(antileak_ctrl.denies_wan("wan1"));
#if defined(__linux__)
    EXPECT_TRUE(antileak_ctrl.allows_extra("wan1"));
#endif
    ASSERT_TRUE(wait_until([&]() {
        return is_paused(gt1.canonical_id) && is_paused(gt2.canonical_id);
    }));

    // Recover wan0 -> all_wans_down_paused(false), t2 resumes, user-paused t1 stays paused
    probe_tx->set_behavior("wan0", true, 5.0);
    ASSERT_TRUE(health_mon.probe_once().has_value());

    EXPECT_FALSE(engine.all_wans_down_paused());
    EXPECT_TRUE(route_ctrl.has_applied("wan0"));
    EXPECT_TRUE(antileak_ctrl.allows_wan("wan0"));
    ASSERT_TRUE(wait_until([&]() {
        return is_paused(gt1.canonical_id) && !is_paused(gt2.canonical_id);
    }));

    // Disabling wan1 removes its PBR route and adds it to denied_native_ids
    {
        config::InterfacePolicyPatch p1;
        p1.enabled = false;
        ASSERT_TRUE(cfg_mgr->update_interface_policy("wan1", p1).has_value());
    }
    ASSERT_TRUE(net_discover.refresh().has_value());
    engine.sync_wan_network_policy();
    EXPECT_FALSE(route_ctrl.has_applied("wan1"));
    EXPECT_FALSE(antileak_ctrl.allows_wan("wan1"));
    EXPECT_FALSE(antileak_ctrl.allows_extra("wan1"));
    EXPECT_TRUE(antileak_ctrl.denies_wan("wan1"));

    // Dropping carrier on wan0 removes its PBR route and adds it to denied_native_ids
    {
        auto ifaces = net_state->get_interfaces();
        for (auto& iface : ifaces) {
            if (iface.name == "wan0") {
                iface.carrier_up = false;
            }
        }
        net_state->set_interfaces(std::move(ifaces));
    }
    ASSERT_TRUE(net_discover.refresh().has_value());
    ASSERT_TRUE(health_mon.probe_once().has_value());
    engine.sync_wan_network_policy();
    EXPECT_FALSE(route_ctrl.has_applied("wan0"));
    EXPECT_FALSE(antileak_ctrl.allows_wan("wan0"));
    EXPECT_FALSE(antileak_ctrl.allows_extra("wan0"));
    EXPECT_TRUE(antileak_ctrl.denies_wan("wan0"));

    engine.stop();
    recovery_mgr.stop();
    health_mon.stop();
    net_discover.stop();
}

// -----------------------------------------------------------------------------
// 7. ListenInterfacesPolicyAndOutboundOnlyPortZero
// -----------------------------------------------------------------------------
TEST(EngineTest, ListenInterfacesPolicyAndOutboundOnlyPortZero) {
    const ScopedDir root(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "listen_policy");

    auto cfg = make_test_config(root.path(), 16881);
    cfg.interfaces["wan0"].is_metered = false;
    cfg.interfaces["wan0"].outbound_only = false;
    cfg.interfaces["wan1"].is_metered = true;
    cfg.interfaces["wan1"].outbound_only = false;
    auto cfg_mgr = std::make_shared<config::ConfigManager>(cfg);

    auto net_state = std::make_shared<SharedNetDiscoveryState>();
    net_state->set_interfaces({
        make_eth_iface("wan0", 2, "127.0.0.1"),
        make_eth_iface("wan1", 3, "127.0.0.2"),
    });

    net_discover::NetDiscoveryOptions nd_opts;
    nd_opts.poll_interval_ms = 0;
    nd_opts.detect_host_manager = false;
    net_discover::NetDiscover net_discover(
        std::make_unique<FakeNetDiscoveryProxy>(net_state), cfg_mgr, nullptr,
        nullptr, nullptr, nd_opts);
    ASSERT_TRUE(net_discover.start().has_value());

    auto probe_tx = std::make_shared<FakeProbeTransport>();
    probe_tx->set_behavior("wan0", true, 5.0);
    probe_tx->set_behavior("wan1", true, 5.0);
    health_mon::HealthMonitorOptions hm_opts;
    hm_opts.run_initial_probe_on_start = false;
    hm_opts.warmup_duration_override_ms = 0;
    health_mon::HealthMonitor health_mon(
        probe_tx, cfg_mgr, nullptr, nullptr, hm_opts,
        std::make_shared<FakeNetDiscoveryProxy>(net_state));
    ASSERT_TRUE(health_mon.start().has_value());
    ASSERT_TRUE(health_mon.probe_once().has_value());

    EngineDependencies deps;
    deps.config_mgr = cfg_mgr;
    deps.net_discover = &net_discover;
    deps.health_mon = &health_mon;

    EngineOptions opts;
    opts.alert_poll_interval = std::chrono::milliseconds(15);

    TorrentEngine engine(deps, opts);
    ASSERT_TRUE(engine.start().has_value());

    // Precedence 1: non-metered wan0 active -> metered wan1 excluded
    EXPECT_EQ(engine.current_listen_interfaces(), "127.0.0.1:16881");

    // Precedence 2: only metered wan1 active -> falls back to metered wan1
    {
        config::InterfacePolicyPatch p0;
        p0.enabled = false;
        ASSERT_TRUE(cfg_mgr->update_interface_policy("wan0", p0).has_value());
    }
    ASSERT_TRUE(net_discover.refresh().has_value());
    ASSERT_TRUE(health_mon.probe_once().has_value());
    engine.sync_wan_network_policy();
    EXPECT_EQ(engine.current_listen_interfaces(), "127.0.0.2:16881");

    // Mixed outbound_only: wan0 incoming, wan1 outbound_only -> wan1 excluded
    {
        config::InterfacePolicyPatch p0;
        p0.enabled = true;
        p0.is_metered = false;
        p0.outbound_only = false;
        ASSERT_TRUE(cfg_mgr->update_interface_policy("wan0", p0).has_value());
        config::InterfacePolicyPatch p1;
        p1.is_metered = false;
        p1.outbound_only = true;
        ASSERT_TRUE(cfg_mgr->update_interface_policy("wan1", p1).has_value());
    }
    ASSERT_TRUE(net_discover.refresh().has_value());
    ASSERT_TRUE(health_mon.probe_once().has_value());
    engine.sync_wan_network_policy();
    EXPECT_EQ(engine.current_listen_interfaces(), "127.0.0.1:16881");

    // Precedence 3: ALL active WANs are outbound_only -> binds <ip>:0 and disables incoming
    {
        config::InterfacePolicyPatch p0;
        p0.outbound_only = true;
        ASSERT_TRUE(cfg_mgr->update_interface_policy("wan0", p0).has_value());
    }
    ASSERT_TRUE(net_discover.refresh().has_value());
    engine.sync_wan_network_policy();
    EXPECT_NE(engine.current_listen_interfaces().find("127.0.0.1:0"),
              std::string::npos);
    EXPECT_NE(engine.current_listen_interfaces().find("127.0.0.2:0"),
              std::string::npos);
    EXPECT_EQ(engine.current_listen_interfaces().find(":16881"),
              std::string::npos);

    // Verify incoming BEP 3 handshake is rejected/closed when outbound_only.
    if (const uint16_t ob_port = engine.listen_port(); ob_port > 0u) {
        lt::io_context probe_ios;
        boost::asio::ip::tcp::socket sock(probe_ios);
        boost::asio::steady_timer timer(probe_ios);
        bool timed_out = false;
        boost::system::error_code conn_ec;
        boost::system::error_code read_ec;
        std::size_t bytes_read = 0;
        std::array<uint8_t, 68> hs_out{};
        hs_out[0] = 19u;
        std::memcpy(hs_out.data() + 1, "BitTorrent protocol", 19);
        std::array<uint8_t, 68> hs_in{};

        const boost::asio::ip::tcp::endpoint ep(
            lt::make_address("127.0.0.1"), ob_port);
        timer.expires_after(std::chrono::milliseconds(500));
        timer.async_wait([&](const boost::system::error_code& tec) {
            if (!tec) {
                timed_out = true;
                boost::system::error_code ignored;
                sock.close(ignored);
            }
        });
        sock.async_connect(ep, [&](const boost::system::error_code& ec) {
            conn_ec = ec;
            if (ec) {
                timer.cancel();
                return;
            }
            boost::asio::async_write(
                sock, boost::asio::buffer(hs_out),
                [&](const boost::system::error_code& wec, std::size_t) {
                    if (wec) {
                        read_ec = wec;
                        timer.cancel();
                        return;
                    }
                    sock.async_read_some(
                        boost::asio::buffer(hs_in),
                        [&](const boost::system::error_code& rec,
                            std::size_t n) {
                            read_ec = rec;
                            bytes_read = n;
                            timer.cancel();
                        });
                });
        });
        probe_ios.run();
        EXPECT_FALSE(timed_out);
        EXPECT_EQ(bytes_read, 0u);
        EXPECT_TRUE(static_cast<bool>(conn_ec) || static_cast<bool>(read_ec));
    }

    // Precedence 4: 0 active WANs -> loopback-only listen_interfaces & empty outgoing_interfaces
    probe_tx->set_behavior("wan0", false, 0.0);
    probe_tx->set_behavior("wan1", false, 0.0);
    ASSERT_TRUE(health_mon.probe_once().has_value());
    engine.sync_wan_network_policy();
    EXPECT_EQ(engine.current_listen_interfaces(), "127.0.0.1:0");
    EXPECT_TRUE(engine.current_outgoing_interfaces().empty());

    // 0-WAN -> active-WAN recovery re-opens listen sockets cleanly
    {
        config::InterfacePolicyPatch p0;
        p0.outbound_only = false;
        ASSERT_TRUE(cfg_mgr->update_interface_policy("wan0", p0).has_value());
    }
    probe_tx->set_behavior("wan0", true, 5.0);
    ASSERT_TRUE(net_discover.refresh().has_value());
    ASSERT_TRUE(health_mon.probe_once().has_value());
    engine.sync_wan_network_policy();
    EXPECT_EQ(engine.current_listen_interfaces(), "127.0.0.1:16881");
    EXPECT_TRUE(engine.is_listening());
    EXPECT_GT(engine.listen_port(), 0u);

    engine.stop();
    health_mon.stop();
    net_discover.stop();
}

// -----------------------------------------------------------------------------
// 8. TrackerAndDhtClassificationPrefersNonMeteredWan
// -----------------------------------------------------------------------------
TEST(EngineTest, TrackerAndDhtClassificationPrefersNonMeteredWan) {
    // Part A: TrackerEndpointSet parsing and gated hostname resolution
    TrackerEndpointSet tes;
    tes.add_url_or_hostport("http://198.51.100.10:19030/announce");
    tes.add_url_or_hostport("https://198.51.100.11/announce");
    tes.add_url_or_hostport("http://198.51.100.12/announce");
    tes.add_url_or_hostport("udp://[2001:db8::1]:6969/announce");

    EXPECT_TRUE(tes.contains("198.51.100.10", 19030));
    EXPECT_FALSE(tes.contains("198.51.100.10", 19050));
    EXPECT_TRUE(tes.contains("198.51.100.11", 443));
    EXPECT_TRUE(tes.contains("198.51.100.12", 80));
    EXPECT_TRUE(tes.contains("2001:db8::1", 6969));

    // Hostname resolution MUST NOT happen when resolver_ios == nullptr
    tes.add_url_or_hostport("localhost:19031", nullptr);
    EXPECT_FALSE(tes.contains("127.0.0.1", 19031));
    EXPECT_FALSE(tes.contains("::1", 19031));

    lt::io_context ios;
    tes.add_url_or_hostport("localhost:19031", &ios);
    EXPECT_TRUE(tes.contains("127.0.0.1", 19031) || tes.contains("::1", 19031));

#if defined(__linux__)
    // Part B: Linux SteerPolicyBridge colocated tracker vs peer disambiguation
    const ScopedDir root(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "tracker_steer");
    const auto seed_dir = root.path() / "seed";
    const auto dl_dir = root.path() / "dl";
    std::filesystem::create_directories(seed_dir);
    std::filesystem::create_directories(dl_dir);

    const auto gt = build_test_torrent_payload(
        seed_dir, "trk_payload", "a.bin", 16384u, 16384,
        "http://198.51.100.10:19030/announce");

    auto cfg = make_test_config(dl_dir, 0);
    cfg.interfaces["wan0"].is_metered = false;
    cfg.interfaces["wan0"].cost_weight = 1.0;
    cfg.interfaces["wan1"].is_metered = true;
    cfg.interfaces["wan1"].cost_weight = 1.0;
    auto cfg_mgr = std::make_shared<config::ConfigManager>(cfg);

    auto net_state = std::make_shared<SharedNetDiscoveryState>();
    net_state->set_interfaces({
        make_eth_iface("wan0", 2, "10.201.0.2", "10.201.0.1"),
        make_eth_iface("wan1", 3, "10.202.0.2", "10.202.0.1"),
    });

    net_discover::NetDiscoveryOptions nd_opts;
    nd_opts.poll_interval_ms = 0;
    nd_opts.detect_host_manager = false;
    net_discover::NetDiscover net_discover(
        std::make_unique<FakeNetDiscoveryProxy>(net_state), cfg_mgr, nullptr,
        nullptr, nullptr, nd_opts);
    ASSERT_TRUE(net_discover.start().has_value());

    auto probe_tx = std::make_shared<FakeProbeTransport>();
    probe_tx->set_behavior("wan0", true, 10.0);
    probe_tx->set_behavior("wan1", true, 10.0);
    health_mon::HealthMonitorOptions hm_opts;
    hm_opts.run_initial_probe_on_start = false;
    hm_opts.warmup_duration_override_ms = 0;
    health_mon::HealthMonitor health_mon(
        probe_tx, cfg_mgr, nullptr, nullptr, hm_opts,
        std::make_shared<FakeNetDiscoveryProxy>(net_state));
    ASSERT_TRUE(health_mon.start().has_value());
    ASSERT_TRUE(health_mon.probe_once().has_value());

    peer_sched::PeerScheduler peer_sched(cfg_mgr);
    peer_sched.on_interfaces_updated(net_discover.snapshot());
    peer_sched.on_health_updated(health_mon.snapshot());

    steer::SteerPolicyBridge steer_bridge;

    EngineDependencies deps;
    deps.config_mgr = cfg_mgr;
    deps.net_discover = &net_discover;
    deps.health_mon = &health_mon;
    deps.peer_sched = &peer_sched;
    deps.steer_bridge = &steer_bridge;

    EngineOptions opts;
    opts.listen_interfaces_override = "127.0.0.1:0";

    TorrentEngine engine(deps, opts);
    ASSERT_TRUE(engine.start().has_value());
    // When steer_bridge is provided on Linux, outgoing_interfaces must be empty
    EXPECT_TRUE(engine.current_outgoing_interfaces().empty());

    ASSERT_TRUE(engine.add_torrent_base64(gt.base64).has_value());
    EXPECT_TRUE(engine.tracker_endpoints().contains("198.51.100.10", 19030));

    auto resolver = engine.make_steer_resolver();

    steer::SteerRequest trk_req{};
    trk_req.hook = steer::HookKind::Connect;
    trk_req.family = steer::AddressFamily::IPv4;
    trk_req.protocol = steer::SteerProtocol::Tcp;
    trk_req.addr_str = "198.51.100.10";
    trk_req.port = 19030;
    trk_req.sockfd_key = 1001;

    const auto trk_dec = resolver(trk_req);
    ASSERT_TRUE(trk_dec.has_value());
    EXPECT_EQ(trk_dec->ifname, "wan0");  // Prefers non-metered wan0
    // Tracker/DHT socket must NOT consume PeerScheduler peer slots
    EXPECT_EQ(peer_sched.interface_snapshot("wan0")->connecting_peers, 0u);
    EXPECT_EQ(peer_sched.interface_snapshot("wan1")->connecting_peers, 0u);

    steer::SteerRequest peer_req = trk_req;
    peer_req.port = 19050;
    peer_req.sockfd_key = 1002;
    const auto peer_dec = resolver(peer_req);
    ASSERT_TRUE(peer_dec.has_value());
    EXPECT_TRUE(peer_dec->ifname == "wan0" || peer_dec->ifname == "wan1");
    EXPECT_EQ(peer_sched.interface_snapshot(peer_dec->ifname)->connecting_peers,
              1u);

    engine.stop();
    health_mon.stop();
    net_discover.stop();
#endif
}

// -----------------------------------------------------------------------------
// 9. StatsAggregatorEndToEndSnapshot
// -----------------------------------------------------------------------------
TEST(EngineTest, StatsAggregatorEndToEndSnapshot) {
    const ScopedDir root(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "stats_e2e");
    const auto seed_dir = root.path() / "seed";
    const auto dl_dir = root.path() / "dl";
    std::filesystem::create_directories(seed_dir);
    std::filesystem::create_directories(dl_dir);

    const auto gt = build_test_torrent_payload(
        seed_dir, "stats_payload", "data.bin", 524288u, 16384);
    // Throttle slightly at start so active_peer_sockets() catches live peer
    auto seeder = start_loopback_seeder(gt, seed_dir, 65536);

    auto cfg_mgr = std::make_shared<config::ConfigManager>(
        make_test_config(dl_dir, 0));
    diag::AlertRingBuffer alerts(64);
    auto net_state = std::make_shared<SharedNetDiscoveryState>();
    net_state->set_interfaces({make_eth_iface("wan0", 2, "127.0.0.1")});

    net_discover::NetDiscoveryOptions nd_opts;
    nd_opts.poll_interval_ms = 0;
    nd_opts.detect_host_manager = false;
    net_discover::NetDiscover net_discover(
        std::make_unique<FakeNetDiscoveryProxy>(net_state), cfg_mgr, nullptr,
        &alerts, nullptr, nd_opts);
    ASSERT_TRUE(net_discover.start().has_value());

    auto probe_tx = std::make_shared<FakeProbeTransport>();
    probe_tx->set_behavior("wan0", true, 5.0);
    health_mon::HealthMonitorOptions hm_opts;
    hm_opts.run_initial_probe_on_start = false;
    hm_opts.warmup_duration_override_ms = 0;
    health_mon::HealthMonitor health_mon(
        probe_tx, cfg_mgr, nullptr, &alerts, hm_opts,
        std::make_shared<FakeNetDiscoveryProxy>(net_state));
    ASSERT_TRUE(health_mon.start().has_value());
    ASSERT_TRUE(health_mon.probe_once().has_value());

    auto counters = std::make_shared<FakeBwCounters>();
    bw_meter::BwMeterOptions bw_opts;
    bw_opts.sample_interval_ms = 50;
    bw_meter::BwMeter bw_meter(counters, cfg_mgr, nullptr, &alerts, bw_opts);
    ASSERT_TRUE(bw_meter.start().has_value());

    peer_sched::PeerScheduler peer_sched(cfg_mgr);
    peer_sched.on_interfaces_updated(net_discover.snapshot());
    peer_sched.on_health_updated(health_mon.snapshot());

    piece_sched::PieceScheduler piece_sched;
    verifier::Verifier verifier(&alerts);

    EngineDependencies deps;
    deps.config_mgr = cfg_mgr;
    deps.net_discover = &net_discover;
    deps.health_mon = &health_mon;
    deps.bw_meter = &bw_meter;
    deps.peer_sched = &peer_sched;
    deps.piece_sched = &piece_sched;
    deps.verifier = &verifier;
    deps.alerts = &alerts;

    EngineOptions opts;
    opts.alert_poll_interval = std::chrono::milliseconds(15);
    opts.stats_poll_interval = std::chrono::milliseconds(30);
    opts.listen_interfaces_override = "127.0.0.1:0";
    opts.outgoing_interfaces_override = "127.0.0.1";

    TorrentEngine engine(deps, opts);
    recovery_mgr::RecoveryManager recovery_mgr(
        &engine, cfg_mgr, &health_mon, &net_discover, nullptr, &alerts);
    recovery_mgr.start();
    ASSERT_TRUE(engine.start().has_value());

    stats::StatsDependencies stats_deps;
    stats_deps.config_mgr = cfg_mgr;
    stats_deps.net_discover = &net_discover;
    stats_deps.health_mon = &health_mon;
    stats_deps.bw_meter = &bw_meter;
    stats_deps.peer_sched = &peer_sched;
    stats_deps.piece_sched = &piece_sched;
    stats_deps.recovery_mgr = &recovery_mgr;
    stats_deps.verifier = &verifier;
    stats_deps.alerts = &alerts;
    stats_deps.engine_provider = &engine;
    stats::StatsAggregator stats_agg(stats_deps);

    ASSERT_TRUE(engine.add_torrent_base64(gt.base64).has_value());
    ASSERT_TRUE(
        engine.connect_peer(gt.canonical_id, "127.0.0.1", seeder.port).has_value());

    std::vector<diag::SocketDiagEntry> live_sockets;
    ASSERT_TRUE(wait_until([&]() {
        live_sockets = engine.active_peer_sockets();
        return !live_sockets.empty() && live_sockets[0].state == "ESTAB";
    }));
    EXPECT_EQ(live_sockets[0].proto, "tcp");
    EXPECT_EQ(live_sockets[0].process, "jumpup");

    seeder.handle.set_upload_limit(-1);

    ASSERT_TRUE(wait_until([&]() {
        stats_agg.tick();
        const auto status = stats_agg.status_snapshot();
        return status.verified_bytes == gt.expected_bytes;
    }));

    const auto eng_torrents = engine.torrents_snapshot();
    const auto agg_torrents = stats_agg.torrents_snapshot();
    ASSERT_EQ(eng_torrents.size(), 1u);
    ASSERT_EQ(agg_torrents.size(), 1u);
    EXPECT_EQ(eng_torrents[0].id, gt.canonical_id);
    EXPECT_EQ(agg_torrents[0].id, gt.canonical_id);
    EXPECT_EQ(agg_torrents[0].verified_bytes, gt.expected_bytes);
    EXPECT_EQ(stats_agg.diagnostics_snapshot().libtorrent_version,
              lt::version());

    engine.stop();
    recovery_mgr.stop();
    bw_meter.stop();
    health_mon.stop();
    net_discover.stop();
}

// -----------------------------------------------------------------------------
// 10. PieceSchedulerPeerLifecycleAndBwMeterDisconnectFlush
// -----------------------------------------------------------------------------
TEST(EngineTest, PieceSchedulerPeerLifecycleAndBwMeterDisconnectFlush) {
    const ScopedDir root(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "piece_bw_lifecycle");
    const auto seed_dir = root.path() / "seed";
    const auto dl_dir = root.path() / "dl";
    std::filesystem::create_directories(seed_dir);
    std::filesystem::create_directories(dl_dir);

    // 1 MiB (64 pieces x 16 KiB) with throttled seeder so Established state,
    // block completions, and endgame evaluation are cleanly observable.
    const auto gt = build_test_torrent_payload(
        seed_dir, "lifecycle_payload", "data.bin", 1048576u, 16384);
    auto seeder = start_loopback_seeder(gt, seed_dir, 32768);

    auto cfg_mgr = std::make_shared<config::ConfigManager>(
        make_test_config(dl_dir, 0));
    diag::AlertRingBuffer alerts(64);
    auto net_state = std::make_shared<SharedNetDiscoveryState>();
    net_state->set_interfaces({make_eth_iface("wan0", 2, "127.0.0.1")});

    net_discover::NetDiscoveryOptions nd_opts;
    nd_opts.poll_interval_ms = 0;
    nd_opts.detect_host_manager = false;
    net_discover::NetDiscover net_discover(
        std::make_unique<FakeNetDiscoveryProxy>(net_state), cfg_mgr, nullptr,
        &alerts, nullptr, nd_opts);
    ASSERT_TRUE(net_discover.start().has_value());

    auto probe_tx = std::make_shared<FakeProbeTransport>();
    probe_tx->set_behavior("wan0", true, 5.0);
    health_mon::HealthMonitorOptions hm_opts;
    hm_opts.run_initial_probe_on_start = false;
    hm_opts.warmup_duration_override_ms = 0;
    health_mon::HealthMonitor health_mon(
        probe_tx, cfg_mgr, nullptr, &alerts, hm_opts,
        std::make_shared<FakeNetDiscoveryProxy>(net_state));
    ASSERT_TRUE(health_mon.start().has_value());
    ASSERT_TRUE(health_mon.probe_once().has_value());

    auto counters = std::make_shared<FakeBwCounters>();
    bw_meter::BwMeterOptions bw_opts;
    bw_opts.sample_interval_ms = 200;
    bw_meter::BwMeter bw_meter(counters, cfg_mgr, nullptr, &alerts, bw_opts);
    ASSERT_TRUE(bw_meter.start().has_value());

    peer_sched::PeerScheduler peer_sched(cfg_mgr);
    peer_sched.on_interfaces_updated(net_discover.snapshot());
    peer_sched.on_health_updated(health_mon.snapshot());

    piece_sched::PieceScheduler piece_sched;
    verifier::Verifier verifier(&alerts);

    EngineDependencies deps;
    deps.config_mgr = cfg_mgr;
    deps.net_discover = &net_discover;
    deps.health_mon = &health_mon;
    deps.bw_meter = &bw_meter;
    deps.peer_sched = &peer_sched;
    deps.piece_sched = &piece_sched;
    deps.verifier = &verifier;
    deps.alerts = &alerts;

    EngineOptions opts;
    opts.alert_poll_interval = std::chrono::milliseconds(15);
    opts.endgame_eval_interval = std::chrono::milliseconds(40);
    // Keep periodic stats_poll_interval large so final disconnect flush is tested
    opts.stats_poll_interval = std::chrono::milliseconds(5000);
    opts.listen_interfaces_override = "127.0.0.1:0";
    opts.outgoing_interfaces_override = "127.0.0.1";

    TorrentEngine engine(deps, opts);
    ASSERT_TRUE(engine.start().has_value());

    ASSERT_TRUE(engine.add_torrent_base64(gt.base64).has_value());
    ASSERT_TRUE(
        engine.connect_peer(gt.canonical_id, "127.0.0.1", seeder.port).has_value());

    ASSERT_TRUE(wait_until([&]() {
        const auto ps = peer_sched.interface_snapshot("wan0");
        const auto pstat = piece_sched.wan_stat("wan0");
        return ps.has_value() && ps->established_peers >= 1u &&
               pstat.has_value() && pstat->completed_blocks > 0u;
    }));

    // Disconnect peer on wan0 -> triggers on_disconnect() BwMeter flush and
    // PeerScheduler on_peer_closed().
    const uint64_t disconnects_before = engine.peer_disconnect_count();
    engine.disconnect_peers_on_wan("wan0", {"127.0.0.1"});

    ASSERT_TRUE(wait_until([&]() {
        const auto ps = peer_sched.interface_snapshot("wan0");
        const auto bw = bw_meter.interface_snapshot("wan0");
        const bool disconnected =
            (engine.peer_disconnect_count() > disconnects_before) ||
            (ps.has_value() && ps->established_peers == 0u &&
             ps->connecting_peers == 0u);
        return disconnected && bw.has_value() && bw->torrent_rx_bytes > 0u;
    }));

    engine.stop();
    bw_meter.stop();
    health_mon.stop();
    net_discover.stop();
}

// -----------------------------------------------------------------------------
// 11. ConcurrentDuplicateAddIdempotency
// -----------------------------------------------------------------------------
TEST(EngineTest, ConcurrentDuplicateAddIdempotency) {
    const ScopedDir root(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "concurrent_dup_add");
    const auto seed_dir = root.path() / "seed";
    const auto dl_dir = root.path() / "dl";
    std::filesystem::create_directories(seed_dir);
    std::filesystem::create_directories(dl_dir);

    const auto gt1 = build_test_torrent_payload(
        seed_dir, "dup1", "a.bin", 16384u, 16384);
    const auto gt2 = build_test_torrent_payload(
        seed_dir, "dup2", "b.bin", 16384u, 16384);

    auto cfg_mgr = std::make_shared<config::ConfigManager>(
        make_test_config(dl_dir, 0));
    verifier::Verifier verifier;

    EngineDependencies deps;
    deps.config_mgr = cfg_mgr;
    deps.verifier = &verifier;

    EngineOptions opts;
    opts.listen_interfaces_override = "127.0.0.1:0";
    opts.outgoing_interfaces_override = "127.0.0.1";
    opts.disable_disk_io = true;

    TorrentEngine engine(deps, opts);
    ASSERT_TRUE(engine.start().has_value());

    constexpr std::size_t kThreads = 4;

    // Case A: 4 threads concurrently calling add_torrent_base64
    {
        std::mutex gate_mu;
        std::condition_variable gate_cv;
        std::size_t ready = 0;
        bool go = false;
        std::vector<common::Result<TorrentAddResult>> results;
        results.reserve(kThreads);
        for (std::size_t i = 0; i < kThreads; ++i) {
            results.push_back(common::Result<TorrentAddResult>::err(
                EINVAL, "uninitialized"));
        }

        std::vector<std::thread> threads;
        threads.reserve(kThreads);
        for (std::size_t i = 0; i < kThreads; ++i) {
            threads.emplace_back([&, i]() {
                {
                    std::unique_lock<std::mutex> lk(gate_mu);
                    ++ready;
                    if (ready == kThreads) {
                        gate_cv.notify_all();
                    }
                    gate_cv.wait(lk, [&]() { return go; });
                }
                results[i] = engine.add_torrent_base64(gt1.base64);
            });
        }
        {
            std::unique_lock<std::mutex> lk(gate_mu);
            gate_cv.wait(lk, [&]() { return ready == kThreads; });
            go = true;
            gate_cv.notify_all();
        }
        for (auto& t : threads) {
            t.join();
        }

        EXPECT_EQ(engine.torrent_count(), 1u);
        std::size_t created_count = 0;
        std::size_t dup_count = 0;
        for (const auto& res : results) {
            ASSERT_TRUE(res.has_value()) << res.error().message;
            EXPECT_EQ(res.value().id, gt1.canonical_id);
            if (!res.value().already_existed) {
                ++created_count;
            } else {
                ++dup_count;
            }
        }
        EXPECT_EQ(created_count, 1u);
        EXPECT_EQ(dup_count, kThreads - 1u);
    }

    // Case B: 4 threads concurrently calling add_magnet
    {
        std::mutex gate_mu;
        std::condition_variable gate_cv;
        std::size_t ready = 0;
        bool go = false;
        std::vector<common::Result<TorrentAddResult>> results;
        results.reserve(kThreads);
        for (std::size_t i = 0; i < kThreads; ++i) {
            results.push_back(common::Result<TorrentAddResult>::err(
                EINVAL, "uninitialized"));
        }

        std::vector<std::thread> threads;
        threads.reserve(kThreads);
        for (std::size_t i = 0; i < kThreads; ++i) {
            threads.emplace_back([&, i]() {
                {
                    std::unique_lock<std::mutex> lk(gate_mu);
                    ++ready;
                    if (ready == kThreads) {
                        gate_cv.notify_all();
                    }
                    gate_cv.wait(lk, [&]() { return go; });
                }
                results[i] = engine.add_magnet(gt2.magnet_uri);
            });
        }
        {
            std::unique_lock<std::mutex> lk(gate_mu);
            gate_cv.wait(lk, [&]() { return ready == kThreads; });
            go = true;
            gate_cv.notify_all();
        }
        for (auto& t : threads) {
            t.join();
        }

        EXPECT_EQ(engine.torrent_count(), 2u);
        std::size_t created_count = 0;
        std::size_t dup_count = 0;
        for (const auto& res : results) {
            ASSERT_TRUE(res.has_value()) << res.error().message;
            EXPECT_EQ(res.value().id, gt2.canonical_id);
            if (!res.value().already_existed) {
                ++created_count;
            } else {
                ++dup_count;
            }
        }
        EXPECT_EQ(created_count, 1u);
        EXPECT_EQ(dup_count, kThreads - 1u);
    }

    engine.stop();
}

// -----------------------------------------------------------------------------
// 12. PauseResumeAllWansDownAndSyncConcurrency
// -----------------------------------------------------------------------------
TEST(EngineTest, PauseResumeAllWansDownAndSyncConcurrency) {
    const ScopedDir root(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "pause_sync_race");
    const auto seed_dir = root.path() / "seed";
    const auto dl_dir = root.path() / "dl";
    std::filesystem::create_directories(seed_dir);
    std::filesystem::create_directories(dl_dir);

    const auto gt = build_test_torrent_payload(
        seed_dir, "race_tor", "file.bin", 16384u, 16384);

    auto cfg_mgr = std::make_shared<config::ConfigManager>(
        make_test_config(dl_dir, 0));
    auto net_state = std::make_shared<SharedNetDiscoveryState>();
    net_state->set_interfaces({make_eth_iface("wan0", 2, "127.0.0.1")});

    net_discover::NetDiscoveryOptions nd_opts;
    nd_opts.poll_interval_ms = 0;
    nd_opts.detect_host_manager = false;
    net_discover::NetDiscover net_discover(
        std::make_unique<FakeNetDiscoveryProxy>(net_state), cfg_mgr, nullptr,
        nullptr, nullptr, nd_opts);
    ASSERT_TRUE(net_discover.start().has_value());

    auto probe_tx = std::make_shared<FakeProbeTransport>();
    probe_tx->set_behavior("wan0", true, 5.0);
    health_mon::HealthMonitorOptions hm_opts;
    hm_opts.run_initial_probe_on_start = false;
    hm_opts.warmup_duration_override_ms = 0;
    health_mon::HealthMonitor health_mon(
        probe_tx, cfg_mgr, nullptr, nullptr, hm_opts,
        std::make_shared<FakeNetDiscoveryProxy>(net_state));
    ASSERT_TRUE(health_mon.start().has_value());
    ASSERT_TRUE(health_mon.probe_once().has_value());

    MockRouteController route_ctrl;
    MockAntiLeakController antileak_ctrl;
    verifier::Verifier verifier;

    EngineDependencies deps;
    deps.config_mgr = cfg_mgr;
    deps.net_discover = &net_discover;
    deps.health_mon = &health_mon;
    deps.verifier = &verifier;
    deps.route_ctrl = &route_ctrl;
    deps.antileak_ctrl = &antileak_ctrl;

    EngineOptions opts;
    opts.alert_poll_interval = std::chrono::milliseconds(15);
    opts.listen_interfaces_override = "127.0.0.1:0";
    opts.outgoing_interfaces_override = "127.0.0.1";
    opts.disable_disk_io = true;

    TorrentEngine engine(deps, opts);
    ASSERT_TRUE(engine.start().has_value());
    ASSERT_TRUE(engine.add_torrent_base64(gt.base64).has_value());

    auto find_snap = [&]() -> std::optional<stats::TorrentTelemetrySnapshot> {
        for (const auto& s : engine.torrents_snapshot()) {
            if (s.id == gt.canonical_id) {
                return s;
            }
        }
        return std::nullopt;
    };

    // resume_torrent() while all WANs are down MUST keep the torrent paused,
    // then clear user_paused so recovery unpauses it.
    engine.set_all_wans_down_pause(true);
    ASSERT_TRUE(engine.resume_torrent(gt.canonical_id).has_value());
    EXPECT_TRUE(engine.all_wans_down_paused());
    {
        const auto snap = find_snap();
        ASSERT_TRUE(snap.has_value());
        EXPECT_TRUE(snap->paused);
        const auto vst = verifier.torrent_status(gt.canonical_id);
        ASSERT_TRUE(vst.has_value());
        EXPECT_TRUE(vst->paused);
    }

    engine.set_all_wans_down_pause(false);
    EXPECT_FALSE(engine.all_wans_down_paused());
    ASSERT_TRUE(wait_until([&]() {
        const auto snap = find_snap();
        return snap.has_value() && !snap->paused;
    }));
    EXPECT_FALSE(verifier.torrent_status(gt.canonical_id)->paused);

    // pause_torrent() while all WANs are down MUST remain paused on recovery.
    engine.set_all_wans_down_pause(true);
    ASSERT_TRUE(engine.pause_torrent(gt.canonical_id).has_value());
    engine.set_all_wans_down_pause(false);
    EXPECT_FALSE(engine.all_wans_down_paused());
    {
        const auto snap = find_snap();
        ASSERT_TRUE(snap.has_value());
        EXPECT_TRUE(snap->paused);
        EXPECT_TRUE(verifier.torrent_status(gt.canonical_id)->paused);
    }

    // Concurrent stress: pause/resume/set_all_wans_down_pause + sync_wan_network_policy
    std::thread t_pause([&]() {
        for (int i = 0; i < 20; ++i) {
            if ((i % 2) == 0) {
                (void)engine.pause_torrent(gt.canonical_id);
            } else {
                (void)engine.resume_torrent(gt.canonical_id);
            }
        }
    });
    std::thread t_wans([&]() {
        for (int i = 0; i < 20; ++i) {
            engine.set_all_wans_down_pause((i % 2) == 0);
        }
    });
    std::thread t_sync1([&]() {
        for (int i = 0; i < 15; ++i) {
            engine.sync_wan_network_policy();
        }
    });
    std::thread t_sync2([&]() {
        for (int i = 0; i < 15; ++i) {
            engine.sync_wan_network_policy();
        }
    });
    t_pause.join();
    t_wans.join();
    t_sync1.join();
    t_sync2.join();

    // Deterministic convergence check after concurrent stress
    engine.set_all_wans_down_pause(true);
    ASSERT_TRUE(engine.resume_torrent(gt.canonical_id).has_value());
    EXPECT_TRUE(find_snap()->paused);
    EXPECT_TRUE(verifier.torrent_status(gt.canonical_id)->paused);

    engine.set_all_wans_down_pause(false);
    ASSERT_TRUE(wait_until([&]() {
        const auto snap = find_snap();
        return snap.has_value() && !snap->paused;
    }));
    EXPECT_FALSE(verifier.torrent_status(gt.canonical_id)->paused);

    engine.sync_wan_network_policy();
    EXPECT_TRUE(route_ctrl.has_applied("wan0"));
    EXPECT_TRUE(antileak_ctrl.allows_wan("wan0"));

    engine.stop();
    health_mon.stop();
    net_discover.stop();
}

// -----------------------------------------------------------------------------
// 13. UnbracketedIpv6DhtNodesAreTracked
// -----------------------------------------------------------------------------
TEST(EngineTest, UnbracketedIpv6DhtNodesAreTracked) {
    const ScopedDir root(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "ipv6_dht_nodes");
    const auto seed_dir = root.path() / "seed";
    const auto dl_dir = root.path() / "dl";
    std::filesystem::create_directories(seed_dir);
    std::filesystem::create_directories(dl_dir);

    const auto gt = build_test_torrent_payload(
        seed_dir,
        "ipv6_dht",
        "data.bin",
        16384u,
        16384,
        "http://198.51.100.10:19030/announce",
        lt::create_torrent::v1_only,
        {{"2001:db8::42", 6881}});

    auto cfg_mgr = std::make_shared<config::ConfigManager>(
        make_test_config(dl_dir, 0));

    EngineDependencies deps;
    deps.config_mgr = cfg_mgr;

    EngineOptions opts;
    opts.listen_interfaces_override = "127.0.0.1:0";
    opts.outgoing_interfaces_override = "127.0.0.1";
    opts.resolve_tracker_hostnames = false;
    opts.disable_disk_io = true;

    TorrentEngine engine(deps, opts);
    ASSERT_TRUE(engine.start().has_value());

    ASSERT_TRUE(engine.add_torrent_base64(gt.base64).has_value());
    EXPECT_TRUE(engine.tracker_endpoints().contains("2001:db8::42", 6881));
    EXPECT_TRUE(engine.tracker_endpoints().contains("198.51.100.10", 19030));

    engine.stop();
}

// -----------------------------------------------------------------------------
// 14. StopResetsStateForCleanRestart
// -----------------------------------------------------------------------------
TEST(EngineTest, StopResetsStateForCleanRestart) {
    const ScopedDir root(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "restart_hygiene");
    const auto seed_dir = root.path() / "seed";
    const auto dl_dir = root.path() / "dl";
    std::filesystem::create_directories(seed_dir);
    std::filesystem::create_directories(dl_dir);

    const auto gt1 = build_test_torrent_payload(
        seed_dir,
        "restart1",
        "a.bin",
        16384u,
        16384,
        "http://198.51.100.20:19030/announce");
    const auto gt2 = build_test_torrent_payload(
        seed_dir, "restart2", "b.bin", 16384u, 16384);

    auto cfg_mgr = std::make_shared<config::ConfigManager>(
        make_test_config(dl_dir, 0));

    EngineDependencies deps;
    deps.config_mgr = cfg_mgr;

    EngineOptions opts;
    opts.listen_interfaces_override = "127.0.0.1:0";
    opts.outgoing_interfaces_override = "127.0.0.1";
    opts.resolve_tracker_hostnames = false;
    opts.disable_disk_io = true;

    TorrentEngine engine(deps, opts);
    ASSERT_TRUE(engine.start().has_value());
    ASSERT_TRUE(engine.add_torrent_base64(gt1.base64).has_value());
    engine.set_all_wans_down_pause(true);

    EXPECT_TRUE(engine.all_wans_down_paused());
    EXPECT_GT(engine.tracker_endpoints().size(), 0u);
    EXPECT_TRUE(engine.tracker_endpoints().contains("198.51.100.20", 19030));

    engine.stop();
    EXPECT_FALSE(engine.is_running());
    EXPECT_FALSE(engine.all_wans_down_paused());
    EXPECT_EQ(engine.tracker_endpoints().size(), 0u);
    EXPECT_EQ(engine.torrent_count(), 0u);

    // Clean restart
    ASSERT_TRUE(engine.start().has_value());
    EXPECT_TRUE(engine.is_running());
    EXPECT_FALSE(engine.all_wans_down_paused());
    EXPECT_EQ(engine.tracker_endpoints().size(), 0u);

    const auto add_res = engine.add_torrent_base64(gt2.base64);
    ASSERT_TRUE(add_res.has_value()) << add_res.error().message;
    EXPECT_FALSE(add_res.value().already_existed);
    EXPECT_EQ(engine.torrent_count(), 1u);

    engine.stop();
}

// Minimal loopback BEP 3/23 HTTP tracker returning a single IPv4 peer.
class LoopbackHttpTracker {
public:
    explicit LoopbackHttpTracker(uint16_t peer_port)
        : acceptor_(io_ctx_), peer_port_(peer_port) {}

    ~LoopbackHttpTracker() { stop(); }

    LoopbackHttpTracker(const LoopbackHttpTracker&) = delete;
    LoopbackHttpTracker& operator=(const LoopbackHttpTracker&) = delete;

    void start() {
        lt::error_code ec;
        const boost::asio::ip::tcp::endpoint ep(
            lt::make_address("127.0.0.1", ec), 0);
        ASSERT_FALSE(ec);
        acceptor_.open(ep.protocol(), ec);
        ASSERT_FALSE(ec);
        acceptor_.set_option(
            boost::asio::ip::tcp::acceptor::reuse_address(true), ec);
        ASSERT_FALSE(ec);
        acceptor_.bind(ep, ec);
        ASSERT_FALSE(ec);
        acceptor_.listen(16, ec);
        ASSERT_FALSE(ec);
        port_ = acceptor_.local_endpoint().port();

        do_accept();
        worker_ = std::thread([this]() { io_ctx_.run(); });
    }

    void stop() {
        if (stopped_.exchange(true)) {
            return;
        }
        boost::asio::post(io_ctx_, [this]() {
            boost::system::error_code ec;
            acceptor_.close(ec);
        });
        if (worker_.joinable()) {
            worker_.join();
        }
    }

    [[nodiscard]] uint16_t port() const noexcept { return port_; }
    [[nodiscard]] std::string url() const {
        return "http://127.0.0.1:" + std::to_string(port_) + "/announce";
    }
    [[nodiscard]] std::size_t active_announces() const noexcept {
        return active_announces_.load(std::memory_order_acquire);
    }

private:
    struct Conn : public std::enable_shared_from_this<Conn> {
        Conn(boost::asio::ip::tcp::socket s,
             uint16_t peer_port,
             std::atomic<std::size_t>& active_announces)
            : sock(std::move(s)),
              peer_port(peer_port),
              active_announces(active_announces) {}

        void start() { do_read(); }

        void do_read() {
            auto self = shared_from_this();
            sock.async_read_some(
                boost::asio::buffer(buf),
                [self](const boost::system::error_code& ec, std::size_t n) {
                    if (ec) {
                        return;
                    }
                    self->req.append(self->buf.data(), n);
                    const auto hdr_end = self->req.find("\r\n\r\n");
                    if (hdr_end == std::string::npos) {
                        if (self->req.size() < 8192u) {
                            self->do_read();
                        }
                        return;
                    }
                    const auto line_end = self->req.find("\r\n");
                    const std::string_view req_line(
                        self->req.data(),
                        line_end == std::string::npos ? self->req.size()
                                                      : line_end);
                    const bool is_stopped =
                        req_line.find("event=stopped") != std::string_view::npos;
                    if (!is_stopped) {
                        self->active_announces.fetch_add(
                            1u, std::memory_order_release);
                    }

                    std::string compact_peer(6u, '\0');
                    compact_peer[0] = 127;
                    compact_peer[1] = 0;
                    compact_peer[2] = 0;
                    compact_peer[3] = 1;
                    compact_peer[4] =
                        static_cast<char>((self->peer_port >> 8) & 0xFFu);
                    compact_peer[5] =
                        static_cast<char>(self->peer_port & 0xFFu);

                    std::string body =
                        "d8:completei1e10:incompletei0e8:intervali1800e"
                        "12:min intervali60e5:peers6:";
                    body.append(compact_peer);
                    body.push_back('e');

                    self->resp =
                        "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n"
                        "Content-Length: " +
                        std::to_string(body.size()) +
                        "\r\nConnection: close\r\n\r\n" + body;

                    boost::asio::async_write(
                        self->sock, boost::asio::buffer(self->resp),
                        [self](const boost::system::error_code&, std::size_t) {
                            boost::system::error_code ignored;
                            self->sock.shutdown(
                                boost::asio::ip::tcp::socket::shutdown_both,
                                ignored);
                            self->sock.close(ignored);
                        });
                });
        }

        boost::asio::ip::tcp::socket sock;
        uint16_t peer_port;
        std::atomic<std::size_t>& active_announces;
        std::array<char, 2048> buf{};
        std::string req{};
        std::string resp{};
    };

    void do_accept() {
        acceptor_.async_accept(
            [this](const boost::system::error_code& ec,
                   boost::asio::ip::tcp::socket sock) {
                if (ec || stopped_.load()) {
                    return;
                }
                std::make_shared<Conn>(
                    std::move(sock), peer_port_, active_announces_)
                    ->start();
                do_accept();
            });
    }

    lt::io_context io_ctx_{};
    boost::asio::ip::tcp::acceptor acceptor_;
    uint16_t peer_port_ = 0;
    uint16_t port_ = 0;
    std::atomic<bool> stopped_{false};
    std::atomic<std::size_t> active_announces_{0};
    std::thread worker_{};
};

// -----------------------------------------------------------------------------
// 15. PauseResumeAndDisconnectReconnectsPromptly
// -----------------------------------------------------------------------------
TEST(EngineTest, PauseResumeAndDisconnectReconnectsPromptly) {
    const ScopedDir root(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "fast_reconnect");
    const auto seed_dir = root.path() / "seed";
    const auto dl_dir = root.path() / "dl";
    std::filesystem::create_directories(seed_dir);
    std::filesystem::create_directories(dl_dir);

    // Build seed metadata first so we know seeder.port for the loopback tracker;
    // adding an announce URL leaves the info dict and canonical infohash identical.
    const auto gt_seed = build_test_torrent_payload(
        seed_dir, "reconn_payload", "data.bin", 524288u, 16384);
    auto seeder = start_loopback_seeder(gt_seed, seed_dir, 32768);
    ASSERT_GT(seeder.port, 0u);

    LoopbackHttpTracker tracker(seeder.port);
    tracker.start();
    ASSERT_GT(tracker.port(), 0u);

    const auto gt = build_test_torrent_payload(
        seed_dir, "reconn_payload", "data.bin", 524288u, 16384,
        tracker.url());
    ASSERT_EQ(gt.canonical_id, gt_seed.canonical_id);

    auto cfg_mgr = std::make_shared<config::ConfigManager>(
        make_test_config(dl_dir, 0));
    diag::AlertRingBuffer alerts(64);
    auto net_state = std::make_shared<SharedNetDiscoveryState>();
    net_state->set_interfaces({make_eth_iface("wan0", 2, "127.0.0.1")});

    net_discover::NetDiscoveryOptions nd_opts;
    nd_opts.poll_interval_ms = 0;
    nd_opts.detect_host_manager = false;
    net_discover::NetDiscover net_discover(
        std::make_unique<FakeNetDiscoveryProxy>(net_state), cfg_mgr, nullptr,
        &alerts, nullptr, nd_opts);
    ASSERT_TRUE(net_discover.start().has_value());

    auto probe_tx = std::make_shared<FakeProbeTransport>();
    probe_tx->set_behavior("wan0", true, 5.0);
    health_mon::HealthMonitorOptions hm_opts;
    hm_opts.run_initial_probe_on_start = false;
    hm_opts.warmup_duration_override_ms = 0;
    health_mon::HealthMonitor health_mon(
        probe_tx, cfg_mgr, nullptr, &alerts, hm_opts,
        std::make_shared<FakeNetDiscoveryProxy>(net_state));
    ASSERT_TRUE(health_mon.start().has_value());
    ASSERT_TRUE(health_mon.probe_once().has_value());

    verifier::Verifier verifier(&alerts);

    EngineDependencies deps;
    deps.config_mgr = cfg_mgr;
    deps.net_discover = &net_discover;
    deps.health_mon = &health_mon;
    deps.verifier = &verifier;
    deps.alerts = &alerts;

    EngineOptions opts;
    opts.alert_poll_interval = std::chrono::milliseconds(15);
    opts.stats_poll_interval = std::chrono::milliseconds(50);
    opts.listen_interfaces_override = "127.0.0.1:0";
    opts.outgoing_interfaces_override = "127.0.0.1";

    TorrentEngine engine(deps, opts);
    ASSERT_TRUE(engine.start().has_value());

    ASSERT_TRUE(engine.add_torrent_base64(gt.base64).has_value());

    auto has_estab_peer = [&]() {
        for (const auto& s : engine.active_peer_sockets()) {
            if (s.state == "ESTAB") {
                return true;
            }
        }
        return false;
    };

    // Initial connection via tracker + partial download
    ASSERT_TRUE(wait_until([&]() {
        const auto st = verifier.torrent_status(gt.canonical_id);
        return tracker.active_announces() >= 1u && has_estab_peer() &&
               st.has_value() && st->verified_bytes > 0u;
    }));

    // 1) Pause -> Resume must bypass tracker min_interval (60s) and reconnect
    //    to the same seeder IP:port well within 8s (min_reconnect_time=1s).
    ASSERT_TRUE(engine.pause_torrent(gt.canonical_id).has_value());
    ASSERT_TRUE(wait_until([&]() {
        return engine.active_peer_sockets().empty();
    }));

    const std::size_t announces_before_resume = tracker.active_announces();
    ASSERT_TRUE(engine.resume_torrent(gt.canonical_id).has_value());
    ASSERT_TRUE(wait_until([&]() {
        return tracker.active_announces() > announces_before_resume &&
               has_estab_peer();
    }));

    // 2) WAN disconnect + reannounce must reconnect to the same seeder IP:port
    //    within ~1s instead of stalling for libtorrent's 60s default.
    const std::size_t announces_before_reannounce = tracker.active_announces();
    engine.disconnect_peers_on_wan("wan0", {"127.0.0.1"});
    ASSERT_TRUE(wait_until([&]() {
        return engine.active_peer_sockets().empty();
    }));

    engine.reannounce_healthy_wans();
    ASSERT_TRUE(wait_until([&]() {
        return tracker.active_announces() > announces_before_reannounce &&
               has_estab_peer();
    }));

    // Unthrottle seeder and verify complete payload download.
    seeder.handle.set_upload_limit(-1);
    ASSERT_TRUE(wait_until([&]() {
        const auto st = verifier.torrent_status(gt.canonical_id);
        return st.has_value() && st->verified_bytes == gt.expected_bytes;
    }));

    engine.stop();
    tracker.stop();
    health_mon.stop();
    net_discover.stop();
}

#if defined(__linux__)
// -----------------------------------------------------------------------------
// 16. SelfConnectToOwnListenEndpointIsRejectedWithoutPeerSlot
// -----------------------------------------------------------------------------
TEST(EngineTest, SelfConnectToOwnListenEndpointIsRejectedWithoutPeerSlot) {
    const ScopedDir root(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "self_connect_reject");
    const auto dl_dir = root.path() / "dl";
    std::filesystem::create_directories(dl_dir);

    auto cfg = make_test_config(dl_dir, 16881);
    auto cfg_mgr = std::make_shared<config::ConfigManager>(cfg);

    auto net_state = std::make_shared<SharedNetDiscoveryState>();
    net_state->set_interfaces({
        make_eth_iface("wan0", 2, "10.201.0.2", "10.201.0.1"),
        make_eth_iface("wan1", 3, "10.202.0.2", "10.202.0.1"),
    });

    net_discover::NetDiscoveryOptions nd_opts;
    nd_opts.poll_interval_ms = 0;
    nd_opts.detect_host_manager = false;
    net_discover::NetDiscover net_discover(
        std::make_unique<FakeNetDiscoveryProxy>(net_state), cfg_mgr, nullptr,
        nullptr, nullptr, nd_opts);
    ASSERT_TRUE(net_discover.start().has_value());

    auto probe_tx = std::make_shared<FakeProbeTransport>();
    probe_tx->set_behavior("wan0", true, 5.0);
    probe_tx->set_behavior("wan1", true, 5.0);
    health_mon::HealthMonitorOptions hm_opts;
    hm_opts.run_initial_probe_on_start = false;
    hm_opts.warmup_duration_override_ms = 0;
    health_mon::HealthMonitor health_mon(
        probe_tx, cfg_mgr, nullptr, nullptr, hm_opts,
        std::make_shared<FakeNetDiscoveryProxy>(net_state));
    ASSERT_TRUE(health_mon.start().has_value());
    ASSERT_TRUE(health_mon.probe_once().has_value());

    peer_sched::PeerScheduler peer_sched(cfg_mgr);
    peer_sched.on_interfaces_updated(net_discover.snapshot());
    peer_sched.on_health_updated(health_mon.snapshot());

    steer::SteerPolicyBridge steer_bridge;
    std::atomic<uint16_t> mptcp_relay_port{0};

    EngineDependencies deps;
    deps.config_mgr = cfg_mgr;
    deps.net_discover = &net_discover;
    deps.health_mon = &health_mon;
    deps.peer_sched = &peer_sched;
    deps.steer_bridge = &steer_bridge;
    deps.active_mptcp_relay_port_provider = [&]() -> std::optional<uint16_t> {
        const uint16_t p = mptcp_relay_port.load(std::memory_order_acquire);
        if (p == 0u) {
            return std::nullopt;
        }
        return p;
    };

    EngineOptions opts;
    opts.alert_poll_interval = std::chrono::milliseconds(15);

    TorrentEngine engine(deps, opts);
    ASSERT_TRUE(engine.start().has_value());
    EXPECT_EQ(engine.current_listen_interfaces(),
              "10.201.0.2:16881,10.202.0.2:16881");

    // TCP self-connects to JumpUp's own WAN listen endpoints must be rejected
    // with ECONNREFUSED without consuming PeerScheduler slots.
    for (const char* self_ip : {"10.201.0.2", "10.202.0.2"}) {
        steer::SteerRequest req{};
        req.hook = steer::HookKind::Connect;
        req.family = steer::AddressFamily::IPv4;
        req.protocol = steer::SteerProtocol::Tcp;
        req.addr_str = self_ip;
        req.port = 16881;
        req.sockfd_key = 5001;

        const auto dec = steer_bridge.evaluate(req);
        EXPECT_FALSE(dec.allow);
        EXPECT_FALSE(dec.bypass);
        EXPECT_EQ(dec.deny_errno, ECONNREFUSED);
    }
    EXPECT_EQ(peer_sched.interface_snapshot("wan0")->connecting_peers, 0u);
    EXPECT_EQ(peer_sched.interface_snapshot("wan1")->connecting_peers, 0u);

    // Even when MPTCP relay is active, TCP self-connect must still be denied
    // before MPTCP redirect runs.
    mptcp_relay_port.store(42424u, std::memory_order_release);
    {
        steer::SteerRequest req{};
        req.hook = steer::HookKind::Connect;
        req.family = steer::AddressFamily::IPv4;
        req.protocol = steer::SteerProtocol::Tcp;
        req.addr_str = "10.201.0.2";
        req.port = 16881;
        req.sockfd_key = 5002;

        const auto dec = steer_bridge.evaluate(req);
        EXPECT_FALSE(dec.allow);
        EXPECT_FALSE(dec.redirect);
        EXPECT_EQ(dec.deny_errno, ECONNREFUSED);
    }
    mptcp_relay_port.store(0u, std::memory_order_release);

    // Loopback continues to bypass in SteerPolicyBridge before resolver runs.
    {
        steer::SteerRequest lo_req{};
        lo_req.hook = steer::HookKind::Connect;
        lo_req.family = steer::AddressFamily::IPv4;
        lo_req.protocol = steer::SteerProtocol::Tcp;
        lo_req.addr_str = "127.0.0.1";
        lo_req.port = 16881;
        lo_req.sockfd_key = 5003;

        const auto lo_dec = steer_bridge.evaluate(lo_req);
        EXPECT_TRUE(lo_dec.allow);
        EXPECT_TRUE(lo_dec.bypass);
    }

    // Different port or non-TCP protocol is not rejected as self-connect.
    {
        steer::SteerRequest udp_req{};
        udp_req.hook = steer::HookKind::Connect;
        udp_req.family = steer::AddressFamily::IPv4;
        udp_req.protocol = steer::SteerProtocol::Udp;
        udp_req.addr_str = "10.201.0.2";
        udp_req.port = 16881;
        udp_req.sockfd_key = 5004;

        const auto udp_dec = steer_bridge.evaluate(udp_req);
        EXPECT_TRUE(udp_dec.allow);
    }
    {
        steer::SteerRequest other_port{};
        other_port.hook = steer::HookKind::Connect;
        other_port.family = steer::AddressFamily::IPv4;
        other_port.protocol = steer::SteerProtocol::Tcp;
        other_port.addr_str = "10.201.0.2";
        other_port.port = 16882;
        other_port.sockfd_key = 5005;

        const auto other_dec = steer_bridge.evaluate(other_port);
        EXPECT_TRUE(other_dec.allow);
        EXPECT_EQ(peer_sched.interface_snapshot("wan0")->connecting_peers +
                      peer_sched.interface_snapshot("wan1")->connecting_peers,
                  2u);
    }

    engine.stop();
    health_mon.stop();
    net_discover.stop();
}
#endif

// -----------------------------------------------------------------------------
// 17. StateDirResolutionRespectsXdgAndHome
// -----------------------------------------------------------------------------
TEST(EnginePersistenceTest, StateDirResolutionRespectsXdgAndHome) {
#if defined(_WIN32)
    StatePathEnv env_win{};
    env_win.local_app_data = "C:\\Users\\tester\\AppData\\Local";
    env_win.home = "C:\\Users\\tester";
    const auto res_win = resolve_default_state_dir(env_win);
    ASSERT_TRUE(res_win.has_value());
    EXPECT_EQ(*res_win,
              std::filesystem::path("C:\\Users\\tester\\AppData\\Local") /
                  "jumpup" / "state");
#else
    StatePathEnv env_both{};
    env_both.xdg_data_home = "/tmp/custom_xdg_data";
    env_both.home = "/home/tester";
    const auto res_both = resolve_default_state_dir(env_both);
    ASSERT_TRUE(res_both.has_value());
    EXPECT_EQ(*res_both,
              std::filesystem::path("/tmp/custom_xdg_data") / "jumpup" / "state");

    StatePathEnv env_home_only{};
    env_home_only.xdg_data_home = "";
    env_home_only.home = "/home/tester";
    const auto res_home = resolve_default_state_dir(env_home_only);
    ASSERT_TRUE(res_home.has_value());
    EXPECT_EQ(*res_home,
              std::filesystem::path("/home/tester") / ".local" / "share" /
                  "jumpup" / "state");
#endif

    StatePathEnv env_empty{};
    EXPECT_FALSE(resolve_default_state_dir(env_empty).has_value());
    env_empty.xdg_data_home = "";
    env_empty.home = "";
    EXPECT_FALSE(resolve_default_state_dir(env_empty).has_value());
}

// -----------------------------------------------------------------------------
// 18. PersistsTorrentAndFastresumeAcrossRestart
// -----------------------------------------------------------------------------
TEST(EnginePersistenceTest, PersistsTorrentAndFastresumeAcrossRestart) {
    const ScopedDir root(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "persist_torrent");
    const auto seed_dir = root.path() / "seed";
    const auto dl_dir = root.path() / "dl";
    const auto state_dir = root.path() / "state";
    std::filesystem::create_directories(seed_dir);
    std::filesystem::create_directories(dl_dir);

    const auto gt = build_test_torrent_payload(
        seed_dir, "persist_tor", "payload.bin", 65536u, 16384);

    auto cfg_mgr = std::make_shared<config::ConfigManager>(
        make_test_config(dl_dir, 0));

    {
        auto seeder = start_loopback_seeder(gt, seed_dir);
        ASSERT_GT(seeder.port, 0u);

        verifier::Verifier verifier1;
        EngineDependencies deps1;
        deps1.config_mgr = cfg_mgr;
        deps1.verifier = &verifier1;

        EngineOptions opts1;
        opts1.alert_poll_interval = std::chrono::milliseconds(15);
        opts1.listen_interfaces_override = "127.0.0.1:0";
        opts1.outgoing_interfaces_override = "127.0.0.1";
        opts1.state_dir = state_dir;

        TorrentEngine engine1(deps1, opts1);
        ASSERT_TRUE(engine1.start().has_value());

        const auto add_res = engine1.add_torrent_base64(gt.base64);
        ASSERT_TRUE(add_res.has_value()) << add_res.error().message;
        ASSERT_TRUE(
            engine1.connect_peer(gt.canonical_id, "127.0.0.1", seeder.port)
                .has_value());

        const auto downloaded_file = dl_dir / gt.relative_file_path;
        ASSERT_TRUE(wait_until([&]() {
            const auto vst = verifier1.torrent_status(gt.canonical_id);
            const auto snaps = engine1.torrents_snapshot();
            std::error_code fec;
            return vst.has_value() && vst->verified_bytes == gt.expected_bytes &&
                   snaps.size() == 1u && snaps[0].progress >= 1.0 &&
                   std::filesystem::exists(downloaded_file, fec) &&
                   std::filesystem::file_size(downloaded_file, fec) ==
                       gt.expected_bytes;
        }));

        engine1.stop();
    }

    // Verify .torrent, .fastresume, .meta exist and no .tmp.* leftovers
    EXPECT_TRUE(std::filesystem::exists(state_dir / (gt.canonical_id + ".torrent")));
    EXPECT_TRUE(std::filesystem::exists(state_dir / (gt.canonical_id + ".fastresume")));
    EXPECT_TRUE(std::filesystem::exists(state_dir / (gt.canonical_id + ".meta")));
    for (const auto& entry : std::filesystem::directory_iterator(state_dir)) {
        EXPECT_EQ(entry.path().filename().string().find(".tmp."),
                  std::string::npos)
            << "Leftover temp file: " << entry.path();
    }

    // Restart engine #2 with NO seeder running
    verifier::Verifier verifier2;
    EngineDependencies deps2;
    deps2.config_mgr = cfg_mgr;
    deps2.verifier = &verifier2;

    EngineOptions opts2;
    opts2.alert_poll_interval = std::chrono::milliseconds(15);
    opts2.listen_interfaces_override = "127.0.0.1:0";
    opts2.outgoing_interfaces_override = "127.0.0.1";
    opts2.state_dir = state_dir;

    TorrentEngine engine2(deps2, opts2);
    ASSERT_TRUE(engine2.start().has_value());

    EXPECT_TRUE(engine2.has_torrent(gt.canonical_id));
    EXPECT_EQ(engine2.torrent_count(), 1u);

    ASSERT_TRUE(wait_until([&]() {
        const auto snaps = engine2.torrents_snapshot();
        return snaps.size() == 1u && snaps[0].id == gt.canonical_id &&
               snaps[0].progress >= 1.0 &&
               snaps[0].verified_bytes == gt.expected_bytes;
    }));

    const auto snaps = engine2.torrents_snapshot();
    ASSERT_EQ(snaps.size(), 1u);
    EXPECT_EQ(snaps[0].id, gt.canonical_id);
    EXPECT_EQ(snaps[0].name, "persist_tor");
    EXPECT_EQ(snaps[0].save_dir, dl_dir.string());
    EXPECT_DOUBLE_EQ(snaps[0].progress, 1.0);
    EXPECT_EQ(snaps[0].verified_bytes, gt.expected_bytes);
    EXPECT_FALSE(snaps[0].paused);

    const auto vst2 = verifier2.torrent_status(gt.canonical_id);
    ASSERT_TRUE(vst2.has_value());
    EXPECT_EQ(vst2->verified_bytes, gt.expected_bytes);

    engine2.stop();
}

TEST(EnginePersistenceTest,
     RestoresPausedAndAutoResumesWhenMissingSaveDirBecomesAvailable) {
    const ScopedDir root(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) /
        "persist_missing_save_dir");
    const auto seed_dir = root.path() / "seed";
    const auto dl_mount = root.path() / "ext_drive";
    const auto dl_mount_backing = root.path() / "ext_drive_unmounted";
    const auto dl_dir = dl_mount / "downloads";
    const auto state_dir = root.path() / "state";
    std::filesystem::create_directories(seed_dir);
    std::filesystem::create_directories(dl_dir);

    const auto gt = build_test_torrent_payload(
        seed_dir, "persist_missing", "payload.bin", 65536u, 16384);
    auto cfg_mgr = std::make_shared<config::ConfigManager>(
        make_test_config(dl_dir, 0));

    {
        auto seeder = start_loopback_seeder(gt, seed_dir);
        ASSERT_GT(seeder.port, 0u);

        verifier::Verifier verifier1;
        EngineDependencies deps1;
        deps1.config_mgr = cfg_mgr;
        deps1.verifier = &verifier1;

        EngineOptions opts1;
        opts1.alert_poll_interval = std::chrono::milliseconds(15);
        opts1.listen_interfaces_override = "127.0.0.1:0";
        opts1.outgoing_interfaces_override = "127.0.0.1";
        opts1.state_dir = state_dir;

        TorrentEngine engine1(deps1, opts1);
        ASSERT_TRUE(engine1.start().has_value());

        ASSERT_TRUE(engine1.add_torrent_base64(gt.base64).has_value());
        ASSERT_TRUE(
            engine1.connect_peer(gt.canonical_id, "127.0.0.1", seeder.port)
                .has_value());

        ASSERT_TRUE(wait_until([&]() {
            const auto vst = verifier1.torrent_status(gt.canonical_id);
            const auto snaps = engine1.torrents_snapshot();
            return vst.has_value() &&
                   vst->verified_bytes == gt.expected_bytes &&
                   snaps.size() == 1u && snaps[0].progress >= 1.0;
        }));

        engine1.stop();
    }

    const auto fastresume_path = state_dir / (gt.canonical_id + ".fastresume");
    ASSERT_TRUE(std::filesystem::exists(fastresume_path));
    const auto original_fastresume_size =
        std::filesystem::file_size(fastresume_path);

    // Simulate unmounted external drive by replacing the mount point with a
    // regular file so creating dl_dir fails even under elevated privileges.
    std::filesystem::rename(dl_mount, dl_mount_backing);
    {
        std::ofstream blocker(dl_mount, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(blocker.is_open());
        blocker << "unmounted";
    }

    diag::AlertRingBuffer alerts2;
    verifier::Verifier verifier2;
    EngineDependencies deps2;
    deps2.config_mgr = cfg_mgr;
    deps2.verifier = &verifier2;
    deps2.alerts = &alerts2;

    EngineOptions opts2;
    opts2.alert_poll_interval = std::chrono::milliseconds(15);
    opts2.disk_check_interval = std::chrono::milliseconds(30);
    opts2.listen_interfaces_override = "127.0.0.1:0";
    opts2.outgoing_interfaces_override = "127.0.0.1";
    opts2.state_dir = state_dir;

    TorrentEngine engine2(deps2, opts2);
    ASSERT_TRUE(engine2.start().has_value());

    EXPECT_TRUE(engine2.has_torrent(gt.canonical_id));
    EXPECT_EQ(engine2.torrent_count(), 1u);

    const auto snaps_missing = engine2.torrents_snapshot();
    ASSERT_EQ(snaps_missing.size(), 1u);
    EXPECT_EQ(snaps_missing[0].id, gt.canonical_id);
    EXPECT_TRUE(snaps_missing[0].paused);
    EXPECT_EQ(snaps_missing[0].verified_bytes, gt.expected_bytes);
    EXPECT_DOUBLE_EQ(snaps_missing[0].progress, 1.0);

    const auto manual_resume_while_missing =
        engine2.resume_torrent(gt.canonical_id);
    EXPECT_FALSE(manual_resume_while_missing.has_value());

    engine2.set_all_wans_down_pause(false);
    const auto snaps_after_wan_up = engine2.torrents_snapshot();
    ASSERT_EQ(snaps_after_wan_up.size(), 1u);
    EXPECT_TRUE(snaps_after_wan_up[0].paused);

    EXPECT_EQ(std::filesystem::file_size(fastresume_path),
              original_fastresume_size);

    // Remount the drive while the engine is running and verify auto-recovery.
    std::filesystem::remove(dl_mount);
    std::filesystem::rename(dl_mount_backing, dl_mount);

    ASSERT_TRUE(wait_until([&]() {
        const auto snaps = engine2.torrents_snapshot();
        return snaps.size() == 1u && !snaps[0].paused &&
               snaps[0].progress >= 1.0 &&
               snaps[0].verified_bytes == gt.expected_bytes;
    }));

    const auto recent_alerts = alerts2.recent_alerts(20);
    bool saw_unavailable = false;
    bool saw_recovered = false;
    for (const auto& a : recent_alerts) {
        if (a.code == "save_dir_unavailable") {
            saw_unavailable = true;
        } else if (a.code == "save_dir_recovered") {
            saw_recovered = true;
        }
    }
    EXPECT_TRUE(saw_unavailable);
    EXPECT_TRUE(saw_recovered);

    engine2.stop();
}

// -----------------------------------------------------------------------------
// 19. PersistsMagnetMetadataAndFastresumeAcrossRestart
// -----------------------------------------------------------------------------
TEST(EnginePersistenceTest, PersistsMagnetMetadataAndFastresumeAcrossRestart) {
    const ScopedDir root(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "persist_magnet");
    const auto seed_dir = root.path() / "seed";
    const auto dl_dir = root.path() / "dl";
    const auto state_dir = root.path() / "state";
    std::filesystem::create_directories(seed_dir);
    std::filesystem::create_directories(dl_dir);

    const auto gt = build_test_torrent_payload(
        seed_dir, "persist_mag", "data.bin", 32768u, 16384);
    auto cfg_mgr = std::make_shared<config::ConfigManager>(
        make_test_config(dl_dir, 0));

    // Part A: magnet receives metadata & downloads from loopback seeder, then restarts without seeder
    {
        auto seeder = start_loopback_seeder(gt, seed_dir);
        ASSERT_GT(seeder.port, 0u);

        verifier::Verifier verifier1;
        EngineDependencies deps1;
        deps1.config_mgr = cfg_mgr;
        deps1.verifier = &verifier1;

        EngineOptions opts1;
        opts1.alert_poll_interval = std::chrono::milliseconds(15);
        opts1.listen_interfaces_override = "127.0.0.1:0";
        opts1.outgoing_interfaces_override = "127.0.0.1";
        opts1.state_dir = state_dir;

        TorrentEngine engine1(deps1, opts1);
        ASSERT_TRUE(engine1.start().has_value());

        const auto add_res = engine1.add_magnet(gt.magnet_uri);
        ASSERT_TRUE(add_res.has_value()) << add_res.error().message;
        ASSERT_TRUE(
            engine1.connect_peer(gt.canonical_id, "127.0.0.1", seeder.port)
                .has_value());

        ASSERT_TRUE(wait_until([&]() {
            const auto vst = verifier1.torrent_status(gt.canonical_id);
            const auto snaps = engine1.torrents_snapshot();
            return vst.has_value() && vst->verified_bytes == gt.expected_bytes &&
                   snaps.size() == 1u && snaps[0].name == "persist_mag" &&
                   snaps[0].progress >= 1.0;
        }));

        engine1.stop();
    }

    EXPECT_TRUE(std::filesystem::exists(state_dir / (gt.canonical_id + ".torrent")));
    EXPECT_TRUE(std::filesystem::exists(state_dir / (gt.canonical_id + ".magnet")));
    EXPECT_TRUE(std::filesystem::exists(state_dir / (gt.canonical_id + ".fastresume")));
    EXPECT_TRUE(std::filesystem::exists(state_dir / (gt.canonical_id + ".meta")));

    {
        verifier::Verifier verifier2;
        EngineDependencies deps2;
        deps2.config_mgr = cfg_mgr;
        deps2.verifier = &verifier2;

        EngineOptions opts2;
        opts2.alert_poll_interval = std::chrono::milliseconds(15);
        opts2.listen_interfaces_override = "127.0.0.1:0";
        opts2.outgoing_interfaces_override = "127.0.0.1";
        opts2.state_dir = state_dir;

        TorrentEngine engine2(deps2, opts2);
        ASSERT_TRUE(engine2.start().has_value());

        EXPECT_TRUE(engine2.has_torrent(gt.canonical_id));
        ASSERT_TRUE(wait_until([&]() {
            const auto snaps = engine2.torrents_snapshot();
            return snaps.size() == 1u && snaps[0].progress >= 1.0 &&
                   snaps[0].verified_bytes == gt.expected_bytes;
        }));

        const auto snaps = engine2.torrents_snapshot();
        ASSERT_EQ(snaps.size(), 1u);
        EXPECT_EQ(snaps[0].name, "persist_mag");
        EXPECT_EQ(snaps[0].save_dir, dl_dir.string());
        EXPECT_DOUBLE_EQ(snaps[0].progress, 1.0);
        EXPECT_EQ(snaps[0].verified_bytes, gt.expected_bytes);

        engine2.stop();
    }

    // Part B: pre-metadata magnet (no peers) survives restart in downloading_metadata state
    const auto pre_state_dir = root.path() / "pre_state";
    const auto gt_pre = build_test_torrent_payload(
        seed_dir, "pre_meta_mag", "pre.bin", 16384u, 16384,
        "http://127.0.0.1:19999/announce");
    const std::string pre_magnet =
        "magnet:?xt=urn:btih:" + gt_pre.canonical_id +
        "&dn=pre_meta_mag&tr=http%3A%2F%2F127.0.0.1%3A19999%2Fannounce";

    {
        verifier::Verifier verifier3;
        EngineDependencies deps3;
        deps3.config_mgr = cfg_mgr;
        deps3.verifier = &verifier3;

        EngineOptions opts3;
        opts3.alert_poll_interval = std::chrono::milliseconds(15);
        opts3.listen_interfaces_override = "127.0.0.1:0";
        opts3.outgoing_interfaces_override = "127.0.0.1";
        opts3.state_dir = pre_state_dir;

        TorrentEngine engine3(deps3, opts3);
        ASSERT_TRUE(engine3.start().has_value());

        const auto add_pre = engine3.add_magnet(pre_magnet);
        ASSERT_TRUE(add_pre.has_value()) << add_pre.error().message;
        EXPECT_EQ(add_pre.value().name, "pre_meta_mag");
        EXPECT_TRUE(std::filesystem::exists(
            pre_state_dir / (gt_pre.canonical_id + ".magnet")));
        EXPECT_TRUE(std::filesystem::exists(
            pre_state_dir / (gt_pre.canonical_id + ".meta")));

        engine3.stop();
    }

    {
        verifier::Verifier verifier4;
        EngineDependencies deps4;
        deps4.config_mgr = cfg_mgr;
        deps4.verifier = &verifier4;

        EngineOptions opts4;
        opts4.alert_poll_interval = std::chrono::milliseconds(15);
        opts4.listen_interfaces_override = "127.0.0.1:0";
        opts4.outgoing_interfaces_override = "127.0.0.1";
        opts4.state_dir = pre_state_dir;

        TorrentEngine engine4(deps4, opts4);
        ASSERT_TRUE(engine4.start().has_value());

        EXPECT_TRUE(engine4.has_torrent(gt_pre.canonical_id));
        const auto snaps = engine4.torrents_snapshot();
        ASSERT_EQ(snaps.size(), 1u);
        EXPECT_EQ(snaps[0].id, gt_pre.canonical_id);
        EXPECT_EQ(snaps[0].state, "downloading_metadata");
        EXPECT_EQ(snaps[0].name, "pre_meta_mag");

        const auto details = engine4.torrent_details(gt_pre.canonical_id);
        ASSERT_TRUE(details.has_value());
        ASSERT_FALSE(details->trackers.empty());
        bool found_tracker = false;
        for (const auto& tr : details->trackers) {
            if (tr.url == "http://127.0.0.1:19999/announce") {
                found_tracker = true;
                break;
            }
        }
        EXPECT_TRUE(found_tracker);

        engine4.stop();
    }
}

// -----------------------------------------------------------------------------
// 20. PersistsPausedStateAndCleansUpOnRemove
// -----------------------------------------------------------------------------
TEST(EnginePersistenceTest, PersistsPausedStateAndCleansUpOnRemove) {
    const ScopedDir root(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "persist_paused");
    const auto seed_dir = root.path() / "seed";
    const auto dl_dir = root.path() / "dl";
    const auto state_dir = root.path() / "state";
    std::filesystem::create_directories(seed_dir);
    std::filesystem::create_directories(dl_dir);

    const auto gt = build_test_torrent_payload(
        seed_dir, "paused_tor", "file.bin", 32768u, 16384);
    auto cfg_mgr = std::make_shared<config::ConfigManager>(
        make_test_config(dl_dir, 0));

    {
        auto seeder = start_loopback_seeder(gt, seed_dir);
        ASSERT_GT(seeder.port, 0u);

        verifier::Verifier verifier1;
        EngineDependencies deps1;
        deps1.config_mgr = cfg_mgr;
        deps1.verifier = &verifier1;

        EngineOptions opts1;
        opts1.alert_poll_interval = std::chrono::milliseconds(15);
        opts1.listen_interfaces_override = "127.0.0.1:0";
        opts1.outgoing_interfaces_override = "127.0.0.1";
        opts1.state_dir = state_dir;

        TorrentEngine engine1(deps1, opts1);
        ASSERT_TRUE(engine1.start().has_value());

        ASSERT_TRUE(engine1.add_torrent_base64(gt.base64).has_value());
        ASSERT_TRUE(
            engine1.connect_peer(gt.canonical_id, "127.0.0.1", seeder.port)
                .has_value());
        ASSERT_TRUE(wait_until([&]() {
            const auto vst = verifier1.torrent_status(gt.canonical_id);
            return vst.has_value() && vst->verified_bytes == gt.expected_bytes;
        }));

        ASSERT_TRUE(engine1.pause_torrent(gt.canonical_id).has_value());
        ASSERT_TRUE(wait_until([&]() {
            const auto snaps = engine1.torrents_snapshot();
            return snaps.size() == 1u && snaps[0].paused;
        }));

        engine1.stop();
    }

    // Engine #2 restores torrent as user-paused, then resumes and removes it
    {
        verifier::Verifier verifier2;
        EngineDependencies deps2;
        deps2.config_mgr = cfg_mgr;
        deps2.verifier = &verifier2;

        EngineOptions opts2;
        opts2.alert_poll_interval = std::chrono::milliseconds(15);
        opts2.listen_interfaces_override = "127.0.0.1:0";
        opts2.outgoing_interfaces_override = "127.0.0.1";
        opts2.state_dir = state_dir;

        TorrentEngine engine2(deps2, opts2);
        ASSERT_TRUE(engine2.start().has_value());

        ASSERT_TRUE(engine2.has_torrent(gt.canonical_id));
        const auto snaps_paused = engine2.torrents_snapshot();
        ASSERT_EQ(snaps_paused.size(), 1u);
        EXPECT_TRUE(snaps_paused[0].paused);
        const auto vst2 = verifier2.torrent_status(gt.canonical_id);
        ASSERT_TRUE(vst2.has_value());
        EXPECT_TRUE(vst2->paused);

        ASSERT_TRUE(engine2.resume_torrent(gt.canonical_id).has_value());
        ASSERT_TRUE(wait_until([&]() {
            const auto snaps = engine2.torrents_snapshot();
            return snaps.size() == 1u && !snaps[0].paused;
        }));

        ASSERT_TRUE(engine2.remove_torrent(gt.canonical_id, false).has_value());
        EXPECT_FALSE(engine2.has_torrent(gt.canonical_id));
        EXPECT_FALSE(
            std::filesystem::exists(state_dir / (gt.canonical_id + ".fastresume")));
        EXPECT_FALSE(
            std::filesystem::exists(state_dir / (gt.canonical_id + ".torrent")));
        EXPECT_FALSE(
            std::filesystem::exists(state_dir / (gt.canonical_id + ".magnet")));
        EXPECT_FALSE(
            std::filesystem::exists(state_dir / (gt.canonical_id + ".meta")));

        engine2.stop();
    }

    // Engine #3 verifies removed torrent does not reappear
    {
        EngineDependencies deps3;
        deps3.config_mgr = cfg_mgr;

        EngineOptions opts3;
        opts3.alert_poll_interval = std::chrono::milliseconds(15);
        opts3.listen_interfaces_override = "127.0.0.1:0";
        opts3.outgoing_interfaces_override = "127.0.0.1";
        opts3.state_dir = state_dir;

        TorrentEngine engine3(deps3, opts3);
        ASSERT_TRUE(engine3.start().has_value());
        EXPECT_EQ(engine3.torrent_count(), 0u);
        EXPECT_FALSE(engine3.has_torrent(gt.canonical_id));
        engine3.stop();
    }
}

// -----------------------------------------------------------------------------
// 21. AllWansDownPauseDoesNotMarkUserPausedOnRestart
// -----------------------------------------------------------------------------
TEST(EnginePersistenceTest, AllWansDownPauseDoesNotMarkUserPausedOnRestart) {
    const ScopedDir root(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "persist_all_wans_down");
    const auto seed_dir = root.path() / "seed";
    const auto dl_dir = root.path() / "dl";
    const auto state_dir = root.path() / "state";
    std::filesystem::create_directories(seed_dir);
    std::filesystem::create_directories(dl_dir);

    const auto gt = build_test_torrent_payload(
        seed_dir, "wans_down_tor", "file.bin", 16384u, 16384);
    auto cfg_mgr = std::make_shared<config::ConfigManager>(
        make_test_config(dl_dir, 0));

    {
        verifier::Verifier verifier1;
        EngineDependencies deps1;
        deps1.config_mgr = cfg_mgr;
        deps1.verifier = &verifier1;

        EngineOptions opts1;
        opts1.alert_poll_interval = std::chrono::milliseconds(15);
        opts1.listen_interfaces_override = "127.0.0.1:0";
        opts1.outgoing_interfaces_override = "127.0.0.1";
        opts1.state_dir = state_dir;

        TorrentEngine engine1(deps1, opts1);
        ASSERT_TRUE(engine1.start().has_value());
        ASSERT_TRUE(engine1.add_torrent_base64(gt.base64).has_value());

        engine1.set_all_wans_down_pause(true);
        EXPECT_TRUE(engine1.all_wans_down_paused());
        ASSERT_TRUE(wait_until([&]() {
            const auto snaps = engine1.torrents_snapshot();
            return snaps.size() == 1u && snaps[0].paused;
        }));

        // Stop while all_wans_down_paused is active
        engine1.stop();
    }

    // Restart with WANs up (all_wans_down_paused == false)
    verifier::Verifier verifier2;
    EngineDependencies deps2;
    deps2.config_mgr = cfg_mgr;
    deps2.verifier = &verifier2;

    EngineOptions opts2;
    opts2.alert_poll_interval = std::chrono::milliseconds(15);
    opts2.listen_interfaces_override = "127.0.0.1:0";
    opts2.outgoing_interfaces_override = "127.0.0.1";
    opts2.state_dir = state_dir;

    TorrentEngine engine2(deps2, opts2);
    ASSERT_TRUE(engine2.start().has_value());

    EXPECT_FALSE(engine2.all_wans_down_paused());
    ASSERT_TRUE(engine2.has_torrent(gt.canonical_id));
    const auto snaps = engine2.torrents_snapshot();
    ASSERT_EQ(snaps.size(), 1u);
    EXPECT_FALSE(snaps[0].paused);

    const auto vst2 = verifier2.torrent_status(gt.canonical_id);
    ASSERT_TRUE(vst2.has_value());
    EXPECT_FALSE(vst2->paused);

    engine2.stop();
}

// -----------------------------------------------------------------------------
// 22. CorruptFastresumeFallsBackToTorrentOrSkipsGracefully
// -----------------------------------------------------------------------------
TEST(EnginePersistenceTest,
     CorruptFastresumeFallsBackToTorrentOrSkipsGracefully) {
    const ScopedDir root(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "corrupt_fastresume");
    const auto seed_dir = root.path() / "seed";
    const auto dl_dir = root.path() / "dl";
    std::filesystem::create_directories(seed_dir);
    std::filesystem::create_directories(dl_dir);

    const auto gt_main = build_test_torrent_payload(
        seed_dir, "good_tor", "good.bin", 16384u, 16384);
    const auto gt_other = build_test_torrent_payload(
        seed_dir, "other_tor", "other.bin", 16384u, 16384);
    auto cfg_mgr = std::make_shared<config::ConfigManager>(
        make_test_config(dl_dir, 0));

    // Generate genuine .torrent + .fastresume for gt_main and gt_other
    const auto state_main = root.path() / "state_main";
    const auto state_other = root.path() / "state_other";
    {
        EngineDependencies deps;
        deps.config_mgr = cfg_mgr;
        EngineOptions opts;
        opts.alert_poll_interval = std::chrono::milliseconds(15);
        opts.listen_interfaces_override = "127.0.0.1:0";
        opts.outgoing_interfaces_override = "127.0.0.1";
        opts.state_dir = state_main;

        TorrentEngine eng(deps, opts);
        ASSERT_TRUE(eng.start().has_value());
        ASSERT_TRUE(eng.add_torrent_base64(gt_main.base64).has_value());
        eng.stop();
    }
    {
        EngineDependencies deps;
        deps.config_mgr = cfg_mgr;
        EngineOptions opts;
        opts.alert_poll_interval = std::chrono::milliseconds(15);
        opts.listen_interfaces_override = "127.0.0.1:0";
        opts.outgoing_interfaces_override = "127.0.0.1";
        opts.state_dir = state_other;

        TorrentEngine eng(deps, opts);
        ASSERT_TRUE(eng.start().has_value());
        ASSERT_TRUE(eng.add_torrent_base64(gt_other.base64).has_value());
        eng.stop();
    }

    const auto fr_main = state_main / (gt_main.canonical_id + ".fastresume");
    const auto fr_other = state_other / (gt_other.canonical_id + ".fastresume");
    ASSERT_TRUE(std::filesystem::exists(fr_main));
    ASSERT_TRUE(std::filesystem::exists(fr_other));

    // Subtest A: corrupt bytes in .fastresume -> falls back to .torrent
    {
        std::ofstream ofs(fr_main, std::ios::binary | std::ios::trunc);
        ofs << "corrupt-not-bencode-data-12345";
    }
    {
        verifier::Verifier verifier;
        EngineDependencies deps;
        deps.config_mgr = cfg_mgr;
        deps.verifier = &verifier;
        EngineOptions opts;
        opts.alert_poll_interval = std::chrono::milliseconds(15);
        opts.listen_interfaces_override = "127.0.0.1:0";
        opts.outgoing_interfaces_override = "127.0.0.1";
        opts.state_dir = state_main;

        TorrentEngine eng(deps, opts);
        ASSERT_TRUE(eng.start().has_value());
        EXPECT_TRUE(eng.has_torrent(gt_main.canonical_id));
        const auto snaps = eng.torrents_snapshot();
        ASSERT_EQ(snaps.size(), 1u);
        EXPECT_EQ(snaps[0].name, "good_tor");
        eng.stop();
    }

    // Subtest B: mismatched infohash .fastresume -> falls back to .torrent
    std::filesystem::copy_file(
        fr_other, fr_main, std::filesystem::copy_options::overwrite_existing);

    // Also place completely corrupt/unrecoverable entries & stale .tmp.* in state_main
    const std::string bogus_id1(40, 'a');
    const std::string bogus_id2(40, 'b');
    {
        std::ofstream ofs(state_main / (bogus_id1 + ".fastresume"),
                          std::ios::binary | std::ios::trunc);
        ofs << "garbage_fastresume";
    }
    {
        std::ofstream ofs(state_main / (bogus_id2 + ".torrent"),
                          std::ios::binary | std::ios::trunc);
        ofs << "garbage_torrent";
    }
    const auto stale_tmp =
        state_main / (gt_main.canonical_id + ".fastresume.tmp.999.1");
    {
        std::ofstream ofs(stale_tmp, std::ios::binary | std::ios::trunc);
        ofs << "stale_tmp";
    }

    {
        verifier::Verifier verifier;
        EngineDependencies deps;
        deps.config_mgr = cfg_mgr;
        deps.verifier = &verifier;
        EngineOptions opts;
        opts.alert_poll_interval = std::chrono::milliseconds(15);
        opts.listen_interfaces_override = "127.0.0.1:0";
        opts.outgoing_interfaces_override = "127.0.0.1";
        opts.state_dir = state_main;

        TorrentEngine eng(deps, opts);
        ASSERT_TRUE(eng.start().has_value());
        EXPECT_TRUE(eng.has_torrent(gt_main.canonical_id));
        EXPECT_EQ(eng.torrent_count(), 1u);
        EXPECT_FALSE(eng.has_torrent(bogus_id1));
        EXPECT_FALSE(eng.has_torrent(bogus_id2));
        EXPECT_FALSE(std::filesystem::exists(stale_tmp));

        const auto snaps = eng.torrents_snapshot();
        ASSERT_EQ(snaps.size(), 1u);
        EXPECT_EQ(snaps[0].name, "good_tor");
        eng.stop();
    }
}

// -----------------------------------------------------------------------------
// 23. UpnpAndNatpmpDefaultsAndDynamicToggle
// -----------------------------------------------------------------------------
TEST(EngineTest, UpnpAndNatpmpDefaultsAndDynamicToggle) {
    const ScopedDir dir(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "upnp_natpmp");
    auto cfg_mgr = std::make_shared<config::ConfigManager>(
        make_test_config(dir.path(), 0));

    EngineOptions opts;
    EXPECT_FALSE(opts.enable_upnp);
    EXPECT_FALSE(opts.enable_natpmp);
    EXPECT_EQ(opts.disk_warn_free_bytes, 1073741824ULL);
    EXPECT_TRUE(opts.pause_on_disk_full);

    opts.alert_poll_interval = std::chrono::milliseconds(15);
    opts.listen_interfaces_override = "127.0.0.1:0";
    opts.outgoing_interfaces_override = "127.0.0.1";
    opts.disable_disk_io = true;

    EngineDependencies deps;
    deps.config_mgr = cfg_mgr;

    TorrentEngine engine(deps, opts);
    ASSERT_TRUE(engine.start().has_value());
    EXPECT_FALSE(engine.upnp_enabled());
    EXPECT_FALSE(engine.natpmp_enabled());

    config::GeneralConfig gcfg = cfg_mgr->snapshot().general;
    gcfg.enable_upnp = true;
    gcfg.enable_natpmp = true;
    engine.apply_general_policy(gcfg);
    EXPECT_TRUE(engine.upnp_enabled());
    EXPECT_TRUE(engine.natpmp_enabled());

    gcfg.enable_upnp = false;
    gcfg.enable_natpmp = false;
    engine.apply_general_policy(gcfg);
    EXPECT_FALSE(engine.upnp_enabled());
    EXPECT_FALSE(engine.natpmp_enabled());

    engine.stop();
}

// -----------------------------------------------------------------------------
// 24. QueryDiskStatusWalksAncestorsAndHandlesUnknown
// -----------------------------------------------------------------------------
TEST(EngineTest, QueryDiskStatusWalksAncestorsAndHandlesUnknown) {
    const ScopedDir dir(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "disk_query");

    const auto nested_missing = dir.path() / "does_not_exist" / "nested" / "dl";
    ASSERT_FALSE(std::filesystem::exists(nested_missing));

    const auto st = query_disk_status(nested_missing, 1024ULL);
    EXPECT_EQ(st.path, nested_missing.string());
    EXPECT_NE(st.status, "unknown");
    EXPECT_NE(st.state, DiskSpaceState::Unknown);
    EXPECT_GT(st.total_bytes, 0u);

    const auto empty_st = query_disk_status(std::filesystem::path{}, 1024ULL);
    EXPECT_EQ(empty_st.status, "unknown");
    EXPECT_EQ(empty_st.state, DiskSpaceState::Unknown);
    EXPECT_NE(empty_st.status, "full");
}

// -----------------------------------------------------------------------------
// 25. DiskSpaceStateMachineAlertsAutoPauseAndRecoveryHysteresis
// -----------------------------------------------------------------------------
TEST(EngineTest, DiskSpaceStateMachineAlertsAutoPauseAndRecoveryHysteresis) {
    const ScopedDir root(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "disk_state_machine");
    const auto seed_dir = root.path() / "seed";
    const auto dl_dir = root.path() / "dl";
    std::filesystem::create_directories(seed_dir);
    std::filesystem::create_directories(dl_dir);

    const auto gt = build_test_torrent_payload(
        seed_dir, "disk_tor", "file.bin", 16384u, 16384);
    auto cfg = make_test_config(dl_dir, 0);
    constexpr uint64_t kMiB = 1024ULL * 1024ULL;
    constexpr uint64_t kWarnBytes = 1000ULL * kMiB;
    cfg.general.disk_warn_free_bytes = kWarnBytes;
    cfg.general.pause_on_disk_full = true;
    auto cfg_mgr = std::make_shared<config::ConfigManager>(cfg);

    std::atomic<uint64_t> fake_avail_bytes{2000ULL * kMiB};
    std::atomic<bool> fake_unknown{false};
    std::mutex notif_mu;
    std::vector<platform::DesktopNotification> notifs;

    diag::AlertRingBuffer alerts(64);
    EngineDependencies deps;
    deps.config_mgr = cfg_mgr;
    deps.alerts = &alerts;
    deps.on_desktop_notify = [&](const platform::DesktopNotification& n) {
        std::lock_guard<std::mutex> lk(notif_mu);
        notifs.push_back(n);
    };
    deps.disk_status_probe = [&](const std::filesystem::path& p,
                                 uint64_t warn) -> DiskStatusSnapshot {
        DiskStatusSnapshot s{};
        s.path = p.string();
        s.warn_threshold_bytes = warn;
        if (fake_unknown.load()) {
            s.status = "unknown";
            s.state = DiskSpaceState::Unknown;
            s.error = "simulated probe error";
            return s;
        }
        const uint64_t avail = fake_avail_bytes.load();
        s.available_bytes = avail;
        s.total_bytes = 4000ULL * kMiB;
        if (avail < kDiskCriticalFreeBytes) {
            s.status = "full";
            s.state = DiskSpaceState::Full;
        } else if (warn > 0u && avail < warn) {
            s.status = "low";
            s.state = DiskSpaceState::Low;
        } else {
            s.status = "ok";
            s.state = DiskSpaceState::Ok;
        }
        return s;
    };

    EngineOptions opts;
    opts.alert_poll_interval = std::chrono::milliseconds(15);
    opts.disk_check_interval = std::chrono::milliseconds(5000);
    opts.listen_interfaces_override = "127.0.0.1:0";
    opts.outgoing_interfaces_override = "127.0.0.1";
    opts.disk_warn_free_bytes = kWarnBytes;
    opts.pause_on_disk_full = true;

    TorrentEngine engine(deps, opts);
    ASSERT_TRUE(engine.start().has_value());
    EXPECT_EQ(engine.disk_space_state(), DiskSpaceState::Ok);

    ASSERT_TRUE(engine.add_torrent_base64(gt.base64).has_value());
    ASSERT_TRUE(wait_until([&]() {
        const auto snaps = engine.torrents_snapshot();
        return snaps.size() == 1u && !snaps[0].paused;
    }));

    // Unknown probe while Ok must never trigger false Full or pause torrents.
    fake_unknown.store(true);
    engine.check_disk_space();
    EXPECT_EQ(engine.disk_space_state(), DiskSpaceState::Ok);
    EXPECT_FALSE(engine.torrents_snapshot()[0].paused);
    fake_unknown.store(false);

    // Ok -> Low
    fake_avail_bytes.store(500ULL * kMiB);
    engine.check_disk_space();
    EXPECT_EQ(engine.disk_space_state(), DiskSpaceState::Low);
    EXPECT_EQ(engine.disk_status().status, "low");
    EXPECT_FALSE(engine.torrents_snapshot()[0].paused);

    // Low -> Full (< 64 MiB) -> auto-pauses active downloading torrent
    fake_avail_bytes.store(32ULL * kMiB);
    engine.check_disk_space();
    EXPECT_EQ(engine.disk_space_state(), DiskSpaceState::Full);
    EXPECT_EQ(engine.disk_status().status, "full");
    ASSERT_TRUE(wait_until([&]() {
        const auto snaps = engine.torrents_snapshot();
        return snaps.size() == 1u && snaps[0].paused;
    }));

    // Hysteresis: 1050 MiB < 1000 MiB + 10% (1100 MiB) -> does not emit disk_space_ok yet
    fake_avail_bytes.store(1050ULL * kMiB);
    engine.check_disk_space();
    EXPECT_NE(engine.disk_space_state(), DiskSpaceState::Ok);
    EXPECT_TRUE(engine.torrents_snapshot()[0].paused);

    // Recovery: 1200 MiB >= 1100 MiB -> transitions to Ok, emits disk_space_ok,
    // and keeps disk-paused torrent paused.
    fake_avail_bytes.store(1200ULL * kMiB);
    engine.check_disk_space();
    EXPECT_EQ(engine.disk_space_state(), DiskSpaceState::Ok);
    EXPECT_EQ(engine.disk_status().status, "ok");
    EXPECT_TRUE(engine.torrents_snapshot()[0].paused);

    // Verify alert sequence
    const auto all_alerts = alerts.recent_alerts(0);
    auto has_alert = [&](std::string_view code) {
        return std::any_of(all_alerts.begin(), all_alerts.end(),
                           [&](const diag::AlertEntry& e) {
                               return e.code == code;
                           });
    };
    EXPECT_TRUE(has_alert("disk_space_low"));
    EXPECT_TRUE(has_alert("disk_space_full"));
    EXPECT_TRUE(has_alert("disk_space_ok"));

    {
        std::lock_guard<std::mutex> lk(notif_mu);
        auto has_notif = [&](std::string_view key,
                             platform::NotificationUrgency urg) {
            return std::any_of(notifs.begin(), notifs.end(),
                               [&](const platform::DesktopNotification& n) {
                                   return n.dedup_key == key &&
                                          n.urgency == urg;
                               });
        };
        EXPECT_TRUE(has_notif("disk_space_low",
                              platform::NotificationUrgency::Normal));
        EXPECT_TRUE(has_notif("disk_space_full",
                              platform::NotificationUrgency::Critical));
        EXPECT_TRUE(has_notif("disk_space_ok",
                              platform::NotificationUrgency::Normal));
    }

    // Manual resume works once space has recovered.
    ASSERT_TRUE(engine.resume_torrent(gt.canonical_id).has_value());
    ASSERT_TRUE(wait_until([&]() {
        const auto snaps = engine.torrents_snapshot();
        return snaps.size() == 1u && !snaps[0].paused;
    }));

    engine.stop();
}

// -----------------------------------------------------------------------------
// 26. TorrentFinishedAlertDispatchesDesktopNotification
// -----------------------------------------------------------------------------
TEST(EngineTest, TorrentFinishedAlertDispatchesDesktopNotification) {
    const ScopedDir root(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "finished_notify");
    const auto seed_dir = root.path() / "seed";
    const auto dl_dir = root.path() / "dl";
    std::filesystem::create_directories(seed_dir);
    std::filesystem::create_directories(dl_dir);

    const auto gt = build_test_torrent_payload(
        seed_dir, "done_tor", "payload.bin", 32768u, 16384);
    auto seeder = start_loopback_seeder(gt, seed_dir);
    ASSERT_NE(seeder.port, 0u);

    auto cfg_mgr = std::make_shared<config::ConfigManager>(
        make_test_config(dl_dir, 0));

    std::mutex notif_mu;
    std::vector<platform::DesktopNotification> notifs;

    EngineDependencies deps;
    deps.config_mgr = cfg_mgr;
    deps.on_desktop_notify = [&](const platform::DesktopNotification& n) {
        std::lock_guard<std::mutex> lk(notif_mu);
        notifs.push_back(n);
    };

    EngineOptions opts;
    opts.alert_poll_interval = std::chrono::milliseconds(15);
    opts.listen_interfaces_override = "127.0.0.1:0";
    opts.outgoing_interfaces_override = "127.0.0.1";

    TorrentEngine engine(deps, opts);
    ASSERT_TRUE(engine.start().has_value());
    ASSERT_TRUE(engine.add_torrent_base64(gt.base64).has_value());
    ASSERT_TRUE(engine.connect_peer(gt.canonical_id, "127.0.0.1", seeder.port)
                    .has_value());

    const std::string expected_key = "done:" + gt.canonical_id;
    ASSERT_TRUE(wait_until([&]() {
        std::lock_guard<std::mutex> lk(notif_mu);
        return std::any_of(notifs.begin(), notifs.end(),
                           [&](const platform::DesktopNotification& n) {
                               return n.dedup_key == expected_key;
                           });
    }, std::chrono::seconds(15)));

    engine.stop();
}

// -----------------------------------------------------------------------------
// 27. LinkLocalOnlyIpv6InterfaceDoesNotInvokeApplyWanRoute
// -----------------------------------------------------------------------------
TEST(EngineTest, LinkLocalOnlyIpv6InterfaceDoesNotInvokeApplyWanRoute) {
    const ScopedDir root(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "link_local_v6");

    auto cfg = make_test_config(root.path(), 0);
    cfg.health.probe_targets = {"127.0.0.1:80", "[fd00:9999::10]:19010"};
    cfg.interfaces["wan0"].enabled = true;
    cfg.interfaces["veth_ll"].enabled = true;
    auto cfg_mgr = std::make_shared<config::ConfigManager>(cfg);

    platform::PlatformInterfaceInfo veth_ll =
        make_eth_iface("veth_ll", 3, "", "");
    veth_ll.ipv6_addrs.push_back({"fe80::1", 64});

    auto net_state = std::make_shared<SharedNetDiscoveryState>();
    net_state->set_interfaces({
        make_eth_iface("wan0", 2, "127.0.0.1"),
        veth_ll,
    });

    net_discover::NetDiscoveryOptions nd_opts;
    nd_opts.poll_interval_ms = 0;
    nd_opts.detect_host_manager = false;
    net_discover::NetDiscover net_discover(
        std::make_unique<FakeNetDiscoveryProxy>(net_state), cfg_mgr, nullptr,
        nullptr, nullptr, nd_opts);
    ASSERT_TRUE(net_discover.start().has_value());

    const auto ll_disc_before = net_discover.find_interface("veth_ll");
    ASSERT_TRUE(ll_disc_before.has_value());
    EXPECT_FALSE(ll_disc_before->is_eligible_wan);

    auto probe_tx = std::make_shared<FakeProbeTransport>();
    probe_tx->set_behavior("wan0", true, 5.0);
    probe_tx->set_behavior("veth_ll", true, 5.0);
    health_mon::HealthMonitorOptions hm_opts;
    hm_opts.run_initial_probe_on_start = false;
    hm_opts.warmup_duration_override_ms = 0;
    health_mon::HealthMonitor health_mon(
        probe_tx, cfg_mgr, nullptr, nullptr, hm_opts,
        std::make_shared<FakeNetDiscoveryProxy>(net_state));
    ASSERT_TRUE(health_mon.start().has_value());
    ASSERT_TRUE(health_mon.probe_once().has_value());

    MockRouteController route_ctrl;
    MockAntiLeakController antileak_ctrl;

    EngineDependencies deps;
    deps.config_mgr = cfg_mgr;
    deps.net_discover = &net_discover;
    deps.health_mon = &health_mon;
    deps.route_ctrl = &route_ctrl;
    deps.antileak_ctrl = &antileak_ctrl;

    EngineOptions opts;
    opts.alert_poll_interval = std::chrono::milliseconds(15);
    opts.disable_disk_io = true;

    TorrentEngine engine(deps, opts);
    ASSERT_TRUE(engine.start().has_value());

    EXPECT_TRUE(route_ctrl.has_applied("wan0"));
    EXPECT_FALSE(route_ctrl.has_applied("veth_ll"));
    const int pre_v6_calls = route_ctrl.apply_calls;
    EXPECT_EQ(pre_v6_calls, 2);

    EXPECT_TRUE(antileak_ctrl.allows_wan("wan0"));
    EXPECT_FALSE(antileak_ctrl.allows_wan("veth_ll"));
    EXPECT_FALSE(antileak_ctrl.allows_extra("veth_ll"));
    EXPECT_TRUE(antileak_ctrl.denies_wan("veth_ll"));

    EXPECT_EQ(engine.current_listen_interfaces(), "127.0.0.1:0");
    EXPECT_EQ(engine.current_outgoing_interfaces(), "127.0.0.1");
    EXPECT_EQ(engine.current_listen_interfaces().find("veth_ll"),
              std::string::npos);
    EXPECT_EQ(engine.current_listen_interfaces().find("fe80::1"),
              std::string::npos);
    EXPECT_EQ(engine.current_outgoing_interfaces().find("veth_ll"),
              std::string::npos);
    EXPECT_EQ(engine.current_outgoing_interfaces().find("fe80::1"),
              std::string::npos);

    // Adding a usable non-link-local IPv6 address makes veth_ll route-ready
    // and moves it out of denied_native_ids into allowed_wans.
    veth_ll.ipv6_addrs.push_back({"fd00:201::2", 64});
    net_state->set_interfaces({
        make_eth_iface("wan0", 2, "127.0.0.1"),
        veth_ll,
    });
    ASSERT_TRUE(net_discover.refresh().has_value());
    const auto ll_disc_after = net_discover.find_interface("veth_ll");
    ASSERT_TRUE(ll_disc_after.has_value());
    EXPECT_TRUE(ll_disc_after->is_eligible_wan);

    ASSERT_TRUE(health_mon.probe_once().has_value());
    engine.sync_wan_network_policy();

    EXPECT_TRUE(route_ctrl.has_applied("veth_ll"));
    EXPECT_GT(route_ctrl.apply_calls, pre_v6_calls);
    {
        std::lock_guard<std::mutex> lk(route_ctrl.mutex_);
        const auto it = route_ctrl.applied.find("veth_ll");
        ASSERT_NE(it, route_ctrl.applied.end());
        ASSERT_TRUE(it->second.ipv6_cidr.has_value());
        EXPECT_EQ(it->second.ipv6_cidr->address, "fd00:201::2");
    }
    EXPECT_FALSE(antileak_ctrl.denies_wan("veth_ll"));
    EXPECT_TRUE(antileak_ctrl.allows_wan("veth_ll"));
    EXPECT_NE(engine.current_listen_interfaces().find("[fd00:201::2]:0"),
              std::string::npos);
    EXPECT_NE(engine.current_outgoing_interfaces().find("fd00:201::2"),
              std::string::npos);

    engine.stop();
    health_mon.stop();
    net_discover.stop();
}

// -----------------------------------------------------------------------------
// 28. LinkLocalOnlySoleInterfaceTriggersZeroWanLockdownAndRecovers
// -----------------------------------------------------------------------------
TEST(EngineTest, LinkLocalOnlySoleInterfaceTriggersZeroWanLockdownAndRecovers) {
    const ScopedDir root(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) /
        "link_local_sole_lockdown");
    const auto seed_dir = root.path() / "seed";
    const auto dl_dir = root.path() / "dl";
    std::filesystem::create_directories(seed_dir);
    std::filesystem::create_directories(dl_dir);

    const auto gt = build_test_torrent_payload(
        seed_dir, "ll_lockdown_tor", "payload.bin", 16384u, 16384);
    auto seeder = start_loopback_seeder(gt, seed_dir);
    ASSERT_NE(seeder.port, 0u);

    auto cfg = make_test_config(dl_dir, 0);
    cfg.health.probe_targets = {"[fd00:9999::10]:19010"};
    cfg.interfaces["veth_ll"].enabled = true;
    auto cfg_mgr = std::make_shared<config::ConfigManager>(cfg);

    platform::PlatformInterfaceInfo veth_ll =
        make_eth_iface("veth_ll", 3, "", "");
    veth_ll.ipv6_addrs.push_back({"fe80::1", 64});

    auto net_state = std::make_shared<SharedNetDiscoveryState>();
    net_state->set_interfaces({veth_ll});

    net_discover::NetDiscoveryOptions nd_opts;
    nd_opts.poll_interval_ms = 0;
    nd_opts.detect_host_manager = false;
    net_discover::NetDiscover net_discover(
        std::make_unique<FakeNetDiscoveryProxy>(net_state), cfg_mgr, nullptr,
        nullptr, nullptr, nd_opts);
    ASSERT_TRUE(net_discover.start().has_value());

    const auto ll_disc_before = net_discover.find_interface("veth_ll");
    ASSERT_TRUE(ll_disc_before.has_value());
    EXPECT_FALSE(ll_disc_before->is_eligible_wan);

    auto probe_tx = std::make_shared<FakeProbeTransport>();
    probe_tx->set_behavior("veth_ll", true, 5.0);
    health_mon::HealthMonitorOptions hm_opts;
    hm_opts.run_initial_probe_on_start = false;
    hm_opts.warmup_duration_override_ms = 0;
    health_mon::HealthMonitor health_mon(
        probe_tx, cfg_mgr, nullptr, nullptr, hm_opts,
        std::make_shared<FakeNetDiscoveryProxy>(net_state));
    ASSERT_TRUE(health_mon.start().has_value());
    ASSERT_TRUE(health_mon.probe_once().has_value());

    MockRouteController route_ctrl;
    MockAntiLeakController antileak_ctrl;

    EngineDependencies deps;
    deps.config_mgr = cfg_mgr;
    deps.net_discover = &net_discover;
    deps.health_mon = &health_mon;
    deps.route_ctrl = &route_ctrl;
    deps.antileak_ctrl = &antileak_ctrl;

    EngineOptions opts;
    opts.alert_poll_interval = std::chrono::milliseconds(15);

    TorrentEngine engine(deps, opts);
    ASSERT_TRUE(engine.start().has_value());

    // 0-WAN lockdown: veth_ll is ineligible, denied, not in allowed_wans, and
    // never appears in listen_interfaces or outgoing_interfaces.
    EXPECT_EQ(route_ctrl.apply_calls, 0);
    EXPECT_FALSE(route_ctrl.has_applied("veth_ll"));
    EXPECT_TRUE(antileak_ctrl.denies_wan("veth_ll"));
    EXPECT_FALSE(antileak_ctrl.allows_wan("veth_ll"));
    EXPECT_FALSE(antileak_ctrl.allows_extra("veth_ll"));
    {
        std::lock_guard<std::mutex> lk(antileak_ctrl.mutex_);
        EXPECT_TRUE(antileak_ctrl.last_policy.allowed_wans.empty());
    }
    EXPECT_EQ(engine.current_listen_interfaces(), "127.0.0.1:0");
    EXPECT_TRUE(engine.current_outgoing_interfaces().empty());
    EXPECT_EQ(engine.current_listen_interfaces().find("veth_ll"),
              std::string::npos);

    // Incoming TCP disabled under 0-WAN lockdown.
    if (const uint16_t lp = engine.listen_port(); lp > 0u) {
        lt::io_context probe_ios;
        boost::asio::ip::tcp::socket sock(probe_ios);
        boost::asio::steady_timer timer(probe_ios);
        bool timed_out = false;
        boost::system::error_code conn_ec;
        boost::system::error_code read_ec;
        std::size_t bytes_read = 0;
        std::array<uint8_t, 68> hs_out{};
        hs_out[0] = 19u;
        std::memcpy(hs_out.data() + 1, "BitTorrent protocol", 19);
        std::array<uint8_t, 68> hs_in{};

        const boost::asio::ip::tcp::endpoint ep(
            lt::make_address("127.0.0.1"), lp);
        timer.expires_after(std::chrono::milliseconds(500));
        timer.async_wait([&](const boost::system::error_code& tec) {
            if (!tec) {
                timed_out = true;
                boost::system::error_code ignored;
                sock.close(ignored);
            }
        });
        sock.async_connect(ep, [&](const boost::system::error_code& ec) {
            conn_ec = ec;
            if (ec) {
                timer.cancel();
                return;
            }
            boost::asio::async_write(
                sock, boost::asio::buffer(hs_out),
                [&](const boost::system::error_code& wec, std::size_t) {
                    if (wec) {
                        read_ec = wec;
                        timer.cancel();
                        return;
                    }
                    sock.async_read_some(
                        boost::asio::buffer(hs_in),
                        [&](const boost::system::error_code& rec,
                            std::size_t n) {
                            read_ec = rec;
                            bytes_read = n;
                            timer.cancel();
                        });
                });
        });
        probe_ios.run();
        EXPECT_FALSE(timed_out);
        EXPECT_EQ(bytes_read, 0u);
        EXPECT_TRUE(static_cast<bool>(conn_ec) || static_cast<bool>(read_ec));
    }

    // Outgoing TCP disabled under 0-WAN lockdown: peer connection never opens.
    ASSERT_TRUE(engine.add_torrent_base64(gt.base64).has_value());
    ASSERT_TRUE(engine.connect_peer(gt.canonical_id, "127.0.0.1", seeder.port)
                    .has_value());
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    {
        const auto snaps = engine.torrents_snapshot();
        ASSERT_EQ(snaps.size(), 1u);
        EXPECT_EQ(snaps[0].active_peers, 0u);
        EXPECT_EQ(snaps[0].verified_bytes, 0u);
        EXPECT_EQ(seeder.handle.status().num_peers, 0);
    }

    // Adding a usable IPv6 address flips veth_ll to eligible, applies its route,
    // and moves it out of denied_native_ids into allowed_wans.
    veth_ll.ipv6_addrs.push_back({"fd00:201::2", 64});
    net_state->set_interfaces({veth_ll});
    ASSERT_TRUE(net_discover.refresh().has_value());
    const auto ll_disc_after = net_discover.find_interface("veth_ll");
    ASSERT_TRUE(ll_disc_after.has_value());
    EXPECT_TRUE(ll_disc_after->is_eligible_wan);

    ASSERT_TRUE(health_mon.probe_once().has_value());
    engine.sync_wan_network_policy();

    EXPECT_TRUE(route_ctrl.has_applied("veth_ll"));
    {
        std::lock_guard<std::mutex> lk(route_ctrl.mutex_);
        const auto it = route_ctrl.applied.find("veth_ll");
        ASSERT_NE(it, route_ctrl.applied.end());
        ASSERT_TRUE(it->second.ipv6_cidr.has_value());
        EXPECT_EQ(it->second.ipv6_cidr->address, "fd00:201::2");
    }
    EXPECT_FALSE(antileak_ctrl.denies_wan("veth_ll"));
    EXPECT_TRUE(antileak_ctrl.allows_wan("veth_ll"));
    EXPECT_EQ(engine.current_listen_interfaces(), "[fd00:201::2]:0");
    EXPECT_EQ(engine.current_outgoing_interfaces(), "fd00:201::2");

    engine.stop();
    health_mon.stop();
    net_discover.stop();
}

// -----------------------------------------------------------------------------
// 29. NonLinuxSocketBinderDeviceIdFormattingAndPolicyFallback
// -----------------------------------------------------------------------------
class FakeOsSocketBinder final : public platform::ISocketBinder {
public:
    explicit FakeOsSocketBinder(platform::PlatformCapabilities caps)
        : caps_(std::move(caps)) {}

    common::Result<void> bind_socket_to_interface(
        platform::NativeSocket,
        platform::AddressFamily,
        std::string_view,
        uint32_t,
        std::string_view) override {
        return common::Result<void>::ok();
    }

    std::string format_libtorrent_device_id(
        const platform::PlatformInterfaceInfo& iface) const override {
        return !iface.native_id.empty() ? iface.native_id : iface.name;
    }

    platform::PlatformCapabilities capabilities() const override {
        return caps_;
    }

private:
    platform::PlatformCapabilities caps_{};
};

class FakeSingleCounters final : public platform::IBwCounters {
public:
    std::vector<platform::InterfaceCounters> rows{};

    common::Result<platform::InterfaceCounters> read_counters(
        std::string_view iface_native_id) override {
        for (const auto& r : rows) {
            if (r.native_id == iface_native_id) {
                return common::Result<platform::InterfaceCounters>::ok(r);
            }
        }
        return common::Result<platform::InterfaceCounters>::err(
            ENODEV, "not found");
    }

    common::Result<std::vector<platform::InterfaceCounters>>
    read_all_counters() override {
        return common::Result<std::vector<platform::InterfaceCounters>>::ok(rows);
    }
};

TEST(EngineTest, WindowsAndMacOsDeviceIdEndpointFormattingAndPolicyFallback) {
    const ScopedDir root(
        std::filesystem::path(JUMPUP_TEST_SCRATCH_DIR) / "win_mac_device_ids");
    const auto dl_dir = root.path() / "dl";
    std::filesystem::create_directories(dl_dir);

    // 1. Windows ISocketBinder: {GUID} emitted for both IPv4+IPv6 and IPv6-only
    {
        const std::string win_guid = "{12345678-1234-1234-1234-1234567890AB}";
        const std::string win_v6_guid = "{ABCDEF12-1234-1234-1234-1234567890AB}";

        auto cfg = make_test_config(dl_dir, 0);
        cfg.health.probe_targets = {"127.0.0.1:19010", "[fd00:9999::10]:19010"};
        // Key policy by native_id for wan1 and by display name for wan2 to
        // verify fallback across NetDiscover, HealthMonitor, and BwMeter.
        cfg.interfaces[win_guid].enabled = true;
        cfg.interfaces[win_guid].is_metered = true;
        cfg.interfaces[win_guid].metered_limit_bytes = 4096u;
        cfg.interfaces["Ethernet 2"].enabled = true;
        auto cfg_mgr = std::make_shared<config::ConfigManager>(cfg);

        auto eth1 = make_eth_iface("Local Area Connection* 10", 11, "127.0.0.1");
        eth1.native_id = win_guid;
        eth1.ipv6_addrs.push_back({"fd00:201::2", 64});

        auto eth2 = make_eth_iface("Ethernet 2", 12, "");
        eth2.native_id = win_v6_guid;
        eth2.ipv6_addrs.push_back({"fd00:202::2", 64});

        auto net_state = std::make_shared<SharedNetDiscoveryState>();
        net_state->set_interfaces({eth1, eth2});

        net_discover::NetDiscoveryOptions nd_opts;
        nd_opts.poll_interval_ms = 0;
        nd_opts.detect_host_manager = false;
        net_discover::NetDiscover net_discover(
            std::make_unique<FakeNetDiscoveryProxy>(net_state), cfg_mgr, nullptr,
            nullptr, nullptr, nd_opts);
        ASSERT_TRUE(net_discover.start().has_value());

        const auto d1 = net_discover.find_interface(win_guid);
        ASSERT_TRUE(d1.has_value());
        EXPECT_TRUE(d1->policy.is_metered);
        EXPECT_EQ(d1->policy.metered_limit_bytes, 4096u);

        auto probe_tx = std::make_shared<FakeProbeTransport>();
        probe_tx->set_behavior(win_guid, true, 5.0);
        probe_tx->set_behavior(win_v6_guid, true, 5.0);
        health_mon::HealthMonitorOptions hm_opts;
        hm_opts.run_initial_probe_on_start = false;
        hm_opts.warmup_duration_override_ms = 0;
        health_mon::HealthMonitor health_mon(
            probe_tx, cfg_mgr, nullptr, nullptr, hm_opts,
            std::make_shared<FakeNetDiscoveryProxy>(net_state));
        ASSERT_TRUE(health_mon.start().has_value());
        ASSERT_TRUE(health_mon.probe_once().has_value());

        const auto h1 = health_mon.interface_health(win_guid);
        ASSERT_TRUE(h1.has_value());
        EXPECT_EQ(h1->state, common::WanState::UP_HEALTHY);

        auto counters = std::make_shared<FakeSingleCounters>();
        counters->rows = {
            platform::InterfaceCounters{
                win_guid, 11, 100, 200, 1, 1, 0, 0, 0, 0,
                std::chrono::steady_clock::now()},
        };
        bw_meter::BwMeterOptions bw_opts;
        bw_opts.sample_interval_ms = 0;
        bw_meter::BwMeter bw_meter(counters, cfg_mgr, nullptr, nullptr, bw_opts);
        bw_meter.on_interfaces_updated({eth1, eth2});
        ASSERT_TRUE(bw_meter.sample_once().has_value());
        const auto bw1 = bw_meter.interface_snapshot(win_guid);
        ASSERT_TRUE(bw1.has_value());
        EXPECT_TRUE(bw1->is_metered);
        EXPECT_EQ(bw1->metered_limit_bytes, 4096u);

        platform::PlatformCapabilities win_caps{};
        win_caps.os = platform::PlatformOs::Windows;
        win_caps.os_name = "windows";
        win_caps.pbr_supported = false;
        win_caps.socket_bind_supported = true;
        FakeOsSocketBinder win_binder(win_caps);

        EngineDependencies deps;
        deps.config_mgr = cfg_mgr;
        deps.net_discover = &net_discover;
        deps.health_mon = &health_mon;
        deps.bw_meter = &bw_meter;
        deps.socket_binder = &win_binder;

        EngineOptions opts;
        opts.alert_poll_interval = std::chrono::milliseconds(15);
        opts.disable_disk_io = true;

        TorrentEngine engine(deps, opts);
        ASSERT_TRUE(engine.start().has_value());

        // eth1 is metered while eth2 is non-metered, so listen_interfaces
        // selects only non-metered eth2 while outgoing_interfaces carries both.
        EXPECT_EQ(engine.current_listen_interfaces().find(win_guid),
                  std::string::npos);
        EXPECT_NE(engine.current_listen_interfaces().find(win_v6_guid + ":0"),
                  std::string::npos);
        EXPECT_NE(engine.current_outgoing_interfaces().find(win_guid),
                  std::string::npos);
        EXPECT_NE(engine.current_outgoing_interfaces().find(win_v6_guid),
                  std::string::npos);
        EXPECT_EQ(engine.current_outgoing_interfaces().find("127.0.0.1"),
                  std::string::npos);
        EXPECT_EQ(engine.current_outgoing_interfaces().find("fd00:202::2"),
                  std::string::npos);

        // Switching eth1 to non-metered puts its {GUID}:0 into listen_interfaces.
        cfg.interfaces[win_guid].is_metered = false;
        ASSERT_TRUE(cfg_mgr->replace_config(cfg).has_value());
        engine.sync_wan_network_policy();
        EXPECT_NE(engine.current_listen_interfaces().find(win_guid + ":0"),
                  std::string::npos);

        engine.stop();
        health_mon.stop();
        net_discover.stop();
    }

    // 2. macOS ISocketBinder: enX for IPv4/dual-stack, normalized global IPv6
    // literal for IPv6-only WANs.
    {
        auto cfg = make_test_config(dl_dir, 0);
        cfg.health.probe_targets = {"127.0.0.1:19010", "[fd00:9999::10]:19010"};
        cfg.interfaces["USB 10/100/1000 LAN"].enabled = true;
        cfg.interfaces["en8"].enabled = true;
        auto cfg_mgr = std::make_shared<config::ConfigManager>(cfg);

        auto mac_v4 = make_eth_iface("USB 10/100/1000 LAN", 21, "127.0.0.1");
        mac_v4.native_id = "en7";
        mac_v4.ipv6_addrs.push_back({"fd00:201::2", 64});

        auto mac_v6 = make_eth_iface("Thunderbolt Ethernet", 22, "");
        mac_v6.native_id = "en8";
        mac_v6.ipv6_addrs.push_back({"fe80::1", 64});
        mac_v6.ipv6_addrs.push_back({"fd00:202::2", 64});

        auto net_state = std::make_shared<SharedNetDiscoveryState>();
        net_state->set_interfaces({mac_v4, mac_v6});

        net_discover::NetDiscoveryOptions nd_opts;
        nd_opts.poll_interval_ms = 0;
        nd_opts.detect_host_manager = false;
        net_discover::NetDiscover net_discover(
            std::make_unique<FakeNetDiscoveryProxy>(net_state), cfg_mgr, nullptr,
            nullptr, nullptr, nd_opts);
        ASSERT_TRUE(net_discover.start().has_value());

        auto probe_tx = std::make_shared<FakeProbeTransport>();
        probe_tx->set_behavior("en7", true, 5.0);
        probe_tx->set_behavior("en8", true, 5.0);
        health_mon::HealthMonitorOptions hm_opts;
        hm_opts.run_initial_probe_on_start = false;
        hm_opts.warmup_duration_override_ms = 0;
        health_mon::HealthMonitor health_mon(
            probe_tx, cfg_mgr, nullptr, nullptr, hm_opts,
            std::make_shared<FakeNetDiscoveryProxy>(net_state));
        ASSERT_TRUE(health_mon.start().has_value());
        ASSERT_TRUE(health_mon.probe_once().has_value());

        platform::PlatformCapabilities mac_caps{};
        mac_caps.os = platform::PlatformOs::MacOs;
        mac_caps.os_name = "macos";
        mac_caps.pbr_supported = false;
        mac_caps.socket_bind_supported = true;
        FakeOsSocketBinder mac_binder(mac_caps);

        EngineDependencies deps;
        deps.config_mgr = cfg_mgr;
        deps.net_discover = &net_discover;
        deps.health_mon = &health_mon;
        deps.socket_binder = &mac_binder;

        EngineOptions opts;
        opts.alert_poll_interval = std::chrono::milliseconds(15);
        opts.disable_disk_io = true;

        TorrentEngine engine(deps, opts);
        ASSERT_TRUE(engine.start().has_value());

        const std::string listen = engine.current_listen_interfaces();
        const std::string outgoing = engine.current_outgoing_interfaces();
        EXPECT_NE(listen.find("en7:0"), std::string::npos);
        EXPECT_NE(listen.find("[fd00:202::2]:0"), std::string::npos);
        EXPECT_EQ(listen.find("en8:0"), std::string::npos);
        EXPECT_EQ(listen.find("fe80::1"), std::string::npos);

        EXPECT_NE(outgoing.find("en7"), std::string::npos);
        EXPECT_NE(outgoing.find("fd00:202::2"), std::string::npos);
        EXPECT_EQ(outgoing.find("en8"), std::string::npos);
        EXPECT_EQ(outgoing.find("fe80::1"), std::string::npos);
        EXPECT_EQ(outgoing.find("127.0.0.1"), std::string::npos);

        engine.stop();
        health_mon.stop();
        net_discover.stop();
    }

    // 3. Linux ISocketBinder (pbr_supported=true) still emits IP literals.
    {
        auto cfg = make_test_config(dl_dir, 0);
        cfg.interfaces["wan0"].enabled = true;
        auto cfg_mgr = std::make_shared<config::ConfigManager>(cfg);

        auto eth = make_eth_iface("wan0", 31, "127.0.0.1");
        auto net_state = std::make_shared<SharedNetDiscoveryState>();
        net_state->set_interfaces({eth});

        net_discover::NetDiscoveryOptions nd_opts;
        nd_opts.poll_interval_ms = 0;
        nd_opts.detect_host_manager = false;
        net_discover::NetDiscover net_discover(
            std::make_unique<FakeNetDiscoveryProxy>(net_state), cfg_mgr, nullptr,
            nullptr, nullptr, nd_opts);
        ASSERT_TRUE(net_discover.start().has_value());

        auto probe_tx = std::make_shared<FakeProbeTransport>();
        probe_tx->set_behavior("wan0", true, 5.0);
        health_mon::HealthMonitorOptions hm_opts;
        hm_opts.run_initial_probe_on_start = false;
        hm_opts.warmup_duration_override_ms = 0;
        health_mon::HealthMonitor health_mon(
            probe_tx, cfg_mgr, nullptr, nullptr, hm_opts,
            std::make_shared<FakeNetDiscoveryProxy>(net_state));
        ASSERT_TRUE(health_mon.start().has_value());
        ASSERT_TRUE(health_mon.probe_once().has_value());

        platform::PlatformCapabilities linux_caps{};
        linux_caps.os = platform::PlatformOs::Linux;
        linux_caps.os_name = "linux";
        linux_caps.pbr_supported = true;
        linux_caps.socket_bind_supported = true;
        FakeOsSocketBinder linux_binder(linux_caps);

        EngineDependencies deps;
        deps.config_mgr = cfg_mgr;
        deps.net_discover = &net_discover;
        deps.health_mon = &health_mon;
        deps.socket_binder = &linux_binder;

        EngineOptions opts;
        opts.alert_poll_interval = std::chrono::milliseconds(15);
        opts.disable_disk_io = true;

        TorrentEngine engine(deps, opts);
        ASSERT_TRUE(engine.start().has_value());

        EXPECT_EQ(engine.current_listen_interfaces(), "127.0.0.1:0");
        EXPECT_EQ(engine.current_outgoing_interfaces(), "127.0.0.1");

        engine.stop();
        health_mon.stop();
        net_discover.stop();
    }
}

}  // namespace
