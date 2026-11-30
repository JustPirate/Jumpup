#pragma once

#include <chrono>
#include <cstdint>
#include <string>

namespace jumpup::bw_meter {

struct InterfaceBandwidth {
    std::string ifname{};
    std::string native_id{};
    uint32_t ifindex = 0;

    double rx_bps = 0.0;
    double tx_bps = 0.0;
    uint64_t total_rx_bytes = 0;
    uint64_t total_tx_bytes = 0;
    uint64_t rx_packets = 0;
    uint64_t tx_packets = 0;
    uint64_t rx_errors = 0;
    uint64_t tx_errors = 0;
    uint64_t rx_dropped = 0;
    uint64_t tx_dropped = 0;

    uint64_t torrent_rx_bytes = 0;
    uint64_t torrent_tx_bytes = 0;
    double torrent_rx_bps = 0.0;
    double torrent_tx_bps = 0.0;
    double background_rx_bps = 0.0;
    double background_tx_bps = 0.0;

    double ewma_dl_capacity_mbps = 10.0;
    double ewma_ul_capacity_mbps = 10.0;
    double available_dl_mbps = 10.0;
    double available_ul_mbps = 10.0;
    double dl_utilization = 0.0;
    double ul_utilization = 0.0;

    bool is_metered = false;
    uint64_t metered_limit_bytes = 0;
    uint64_t metered_bytes_used = 0;
    bool metered_cap_reached = false;

    std::chrono::steady_clock::time_point last_sample_at{};

    bool operator==(const InterfaceBandwidth&) const = default;
};

[[nodiscard]] uint64_t compute_counter_delta(
    uint64_t prev,
    uint64_t curr,
    double dt_sec) noexcept;

}  // namespace jumpup::bw_meter
