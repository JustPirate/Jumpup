#include "jumpup/platform/notifications.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fcntl.h>
#include <mutex>
#include <string>
#include <sys/types.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

#if JUMPUP_HAVE_SYSTEMD
#include <systemd/sd-bus.h>
#endif

namespace jumpup::platform {

namespace {

constexpr std::size_t kMaxNotifyQueueDepth = 32;
constexpr uint64_t kDbusNotifyTimeoutUsec = 1500ULL * 1000ULL;
constexpr auto kSubprocessTimeout = std::chrono::milliseconds(1500);

std::string read_env_str(const char* name) {
    const char* val = std::getenv(name);
    if (val == nullptr) {
        return {};
    }
    return std::string(val);
}

void redirect_stdio_to_devnull() noexcept {
    const int devnull = ::open("/dev/null", O_RDWR);
    if (devnull < 0) {
        return;
    }
    (void)::dup2(devnull, STDIN_FILENO);
    (void)::dup2(devnull, STDOUT_FILENO);
    (void)::dup2(devnull, STDERR_FILENO);
    if (devnull > STDERR_FILENO) {
        ::close(devnull);
    }
}

bool run_notify_command_execvp(const std::string& cmd,
                               const DesktopNotification& notification) {
    if (cmd.empty()) {
        return false;
    }

    std::vector<std::string> args;
    args.reserve(9);
    args.push_back(cmd);
    args.push_back("--app-name=JumpUp");
    args.push_back("--urgency=" + std::string(to_string(notification.urgency)));
    args.push_back("--icon=" + (notification.icon_name.empty()
                                    ? std::string("jumpup")
                                    : notification.icon_name));
    if (!notification.category.empty()) {
        args.push_back("--category=" + notification.category);
    }
    if (notification.expire_timeout_ms >= 0) {
        args.push_back("--expire-time=" +
                       std::to_string(notification.expire_timeout_ms));
    }
    args.push_back("--");
    args.push_back(notification.title);
    if (!notification.body.empty()) {
        args.push_back(notification.body);
    }

    std::vector<char*> argv;
    argv.reserve(args.size() + 1);
    for (auto& s : args) {
        argv.push_back(s.data());
    }
    argv.push_back(nullptr);

    const pid_t pid = ::fork();
    if (pid < 0) {
        return false;
    }
    if (pid == 0) {
        redirect_stdio_to_devnull();
        ::execvp(cmd.c_str(), argv.data());
        ::_exit(127);
    }

    const auto deadline = std::chrono::steady_clock::now() + kSubprocessTimeout;
    int status = 0;
    for (;;) {
        const pid_t wr = ::waitpid(pid, &status, WNOHANG);
        if (wr == pid) {
            return WIFEXITED(status) && WEXITSTATUS(status) == 0;
        }
        if (wr < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            (void)::kill(pid, SIGKILL);
            while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
            }
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

#if JUMPUP_HAVE_SYSTEMD
bool send_via_sdbus(sd_bus** bus_ptr, const DesktopNotification& notification) {
    if (bus_ptr == nullptr) {
        return false;
    }
    if (*bus_ptr == nullptr) {
        if (::sd_bus_open_user(bus_ptr) < 0) {
            *bus_ptr = nullptr;
            return false;
        }
    }

    sd_bus_message* msg = nullptr;
    int r = ::sd_bus_message_new_method_call(
        *bus_ptr, &msg,
        "org.freedesktop.Notifications",
        "/org/freedesktop/Notifications",
        "org.freedesktop.Notifications",
        "Notify");
    if (r < 0) {
        if (msg != nullptr) {
            ::sd_bus_message_unref(msg);
        }
        return false;
    }

    const std::string& icon =
        notification.icon_name.empty() ? std::string("jumpup")
                                       : notification.icon_name;

    r = ::sd_bus_message_append(
        msg, "susss",
        "JumpUp",
        static_cast<uint32_t>(0),
        icon.c_str(),
        notification.title.c_str(),
        notification.body.c_str());

    if (r >= 0) {
        r = ::sd_bus_message_open_container(msg, 'a', "s");
        if (r >= 0) {
            r = ::sd_bus_message_close_container(msg);
        }
    }

    if (r >= 0) {
        r = ::sd_bus_message_open_container(msg, 'a', "{sv}");
    }
    if (r >= 0) {
        r = ::sd_bus_message_open_container(msg, 'e', "sv");
        if (r >= 0) {
            r = ::sd_bus_message_append_basic(msg, 's', "urgency");
        }
        if (r >= 0) {
            r = ::sd_bus_message_open_container(msg, 'v', "y");
            if (r >= 0) {
                const uint8_t urg = static_cast<uint8_t>(notification.urgency);
                r = ::sd_bus_message_append_basic(msg, 'y', &urg);
                if (r >= 0) {
                    r = ::sd_bus_message_close_container(msg);
                }
            }
        }
        if (r >= 0) {
            r = ::sd_bus_message_close_container(msg);
        }
    }
    if (r >= 0 && !notification.category.empty()) {
        r = ::sd_bus_message_open_container(msg, 'e', "sv");
        if (r >= 0) {
            r = ::sd_bus_message_append_basic(msg, 's', "category");
        }
        if (r >= 0) {
            r = ::sd_bus_message_open_container(msg, 'v', "s");
            if (r >= 0) {
                r = ::sd_bus_message_append_basic(
                    msg, 's', notification.category.c_str());
                if (r >= 0) {
                    r = ::sd_bus_message_close_container(msg);
                }
            }
        }
        if (r >= 0) {
            r = ::sd_bus_message_close_container(msg);
        }
    }
    if (r >= 0) {
        r = ::sd_bus_message_close_container(msg);
    }

    if (r >= 0) {
        const int32_t timeout_ms = notification.expire_timeout_ms;
        r = ::sd_bus_message_append_basic(msg, 'i', &timeout_ms);
    }

    if (r < 0) {
        ::sd_bus_message_unref(msg);
        return false;
    }

    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message* reply = nullptr;
    r = ::sd_bus_call(*bus_ptr, msg, kDbusNotifyTimeoutUsec, &error, &reply);
    ::sd_bus_error_free(&error);
    ::sd_bus_message_unref(msg);
    if (reply != nullptr) {
        ::sd_bus_message_unref(reply);
    }

    if (r < 0) {
        if (r == -ENOTCONN || r == -ECONNRESET || r == -EPIPE) {
            *bus_ptr = ::sd_bus_flush_close_unref(*bus_ptr);
        }
        return false;
    }
    return true;
}
#endif

class LinuxDesktopNotifier final : public INotificationSink {
public:
    LinuxDesktopNotifier() = default;

    ~LinuxDesktopNotifier() override {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopping_ = true;
            queue_.clear();
        }
        cv_.notify_all();
        if (worker_thread_.joinable()) {
            worker_thread_.join();
        }
    }

    LinuxDesktopNotifier(const LinuxDesktopNotifier&) = delete;
    LinuxDesktopNotifier& operator=(const LinuxDesktopNotifier&) = delete;

    void notify(const DesktopNotification& notification) override {
        const std::string hook_cmd = read_env_str("JUMPUP_NOTIFY_CMD");
        const std::string dbus_addr = read_env_str("DBUS_SESSION_BUS_ADDRESS");
        if (hook_cmd.empty() && dbus_addr.empty()) {
            // Headless environment: silently skip without spawning worker threads.
            return;
        }

        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_) {
            return;
        }
        if (!worker_started_) {
            worker_started_ = true;
            worker_thread_ = std::thread(&LinuxDesktopNotifier::worker_loop, this);
        }
        if (queue_.size() >= kMaxNotifyQueueDepth) {
            auto evict_it = std::find_if(
                queue_.begin(), queue_.end(),
                [](const DesktopNotification& queued) {
                    return queued.urgency != NotificationUrgency::Critical;
                });
            if (evict_it != queue_.end()) {
                queue_.erase(evict_it);
            } else {
                queue_.pop_front();
            }
        }
        queue_.push_back(notification);
        cv_.notify_one();
    }

private:
    void worker_loop() {
#if JUMPUP_HAVE_SYSTEMD
        sd_bus* bus = nullptr;
#endif
        for (;;) {
            DesktopNotification item;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                cv_.wait(lock, [this]() {
                    return stopping_ || !queue_.empty();
                });
                if (stopping_ && queue_.empty()) {
                    break;
                }
                item = std::move(queue_.front());
                queue_.pop_front();
            }

            const std::string hook_cmd = read_env_str("JUMPUP_NOTIFY_CMD");
            if (!hook_cmd.empty()) {
                (void)run_notify_command_execvp(hook_cmd, item);
                continue;
            }

            const std::string dbus_addr = read_env_str("DBUS_SESSION_BUS_ADDRESS");
            if (dbus_addr.empty()) {
                continue;
            }

            bool sent = false;
#if JUMPUP_HAVE_SYSTEMD
            sent = send_via_sdbus(&bus, item);
#endif
            if (!sent) {
                (void)run_notify_command_execvp("notify-send", item);
            }
        }
#if JUMPUP_HAVE_SYSTEMD
        if (bus != nullptr) {
            ::sd_bus_flush_close_unref(bus);
        }
#endif
    }

    std::mutex mutex_{};
    std::condition_variable cv_{};
    std::deque<DesktopNotification> queue_{};
    std::thread worker_thread_{};
    bool worker_started_ = false;
    bool stopping_ = false;
};

}  // namespace

std::unique_ptr<INotificationSink> create_desktop_notifier() {
    return std::make_unique<LinuxDesktopNotifier>();
}

}  // namespace jumpup::platform
