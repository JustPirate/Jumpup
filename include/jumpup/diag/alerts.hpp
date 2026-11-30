#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace jumpup::diag {

enum class AlertSeverity : uint8_t {
    Info,
    Warning,
    Error,
    Critical
};

[[nodiscard]] std::string_view to_string(AlertSeverity severity) noexcept;

struct AlertEntry {
    uint64_t id = 0;
    std::chrono::system_clock::time_point timestamp{};
    AlertSeverity severity = AlertSeverity::Info;
    std::string component{};
    std::string code{};
    std::string message{};
    std::string ifname{};

    bool operator==(const AlertEntry&) const = default;
};

class AlertRingBuffer {
public:
    explicit AlertRingBuffer(std::size_t capacity = 256);

    uint64_t push_alert(AlertSeverity severity,
                        std::string_view component,
                        std::string_view code,
                        std::string_view message,
                        std::string_view ifname = {});

    // Returns up to `limit` most recent alerts in newest-first order.
    // `limit == 0` returns all buffered alerts.
    [[nodiscard]] std::vector<AlertEntry> recent_alerts(
        std::size_t limit = 0) const;

    // Returns alerts with id > after_id in chronological (oldest-first) order.
    [[nodiscard]] std::vector<AlertEntry> alerts_since(uint64_t after_id) const;

    [[nodiscard]] std::size_t size() const;
    [[nodiscard]] std::size_t capacity() const noexcept { return capacity_; }
    [[nodiscard]] uint64_t total_pushed() const;
    void clear();

private:
    std::size_t capacity_;
    mutable std::mutex mutex_{};
    std::vector<AlertEntry> ring_{};
    std::size_t head_ = 0;
    std::size_t count_ = 0;
    uint64_t next_id_ = 1;
};

}  // namespace jumpup::diag
