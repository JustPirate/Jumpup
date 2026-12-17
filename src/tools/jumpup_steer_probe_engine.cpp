#include "jumpup_steer_probe_engine.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/alert_types.hpp>
#include <libtorrent/create_torrent.hpp>
#include <libtorrent/disabled_disk_io.hpp>
#include <libtorrent/load_torrent.hpp>
#include <libtorrent/peer_info.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/session_params.hpp>
#include <libtorrent/settings_pack.hpp>
#include <libtorrent/socket_type.hpp>
#include <libtorrent/torrent_flags.hpp>
#include <libtorrent/torrent_handle.hpp>
#include <libtorrent/torrent_status.hpp>
#include <libtorrent/version.hpp>
#include <netinet/in.h>
#include <poll.h>
#include <set>
#include <sys/socket.h>
#include <unistd.h>

namespace jumpup::steer::probe {

namespace {

volatile std::sig_atomic_t g_stop_requested = 0;

void handle_signal(int) noexcept {
    g_stop_requested = 1;
}

class ScopedFd {
public:
    explicit ScopedFd(int fd = -1) noexcept : fd_(fd) {}
    ~ScopedFd() { reset(); }

    ScopedFd(const ScopedFd&) = delete;
    ScopedFd& operator=(const ScopedFd&) = delete;

    ScopedFd(ScopedFd&& other) noexcept : fd_(other.fd_) { other.fd_ = -1; }
    ScopedFd& operator=(ScopedFd&& other) noexcept {
        if (this != &other) {
            reset();
            fd_ = other.fd_;
            other.fd_ = -1;
        }
        return *this;
    }

    [[nodiscard]] int get() const noexcept { return fd_; }
    [[nodiscard]] bool valid() const noexcept { return fd_ >= 0; }

    void reset(int new_fd = -1) noexcept {
        if (fd_ >= 0) {
            ::close(fd_);
        }
        fd_ = new_fd;
    }

private:
    int fd_ = -1;
};

class SessionGuard {
public:
    explicit SessionGuard(lt::session_params&& params)
        : session_(std::move(params)) {}

    ~SessionGuard() {
        proxy_ = session_.abort();
    }

    SessionGuard(const SessionGuard&) = delete;
    SessionGuard& operator=(const SessionGuard&) = delete;

    lt::session& get() noexcept { return session_; }

private:
    lt::session session_;
    lt::session_proxy proxy_{};
};

std::string format_endpoint(const EndpointSpec& ep) {
    if (ep.is_ipv6) {
        return "[" + ep.host + "]:" + std::to_string(ep.port);
    }
    return ep.host + ":" + std::to_string(ep.port);
}

std::string format_lt_endpoint(const lt::tcp::endpoint& ep) {
    if (ep.address().is_v6()) {
        return "[" + ep.address().to_string() + "]:" + std::to_string(ep.port());
    }
    return ep.address().to_string() + ":" + std::to_string(ep.port());
}

lt::tcp::endpoint to_lt_tcp_endpoint(const EndpointSpec& ep, lt::error_code& ec) {
    const auto addr = lt::make_address(ep.host, ec);
    if (ec) {
        return {};
    }
    return lt::tcp::endpoint(addr, ep.port);
}

lt::settings_pack build_base_settings(const ProbeOptions& opts) {
    lt::settings_pack sp;
    sp.set_bool(lt::settings_pack::enable_upnp, false);
    sp.set_bool(lt::settings_pack::enable_natpmp, false);
    sp.set_bool(lt::settings_pack::enable_lsd, false);
    sp.set_bool(lt::settings_pack::enable_dht, opts.effective_enable_dht());

    const bool tcp_on = opts.effective_enable_tcp();
    const bool utp_on = opts.effective_enable_utp();
    const bool out_utp_on = opts.effective_outgoing_utp();

    sp.set_bool(lt::settings_pack::enable_incoming_tcp, tcp_on);
    sp.set_bool(lt::settings_pack::enable_outgoing_tcp, tcp_on);
    sp.set_bool(lt::settings_pack::enable_incoming_utp, utp_on);
    sp.set_bool(lt::settings_pack::enable_outgoing_utp, out_utp_on);
    sp.set_bool(lt::settings_pack::allow_multiple_connections_per_ip, true);

    const lt::alert_category_t mask =
        lt::alert_category::error | lt::alert_category::status | lt::alert_category::peer |
        lt::alert_category::tracker | lt::alert_category::connect |
        lt::alert_category::ip_block | lt::alert_category::dht;
    sp.set_int(lt::settings_pack::alert_mask, static_cast<int>(static_cast<unsigned int>(mask)));

    if (opts.listen_interfaces.has_value()) {
        sp.set_str(lt::settings_pack::listen_interfaces, *opts.listen_interfaces);
    }
    if (opts.outgoing_interfaces.has_value()) {
        sp.set_str(lt::settings_pack::outgoing_interfaces, *opts.outgoing_interfaces);
    }
    if (opts.effective_enable_dht() && !opts.dht_nodes.empty()) {
        std::string nodes;
        for (std::size_t i = 0; i < opts.dht_nodes.size(); ++i) {
            if (i > 0) {
                nodes.push_back(',');
            }
            nodes.append(format_endpoint(opts.dht_nodes[i]));
        }
        sp.set_str(lt::settings_pack::dht_bootstrap_nodes, nodes);
    }
    return sp;
}

ProbeTelemetry make_base_telemetry(const ProbeOptions& opts) {
    ProbeTelemetry t{};
    t.mode = std::string(to_string(opts.mode));
    t.libtorrent_version = lt::version();
    t.listen_interfaces = opts.listen_interfaces;
    t.outgoing_interfaces = opts.outgoing_interfaces;
    t.enable_tcp = opts.effective_enable_tcp();
    t.enable_utp = opts.effective_enable_utp();
    t.outgoing_utp = opts.effective_outgoing_utp();
    t.enable_dht = opts.effective_enable_dht();
    if (opts.mode == ProbeMode::UtpClient || t.enable_utp || t.outgoing_utp) {
        t.utp_stream_set_option_noop = true;
        t.udp_bind_steering = "listen_interfaces + bind(SO_MARK/SO_BINDTODEVICE)";
    }
    return t;
}

struct AlertSummary {
    bool saw_peer_blocked_invalid_iface = false;
    bool dht_bootstrapped = false;
    std::string last_peer_error{};
    std::string last_tracker_error{};
    int dht_replies = 0;
};

void collect_handshaked_peers(const lt::torrent_handle& th,
                              bool require_utp,
                              std::set<std::string>& verified_peers) {
    std::vector<lt::peer_info> peers;
    th.get_peer_info(peers);
    for (const auto& p : peers) {
        const bool connecting = bool(p.flags & lt::peer_info::connecting);
        const bool handshake = bool(p.flags & lt::peer_info::handshake);
        const bool is_utp = bool(p.flags & lt::peer_info::utp_socket);
        if (!connecting && !handshake && (!require_utp || is_utp)) {
            verified_peers.insert(format_lt_endpoint(p.remote_endpoint()));
        }
    }
}

const char* socket_type_to_str(lt::socket_type_t st) noexcept {
    switch (st) {
        case lt::socket_type_t::tcp:
            return "tcp";
        case lt::socket_type_t::socks5:
            return "socks5";
        case lt::socket_type_t::http:
            return "http";
        case lt::socket_type_t::utp:
            return "utp";
        case lt::socket_type_t::i2p:
            return "i2p";
        case lt::socket_type_t::rtc:
            return "rtc";
        case lt::socket_type_t::tcp_ssl:
            return "tcp_ssl";
        case lt::socket_type_t::socks5_ssl:
            return "socks5_ssl";
        case lt::socket_type_t::http_ssl:
            return "http_ssl";
        case lt::socket_type_t::utp_ssl:
            return "utp_ssl";
    }
    return "unknown";
}

void drain_alerts(lt::session& ses, ProbeTelemetry& telemetry, AlertSummary& summary) {
    std::vector<lt::alert*> alerts;
    ses.pop_alerts(&alerts);
    for (lt::alert* a : alerts) {
        if (telemetry.alerts.size() < 256) {
            telemetry.alerts.push_back(AlertRecord{a->what(), a->message()});
        }
        if (const auto* ls = lt::alert_cast<lt::listen_succeeded_alert>(a)) {
            telemetry.listen_succeeded.push_back(
                ls->address.to_string() + ":" + std::to_string(ls->port) + " (" +
                socket_type_to_str(ls->socket_type) + ")");
        } else if (const auto* lf = lt::alert_cast<lt::listen_failed_alert>(a)) {
            telemetry.listen_failed.push_back(
                std::string(lf->listen_interface()) + ":" + std::to_string(lf->port) + " (" +
                lf->error.message() + ")");
        } else if (const auto* pb = lt::alert_cast<lt::peer_blocked_alert>(a)) {
            if (pb->reason == lt::peer_blocked_alert::invalid_local_interface) {
                summary.saw_peer_blocked_invalid_iface = true;
                summary.last_peer_error = "invalid_local_interface: " + pb->message();
            } else {
                summary.last_peer_error = "peer_blocked: " + pb->message();
            }
        } else if (const auto* pd = lt::alert_cast<lt::peer_disconnected_alert>(a)) {
            if (pd->error) {
                summary.last_peer_error = pd->error.message() + " (" + pd->message() + ")";
            } else if (summary.last_peer_error.empty()) {
                summary.last_peer_error = pd->message();
            }
        } else if (const auto* pe = lt::alert_cast<lt::peer_error_alert>(a)) {
            summary.last_peer_error = pe->error.message();
        } else if (const auto* ue = lt::alert_cast<lt::udp_error_alert>(a)) {
            if (ue->error && summary.last_peer_error.empty()) {
                summary.last_peer_error = "udp_error: " + ue->error.message();
            }
        } else if (const auto* te = lt::alert_cast<lt::tracker_error_alert>(a)) {
            ++telemetry.tracker_errors;
            summary.last_tracker_error = te->error.message();
            if (te->failure_reason() != nullptr && te->failure_reason()[0] != '\0') {
                summary.last_tracker_error += " (" + std::string(te->failure_reason()) + ")";
            }
        } else if (lt::alert_cast<lt::tracker_reply_alert>(a) != nullptr) {
            ++telemetry.tracker_replies;
        } else if (lt::alert_cast<lt::dht_bootstrap_alert>(a) != nullptr) {
            summary.dht_bootstrapped = true;
        } else if (lt::alert_cast<lt::dht_reply_alert>(a) != nullptr) {
            ++summary.dht_replies;
        } else if (const auto* ds = lt::alert_cast<lt::dht_stats_alert>(a)) {
            int count = 0;
            for (const auto& bucket : ds->routing_table) {
                count += bucket.num_nodes;
            }
            telemetry.dht_nodes = count;
        }
    }
}

lt::add_torrent_params load_torrent_buffer_compat(
    lt::span<char const> buf,
    lt::error_code& ec) {
    ec.clear();
    try {
        return lt::load_torrent_buffer(buf, lt::load_torrent_limits{});
    } catch (const lt::system_error& ex) {
        ec = ex.code();
        if (!ec) {
            ec = lt::error_code(EINVAL, lt::generic_category());
        }
        return {};
    }
}

lt::add_torrent_params load_torrent_file_compat(
    const std::string& path,
    lt::error_code& ec) {
    ec.clear();
    try {
        return lt::load_torrent_file(path, lt::load_torrent_limits{});
    } catch (const lt::system_error& ex) {
        ec = ex.code();
        if (!ec) {
            ec = lt::error_code(EINVAL, lt::generic_category());
        }
        return {};
    }
}

lt::add_torrent_params make_synthetic_torrent(const std::vector<std::string>& tracker_urls,
                                              lt::error_code& ec) {
    constexpr int kPieceSize = 16384;
    std::vector<lt::create_file_entry> files;
    files.emplace_back("probe.bin", static_cast<std::int64_t>(kPieceSize));
    lt::create_torrent ct(std::move(files), kPieceSize, lt::create_torrent::v1_only);
    ct.set_hash(lt::piece_index_t{0}, lt::sha1_hash::max());
    for (const auto& url : tracker_urls) {
        ct.add_tracker(url, 0);
    }
    const std::vector<char> buf = ct.generate_buf();
    lt::add_torrent_params atp = load_torrent_buffer_compat(buf, ec);
    if (!ec) {
        atp.save_path = ".";
        atp.flags &= ~(lt::torrent_flags::paused | lt::torrent_flags::auto_managed);
    }
    return atp;
}

int remaining_ms_until(std::chrono::steady_clock::time_point deadline) noexcept {
    const auto now = std::chrono::steady_clock::now();
    if (now >= deadline) {
        return 0;
    }
    const auto ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
    return (ms > 0) ? static_cast<int>(ms) : 1;
}

bool create_payload_and_torrent(const ProbeOptions& opts, std::string& out_error) {
    namespace fs = std::filesystem;
    std::error_code fs_ec;
    fs::create_directories(opts.save_dir, fs_ec);
    if (fs_ec) {
        out_error = "failed to create --save-dir: " + fs_ec.message();
        return false;
    }

    const fs::path payload_path = fs::path(opts.save_dir) / "payload.bin";
    {
        std::ofstream ofs(payload_path, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            out_error = "failed to open payload file for writing: " + payload_path.string();
            return false;
        }
        std::vector<char> chunk(65536);
        for (std::size_t i = 0; i < chunk.size(); ++i) {
            chunk[i] = static_cast<char>((i * 131u + 17u) & 0xFFu);
        }
        uint64_t remaining = opts.payload_size;
        while (remaining > 0) {
            const std::size_t to_write =
                static_cast<std::size_t>(std::min<uint64_t>(remaining, chunk.size()));
            ofs.write(chunk.data(), static_cast<std::streamsize>(to_write));
            if (!ofs) {
                out_error = "failed writing payload file: " + payload_path.string();
                return false;
            }
            remaining -= to_write;
        }
    }

    constexpr int kPieceSize = 16384;
    std::vector<lt::create_file_entry> files;
    files.emplace_back("payload.bin", static_cast<std::int64_t>(opts.payload_size));
    lt::create_torrent ct(std::move(files), kPieceSize, lt::create_torrent::v1_only);
    for (const auto& url : opts.tracker_urls) {
        ct.add_tracker(url, 0);
    }

    lt::error_code ec;
    lt::set_piece_hashes(ct, opts.save_dir, ec);
    if (ec) {
        out_error = "set_piece_hashes failed: " + ec.message();
        return false;
    }

    const std::vector<char> buf = ct.generate_buf();
    const fs::path final_path(opts.out_torrent_path);
    if (final_path.has_parent_path()) {
        fs::create_directories(final_path.parent_path(), fs_ec);
        if (fs_ec) {
            out_error = "failed creating --out-torrent parent directory: " + fs_ec.message();
            return false;
        }
    }
    const fs::path tmp_path(opts.out_torrent_path + ".tmp");
    {
        std::ofstream tofs(tmp_path, std::ios::binary | std::ios::trunc);
        if (!tofs) {
            out_error = "failed opening temp torrent file: " + tmp_path.string();
            return false;
        }
        tofs.write(buf.data(), static_cast<std::streamsize>(buf.size()));
        if (!tofs) {
            out_error = "failed writing temp torrent file: " + tmp_path.string();
            return false;
        }
    }
    fs::rename(tmp_path, final_path, fs_ec);
    if (fs_ec) {
        out_error = "failed renaming torrent file: " + fs_ec.message();
        return false;
    }
    return true;
}

ProbeTelemetry run_tcp_client(const ProbeOptions& opts) {
    ProbeTelemetry telemetry = make_base_telemetry(opts);
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(opts.timeout_sec);

    for (const auto& target : opts.targets) {
        const int family = target.is_ipv6 ? AF_INET6 : AF_INET;
        ScopedFd fd(::socket(family, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0));
        if (!fd.valid()) {
            telemetry.error = "socket() failed: " + std::string(std::strerror(errno));
            return telemetry;
        }

        sockaddr_storage ss{};
        socklen_t slen = 0;
        if (target.is_ipv6) {
            sockaddr_in6 sin6{};
            sin6.sin6_family = AF_INET6;
            sin6.sin6_port = htons(target.port);
            if (::inet_pton(AF_INET6, target.host.c_str(), &sin6.sin6_addr) != 1) {
                telemetry.error = "invalid IPv6 target: " + format_endpoint(target);
                return telemetry;
            }
            std::memcpy(&ss, &sin6, sizeof(sin6));
            slen = sizeof(sin6);
        } else {
            sockaddr_in sin{};
            sin.sin_family = AF_INET;
            sin.sin_port = htons(target.port);
            if (::inet_pton(AF_INET, target.host.c_str(), &sin.sin_addr) != 1) {
                telemetry.error = "invalid IPv4 target: " + format_endpoint(target);
                return telemetry;
            }
            std::memcpy(&ss, &sin, sizeof(sin));
            slen = sizeof(sin);
        }

        int rc = ::connect(fd.get(), reinterpret_cast<const sockaddr*>(&ss), slen);
        if (rc != 0) {
            if (errno != EINPROGRESS) {
                telemetry.error = "connect(" + format_endpoint(target) +
                                  ") failed: " + std::string(std::strerror(errno));
                return telemetry;
            }
            pollfd pfd{fd.get(), POLLOUT, 0};
            const int rem = remaining_ms_until(deadline);
            if (rem <= 0) {
                telemetry.error = "connect(" + format_endpoint(target) + ") timed out";
                return telemetry;
            }
            const int prc = ::poll(&pfd, 1, rem);
            if (prc == 0) {
                telemetry.error = "connect(" + format_endpoint(target) + ") timed out";
                return telemetry;
            }
            if (prc < 0) {
                telemetry.error = "poll() failed: " + std::string(std::strerror(errno));
                return telemetry;
            }
            int so_err = 0;
            socklen_t err_len = sizeof(so_err);
            if (::getsockopt(fd.get(), SOL_SOCKET, SO_ERROR, &so_err, &err_len) != 0) {
                telemetry.error = "getsockopt(SO_ERROR) failed: " + std::string(std::strerror(errno));
                return telemetry;
            }
            if (so_err != 0) {
                telemetry.error = "connect(" + format_endpoint(target) +
                                  ") failed: " + std::string(std::strerror(so_err));
                return telemetry;
            }
        }

        telemetry.connected_peers.push_back(format_endpoint(target));

        const char ping[] = "PING\n";
        const ssize_t sent = ::send(fd.get(), ping, sizeof(ping) - 1, MSG_NOSIGNAL);
        if (sent > 0) {
            telemetry.bytes_uploaded += static_cast<uint64_t>(sent);
        }

        // Wait briefly for peer payload or orderly EOF (keeps socket visible in ss during server sleep).
        char buf[256];
        for (;;) {
            const int rem = remaining_ms_until(deadline);
            if (rem <= 0) {
                break;
            }
            pollfd pfd{fd.get(), POLLIN, 0};
            const int prc = ::poll(&pfd, 1, rem);
            if (prc <= 0) {
                break;
            }
            const ssize_t n = ::recv(fd.get(), buf, sizeof(buf), 0);
            if (n > 0) {
                telemetry.bytes_downloaded += static_cast<uint64_t>(n);
                continue;
            }
            break;
        }
    }

    telemetry.ok = true;
    return telemetry;
}

ProbeTelemetry run_utp_client(const ProbeOptions& opts) {
    ProbeTelemetry telemetry = make_base_telemetry(opts);
    AlertSummary summary{};

    lt::settings_pack sp = build_base_settings(opts);
    sp.set_bool(lt::settings_pack::close_redundant_connections, false);
    lt::session_params params(std::move(sp));
    params.disk_io_constructor = lt::disabled_disk_io_constructor;
    SessionGuard ses_guard(std::move(params));
    lt::session& ses = ses_guard.get();

    lt::error_code ec;
    lt::add_torrent_params atp;
    if (!opts.torrent_path.empty()) {
        atp = load_torrent_file_compat(opts.torrent_path, ec);
        if (ec) {
            telemetry.error = "load_torrent_file failed: " + ec.message();
            return telemetry;
        }
        atp.save_path = opts.save_dir;
        atp.flags &= ~(lt::torrent_flags::paused | lt::torrent_flags::auto_managed);
    } else {
        atp = make_synthetic_torrent({}, ec);
        if (ec) {
            telemetry.error = "failed to build synthetic torrent: " + ec.message();
            return telemetry;
        }
    }
    atp.flags |= lt::torrent_flags::upload_mode;
    const lt::torrent_handle th = ses.add_torrent(std::move(atp), ec);
    if (ec) {
        telemetry.error = "add_torrent failed: " + ec.message();
        return telemetry;
    }

    std::vector<std::string> expected_targets;
    expected_targets.reserve(opts.targets.size());
    for (const auto& target : opts.targets) {
        const auto ep = to_lt_tcp_endpoint(target, ec);
        if (ec) {
            telemetry.error = "invalid target endpoint: " + format_endpoint(target);
            return telemetry;
        }
        expected_targets.push_back(format_lt_endpoint(ep));
        th.connect_peer(ep, {}, lt::pex_utp);
    }

    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(opts.timeout_sec);
    const bool explicit_nonempty_listen =
        opts.listen_interfaces.has_value() && !opts.listen_interfaces->empty();
    const bool require_utp = !opts.effective_enable_tcp();
    std::set<std::string> verified_peers;

    auto all_targets_verified = [&]() -> bool {
        if (expected_targets.empty()) {
            return false;
        }
        for (const auto& ep_str : expected_targets) {
            if (verified_peers.find(ep_str) == verified_peers.end()) {
                return false;
            }
        }
        return true;
    };

    while (g_stop_requested == 0) {
        const int rem = remaining_ms_until(deadline);
        if (rem <= 0) {
            break;
        }
        ses.wait_for_alert(lt::milliseconds(std::min(rem, 50)));
        drain_alerts(ses, telemetry, summary);

        if (explicit_nonempty_listen && !telemetry.listen_failed.empty() &&
            telemetry.listen_succeeded.empty()) {
            telemetry.error = "listen_failed: " + telemetry.listen_failed.front();
            return telemetry;
        }
        if (telemetry.outgoing_utp && !expected_targets.empty()) {
            collect_handshaked_peers(th, require_utp, verified_peers);
            if (all_targets_verified()) {
                telemetry.connected_peers.assign(verified_peers.begin(), verified_peers.end());
                telemetry.ok = true;
                return telemetry;
            }
        }
    }

    drain_alerts(ses, telemetry, summary);
    if (telemetry.outgoing_utp) {
        collect_handshaked_peers(th, require_utp, verified_peers);
    }
    telemetry.connected_peers.assign(verified_peers.begin(), verified_peers.end());

    if (explicit_nonempty_listen && telemetry.listen_succeeded.empty() && !ses.is_listening()) {
        telemetry.error = "listen_failed: no listening socket opened for '" +
                          *opts.listen_interfaces + "'";
        return telemetry;
    }

    if (!opts.effective_outgoing_utp()) {
        telemetry.ok = true;
        return telemetry;
    }

    if (all_targets_verified()) {
        telemetry.ok = true;
        return telemetry;
    }

    telemetry.error = summary.last_peer_error.empty() ? "uTP peer connection timed out"
                                                      : summary.last_peer_error;
    return telemetry;
}

ProbeTelemetry run_seeder(const ProbeOptions& opts) {
    ProbeTelemetry telemetry = make_base_telemetry(opts);
    AlertSummary summary{};

    std::string torrent_to_load = opts.torrent_path;
    if (torrent_to_load.empty()) {
        std::string err;
        if (!create_payload_and_torrent(opts, err)) {
            telemetry.error = std::move(err);
            return telemetry;
        }
        torrent_to_load = opts.out_torrent_path;
    }

    lt::error_code ec;
    lt::add_torrent_params atp = load_torrent_file_compat(torrent_to_load, ec);
    if (ec) {
        telemetry.error = "load_torrent_file failed: " + ec.message();
        return telemetry;
    }
    atp.save_path = opts.save_dir;
    atp.flags |= lt::torrent_flags::seed_mode;
    atp.flags &= ~(lt::torrent_flags::paused | lt::torrent_flags::auto_managed);

    lt::session_params params(build_base_settings(opts));
    SessionGuard ses_guard(std::move(params));
    lt::session& ses = ses_guard.get();

    const lt::torrent_handle th = ses.add_torrent(std::move(atp), ec);
    if (ec) {
        telemetry.error = "add_torrent failed: " + ec.message();
        return telemetry;
    }

    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(opts.timeout_sec);
    const bool explicit_nonempty_listen =
        opts.listen_interfaces.has_value() && !opts.listen_interfaces->empty();

    while (g_stop_requested == 0) {
        const int rem = remaining_ms_until(deadline);
        if (rem <= 0) {
            break;
        }
        ses.wait_for_alert(lt::milliseconds(std::min(rem, 100)));
        drain_alerts(ses, telemetry, summary);

        if (explicit_nonempty_listen && !telemetry.listen_failed.empty() &&
            telemetry.listen_succeeded.empty()) {
            telemetry.error = "listen_failed: " + telemetry.listen_failed.front();
            return telemetry;
        }
    }

    drain_alerts(ses, telemetry, summary);
    const lt::torrent_status st = th.status();
    telemetry.bytes_uploaded = static_cast<uint64_t>(st.total_payload_upload);
    telemetry.bytes_downloaded = static_cast<uint64_t>(st.total_payload_download);

    if (explicit_nonempty_listen && telemetry.listen_succeeded.empty() && !ses.is_listening()) {
        telemetry.error = "listen_failed: no listening socket opened";
        return telemetry;
    }

    telemetry.ok = true;
    return telemetry;
}

ProbeTelemetry run_leecher(const ProbeOptions& opts) {
    ProbeTelemetry telemetry = make_base_telemetry(opts);
    AlertSummary summary{};

    lt::error_code ec;
    lt::add_torrent_params atp = load_torrent_file_compat(opts.torrent_path, ec);
    if (ec) {
        telemetry.error = "load_torrent_file failed: " + ec.message();
        return telemetry;
    }
    atp.save_path = opts.save_dir;
    atp.flags &= ~(lt::torrent_flags::paused | lt::torrent_flags::auto_managed);

    lt::session_params params(build_base_settings(opts));
    SessionGuard ses_guard(std::move(params));
    lt::session& ses = ses_guard.get();

    const lt::torrent_handle th = ses.add_torrent(std::move(atp), ec);
    if (ec) {
        telemetry.error = "add_torrent failed: " + ec.message();
        return telemetry;
    }

    for (const auto& target : opts.targets) {
        const auto ep = to_lt_tcp_endpoint(target, ec);
        if (ec) {
            telemetry.error = "invalid target endpoint: " + format_endpoint(target);
            return telemetry;
        }
        th.connect_peer(ep);
    }

    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(opts.timeout_sec);
    const bool explicit_nonempty_listen =
        opts.listen_interfaces.has_value() && !opts.listen_interfaces->empty();
    std::set<std::string> verified_peers;

    while (g_stop_requested == 0) {
        const int rem = remaining_ms_until(deadline);
        if (rem <= 0) {
            break;
        }
        ses.wait_for_alert(lt::milliseconds(std::min(rem, 100)));
        drain_alerts(ses, telemetry, summary);
        collect_handshaked_peers(th, false, verified_peers);

        if (explicit_nonempty_listen && !telemetry.listen_failed.empty() &&
            telemetry.listen_succeeded.empty()) {
            telemetry.connected_peers.assign(verified_peers.begin(), verified_peers.end());
            telemetry.error = "listen_failed: " + telemetry.listen_failed.front();
            return telemetry;
        }

        const lt::torrent_status st = th.status();
        telemetry.bytes_downloaded = static_cast<uint64_t>(st.total_payload_download);
        telemetry.bytes_uploaded = static_cast<uint64_t>(st.total_payload_upload);
        if (st.errc) {
            telemetry.connected_peers.assign(verified_peers.begin(), verified_peers.end());
            telemetry.error = "torrent_error: " + st.errc.message();
            return telemetry;
        }
        if (st.is_finished || st.is_seeding) {
            telemetry.connected_peers.assign(verified_peers.begin(), verified_peers.end());
            telemetry.ok = true;
            return telemetry;
        }
    }

    drain_alerts(ses, telemetry, summary);
    collect_handshaked_peers(th, false, verified_peers);
    telemetry.connected_peers.assign(verified_peers.begin(), verified_peers.end());
    const lt::torrent_status st = th.status();
    telemetry.bytes_downloaded = static_cast<uint64_t>(st.total_payload_download);
    telemetry.bytes_uploaded = static_cast<uint64_t>(st.total_payload_upload);

    if (st.is_finished || st.is_seeding) {
        telemetry.ok = true;
        return telemetry;
    }

    if (summary.saw_peer_blocked_invalid_iface) {
        telemetry.error = summary.last_peer_error;
    } else if (!summary.last_peer_error.empty()) {
        telemetry.error = "leecher incomplete (" + summary.last_peer_error + ")";
    } else {
        telemetry.error = "leecher timed out before download completed";
    }
    return telemetry;
}

ProbeTelemetry run_tracker_dht(const ProbeOptions& opts) {
    ProbeTelemetry telemetry = make_base_telemetry(opts);
    AlertSummary summary{};

    lt::session_params params(build_base_settings(opts));
    params.disk_io_constructor = lt::disabled_disk_io_constructor;
    SessionGuard ses_guard(std::move(params));
    lt::session& ses = ses_guard.get();

    lt::error_code ec;
    lt::add_torrent_params atp = make_synthetic_torrent(opts.tracker_urls, ec);
    if (ec) {
        telemetry.error = "failed to build synthetic torrent: " + ec.message();
        return telemetry;
    }
    const lt::sha1_hash ih = atp.ti ? atp.ti->info_hashes().v1 : lt::sha1_hash{};
    const lt::torrent_handle th = ses.add_torrent(std::move(atp), ec);
    if (ec) {
        telemetry.error = "add_torrent failed: " + ec.message();
        return telemetry;
    }

    if (opts.effective_enable_dht()) {
        for (const auto& node : opts.dht_nodes) {
            ses.add_dht_node({node.host, static_cast<int>(node.port)});
        }
        ses.dht_get_peers(ih);
    }
    if (!opts.tracker_urls.empty()) {
        th.force_reannounce();
    }

    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(opts.timeout_sec);
    const bool explicit_nonempty_listen =
        opts.listen_interfaces.has_value() && !opts.listen_interfaces->empty();

    while (g_stop_requested == 0) {
        const int rem = remaining_ms_until(deadline);
        if (rem <= 0) {
            break;
        }
        ses.wait_for_alert(lt::milliseconds(std::min(rem, 100)));
        drain_alerts(ses, telemetry, summary);

        if (explicit_nonempty_listen && !telemetry.listen_failed.empty() &&
            telemetry.listen_succeeded.empty()) {
            telemetry.error = "listen_failed: " + telemetry.listen_failed.front();
            return telemetry;
        }

        const bool tracker_done =
            opts.tracker_urls.empty() || (telemetry.tracker_replies > 0);
        const bool dht_done =
            !opts.effective_enable_dht() || (summary.dht_replies > 0);
        if (tracker_done && dht_done &&
            (!opts.tracker_urls.empty() || opts.effective_enable_dht())) {
            if (opts.effective_enable_dht()) {
                ses.post_dht_stats();
                ses.wait_for_alert(lt::milliseconds(50));
                drain_alerts(ses, telemetry, summary);
            }
            telemetry.ok = true;
            return telemetry;
        }

        if (!opts.tracker_urls.empty() && !opts.effective_enable_dht() &&
            telemetry.tracker_errors >= static_cast<int>(opts.tracker_urls.size()) &&
            telemetry.tracker_replies == 0) {
            telemetry.error = "tracker_error: " + summary.last_tracker_error;
            return telemetry;
        }
    }

    if (opts.effective_enable_dht()) {
        ses.post_dht_stats();
        ses.wait_for_alert(lt::milliseconds(50));
    }
    drain_alerts(ses, telemetry, summary);

    if (telemetry.tracker_replies > 0 && telemetry.tracker_errors == 0) {
        telemetry.ok = true;
        return telemetry;
    }
    if (telemetry.tracker_errors > 0) {
        telemetry.error = "tracker_error: " + summary.last_tracker_error;
        return telemetry;
    }
    if (opts.tracker_urls.empty() && opts.effective_enable_dht() &&
        (summary.dht_replies > 0 || summary.dht_bootstrapped)) {
        telemetry.ok = true;
        return telemetry;
    }
    if (!opts.tracker_urls.empty() || opts.effective_enable_dht()) {
        telemetry.error = "tracker-dht operation timed out";
        return telemetry;
    }

    telemetry.ok = true;
    return telemetry;
}

}  // namespace

ProbeTelemetry run_probe(const ProbeOptions& opts) {
    std::signal(SIGINT, handle_signal);
    std::signal(SIGTERM, handle_signal);

    switch (opts.mode) {
        case ProbeMode::TcpClient:
            return run_tcp_client(opts);
        case ProbeMode::UtpClient:
            return run_utp_client(opts);
        case ProbeMode::Seeder:
            return run_seeder(opts);
        case ProbeMode::Leecher:
            return run_leecher(opts);
        case ProbeMode::TrackerDht:
            return run_tracker_dht(opts);
    }
    ProbeTelemetry t = make_base_telemetry(opts);
    t.error = "unsupported probe mode";
    return t;
}

}  // namespace jumpup::steer::probe
