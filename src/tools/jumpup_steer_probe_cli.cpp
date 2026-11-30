#include "jumpup_steer_probe_types.hpp"

#include <arpa/inet.h>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <sstream>

namespace jumpup::steer::probe {

namespace {

bool equals_ascii_ci(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        const auto ca = static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(a[i])));
        const auto cb = static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(b[i])));
        if (ca != cb) {
            return false;
        }
    }
    return true;
}

jumpup::common::Result<uint16_t> parse_port_str(std::string_view raw) {
    if (raw.empty()) {
        return jumpup::common::Result<uint16_t>::err(EINVAL, "port must not be empty");
    }
    for (const char ch : raw) {
        if (std::isdigit(static_cast<unsigned char>(ch)) == 0) {
            return jumpup::common::Result<uint16_t>::err(EINVAL, "port must be numeric");
        }
    }
    uint32_t value = 0;
    const auto [ptr, ec] = std::from_chars(raw.data(), raw.data() + raw.size(), value, 10);
    if (ec != std::errc{} || ptr != raw.data() + raw.size() || value == 0u || value > 65535u) {
        return jumpup::common::Result<uint16_t>::err(EINVAL, "port out of range 1..65535");
    }
    return jumpup::common::Result<uint16_t>::ok(static_cast<uint16_t>(value));
}

jumpup::common::Result<bool> parse_bool_flag(std::string_view raw) {
    if (raw == "1" || equals_ascii_ci(raw, "true") || equals_ascii_ci(raw, "yes") ||
        equals_ascii_ci(raw, "on")) {
        return jumpup::common::Result<bool>::ok(true);
    }
    if (raw == "0" || equals_ascii_ci(raw, "false") || equals_ascii_ci(raw, "no") ||
        equals_ascii_ci(raw, "off")) {
        return jumpup::common::Result<bool>::ok(false);
    }
    return jumpup::common::Result<bool>::err(EINVAL, "invalid boolean value (expected 0 or 1)");
}

jumpup::common::Result<uint64_t> parse_u64(std::string_view raw) {
    if (raw.empty()) {
        return jumpup::common::Result<uint64_t>::err(EINVAL, "integer must not be empty");
    }
    for (const char ch : raw) {
        if (std::isdigit(static_cast<unsigned char>(ch)) == 0) {
            return jumpup::common::Result<uint64_t>::err(EINVAL, "expected unsigned integer");
        }
    }
    uint64_t value = 0;
    const auto [ptr, ec] = std::from_chars(raw.data(), raw.data() + raw.size(), value, 10);
    if (ec != std::errc{} || ptr != raw.data() + raw.size()) {
        return jumpup::common::Result<uint64_t>::err(EINVAL, "integer overflow or invalid format");
    }
    return jumpup::common::Result<uint64_t>::ok(value);
}

jumpup::common::Result<EndpointSpec> parse_endpoint_impl(std::string_view raw,
                                                         bool require_numeric_ip) {
    if (raw.empty()) {
        return jumpup::common::Result<EndpointSpec>::err(EINVAL, "endpoint must not be empty");
    }

    if (raw.front() == '[') {
        const auto close = raw.find(']');
        if (close == std::string_view::npos || close == 1 || close + 1 >= raw.size() ||
            raw[close + 1] != ':') {
            return jumpup::common::Result<EndpointSpec>::err(
                EINVAL, "IPv6 endpoint must have form '[ipv6]:port'");
        }
        const std::string_view ip_sv = raw.substr(1, close - 1);
        const std::string_view port_sv = raw.substr(close + 2);
        if (ip_sv.size() >= INET6_ADDRSTRLEN) {
            return jumpup::common::Result<EndpointSpec>::err(EINVAL, "IPv6 address too long");
        }
        char buf[INET6_ADDRSTRLEN]{};
        std::memcpy(buf, ip_sv.data(), ip_sv.size());
        struct in6_addr in6 {};
        if (::inet_pton(AF_INET6, buf, &in6) != 1) {
            return jumpup::common::Result<EndpointSpec>::err(EINVAL, "invalid IPv6 address");
        }
        const auto port_res = parse_port_str(port_sv);
        if (!port_res) {
            return jumpup::common::Result<EndpointSpec>::err(port_res.error());
        }
        return jumpup::common::Result<EndpointSpec>::ok(
            EndpointSpec{std::string(ip_sv), port_res.value(), true});
    }

    const auto colon = raw.find(':');
    if (colon == std::string_view::npos || colon == 0) {
        return jumpup::common::Result<EndpointSpec>::err(EINVAL, "endpoint must have form 'host:port'");
    }
    if (raw.find(':', colon + 1) != std::string_view::npos) {
        return jumpup::common::Result<EndpointSpec>::err(
            EINVAL, "IPv6 endpoints must be bracketed as '[ipv6]:port'");
    }

    const std::string_view host_sv = raw.substr(0, colon);
    const std::string_view port_sv = raw.substr(colon + 1);
    const auto port_res = parse_port_str(port_sv);
    if (!port_res) {
        return jumpup::common::Result<EndpointSpec>::err(port_res.error());
    }

    if (require_numeric_ip) {
        if (host_sv.size() >= INET_ADDRSTRLEN) {
            return jumpup::common::Result<EndpointSpec>::err(EINVAL, "invalid IPv4 address");
        }
        char buf[INET_ADDRSTRLEN]{};
        std::memcpy(buf, host_sv.data(), host_sv.size());
        struct in_addr in4 {};
        if (::inet_pton(AF_INET, buf, &in4) != 1) {
            return jumpup::common::Result<EndpointSpec>::err(EINVAL, "invalid IPv4 address");
        }
    }

    return jumpup::common::Result<EndpointSpec>::ok(
        EndpointSpec{std::string(host_sv), port_res.value(), false});
}

void append_string_array(std::ostringstream& oss, const std::vector<std::string>& items) {
    oss << '[';
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (i > 0) {
            oss << ',';
        }
        oss << '"' << json_escape(items[i]) << '"';
    }
    oss << ']';
}

}  // namespace

std::optional<ProbeMode> parse_probe_mode(std::string_view raw) noexcept {
    if (raw == "tcp-client") {
        return ProbeMode::TcpClient;
    }
    if (raw == "utp-client") {
        return ProbeMode::UtpClient;
    }
    if (raw == "seeder") {
        return ProbeMode::Seeder;
    }
    if (raw == "leecher") {
        return ProbeMode::Leecher;
    }
    if (raw == "tracker-dht") {
        return ProbeMode::TrackerDht;
    }
    return std::nullopt;
}

std::string_view to_string(ProbeMode mode) noexcept {
    switch (mode) {
        case ProbeMode::TcpClient:
            return "tcp-client";
        case ProbeMode::UtpClient:
            return "utp-client";
        case ProbeMode::Seeder:
            return "seeder";
        case ProbeMode::Leecher:
            return "leecher";
        case ProbeMode::TrackerDht:
            return "tracker-dht";
    }
    return "unknown";
}

jumpup::common::Result<EndpointSpec> parse_ip_endpoint(std::string_view raw) {
    return parse_endpoint_impl(raw, true);
}

jumpup::common::Result<EndpointSpec> parse_host_port(std::string_view raw) {
    return parse_endpoint_impl(raw, false);
}

bool ProbeOptions::effective_enable_tcp() const noexcept {
    if (enable_tcp.has_value()) {
        return *enable_tcp;
    }
    return mode != ProbeMode::UtpClient;
}

bool ProbeOptions::effective_enable_utp() const noexcept {
    if (enable_utp.has_value()) {
        return *enable_utp;
    }
    return true;
}

bool ProbeOptions::effective_outgoing_utp() const noexcept {
    if (outgoing_utp.has_value()) {
        return *outgoing_utp;
    }
    return effective_enable_utp();
}

bool ProbeOptions::effective_enable_dht() const noexcept {
    if (enable_dht.has_value()) {
        return *enable_dht;
    }
    return !dht_nodes.empty();
}

jumpup::common::Result<ProbeOptions> parse_probe_args(int argc, const char* const* argv) {
    ProbeOptions opts{};

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            opts.show_help = true;
            return jumpup::common::Result<ProbeOptions>::ok(std::move(opts));
        }
        if (arg == "--version") {
            opts.show_version = true;
            return jumpup::common::Result<ProbeOptions>::ok(std::move(opts));
        }
        if (arg == "--json") {
            opts.json = true;
            continue;
        }

        std::string_view flag = arg;
        std::string_view val{};
        bool has_inline_val = false;
        const auto eq = arg.find('=');
        if (eq != std::string_view::npos) {
            flag = arg.substr(0, eq);
            val = arg.substr(eq + 1);
            has_inline_val = true;
        }

        auto need_value = [&](std::string_view& out_val) -> jumpup::common::Result<void> {
            if (has_inline_val) {
                out_val = val;
                return jumpup::common::Result<void>::ok();
            }
            if (i + 1 >= argc) {
                return jumpup::common::Result<void>::err(
                    EINVAL, "missing value for option '" + std::string(flag) + "'");
            }
            out_val = argv[++i];
            return jumpup::common::Result<void>::ok();
        };

        std::string_view v{};
        if (flag == "--mode") {
            if (auto r = need_value(v); !r) {
                return jumpup::common::Result<ProbeOptions>::err(r.error());
            }
            const auto m = parse_probe_mode(v);
            if (!m) {
                return jumpup::common::Result<ProbeOptions>::err(
                    EINVAL, "unsupported --mode '" + std::string(v) + "'");
            }
            opts.mode = *m;
            opts.has_mode = true;
        } else if (flag == "--target") {
            if (auto r = need_value(v); !r) {
                return jumpup::common::Result<ProbeOptions>::err(r.error());
            }
            auto ep = parse_ip_endpoint(v);
            if (!ep) {
                return jumpup::common::Result<ProbeOptions>::err(ep.error());
            }
            opts.targets.push_back(std::move(ep).value());
        } else if (flag == "--listen") {
            if (auto r = need_value(v); !r) {
                return jumpup::common::Result<ProbeOptions>::err(r.error());
            }
            opts.listen_interfaces = std::string(v);
        } else if (flag == "--torrent") {
            if (auto r = need_value(v); !r) {
                return jumpup::common::Result<ProbeOptions>::err(r.error());
            }
            opts.torrent_path = std::string(v);
        } else if (flag == "--out-torrent") {
            if (auto r = need_value(v); !r) {
                return jumpup::common::Result<ProbeOptions>::err(r.error());
            }
            opts.out_torrent_path = std::string(v);
        } else if (flag == "--save-dir") {
            if (auto r = need_value(v); !r) {
                return jumpup::common::Result<ProbeOptions>::err(r.error());
            }
            opts.save_dir = std::string(v);
        } else if (flag == "--payload-size") {
            if (auto r = need_value(v); !r) {
                return jumpup::common::Result<ProbeOptions>::err(r.error());
            }
            auto sz = parse_u64(v);
            if (!sz || sz.value() == 0) {
                return jumpup::common::Result<ProbeOptions>::err(
                    EINVAL, "--payload-size must be a positive integer");
            }
            opts.payload_size = sz.value();
        } else if (flag == "--enable-tcp") {
            if (auto r = need_value(v); !r) {
                return jumpup::common::Result<ProbeOptions>::err(r.error());
            }
            auto b = parse_bool_flag(v);
            if (!b) {
                return jumpup::common::Result<ProbeOptions>::err(b.error());
            }
            opts.enable_tcp = b.value();
        } else if (flag == "--enable-utp") {
            if (auto r = need_value(v); !r) {
                return jumpup::common::Result<ProbeOptions>::err(r.error());
            }
            auto b = parse_bool_flag(v);
            if (!b) {
                return jumpup::common::Result<ProbeOptions>::err(b.error());
            }
            opts.enable_utp = b.value();
        } else if (flag == "--outgoing-utp") {
            if (auto r = need_value(v); !r) {
                return jumpup::common::Result<ProbeOptions>::err(r.error());
            }
            auto b = parse_bool_flag(v);
            if (!b) {
                return jumpup::common::Result<ProbeOptions>::err(b.error());
            }
            opts.outgoing_utp = b.value();
        } else if (flag == "--enable-dht") {
            if (auto r = need_value(v); !r) {
                return jumpup::common::Result<ProbeOptions>::err(r.error());
            }
            auto b = parse_bool_flag(v);
            if (!b) {
                return jumpup::common::Result<ProbeOptions>::err(b.error());
            }
            opts.enable_dht = b.value();
        } else if (flag == "--tracker-url") {
            if (auto r = need_value(v); !r) {
                return jumpup::common::Result<ProbeOptions>::err(r.error());
            }
            if (v.empty()) {
                return jumpup::common::Result<ProbeOptions>::err(
                    EINVAL, "--tracker-url must not be empty");
            }
            opts.tracker_urls.emplace_back(v);
        } else if (flag == "--dht-node") {
            if (auto r = need_value(v); !r) {
                return jumpup::common::Result<ProbeOptions>::err(r.error());
            }
            std::size_t start = 0;
            while (start <= v.size()) {
                const auto comma = v.find(',', start);
                const auto item = (comma == std::string_view::npos)
                                      ? v.substr(start)
                                      : v.substr(start, comma - start);
                if (!item.empty()) {
                    auto ep = parse_host_port(item);
                    if (!ep) {
                        return jumpup::common::Result<ProbeOptions>::err(ep.error());
                    }
                    opts.dht_nodes.push_back(std::move(ep).value());
                }
                if (comma == std::string_view::npos) {
                    break;
                }
                start = comma + 1;
            }
        } else if (flag == "--outgoing-interfaces") {
            if (auto r = need_value(v); !r) {
                return jumpup::common::Result<ProbeOptions>::err(r.error());
            }
            opts.outgoing_interfaces = std::string(v);
        } else if (flag == "--timeout-sec") {
            if (auto r = need_value(v); !r) {
                return jumpup::common::Result<ProbeOptions>::err(r.error());
            }
            auto t = parse_u64(v);
            if (!t || t.value() == 0 || t.value() > 3600) {
                return jumpup::common::Result<ProbeOptions>::err(
                    EINVAL, "--timeout-sec must be in range 1..3600");
            }
            opts.timeout_sec = static_cast<int>(t.value());
        } else {
            return jumpup::common::Result<ProbeOptions>::err(
                EINVAL, "unknown option '" + std::string(arg) + "'");
        }
    }

    if (!opts.has_mode) {
        return jumpup::common::Result<ProbeOptions>::err(EINVAL, "--mode is required");
    }

    if (opts.mode == ProbeMode::TcpClient && opts.targets.empty()) {
        return jumpup::common::Result<ProbeOptions>::err(
            EINVAL, "--mode tcp-client requires at least one --target");
    }
    if (opts.mode == ProbeMode::UtpClient && opts.targets.empty()) {
        return jumpup::common::Result<ProbeOptions>::err(
            EINVAL, "--mode utp-client requires at least one --target");
    }
    if (opts.mode == ProbeMode::Seeder && opts.torrent_path.empty() &&
        opts.out_torrent_path.empty()) {
        return jumpup::common::Result<ProbeOptions>::err(
            EINVAL, "--mode seeder requires --torrent or --out-torrent");
    }
    if (opts.mode == ProbeMode::Leecher && opts.torrent_path.empty()) {
        return jumpup::common::Result<ProbeOptions>::err(
            EINVAL, "--mode leecher requires --torrent");
    }

    return jumpup::common::Result<ProbeOptions>::ok(std::move(opts));
}

std::string probe_usage(std::string_view prog_name) {
    std::ostringstream oss;
    oss << "Usage: " << prog_name << " --mode <mode> [options]\n"
        << "Modes: tcp-client | utp-client | seeder | leecher | tracker-dht\n"
        << "Options:\n"
        << "  --target <ip:port|[ipv6]:port>   Target peer endpoint (repeatable)\n"
        << "  --listen <interfaces>            libtorrent listen_interfaces (or \"\")\n"
        << "  --torrent <path>                 Input .torrent file\n"
        << "  --out-torrent <path>             Output .torrent file (seeder)\n"
        << "  --save-dir <dir>                 Payload directory (default: .)\n"
        << "  --payload-size <bytes>           Generated payload size (default: 65536)\n"
        << "  --enable-tcp <0|1>               Enable incoming/outgoing TCP\n"
        << "  --enable-utp <0|1>               Enable incoming/outgoing uTP\n"
        << "  --outgoing-utp <0|1>             Override enable_outgoing_utp\n"
        << "  --enable-dht <0|1>               Enable DHT\n"
        << "  --tracker-url <url>              Tracker announce URL (repeatable)\n"
        << "  --dht-node <host:port>           DHT bootstrap node (repeatable)\n"
        << "  --outgoing-interfaces <ifaces>   libtorrent outgoing_interfaces\n"
        << "  --timeout-sec <sec>              Timeout in seconds (default: 10)\n"
        << "  --json                           Emit JSON telemetry\n"
        << "  --version                        Print version and exit\n"
        << "  --help                           Show this help message\n";
    return oss.str();
}

std::string json_escape(std::string_view raw) {
    std::string out;
    out.reserve(raw.size() + 8);
    for (const char ch : raw) {
        const auto uch = static_cast<unsigned char>(ch);
        switch (ch) {
            case '"':
                out.append("\\\"");
                break;
            case '\\':
                out.append("\\\\");
                break;
            case '\b':
                out.append("\\b");
                break;
            case '\f':
                out.append("\\f");
                break;
            case '\n':
                out.append("\\n");
                break;
            case '\r':
                out.append("\\r");
                break;
            case '\t':
                out.append("\\t");
                break;
            default:
                if (uch < 0x20u) {
                    char buf[7]{};
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(uch));
                    out.append(buf);
                } else {
                    out.push_back(ch);
                }
                break;
        }
    }
    return out;
}

std::string to_json(const ProbeTelemetry& telemetry) {
    std::ostringstream oss;
    oss << '{';
    oss << "\"ok\":" << (telemetry.ok ? "true" : "false") << ',';
    oss << "\"mode\":\"" << json_escape(telemetry.mode) << "\",";
    oss << "\"libtorrent_version\":\"" << json_escape(telemetry.libtorrent_version) << "\",";
    oss << "\"error\":\"" << json_escape(telemetry.error) << "\",";

    oss << "\"listen_interfaces\":";
    if (telemetry.listen_interfaces.has_value()) {
        oss << '"' << json_escape(*telemetry.listen_interfaces) << '"';
    } else {
        oss << "null";
    }
    oss << ',';

    oss << "\"outgoing_interfaces\":";
    if (telemetry.outgoing_interfaces.has_value()) {
        oss << '"' << json_escape(*telemetry.outgoing_interfaces) << '"';
    } else {
        oss << "null";
    }
    oss << ',';

    oss << "\"enable_tcp\":" << (telemetry.enable_tcp ? "true" : "false") << ',';
    oss << "\"enable_utp\":" << (telemetry.enable_utp ? "true" : "false") << ',';
    oss << "\"outgoing_utp\":" << (telemetry.outgoing_utp ? "true" : "false") << ',';
    oss << "\"enable_dht\":" << (telemetry.enable_dht ? "true" : "false") << ',';
    oss << "\"utp_stream_set_option_noop\":"
        << (telemetry.utp_stream_set_option_noop ? "true" : "false") << ',';
    oss << "\"udp_bind_steering\":\"" << json_escape(telemetry.udp_bind_steering) << "\",";

    oss << "\"listen_succeeded\":";
    append_string_array(oss, telemetry.listen_succeeded);
    oss << ',';

    oss << "\"listen_failed\":";
    append_string_array(oss, telemetry.listen_failed);
    oss << ',';

    oss << "\"connected_peers\":";
    append_string_array(oss, telemetry.connected_peers);
    oss << ',';

    oss << "\"alerts\":[";
    for (std::size_t i = 0; i < telemetry.alerts.size(); ++i) {
        if (i > 0) {
            oss << ',';
        }
        oss << "{\"type\":\"" << json_escape(telemetry.alerts[i].type) << "\",\"message\":\""
            << json_escape(telemetry.alerts[i].message) << "\"}";
    }
    oss << "],";

    oss << "\"bytes_downloaded\":" << telemetry.bytes_downloaded << ',';
    oss << "\"bytes_uploaded\":" << telemetry.bytes_uploaded << ',';
    oss << "\"dht_nodes\":" << telemetry.dht_nodes << ',';
    oss << "\"tracker_replies\":" << telemetry.tracker_replies << ',';
    oss << "\"tracker_errors\":" << telemetry.tracker_errors;
    oss << '}';
    return oss.str();
}

}  // namespace jumpup::steer::probe
