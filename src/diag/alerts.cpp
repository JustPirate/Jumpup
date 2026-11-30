#include "jumpup/diag/alerts.hpp"

#include <algorithm>
#include <utility>

namespace jumpup::diag {

std::string_view to_string(AlertSeverity severity) noexcept {
    switch (severity) {
        case AlertSeverity::Info:
            return "INFO";
        case AlertSeverity::Warning:
            return "WARNING";
        case AlertSeverity::Error:
            return "ERROR";
        case AlertSeverity::Critical:
            return "CRITICAL";
    }
    return "INFO";
}

AlertRingBuffer::AlertRingBuffer(std::size_t capacity)
    : capacity_(std::max<std::size_t>(1u, capacity)),
      ring_(capacity_) {}

uint64_t AlertRingBuffer::push_alert(AlertSeverity severity,
                                     std::string_view component,
                                     std::string_view code,
                                     std::string_view message,
                                     std::string_view ifname) {
    std::lock_guard<std::mutex> lock(mutex_);
    const uint64_t assigned_id = next_id_++;

    AlertEntry entry{};
    entry.id = assigned_id;
    entry.timestamp = std::chrono::system_clock::now();
    entry.severity = severity;
    entry.component = std::string(component);
    entry.code = std::string(code);
    entry.message = std::string(message);
    entry.ifname = std::string(ifname);

    ring_[head_] = std::move(entry);
    head_ = (head_ + 1u) % capacity_;
    if (count_ < capacity_) {
        ++count_;
    }
    return assigned_id;
}

std::vector<AlertEntry> AlertRingBuffer::recent_alerts(std::size_t limit) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const std::size_t n =
        (limit == 0u || limit > count_) ? count_ : limit;
    std::vector<AlertEntry> out;
    out.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t idx = (head_ + capacity_ - 1u - i) % capacity_;
        out.push_back(ring_[idx]);
    }
    return out;
}

std::vector<AlertEntry> AlertRingBuffer::alerts_since(uint64_t after_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<AlertEntry> out;
    if (count_ == 0u) {
        return out;
    }
    const std::size_t oldest_idx = (head_ + capacity_ - count_) % capacity_;
    for (std::size_t i = 0; i < count_; ++i) {
        const std::size_t idx = (oldest_idx + i) % capacity_;
        if (ring_[idx].id > after_id) {
            out.push_back(ring_[idx]);
        }
    }
    return out;
}

std::size_t AlertRingBuffer::size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return count_;
}

uint64_t AlertRingBuffer::total_pushed() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return next_id_ - 1u;
}

void AlertRingBuffer::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    head_ = 0;
    count_ = 0;
}

}  // namespace jumpup::diag
