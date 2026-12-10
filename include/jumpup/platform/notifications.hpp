#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>

namespace jumpup::platform {

enum class NotificationUrgency : uint8_t {
    Low = 0,
    Normal = 1,
    Critical = 2
};

[[nodiscard]] constexpr std::string_view to_string(
    NotificationUrgency urgency) noexcept {
    switch (urgency) {
        case NotificationUrgency::Low:
            return "low";
        case NotificationUrgency::Normal:
            return "normal";
        case NotificationUrgency::Critical:
            return "critical";
    }
    return "normal";
}

struct DesktopNotification {
    std::string title{};
    std::string body{};
    NotificationUrgency urgency = NotificationUrgency::Normal;
    std::string dedup_key{};
    std::string icon_name{"jumpup"};
    std::string category{};
    int32_t expire_timeout_ms = -1;

    bool operator==(const DesktopNotification&) const = default;
};

class INotificationSink {
public:
    virtual ~INotificationSink() = default;

    // Non-blocking notification submission. Implementations must not throw
    // or stall caller threads.
    virtual void notify(const DesktopNotification& notification) = 0;
};

class NotificationDispatcher {
public:
    static constexpr std::size_t kMaxDedupEntries = 256;

    explicit NotificationDispatcher(
        std::shared_ptr<INotificationSink> sink,
        std::chrono::milliseconds cooldown = std::chrono::seconds(30),
        std::size_t max_dedup_entries = kMaxDedupEntries);

    void set_enabled(bool enabled) noexcept;
    [[nodiscard]] bool is_enabled() const noexcept;

    void set_cooldown(std::chrono::milliseconds cooldown) noexcept;
    [[nodiscard]] std::chrono::milliseconds cooldown() const noexcept;

    void set_sink(std::shared_ptr<INotificationSink> sink);

    bool dispatch(const DesktopNotification& notification);
    bool dispatch_at(const DesktopNotification& notification,
                     std::chrono::steady_clock::time_point now);

    [[nodiscard]] std::size_t dedup_cache_size() const;
    void clear_dedup_cache();

private:
    void evict_if_needed_locked(std::chrono::steady_clock::time_point now);

    mutable std::mutex mutex_{};
    std::shared_ptr<INotificationSink> sink_{};
    bool enabled_ = true;
    std::chrono::milliseconds cooldown_{std::chrono::seconds(30)};
    std::size_t max_dedup_entries_ = kMaxDedupEntries;
    std::unordered_map<std::string, std::chrono::steady_clock::time_point>
        last_dispatched_{};
};

// Creates the platform desktop notification sink.
// On Linux, dispatches asynchronously via sd-bus (org.freedesktop.Notifications)
// or JUMPUP_NOTIFY_CMD / notify-send via fork+execvp; headless environments with
// empty DBUS_SESSION_BUS_ADDRESS and no JUMPUP_NOTIFY_CMD silently skip.
// On non-Linux platforms, returns a non-null no-op sink.
[[nodiscard]] std::unique_ptr<INotificationSink> create_desktop_notifier();

}  // namespace jumpup::platform
