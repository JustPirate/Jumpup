#include "jumpup/platform/notifications.hpp"
#include "jumpup/platform/tray.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#if !defined(_WIN32)
#include <csignal>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

using namespace jumpup::platform;
namespace fs = std::filesystem;

class ScopedEnvVar {
public:
    explicit ScopedEnvVar(std::string name) : name_(std::move(name)) {
        const char* cur = std::getenv(name_.c_str());
        if (cur != nullptr) {
            had_original_ = true;
            original_value_ = cur;
        }
    }

    ~ScopedEnvVar() { restore(); }

    ScopedEnvVar(const ScopedEnvVar&) = delete;
    ScopedEnvVar& operator=(const ScopedEnvVar&) = delete;

    void set(const std::string& value) const {
#if defined(_WIN32)
        (void)::_putenv_s(name_.c_str(), value.c_str());
#else
        (void)::setenv(name_.c_str(), value.c_str(), 1);
#endif
    }

    void unset() const {
#if defined(_WIN32)
        (void)::_putenv_s(name_.c_str(), "");
#else
        (void)::unsetenv(name_.c_str());
#endif
    }

    void restore() const {
        if (had_original_) {
            set(original_value_);
        } else {
            unset();
        }
    }

private:
    std::string name_{};
    bool had_original_ = false;
    std::string original_value_{};
};

class RecordingNotificationSink final : public INotificationSink {
public:
    void notify(const DesktopNotification& notification) override {
        std::lock_guard<std::mutex> lock(mutex_);
        received_.push_back(notification);
    }

    std::vector<DesktopNotification> snapshot() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return received_;
    }

    std::size_t count() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return received_.size();
    }

private:
    mutable std::mutex mutex_{};
    std::vector<DesktopNotification> received_{};
};

#if !defined(_WIN32)
struct ScopedTempDir {
    fs::path path{};

    explicit ScopedTempDir(const std::string& tag) {
        const auto pid = static_cast<unsigned long>(::getpid());
        path = fs::temp_directory_path() /
               ("jumpup_desktop_test_" + tag + "_" + std::to_string(pid));
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path, ec);
    }

    ~ScopedTempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }

    ScopedTempDir(const ScopedTempDir&) = delete;
    ScopedTempDir& operator=(const ScopedTempDir&) = delete;
};

void write_executable_script(const fs::path& p, std::string_view content) {
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    ASSERT_TRUE(ofs.is_open()) << "Failed to create script: " << p;
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
    ASSERT_TRUE(ofs.good());
    ofs.close();
    ASSERT_EQ(::chmod(p.c_str(), 0755), 0);
}

std::vector<std::string> read_nul_separated_file(const fs::path& p) {
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs.is_open()) {
        return {};
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    const std::string raw = oss.str();
    std::vector<std::string> out;
    std::size_t pos = 0;
    while (pos < raw.size()) {
        const std::size_t nul = raw.find('\0', pos);
        if (nul == std::string::npos) {
            out.emplace_back(raw.substr(pos));
            break;
        }
        out.emplace_back(raw.substr(pos, nul - pos));
        pos = nul + 1;
    }
    return out;
}

bool wait_for_file(const fs::path& p, std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        std::error_code ec;
        if (fs::exists(p, ec) && !ec) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    std::error_code ec;
    return fs::exists(p, ec) && !ec;
}
#endif  // !defined(_WIN32)

// -----------------------------------------------------------------------------
// 1. NotificationDispatcher Tests
// -----------------------------------------------------------------------------

TEST(NotificationDispatcherTest, UrgencyToStringAndRejectsEmptyNotification) {
    EXPECT_EQ(to_string(NotificationUrgency::Low), "low");
    EXPECT_EQ(to_string(NotificationUrgency::Normal), "normal");
    EXPECT_EQ(to_string(NotificationUrgency::Critical), "critical");

    auto sink = std::make_shared<RecordingNotificationSink>();
    NotificationDispatcher dispatcher(sink, std::chrono::seconds(30));

    const auto t0 = std::chrono::steady_clock::now();
    DesktopNotification empty{};
    EXPECT_FALSE(dispatcher.dispatch(empty));
    EXPECT_FALSE(dispatcher.dispatch_at(empty, t0));
    EXPECT_EQ(sink->count(), 0u);
    EXPECT_EQ(dispatcher.dedup_cache_size(), 0u);

    // Non-empty body alone is valid.
    DesktopNotification body_only{};
    body_only.body = "Body only";
    body_only.dedup_key = "body_only";
    EXPECT_TRUE(dispatcher.dispatch_at(body_only, t0));
    EXPECT_EQ(sink->count(), 1u);

    // Non-empty title alone is valid.
    DesktopNotification title_only{};
    title_only.title = "Title only";
    EXPECT_TRUE(dispatcher.dispatch_at(title_only, t0));
    EXPECT_EQ(sink->count(), 2u);
}

TEST(NotificationDispatcherTest, RespectsEnabledToggleAndNullSink) {
    auto sink = std::make_shared<RecordingNotificationSink>();
    NotificationDispatcher dispatcher(sink, std::chrono::seconds(30));
    EXPECT_TRUE(dispatcher.is_enabled());
    EXPECT_EQ(dispatcher.cooldown(), std::chrono::seconds(30));

    const auto t0 = std::chrono::steady_clock::now();
    DesktopNotification n{};
    n.title = "WAN Failover";
    n.body = "Switched to wlan0";
    n.dedup_key = "wan_failover";

    dispatcher.set_enabled(false);
    EXPECT_FALSE(dispatcher.is_enabled());
    EXPECT_FALSE(dispatcher.dispatch_at(n, t0));
    EXPECT_EQ(sink->count(), 0u);
    EXPECT_EQ(dispatcher.dedup_cache_size(), 0u);

    dispatcher.set_enabled(true);
    EXPECT_TRUE(dispatcher.is_enabled());
    EXPECT_TRUE(dispatcher.dispatch_at(n, t0));
    EXPECT_EQ(sink->count(), 1u);

    dispatcher.set_sink(nullptr);
    EXPECT_FALSE(dispatcher.dispatch_at(n, t0 + std::chrono::seconds(60)));
    EXPECT_EQ(sink->count(), 1u);
}

TEST(NotificationDispatcherTest, DeduplicatesByKeyWithinCooldown) {
    auto sink = std::make_shared<RecordingNotificationSink>();
    NotificationDispatcher dispatcher(sink, std::chrono::seconds(30));
    const auto t0 = std::chrono::steady_clock::time_point(std::chrono::seconds(100));

    DesktopNotification n1{};
    n1.title = "WAN Down";
    n1.body = "eth0 offline";
    n1.dedup_key = "wan_down:eth0";

    DesktopNotification n2{};
    n2.title = "WAN Down";
    n2.body = "wlan0 offline";
    n2.dedup_key = "wan_down:wlan0";

    EXPECT_TRUE(dispatcher.dispatch_at(n1, t0));
    EXPECT_FALSE(dispatcher.dispatch_at(n1, t0 + std::chrono::seconds(1)));
    EXPECT_FALSE(dispatcher.dispatch_at(n1, t0 + std::chrono::seconds(29)));
    EXPECT_TRUE(dispatcher.dispatch_at(n2, t0 + std::chrono::seconds(5)));
    EXPECT_EQ(sink->count(), 2u);
    EXPECT_EQ(dispatcher.dedup_cache_size(), 2u);

    // At exactly cooldown boundary, dispatch succeeds and resets cooldown window.
    EXPECT_TRUE(dispatcher.dispatch_at(n1, t0 + std::chrono::seconds(30)));
    EXPECT_EQ(sink->count(), 3u);
    EXPECT_FALSE(dispatcher.dispatch_at(n1, t0 + std::chrono::seconds(45)));
    EXPECT_TRUE(dispatcher.dispatch_at(n1, t0 + std::chrono::seconds(60)));
    EXPECT_EQ(sink->count(), 4u);

    // Empty dedup_key is never deduplicated.
    DesktopNotification unkeyed{};
    unkeyed.title = "Completed";
    unkeyed.body = "debian.iso";
    EXPECT_TRUE(dispatcher.dispatch_at(unkeyed, t0 + std::chrono::seconds(61)));
    EXPECT_TRUE(dispatcher.dispatch_at(unkeyed, t0 + std::chrono::seconds(61)));
    EXPECT_EQ(sink->count(), 6u);

    // Clear cache allows immediate re-dispatch.
    dispatcher.clear_dedup_cache();
    EXPECT_EQ(dispatcher.dedup_cache_size(), 0u);
    EXPECT_TRUE(dispatcher.dispatch_at(n1, t0 + std::chrono::seconds(62)));
    EXPECT_EQ(sink->count(), 7u);
}

TEST(NotificationDispatcherTest, BoundedDedupCacheEvictsExpiredAndOldest) {
    auto sink = std::make_shared<RecordingNotificationSink>();
    NotificationDispatcher dispatcher(sink, std::chrono::seconds(60), 3u);
    const auto t0 = std::chrono::steady_clock::time_point(std::chrono::seconds(1000));

    auto make_notif = [](const std::string& key) {
        DesktopNotification n{};
        n.title = "Alert " + key;
        n.dedup_key = key;
        return n;
    };

    EXPECT_TRUE(dispatcher.dispatch_at(make_notif("k1"), t0));
    EXPECT_TRUE(dispatcher.dispatch_at(make_notif("k2"), t0 + std::chrono::seconds(1)));
    EXPECT_TRUE(dispatcher.dispatch_at(make_notif("k3"), t0 + std::chrono::seconds(2)));
    ASSERT_EQ(dispatcher.dedup_cache_size(), 3u);

    // All 3 are still inside 60s cooldown; inserting k4 must evict oldest (k1).
    EXPECT_TRUE(dispatcher.dispatch_at(make_notif("k4"), t0 + std::chrono::seconds(3)));
    EXPECT_EQ(dispatcher.dedup_cache_size(), 3u);

    // k2, k3, k4 remain deduplicated.
    EXPECT_FALSE(dispatcher.dispatch_at(make_notif("k2"), t0 + std::chrono::seconds(4)));
    EXPECT_FALSE(dispatcher.dispatch_at(make_notif("k3"), t0 + std::chrono::seconds(4)));
    EXPECT_FALSE(dispatcher.dispatch_at(make_notif("k4"), t0 + std::chrono::seconds(4)));

    // k1 was evicted, so it dispatches again immediately and evicts oldest (k2).
    EXPECT_TRUE(dispatcher.dispatch_at(make_notif("k1"), t0 + std::chrono::seconds(5)));
    EXPECT_EQ(dispatcher.dedup_cache_size(), 3u);

    // Advance past k3 and k4 cooldowns; inserting k5 prunes expired entries cleanly.
    EXPECT_TRUE(dispatcher.dispatch_at(make_notif("k5"), t0 + std::chrono::seconds(70)));
    EXPECT_LE(dispatcher.dedup_cache_size(), 3u);

    // Upper cap clamping: requesting more than kMaxDedupEntries still caps at 256.
    NotificationDispatcher capped_dispatcher(sink, std::chrono::seconds(600), 1000u);
    for (std::size_t i = 0; i < NotificationDispatcher::kMaxDedupEntries + 40u; ++i) {
        EXPECT_TRUE(capped_dispatcher.dispatch_at(
            make_notif("key_" + std::to_string(i)),
            t0 + std::chrono::milliseconds(static_cast<int64_t>(i))));
        EXPECT_LE(capped_dispatcher.dedup_cache_size(),
                  NotificationDispatcher::kMaxDedupEntries);
    }
    EXPECT_EQ(capped_dispatcher.dedup_cache_size(),
              NotificationDispatcher::kMaxDedupEntries);
}

TEST(NotificationDispatcherTest, ConcurrentDispatchAndToggleAreSafe) {
    auto sink = std::make_shared<RecordingNotificationSink>();
    NotificationDispatcher dispatcher(sink, std::chrono::milliseconds(1), 64u);

    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&, t]() {
            for (int i = 0; i < 100; ++i) {
                DesktopNotification n{};
                n.title = "Concurrent";
                n.body = "msg";
                n.dedup_key = "k_" + std::to_string((t * 100 + i) % 16);
                (void)dispatcher.dispatch(n);
                if (i % 25 == 0) {
                    dispatcher.set_enabled((i % 50) == 0);
                }
            }
        });
    }
    for (auto& th : threads) {
        th.join();
    }
    dispatcher.set_enabled(true);
    EXPECT_LE(dispatcher.dedup_cache_size(), 64u);
}

// -----------------------------------------------------------------------------
// 2. Desktop Notifier Tests
// -----------------------------------------------------------------------------

TEST(DesktopNotifierTest, HeadlessEnvironmentSilentlySkipsWithoutHanging) {
    ScopedEnvVar dbus_guard("DBUS_SESSION_BUS_ADDRESS");
    ScopedEnvVar hook_guard("JUMPUP_NOTIFY_CMD");
    dbus_guard.set("");
    hook_guard.set("");

    auto notifier = create_desktop_notifier();
    ASSERT_NE(notifier, nullptr);

    DesktopNotification n{};
    n.title = "Headless Test";
    n.body = "Should skip silently";
    n.urgency = NotificationUrgency::Normal;

    notifier->notify(n);
    notifier->notify(n);
    notifier.reset();
}

#if defined(__linux__)
TEST(DesktopNotifierTest, InvokesHookCommandViaExecvpWithoutShellInjection) {
    ScopedEnvVar dbus_guard("DBUS_SESSION_BUS_ADDRESS");
    ScopedEnvVar hook_guard("JUMPUP_NOTIFY_CMD");
    dbus_guard.set("");

    ScopedTempDir tmp("notify_hook");
    const fs::path hook_script = tmp.path / "notify_hook.sh";
    const fs::path args_tmp = tmp.path / "args.tmp";
    const fs::path args_out = tmp.path / "args.bin";
    const fs::path pwned_file = tmp.path / "pwned_marker";

    const std::string script_body =
        "#!/bin/sh\n"
        "printf '%s\\0' \"$@\" > \"" +
        args_tmp.string() +
        "\"\n"
        "mv -f \"" +
        args_tmp.string() + "\" \"" + args_out.string() + "\"\n";
    write_executable_script(hook_script, script_body);

    hook_guard.set(hook_script.string());

    auto notifier = create_desktop_notifier();
    ASSERT_NE(notifier, nullptr);

    const std::string malicious_title =
        "Alert \"quoted\"; touch " + pwned_file.string() + " && echo pwned";
    const std::string malicious_body =
        "Body $(echo injected) `uname` 'single' ; rm -rf /";

    DesktopNotification n{};
    n.title = malicious_title;
    n.body = malicious_body;
    n.urgency = NotificationUrgency::Critical;
    n.icon_name = "jumpup-alert";
    n.category = "network.error";
    n.expire_timeout_ms = 5000;

    notifier->notify(n);

    // Wait for worker thread to invoke hook script before destroying notifier,
    // because ~LinuxDesktopNotifier clears any queued, not-yet-popped items.
    ASSERT_TRUE(wait_for_file(args_out, std::chrono::milliseconds(3000)))
        << "Hook script did not produce output file in time";

    const auto recorded = read_nul_separated_file(args_out);
    const std::vector<std::string> expected{
        "--app-name=JumpUp",
        "--urgency=critical",
        "--icon=jumpup-alert",
        "--category=network.error",
        "--expire-time=5000",
        "--",
        malicious_title,
        malicious_body,
    };
    EXPECT_EQ(recorded, expected);
    EXPECT_FALSE(fs::exists(pwned_file))
        << "Shell injection occurred via notification title/body";

    // Second dispatch: default icon fallback, Low urgency, empty body omitted.
    std::error_code ec;
    fs::remove(args_out, ec);

    DesktopNotification n2{};
    n2.title = "Low Priority";
    n2.urgency = NotificationUrgency::Low;
    n2.icon_name = "";
    notifier->notify(n2);

    ASSERT_TRUE(wait_for_file(args_out, std::chrono::milliseconds(3000)))
        << "Hook script did not produce second output file in time";
    const auto recorded2 = read_nul_separated_file(args_out);
    const std::vector<std::string> expected2{
        "--app-name=JumpUp",
        "--urgency=low",
        "--icon=jumpup",
        "--",
        "Low Priority",
    };
    EXPECT_EQ(recorded2, expected2);
}

TEST(DesktopNotifierTest, QueueOverflowPreservesCriticalOverNormalAndLow) {
    ScopedEnvVar dbus_guard("DBUS_SESSION_BUS_ADDRESS");
    ScopedEnvVar hook_guard("JUMPUP_NOTIFY_CMD");
    dbus_guard.set("");

    ScopedTempDir tmp("notify_overflow");
    const fs::path hook_script = tmp.path / "overflow_hook.sh";
    const fs::path started_flag = tmp.path / "started.flag";
    const fs::path release_flag = tmp.path / "release.flag";
    const fs::path delivered_log = tmp.path / "delivered.log";

    const std::string script_body =
        "#!/bin/sh\n"
        "urg=\"\"\n"
        "title=\"\"\n"
        "seen_sep=0\n"
        "for a in \"$@\"; do\n"
        "  if [ \"$seen_sep\" -eq 1 ]; then\n"
        "    title=$a\n"
        "    break\n"
        "  fi\n"
        "  case \"$a\" in\n"
        "    --urgency=*) urg=${a#--urgency=} ;;\n"
        "    --) seen_sep=1 ;;\n"
        "  esac\n"
        "done\n"
        "if [ \"$title\" = \"gate-blocker\" ]; then\n"
        "  : > \"" + started_flag.string() + "\"\n"
        "  i=0\n"
        "  while [ ! -f \"" + release_flag.string() + "\" ] && [ \"$i\" -lt 100 ]; do\n"
        "    sleep 0.01\n"
        "    i=$((i + 1))\n"
        "  done\n"
        "fi\n"
        "printf '%s|%s\\n' \"$urg\" \"$title\" >> \"" + delivered_log.string() + "\"\n";
    write_executable_script(hook_script, script_body);
    hook_guard.set(hook_script.string());

    auto notifier = create_desktop_notifier();
    ASSERT_NE(notifier, nullptr);

    // Block worker thread on initial item so subsequent items overflow the queue deterministically.
    DesktopNotification gate{};
    gate.title = "gate-blocker";
    gate.urgency = NotificationUrgency::Normal;
    notifier->notify(gate);

    ASSERT_TRUE(wait_for_file(started_flag, std::chrono::milliseconds(3000)))
        << "Worker did not start gate-blocker hook in time";

    for (int idx = 1; idx <= 2; ++idx) {
        DesktopNotification crit{};
        crit.title = "crit-" + std::to_string(idx);
        crit.urgency = NotificationUrgency::Critical;
        notifier->notify(crit);
    }

    for (int i = 0; i < 40; ++i) {
        DesktopNotification n{};
        n.title = "norm-" + std::to_string(i);
        n.urgency =
            (i % 2 == 0) ? NotificationUrgency::Normal : NotificationUrgency::Low;
        notifier->notify(n);
    }

    // Release gate-blocker and wait until the tail item ("norm-39") is delivered.
    {
        std::ofstream ofs(release_flag);
        ASSERT_TRUE(ofs.is_open());
        ofs << "go\n";
    }

    std::string log_text;
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(5000);
    while (std::chrono::steady_clock::now() < deadline) {
        std::ifstream ifs(delivered_log);
        if (ifs.is_open()) {
            std::ostringstream oss;
            oss << ifs.rdbuf();
            log_text = oss.str();
            if (log_text.find("|norm-39\n") != std::string::npos) {
                break;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }

    ASSERT_NE(log_text.find("|norm-39\n"), std::string::npos)
        << "Timed out waiting for queue drain; log:\n"
        << log_text;

    EXPECT_NE(log_text.find("critical|crit-1\n"), std::string::npos)
        << "Critical notification crit-1 was evicted on queue overflow:\n"
        << log_text;
    EXPECT_NE(log_text.find("critical|crit-2\n"), std::string::npos)
        << "Critical notification crit-2 was evicted on queue overflow:\n"
        << log_text;
    EXPECT_EQ(log_text.find("|norm-0\n"), std::string::npos)
        << "Expected oldest non-Critical item norm-0 to be evicted:\n"
        << log_text;

    std::size_t line_count = 0;
    for (const char ch : log_text) {
        if (ch == '\n') {
            ++line_count;
        }
    }
    EXPECT_LE(line_count, 33u);
}
#endif  // defined(__linux__)

// -----------------------------------------------------------------------------
// 3. Tray Indicator Tests
// -----------------------------------------------------------------------------

TEST(TrayIndicatorTest, HeadlessStartUpdateStopLifecycleIsClean) {
    ScopedEnvVar dbus_guard("DBUS_SESSION_BUS_ADDRESS");
    dbus_guard.set("");

    std::atomic<int> open_calls{0};
    std::atomic<int> pause_calls{0};
    std::atomic<int> quit_calls{0};

    TrayCallbacks callbacks{};
    callbacks.on_open_ui = [&]() { open_calls.fetch_add(1); };
    callbacks.on_toggle_pause = [&]() { pause_calls.fetch_add(1); };
    callbacks.on_quit = [&]() { quit_calls.fetch_add(1); };

    auto tray = create_tray_indicator(std::move(callbacks));
    ASSERT_NE(tray, nullptr);
    EXPECT_FALSE(tray->is_running());

    const auto start_res = tray->start();
    ASSERT_TRUE(start_res.has_value()) << start_res.error().message;
#if defined(__linux__)
    EXPECT_FALSE(tray->is_running());
#endif

    TrayStatus st{};
    st.title = "JumpUp";
    st.tooltip = "2/3 WANs active";
    st.icon_name = "jumpup";
    st.active_wans = 2;
    st.total_wans = 3;
    st.active_torrents = 4;
    st.download_rate_bps = 12'500'000ULL;
    st.upload_rate_bps = 1'200'000ULL;
    st.paused = false;
    st.needs_attention = false;
    tray->update_status(st);

    st.paused = true;
    st.needs_attention = true;
    tray->update_status(st);

    tray->stop();
    tray->stop();
    EXPECT_FALSE(tray->is_running());
    tray.reset();

    EXPECT_EQ(open_calls.load(), 0);
    EXPECT_EQ(pause_calls.load(), 0);
    EXPECT_EQ(quit_calls.load(), 0);
}

TEST(TrayIndicatorTest, IdempotentStartStopAndStatusUpdatesAreSafe) {
    ScopedEnvVar dbus_guard("DBUS_SESSION_BUS_ADDRESS");
    dbus_guard.set("");

    TrayCallbacks callbacks{};
    auto tray = create_tray_indicator(std::move(callbacks));
    ASSERT_NE(tray, nullptr);

    ASSERT_TRUE(tray->start().has_value());
    ASSERT_TRUE(tray->start().has_value());

    TrayStatus st{};
    st.title = "JumpUp";
    st.tooltip = "1/2 WANs active";
    st.active_wans = 1;
    st.total_wans = 2;
    st.active_torrents = 1;
    st.download_rate_bps = 1024ULL * 512ULL;
    st.upload_rate_bps = 64ULL * 1024ULL;
    tray->update_status(st);

    st.paused = true;
    st.needs_attention = true;
    tray->update_status(st);

    tray->stop();
    tray->stop();
    EXPECT_FALSE(tray->is_running());
}

#if defined(__linux__)
TEST(TrayIndicatorTest, RestartAfterWorkerExitAndSelfStopFromCallbackAreSafe) {
    if (::access("/usr/bin/dbus-daemon", X_OK) != 0 ||
        ::access("/usr/bin/gdbus", X_OK) != 0) {
        GTEST_SKIP() << "dbus-daemon and gdbus required for live SNI tray test";
    }

    ScopedEnvVar dbus_guard("DBUS_SESSION_BUS_ADDRESS");
    ScopedTempDir tmp("sni_lifecycle");

    auto spawn_bus = [&](const fs::path& sock_path, pid_t& out_pid) -> std::string {
        ::unlink(sock_path.c_str());
        const std::string addr = "unix:path=" + sock_path.string();
        const pid_t pid = ::fork();
        if (pid == 0) {
            const std::string arg_addr = "--address=" + addr;
            ::execl("/usr/bin/dbus-daemon", "/usr/bin/dbus-daemon", "--session",
                    "--nofork", "--nopidfile", arg_addr.c_str(), nullptr);
            ::_exit(127);
        }
        EXPECT_GT(pid, 0);
        out_pid = pid;
        if (!wait_for_file(sock_path, std::chrono::milliseconds(3000))) {
            return {};
        }
        return addr;
    };

    pid_t bus1_pid = -1;
    const std::string bus1_addr = spawn_bus(tmp.path / "bus1.sock", bus1_pid);
    ASSERT_FALSE(bus1_addr.empty());
    dbus_guard.set(bus1_addr);

    std::atomic<int> open_calls{0};
    std::unique_ptr<ITrayIndicator> tray;
    TrayCallbacks cbs{};
    cbs.on_open_ui = [&]() {
        open_calls.fetch_add(1, std::memory_order_relaxed);
        tray->stop();
    };
    tray = create_tray_indicator(std::move(cbs));
    ASSERT_NE(tray, nullptr);
    ASSERT_TRUE(tray->start().has_value());
    if (!tray->is_running()) {
        ::kill(bus1_pid, SIGKILL);
        int st1 = 0;
        (void)::waitpid(bus1_pid, &st1, 0);
        GTEST_SKIP() << "SNI tray backend not compiled with libsystemd";
    }

    // Find our registered SNI bus name and invoke Activate(0, 0) to trigger on_open_ui -> stop().
    const std::string prefix =
        "org.kde.StatusNotifierItem-" + std::to_string(::getpid()) + "-";
    std::string dest_name;
    const std::string list_cmd =
        "/usr/bin/gdbus call --session --dest org.freedesktop.DBus "
        "--object-path /org/freedesktop/DBus "
        "--method org.freedesktop.DBus.ListNames 2>/dev/null";
    if (FILE* fp = ::popen(list_cmd.c_str(), "r")) {
        std::string out;
        char buf[512]{};
        while (const std::size_t n = ::fread(buf, 1, sizeof(buf), fp)) {
            out.append(buf, n);
        }
        ::pclose(fp);
        const std::size_t pos = out.find(prefix);
        if (pos != std::string::npos) {
            const std::size_t end = out.find('\'', pos);
            if (end != std::string::npos) {
                dest_name = out.substr(pos, end - pos);
            }
        }
    }
    ASSERT_FALSE(dest_name.empty());

    const std::string act_cmd =
        "/usr/bin/gdbus call --session --dest '" + dest_name +
        "' --object-path /StatusNotifierItem "
        "--method org.kde.StatusNotifierItem.Activate 0 0 >/dev/null 2>&1";
    ASSERT_EQ(::system(act_cmd.c_str()), 0);

    const auto stop_deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(3000);
    while (tray->is_running() &&
           std::chrono::steady_clock::now() < stop_deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    EXPECT_EQ(open_calls.load(), 1);
    EXPECT_FALSE(tray->is_running());

    // Restart after self-stop from callback, then kill dbus-daemon to force worker exit.
    ASSERT_TRUE(tray->start().has_value());
    if (!tray->is_running()) {
        ::kill(bus1_pid, SIGKILL);
        int st1 = 0;
        (void)::waitpid(bus1_pid, &st1, 0);
        GTEST_SKIP() << "SNI tray backend not compiled with libsystemd";
    }

    ::kill(bus1_pid, SIGKILL);
    int st1 = 0;
    (void)::waitpid(bus1_pid, &st1, 0);

    const auto exit_deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(3000);
    while (tray->is_running() &&
           std::chrono::steady_clock::now() < exit_deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    EXPECT_FALSE(tray->is_running());

    // Restart on a new session bus after worker exited on D-Bus error (BUG-08).
    pid_t bus2_pid = -1;
    const std::string bus2_addr = spawn_bus(tmp.path / "bus2.sock", bus2_pid);
    ASSERT_FALSE(bus2_addr.empty());
    dbus_guard.set(bus2_addr);

    ASSERT_TRUE(tray->start().has_value());
    EXPECT_TRUE(tray->is_running());
    tray->stop();
    EXPECT_FALSE(tray->is_running());
    tray.reset();

    ::kill(bus2_pid, SIGKILL);
    int st2 = 0;
    (void)::waitpid(bus2_pid, &st2, 0);
}
#endif

}  // namespace
