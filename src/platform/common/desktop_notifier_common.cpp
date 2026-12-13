#include "jumpup/platform/notifications.hpp"

#include <algorithm>
#include <utility>

namespace jumpup::platform {

NotificationDispatcher::NotificationDispatcher(
    std::shared_ptr<INotificationSink> sink,
    std::chrono::milliseconds cooldown,
    std::size_t max_dedup_entries)
    : sink_(std::move(sink)),
      cooldown_(cooldown < std::chrono::milliseconds::zero()
                    ? std::chrono::milliseconds::zero()
                    : cooldown),
      max_dedup_entries_(std::min(max_dedup_entries, kMaxDedupEntries)) {}

void NotificationDispatcher::set_enabled(bool enabled) noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    enabled_ = enabled;
}

bool NotificationDispatcher::is_enabled() const noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    return enabled_;
}

void NotificationDispatcher::set_cooldown(
    std::chrono::milliseconds cooldown) noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    cooldown_ = cooldown < std::chrono::milliseconds::zero()
                    ? std::chrono::milliseconds::zero()
                    : cooldown;
}

std::chrono::milliseconds NotificationDispatcher::cooldown() const noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    return cooldown_;
}

void NotificationDispatcher::set_sink(std::shared_ptr<INotificationSink> sink) {
    std::lock_guard<std::mutex> lock(mutex_);
    sink_ = std::move(sink);
}

bool NotificationDispatcher::dispatch(const DesktopNotification& notification) {
    return dispatch_at(notification, std::chrono::steady_clock::now());
}

bool NotificationDispatcher::dispatch_at(
    const DesktopNotification& notification,
    std::chrono::steady_clock::time_point now) {
    if (notification.title.empty() && notification.body.empty()) {
        return false;
    }

    std::shared_ptr<INotificationSink> sink_copy;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!enabled_ || !sink_) {
            return false;
        }

        if (!notification.dedup_key.empty() &&
            cooldown_ > std::chrono::milliseconds::zero() &&
            max_dedup_entries_ > 0u) {
            const auto it = last_dispatched_.find(notification.dedup_key);
            if (it != last_dispatched_.end()) {
                if (now >= it->second && (now - it->second) < cooldown_) {
                    return false;
                }
                it->second = now;
            } else {
                evict_if_needed_locked(now);
                last_dispatched_.emplace(notification.dedup_key, now);
            }
        }

        sink_copy = sink_;
    }

    sink_copy->notify(notification);
    return true;
}

std::size_t NotificationDispatcher::dedup_cache_size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return last_dispatched_.size();
}

void NotificationDispatcher::clear_dedup_cache() {
    std::lock_guard<std::mutex> lock(mutex_);
    last_dispatched_.clear();
}

void NotificationDispatcher::evict_if_needed_locked(
    std::chrono::steady_clock::time_point now) {
    if (max_dedup_entries_ == 0u ||
        last_dispatched_.size() < max_dedup_entries_) {
        return;
    }

    // First drop any expired entries.
    for (auto it = last_dispatched_.begin(); it != last_dispatched_.end();) {
        if (now >= it->second && (now - it->second) >= cooldown_) {
            it = last_dispatched_.erase(it);
        } else {
            ++it;
        }
    }

    // If still at capacity, evict oldest entries until below cap.
    while (last_dispatched_.size() >= max_dedup_entries_) {
        auto oldest = last_dispatched_.begin();
        for (auto it = std::next(oldest); it != last_dispatched_.end(); ++it) {
            if (it->second < oldest->second) {
                oldest = it;
            }
        }
        last_dispatched_.erase(oldest);
    }
}

#if !defined(__linux__) && !defined(_WIN32) && !defined(__APPLE__)
namespace {

class NoopNotificationSink final : public INotificationSink {
public:
    void notify(const DesktopNotification& notification) override {
        (void)notification;
    }
};

}  // namespace

std::unique_ptr<INotificationSink> create_desktop_notifier() {
    return std::make_unique<NoopNotificationSink>();
}
#endif

}  // namespace jumpup::platform
