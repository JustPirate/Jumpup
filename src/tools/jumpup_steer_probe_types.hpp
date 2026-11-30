#pragma once

#include "jumpup/common/types.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace jumpup::steer::probe {

enum class ProbeMode : uint8_t {
    TcpClient,
    UtpClient,
    Seeder,
    Leecher,
    TrackerDht
};

[[nodiscard]] std::optional<ProbeMode> parse_probe_mode(std::string_view raw) noexcept;
[[nodiscard]] std::string_view to_string(ProbeMode mode) noexcept;

struct EndpointSpec {
    std::string host{};
    uint16_t port = 0;
    bool is_ipv6 = false;

    bool operator==(const EndpointSpec&) const = default;
};

[[nodiscard]] jumpup::common::Result<EndpointSpec> parse_ip_endpoint(std::string_view raw);
[[nodiscard]] jumpup::common::Result<EndpointSpec> parse_host_port(std::string_view raw);

struct ProbeOptions {
    bool show_help = false;
    bool show_version = false;
    ProbeMode mode = ProbeMode::TcpClient;
    bool has_mode = false;

    std::vector<EndpointSpec> targets{};
    std::optional<std::string> listen_interfaces{};
    std::string torrent_path{};
    std::string out_torrent_path{};
    std::string save_dir = ".";
    uint64_t payload_size = 65536;

    std::optional<bool> enable_tcp{};
    std::optional<bool> enable_utp{};
    std::optional<bool> outgoing_utp{};
    std::optional<bool> enable_dht{};

    std::vector<std::string> tracker_urls{};
    std::vector<EndpointSpec> dht_nodes{};
    std::optional<std::string> outgoing_interfaces{};

    int timeout_sec = 10;
    bool json = false;

    [[nodiscard]] bool effective_enable_tcp() const noexcept;
    [[nodiscard]] bool effective_enable_utp() const noexcept;
    [[nodiscard]] bool effective_outgoing_utp() const noexcept;
    [[nodiscard]] bool effective_enable_dht() const noexcept;
};

[[nodiscard]] jumpup::common::Result<ProbeOptions> parse_probe_args(int argc,
                                                                    const char* const* argv);
[[nodiscard]] std::string probe_usage(std::string_view prog_name);

struct AlertRecord {
    std::string type{};
    std::string message{};

    bool operator==(const AlertRecord&) const = default;
};

struct ProbeTelemetry {
    bool ok = false;
    std::string mode{};
    std::string libtorrent_version{};
    std::string error{};

    std::optional<std::string> listen_interfaces{};
    std::optional<std::string> outgoing_interfaces{};

    bool enable_tcp = false;
    bool enable_utp = false;
    bool outgoing_utp = false;
    bool enable_dht = false;

    bool utp_stream_set_option_noop = false;
    std::string udp_bind_steering{};

    std::vector<std::string> listen_succeeded{};
    std::vector<std::string> listen_failed{};
    std::vector<std::string> connected_peers{};
    std::vector<AlertRecord> alerts{};

    uint64_t bytes_downloaded = 0;
    uint64_t bytes_uploaded = 0;
    int dht_nodes = 0;
    int tracker_replies = 0;
    int tracker_errors = 0;
};

[[nodiscard]] std::string json_escape(std::string_view raw);
[[nodiscard]] std::string to_json(const ProbeTelemetry& telemetry);

}  // namespace jumpup::steer::probe
