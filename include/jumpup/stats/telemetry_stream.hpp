#pragma once

#include "jumpup/common/types.hpp"
#include "jumpup/stats/stats.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace jumpup::stats {

struct TelemetryStreamOptions {
    std::chrono::milliseconds push_interval{1000};
    bool tick_aggregator = true;
    bool preview_mode = false;

    bool enable_ws_server = false;
    std::string ws_bind = "127.0.0.1";
    uint16_t ws_port = 0;  // 0 = ephemeral port

    bool enable_ipc_server = false;
    std::string ipc_endpoint{};  // POSIX: <104-byte AF_UNIX path; Windows: \\.\pipe\...

    std::size_t max_clients = 64;
};

class TelemetryStream {
public:
    using FrameCallback =
        std::function<void(uint64_t sequence, const std::string& json_payload)>;

    explicit TelemetryStream(StatsAggregator& aggregator,
                             TelemetryStreamOptions opts = {});
    ~TelemetryStream();

    TelemetryStream(const TelemetryStream&) = delete;
    TelemetryStream& operator=(const TelemetryStream&) = delete;
    TelemetryStream(TelemetryStream&&) = delete;
    TelemetryStream& operator=(TelemetryStream&&) = delete;

    [[nodiscard]] common::Result<void> start();
    void stop();
    [[nodiscard]] bool is_running() const noexcept;

    [[nodiscard]] uint64_t subscribe(FrameCallback cb);
    void unsubscribe(uint64_t id);

    void notify_now();

    [[nodiscard]] std::string latest_snapshot_json() const;
    [[nodiscard]] uint16_t ws_port() const noexcept;
    [[nodiscard]] std::string ipc_endpoint() const;
    [[nodiscard]] std::size_t subscriber_count() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace jumpup::stats
