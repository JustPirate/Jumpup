#ifdef __APPLE__

#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#if JUMPUP_HAVE_USER_NOTIFICATIONS
#import <UserNotifications/UserNotifications.h>
#endif

#include "jumpup/platform/notifications.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <crt_externs.h>
#include <deque>
#include <fcntl.h>
#include <mutex>
#include <signal.h>
#include <spawn.h>
#include <string>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

namespace jumpup::platform {

namespace {

constexpr std::size_t kMaxNotifyQueueDepth = 32;
constexpr auto kOsascriptTimeout = std::chrono::milliseconds(1500);

bool has_macos_gui_session() noexcept {
    if (std::getenv("SSH_CONNECTION") != nullptr ||
        std::getenv("SSH_TTY") != nullptr) {
        return false;
    }
    CFDictionaryRef dict = ::CGSessionCopyCurrentDictionary();
    if (dict == nullptr) {
        return false;
    }
    bool gui_ready = false;
    const void* login_done =
        ::CFDictionaryGetValue(dict, kCGSessionLoginDoneKey);
    if (login_done != nullptr &&
        ::CFGetTypeID(login_done) == ::CFBooleanGetTypeID()) {
        gui_ready = ::CFBooleanGetValue(static_cast<CFBooleanRef>(login_done));
    } else {
        const void* on_console =
            ::CFDictionaryGetValue(dict, kCGSessionOnConsoleKey);
        if (on_console != nullptr &&
            ::CFGetTypeID(on_console) == ::CFBooleanGetTypeID()) {
            gui_ready =
                ::CFBooleanGetValue(static_cast<CFBooleanRef>(on_console));
        }
    }
    ::CFRelease(dict);
    return gui_ready;
}

bool has_bundle_identifier() noexcept {
    @autoreleasepool {
        NSBundle* bundle = [NSBundle mainBundle];
        if (bundle == nil) {
            return false;
        }
        NSString* bid = [bundle bundleIdentifier];
        return bid != nil && [bid length] > 0;
    }
}

NSString* nsstring_from_utf8(const std::string& s, NSString* fallback = @"") {
    if (s.empty()) {
        return fallback;
    }
    NSString* ns = [[NSString alloc] initWithBytes:s.data()
                                            length:s.size()
                                          encoding:NSUTF8StringEncoding];
    return ns != nil ? ns : fallback;
}

bool send_via_user_notifications(const DesktopNotification& item) {
#if JUMPUP_HAVE_USER_NOTIFICATIONS
    // CRITICAL: Never call [UNUserNotificationCenter currentNotificationCenter]
    // in unbundled CLI/daemon/CTest binaries where bundleIdentifier is nil, or
    // Apple's framework throws NSInternalInconsistencyException (SIGABRT).
    if (!has_bundle_identifier()) {
        return false;
    }
    if (@available(macOS 10.14, *)) {
        @autoreleasepool {
            @try {
                UNUserNotificationCenter* center =
                    [UNUserNotificationCenter currentNotificationCenter];
                if (center == nil) {
                    return false;
                }

                __block BOOL authorized = NO;
                dispatch_semaphore_t auth_sem = dispatch_semaphore_create(0);
                [center
                    requestAuthorizationWithOptions:
                        (UNAuthorizationOptionAlert | UNAuthorizationOptionSound)
                                  completionHandler:^(BOOL granted,
                                                      NSError* _Nullable error) {
                                      (void)error;
                                      authorized = granted;
                                      dispatch_semaphore_signal(auth_sem);
                                  }];
                const dispatch_time_t auth_wait = dispatch_time(
                    DISPATCH_TIME_NOW, static_cast<int64_t>(1500) * 1000000LL);
                if (dispatch_semaphore_wait(auth_sem, auth_wait) != 0 ||
                    !authorized) {
                    return false;
                }

                UNMutableNotificationContent* content =
                    [[UNMutableNotificationContent alloc] init];
                content.title = nsstring_from_utf8(item.title, @"JumpUp");
                if (!item.body.empty()) {
                    content.body = nsstring_from_utf8(item.body, @"");
                }
                if (item.urgency != NotificationUrgency::Low) {
                    content.sound = [UNNotificationSound defaultSound];
                }

                NSString* req_id = [[NSUUID UUID] UUIDString];
                UNNotificationRequest* req =
                    [UNNotificationRequest requestWithIdentifier:req_id
                                                         content:content
                                                         trigger:nil];

                __block BOOL delivered = NO;
                dispatch_semaphore_t add_sem = dispatch_semaphore_create(0);
                [center
                    addNotificationRequest:req
                     withCompletionHandler:^(NSError* _Nullable error) {
                         delivered = (error == nil);
                         dispatch_semaphore_signal(add_sem);
                     }];
                const dispatch_time_t add_wait = dispatch_time(
                    DISPATCH_TIME_NOW, static_cast<int64_t>(1500) * 1000000LL);
                if (dispatch_semaphore_wait(add_sem, add_wait) != 0) {
                    return false;
                }
                return delivered == YES;
            } @catch (NSException*) {
                return false;
            }
        }
    }
#else
    (void)item;
#endif
    return false;
}

bool send_via_osascript(const DesktopNotification& item) {
    // Pass body and title via argv ("on run argv") so no shell or AppleScript
    // escaping/injection is ever possible.
    std::string body_arg = item.body;
    std::string title_arg = item.title.empty() ? std::string("JumpUp") : item.title;

    std::vector<std::string> args{
        "/usr/bin/osascript",
        "-e",
        "on run argv",
        "-e",
        "display notification (item 1 of argv) with title (item 2 of argv)",
        "-e",
        "end run",
        "--",
        body_arg,
        title_arg,
    };

    std::vector<char*> argv;
    argv.reserve(args.size() + 1u);
    for (auto& s : args) {
        argv.push_back(s.data());
    }
    argv.push_back(nullptr);

    posix_spawn_file_actions_t actions;
    ::posix_spawn_file_actions_init(&actions);
    ::posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null",
                                       O_RDONLY, 0);
    ::posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null",
                                       O_WRONLY, 0);
    ::posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null",
                                       O_WRONLY, 0);

    pid_t pid = -1;
    char** envp = *::_NSGetEnviron();
    const int rc = ::posix_spawn(&pid, "/usr/bin/osascript", &actions, nullptr,
                                 argv.data(), envp);
    ::posix_spawn_file_actions_destroy(&actions);
    if (rc != 0 || pid <= 0) {
        return false;
    }

    const auto deadline = std::chrono::steady_clock::now() + kOsascriptTimeout;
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
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

class MacDesktopNotifier final : public INotificationSink {
public:
    MacDesktopNotifier() = default;

    ~MacDesktopNotifier() override {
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

    MacDesktopNotifier(const MacDesktopNotifier&) = delete;
    MacDesktopNotifier& operator=(const MacDesktopNotifier&) = delete;

    void notify(const DesktopNotification& notification) override {
        if (!has_macos_gui_session()) {
            // Headless / SSH / non-Aqua session: skip cleanly without threads.
            return;
        }

        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_) {
            return;
        }
        if (!worker_started_) {
            worker_started_ = true;
            worker_thread_ =
                std::thread(&MacDesktopNotifier::worker_loop, this);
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

            if (!has_macos_gui_session()) {
                continue;
            }
            if (!send_via_user_notifications(item)) {
                (void)send_via_osascript(item);
            }
        }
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
    return std::make_unique<MacDesktopNotifier>();
}

}  // namespace jumpup::platform

#endif  // __APPLE__
