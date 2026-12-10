#include "jumpup/platform/tray.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <future>
#include <mutex>
#include <poll.h>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <time.h>
#include <unistd.h>
#include <utility>
#include <vector>

#if JUMPUP_HAVE_SYSTEMD
#include <systemd/sd-bus.h>
#endif

namespace jumpup::platform {

namespace {

#if JUMPUP_HAVE_SYSTEMD

std::atomic<uint64_t> g_sni_instance_counter{1};

constexpr int32_t kMenuRootId = 0;
constexpr int32_t kMenuOpenUiId = 1;
constexpr int32_t kMenuStatusId = 2;
constexpr int32_t kMenuSep1Id = 3;
constexpr int32_t kMenuTogglePauseId = 4;
constexpr int32_t kMenuSep2Id = 5;
constexpr int32_t kMenuQuitId = 6;

std::string format_rate_bps(uint64_t bps) {
    std::ostringstream oss;
    if (bps < 1024ULL) {
        oss << bps << " B/s";
    } else if (bps < 1024ULL * 1024ULL) {
        oss.precision(1);
        oss << std::fixed << (static_cast<double>(bps) / 1024.0) << " KiB/s";
    } else {
        oss.precision(2);
        oss << std::fixed << (static_cast<double>(bps) / (1024.0 * 1024.0))
            << " MiB/s";
    }
    return oss.str();
}

std::string format_status_menu_label(const TrayStatus& st) {
    std::ostringstream oss;
    oss << "WANs: " << st.active_wans << "/" << st.total_wans
        << " | DL: " << format_rate_bps(st.download_rate_bps)
        << " | UL: " << format_rate_bps(st.upload_rate_bps);
    if (st.paused) {
        oss << " (Paused)";
    }
    return oss.str();
}

bool wants_property(const std::vector<std::string>& requested,
                    std::string_view prop_name) {
    if (requested.empty()) {
        return true;
    }
    return std::find(requested.begin(), requested.end(), prop_name) !=
           requested.end();
}

int append_dict_string(sd_bus_message* m,
                       const char* key,
                       const std::string& value) {
    int r = ::sd_bus_message_open_container(m, 'e', "sv");
    if (r < 0) return r;
    r = ::sd_bus_message_append_basic(m, 's', key);
    if (r < 0) return r;
    r = ::sd_bus_message_open_container(m, 'v', "s");
    if (r < 0) return r;
    r = ::sd_bus_message_append_basic(m, 's', value.c_str());
    if (r < 0) return r;
    r = ::sd_bus_message_close_container(m);
    if (r < 0) return r;
    return ::sd_bus_message_close_container(m);
}

int append_dict_bool(sd_bus_message* m, const char* key, bool value) {
    int r = ::sd_bus_message_open_container(m, 'e', "sv");
    if (r < 0) return r;
    r = ::sd_bus_message_append_basic(m, 's', key);
    if (r < 0) return r;
    r = ::sd_bus_message_open_container(m, 'v', "b");
    if (r < 0) return r;
    const int b = value ? 1 : 0;
    r = ::sd_bus_message_append_basic(m, 'b', &b);
    if (r < 0) return r;
    r = ::sd_bus_message_close_container(m);
    if (r < 0) return r;
    return ::sd_bus_message_close_container(m);
}

uint64_t monotonic_now_usec() noexcept {
    struct timespec ts {};
    if (::clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return static_cast<uint64_t>(ts.tv_sec) * 1000000ULL +
           static_cast<uint64_t>(ts.tv_nsec) / 1000ULL;
}

void drain_pipe(int fd) noexcept {
    char buf[64];
    for (;;) {
        const ssize_t n = ::read(fd, buf, sizeof(buf));
        if (n <= 0) {
            break;
        }
    }
}

class LinuxSniTrayIndicator final : public ITrayIndicator {
public:
    explicit LinuxSniTrayIndicator(TrayCallbacks callbacks)
        : callbacks_(std::move(callbacks)) {}

    ~LinuxSniTrayIndicator() override { stop(); }

    LinuxSniTrayIndicator(const LinuxSniTrayIndicator&) = delete;
    LinuxSniTrayIndicator& operator=(const LinuxSniTrayIndicator&) = delete;

    common::Result<void> start() override {
        std::lock_guard<std::mutex> lock(lifecycle_mutex_);
        if (running_.load(std::memory_order_acquire)) {
            return common::Result<void>::ok();
        }

        const char* dbus_addr = std::getenv("DBUS_SESSION_BUS_ADDRESS");
        if (dbus_addr == nullptr || dbus_addr[0] == '\0') {
            // Headless session: instant zero-thread no-op.
            return common::Result<void>::ok();
        }

        int pipefds[2] = {-1, -1};
        if (::pipe2(pipefds, O_NONBLOCK | O_CLOEXEC) != 0) {
            return common::Result<void>::err(
                common::Error::from_errno(errno, "create tray wake pipe"));
        }

        {
            std::lock_guard<std::mutex> state_lock(state_mutex_);
            wake_read_fd_ = pipefds[0];
            wake_write_fd_ = pipefds[1];
        }

        stop_requested_.store(false, std::memory_order_release);
        std::promise<common::Result<void>> ready_promise;
        auto ready_future = ready_promise.get_future();

        worker_thread_ = std::thread(&LinuxSniTrayIndicator::worker_main,
                                     this, std::move(ready_promise));

        auto init_res = ready_future.get();
        if (!init_res.has_value()) {
            if (worker_thread_.joinable()) {
                worker_thread_.join();
            }
            close_wake_pipe();
            running_.store(false, std::memory_order_release);
            return init_res;
        }

        return common::Result<void>::ok();
    }

    void update_status(const TrayStatus& status) override {
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            status_ = status;
            ++menu_revision_;
            status_dirty_.store(true, std::memory_order_release);
            if (wake_write_fd_ >= 0) {
                const uint8_t byte = 1;
                (void)::write(wake_write_fd_, &byte, sizeof(byte));
            }
        }
    }

    void stop() override {
        std::lock_guard<std::mutex> lock(lifecycle_mutex_);
        if (worker_thread_.joinable()) {
            stop_requested_.store(true, std::memory_order_release);
            {
                std::lock_guard<std::mutex> state_lock(state_mutex_);
                if (wake_write_fd_ >= 0) {
                    const uint8_t byte = 1;
                    (void)::write(wake_write_fd_, &byte, sizeof(byte));
                }
            }
            if (worker_thread_.get_id() != std::this_thread::get_id()) {
                worker_thread_.join();
            }
        }
        close_wake_pipe();
        running_.store(false, std::memory_order_release);
    }

    bool is_running() const noexcept override {
        return running_.load(std::memory_order_acquire);
    }

private:
    void close_wake_pipe() noexcept {
        std::lock_guard<std::mutex> state_lock(state_mutex_);
        if (wake_read_fd_ >= 0) {
            ::close(wake_read_fd_);
            wake_read_fd_ = -1;
        }
        if (wake_write_fd_ >= 0) {
            ::close(wake_write_fd_);
            wake_write_fd_ = -1;
        }
    }

    TrayStatus snapshot_status(uint32_t* out_rev = nullptr) const {
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (out_rev != nullptr) {
            *out_rev = menu_revision_;
        }
        return status_;
    }

    std::string sni_status_string(const TrayStatus& st) const {
        return st.needs_attention ? "NeedsAttention" : "Active";
    }

    void worker_main(std::promise<common::Result<void>> ready_promise) {
        sd_bus* bus = nullptr;
        sd_bus_slot* sni_slot = nullptr;
        sd_bus_slot* menu_slot = nullptr;
        sd_bus_slot* match_slot = nullptr;
        sd_bus_slot* reg_slot = nullptr;

        auto cleanup = [&]() {
            if (reg_slot != nullptr) {
                ::sd_bus_slot_unref(reg_slot);
                reg_slot = nullptr;
            }
            if (match_slot != nullptr) {
                ::sd_bus_slot_unref(match_slot);
                match_slot = nullptr;
            }
            if (menu_slot != nullptr) {
                ::sd_bus_slot_unref(menu_slot);
                menu_slot = nullptr;
            }
            if (sni_slot != nullptr) {
                ::sd_bus_slot_unref(sni_slot);
                sni_slot = nullptr;
            }
            if (bus != nullptr) {
                ::sd_bus_flush_close_unref(bus);
                bus = nullptr;
            }
        };

        int r = ::sd_bus_open_user(&bus);
        if (r < 0) {
            cleanup();
            ready_promise.set_value(common::Result<void>::err(
                -r, "sd_bus_open_user failed for tray SNI"));
            return;
        }

        const uint64_t inst =
            g_sni_instance_counter.fetch_add(1, std::memory_order_relaxed);
        service_name_ = "org.kde.StatusNotifierItem-" +
                        std::to_string(::getpid()) + "-" +
                        std::to_string(inst);

        r = ::sd_bus_add_object_vtable(
            bus, &sni_slot,
            "/StatusNotifierItem",
            "org.kde.StatusNotifierItem",
            sni_vtable(),
            this);
        if (r < 0) {
            cleanup();
            ready_promise.set_value(common::Result<void>::err(
                -r, "failed to export /StatusNotifierItem vtable"));
            return;
        }

        r = ::sd_bus_add_object_vtable(
            bus, &menu_slot,
            "/MenuBar",
            "com.canonical.dbusmenu",
            dbusmenu_vtable(),
            this);
        if (r < 0) {
            cleanup();
            ready_promise.set_value(common::Result<void>::err(
                -r, "failed to export /MenuBar dbusmenu vtable"));
            return;
        }

        r = ::sd_bus_request_name(bus, service_name_.c_str(), 0);
        if (r < 0) {
            cleanup();
            ready_promise.set_value(common::Result<void>::err(
                -r, "failed to acquire SNI bus name '" + service_name_ + "'"));
            return;
        }

        r = ::sd_bus_add_match(
            bus, &match_slot,
            "type='signal',"
            "sender='org.freedesktop.DBus',"
            "path='/org/freedesktop/DBus',"
            "interface='org.freedesktop.DBus',"
            "member='NameOwnerChanged',"
            "arg0='org.kde.StatusNotifierWatcher'",
            &LinuxSniTrayIndicator::on_name_owner_changed,
            this);
        if (r < 0) {
            cleanup();
            ready_promise.set_value(common::Result<void>::err(
                -r, "failed to watch StatusNotifierWatcher NameOwnerChanged"));
            return;
        }

        reg_slot_ptr_ = &reg_slot;
        register_with_watcher(bus);

        TrayStatus last_emitted = snapshot_status();
        std::string last_sni_status = sni_status_string(last_emitted);

        running_.store(true, std::memory_order_release);
        ready_promise.set_value(common::Result<void>::ok());

        for (;;) {
            do {
                r = ::sd_bus_process(bus, nullptr);
            } while (r > 0 && !stop_requested_.load(std::memory_order_acquire));

            if (r < 0 || stop_requested_.load(std::memory_order_acquire)) {
                break;
            }

            if (status_dirty_.exchange(false, std::memory_order_acq_rel)) {
                uint32_t rev = 1;
                const TrayStatus cur = snapshot_status(&rev);
                const std::string cur_sni_status = sni_status_string(cur);

                if (cur.title != last_emitted.title) {
                    (void)::sd_bus_emit_signal(
                        bus, "/StatusNotifierItem",
                        "org.kde.StatusNotifierItem", "NewTitle", "");
                }
                if (cur.icon_name != last_emitted.icon_name) {
                    (void)::sd_bus_emit_signal(
                        bus, "/StatusNotifierItem",
                        "org.kde.StatusNotifierItem", "NewIcon", "");
                }
                if (cur_sni_status != last_sni_status) {
                    (void)::sd_bus_emit_signal(
                        bus, "/StatusNotifierItem",
                        "org.kde.StatusNotifierItem", "NewStatus", "s",
                        cur_sni_status.c_str());
                }
                (void)::sd_bus_emit_signal(
                    bus, "/StatusNotifierItem",
                    "org.kde.StatusNotifierItem", "NewToolTip", "");
                (void)::sd_bus_emit_signal(
                    bus, "/MenuBar",
                    "com.canonical.dbusmenu", "LayoutUpdated", "ui",
                    rev, static_cast<int32_t>(kMenuRootId));

                last_emitted = cur;
                last_sni_status = cur_sni_status;
                while (::sd_bus_process(bus, nullptr) > 0 &&
                       !stop_requested_.load(std::memory_order_acquire)) {
                }
            }

            if (stop_requested_.load(std::memory_order_acquire)) {
                break;
            }

            (void)::sd_bus_flush(bus);

            const int bus_fd = ::sd_bus_get_fd(bus);
            const int bus_events = ::sd_bus_get_events(bus);
            if (bus_fd < 0 || bus_events < 0) {
                break;
            }

            uint64_t timeout_usec = UINT64_MAX;
            if (::sd_bus_get_timeout(bus, &timeout_usec) < 0) {
                break;
            }

            int wake_fd = -1;
            {
                std::lock_guard<std::mutex> sl(state_mutex_);
                wake_fd = wake_read_fd_;
            }
            if (wake_fd < 0) {
                break;
            }

            struct pollfd fds[2]{};
            fds[0].fd = bus_fd;
            fds[0].events = static_cast<short>(bus_events);
            fds[1].fd = wake_fd;
            fds[1].events = POLLIN;

            struct timespec ts {};
            const struct timespec* ts_ptr = nullptr;
            if (timeout_usec != UINT64_MAX) {
                const uint64_t now = monotonic_now_usec();
                const uint64_t rel_usec =
                    timeout_usec > now ? (timeout_usec - now) : 0ULL;
                const uint64_t capped_usec =
                    std::min<uint64_t>(rel_usec, 60ULL * 1000000ULL);
                ts.tv_sec = static_cast<time_t>(capped_usec / 1000000ULL);
                ts.tv_nsec =
                    static_cast<long>((capped_usec % 1000000ULL) * 1000ULL);
                ts_ptr = &ts;
            }

            const int pr = ::ppoll(fds, 2, ts_ptr, nullptr);
            if (pr < 0) {
                if (errno == EINTR) {
                    continue;
                }
                break;
            }
            if ((fds[1].revents & POLLIN) != 0) {
                drain_pipe(wake_fd);
            }
        }

        reg_slot_ptr_ = nullptr;
        cleanup();
        running_.store(false, std::memory_order_release);
    }

    void register_with_watcher(sd_bus* bus) {
        if (bus == nullptr || service_name_.empty()) {
            return;
        }
        if (reg_slot_ptr_ != nullptr && *reg_slot_ptr_ != nullptr) {
            ::sd_bus_slot_unref(*reg_slot_ptr_);
            *reg_slot_ptr_ = nullptr;
        }
        sd_bus_slot* slot = nullptr;
        const int r = ::sd_bus_call_method_async(
            bus,
            &slot,
            "org.kde.StatusNotifierWatcher",
            "/StatusNotifierWatcher",
            "org.kde.StatusNotifierWatcher",
            "RegisterStatusNotifierItem",
            &LinuxSniTrayIndicator::on_register_reply,
            this,
            "s",
            service_name_.c_str());
        if (r >= 0 && reg_slot_ptr_ != nullptr) {
            *reg_slot_ptr_ = slot;
        } else if (slot != nullptr) {
            ::sd_bus_slot_unref(slot);
        }
    }

    static int on_register_reply(sd_bus_message* m,
                                 void* userdata,
                                 sd_bus_error* ret_error) {
        (void)m;
        (void)ret_error;
        auto* self = static_cast<LinuxSniTrayIndicator*>(userdata);
        if (self != nullptr && self->reg_slot_ptr_ != nullptr &&
            *self->reg_slot_ptr_ != nullptr) {
            ::sd_bus_slot_unref(*self->reg_slot_ptr_);
            *self->reg_slot_ptr_ = nullptr;
        }
        return 1;
    }

    static int on_name_owner_changed(sd_bus_message* m,
                                     void* userdata,
                                     sd_bus_error* ret_error) {
        (void)ret_error;
        auto* self = static_cast<LinuxSniTrayIndicator*>(userdata);
        if (self == nullptr) {
            return 0;
        }
        const char* name = nullptr;
        const char* old_owner = nullptr;
        const char* new_owner = nullptr;
        if (::sd_bus_message_read(m, "sss", &name, &old_owner, &new_owner) >= 0) {
            if (name != nullptr &&
                std::strcmp(name, "org.kde.StatusNotifierWatcher") == 0 &&
                new_owner != nullptr && new_owner[0] != '\0') {
                self->register_with_watcher(::sd_bus_message_get_bus(m));
            }
        }
        return 1;
    }

    // ---- org.kde.StatusNotifierItem callbacks ----

    static int prop_category(sd_bus*, const char*, const char*, const char*,
                             sd_bus_message* reply, void*, sd_bus_error*) {
        return ::sd_bus_message_append_basic(reply, 's', "ApplicationStatus");
    }

    static int prop_id(sd_bus*, const char*, const char*, const char*,
                       sd_bus_message* reply, void*, sd_bus_error*) {
        return ::sd_bus_message_append_basic(reply, 's', "jumpup");
    }

    static int prop_title(sd_bus*, const char*, const char*, const char*,
                          sd_bus_message* reply, void* userdata,
                          sd_bus_error*) {
        const auto* self = static_cast<const LinuxSniTrayIndicator*>(userdata);
        const TrayStatus st = self->snapshot_status();
        const std::string title = st.title.empty() ? std::string("JumpUp")
                                                   : st.title;
        return ::sd_bus_message_append_basic(reply, 's', title.c_str());
    }

    static int prop_status(sd_bus*, const char*, const char*, const char*,
                           sd_bus_message* reply, void* userdata,
                           sd_bus_error*) {
        const auto* self = static_cast<const LinuxSniTrayIndicator*>(userdata);
        const TrayStatus st = self->snapshot_status();
        const std::string status = self->sni_status_string(st);
        return ::sd_bus_message_append_basic(reply, 's', status.c_str());
    }

    static int prop_window_id(sd_bus*, const char*, const char*, const char*,
                              sd_bus_message* reply, void*, sd_bus_error*) {
        const uint32_t win_id = 0;
        return ::sd_bus_message_append_basic(reply, 'u', &win_id);
    }

    static int prop_icon_name(sd_bus*, const char*, const char*, const char*,
                              sd_bus_message* reply, void* userdata,
                              sd_bus_error*) {
        const auto* self = static_cast<const LinuxSniTrayIndicator*>(userdata);
        const TrayStatus st = self->snapshot_status();
        const std::string icon =
            st.icon_name.empty() ? std::string("jumpup") : st.icon_name;
        return ::sd_bus_message_append_basic(reply, 's', icon.c_str());
    }

    static int prop_empty_string(sd_bus*, const char*, const char*, const char*,
                                 sd_bus_message* reply, void*, sd_bus_error*) {
        return ::sd_bus_message_append_basic(reply, 's', "");
    }

    static int prop_item_is_menu(sd_bus*, const char*, const char*, const char*,
                                 sd_bus_message* reply, void*, sd_bus_error*) {
        const int is_menu = 0;
        return ::sd_bus_message_append_basic(reply, 'b', &is_menu);
    }

    static int prop_menu_path(sd_bus*, const char*, const char*, const char*,
                              sd_bus_message* reply, void*, sd_bus_error*) {
        return ::sd_bus_message_append_basic(reply, 'o', "/MenuBar");
    }

    static int prop_tooltip(sd_bus*, const char*, const char*, const char*,
                            sd_bus_message* reply, void* userdata,
                            sd_bus_error*) {
        const auto* self = static_cast<const LinuxSniTrayIndicator*>(userdata);
        const TrayStatus st = self->snapshot_status();
        const std::string icon =
            st.icon_name.empty() ? std::string("jumpup") : st.icon_name;
        const std::string title =
            st.title.empty() ? std::string("JumpUp") : st.title;
        const std::string body =
            st.tooltip.empty() ? format_status_menu_label(st) : st.tooltip;

        int r = ::sd_bus_message_open_container(reply, 'r', "sa(iiay)ss");
        if (r < 0) return r;
        r = ::sd_bus_message_append_basic(reply, 's', icon.c_str());
        if (r < 0) return r;
        r = ::sd_bus_message_open_container(reply, 'a', "(iiay)");
        if (r < 0) return r;
        r = ::sd_bus_message_close_container(reply);
        if (r < 0) return r;
        r = ::sd_bus_message_append_basic(reply, 's', title.c_str());
        if (r < 0) return r;
        r = ::sd_bus_message_append_basic(reply, 's', body.c_str());
        if (r < 0) return r;
        return ::sd_bus_message_close_container(reply);
    }

    static int method_activate(sd_bus_message* m,
                               void* userdata,
                               sd_bus_error* ret_error) {
        (void)ret_error;
        int32_t x = 0;
        int32_t y = 0;
        const int r = ::sd_bus_message_read(m, "ii", &x, &y);
        if (r < 0) return r;

        auto* self = static_cast<LinuxSniTrayIndicator*>(userdata);
        if (self != nullptr && self->callbacks_.on_open_ui) {
            self->callbacks_.on_open_ui();
        }
        return ::sd_bus_reply_method_return(m, "");
    }

    static int method_noop_ii(sd_bus_message* m, void*, sd_bus_error*) {
        int32_t x = 0;
        int32_t y = 0;
        const int r = ::sd_bus_message_read(m, "ii", &x, &y);
        if (r < 0) return r;
        return ::sd_bus_reply_method_return(m, "");
    }

    static int method_noop_is(sd_bus_message* m, void*, sd_bus_error*) {
        int32_t delta = 0;
        const char* orientation = nullptr;
        const int r = ::sd_bus_message_read(m, "is", &delta, &orientation);
        if (r < 0) return r;
        return ::sd_bus_reply_method_return(m, "");
    }

    // ---- com.canonical.dbusmenu callbacks ----

    static int menu_prop_version(sd_bus*, const char*, const char*, const char*,
                                 sd_bus_message* reply, void*, sd_bus_error*) {
        const uint32_t version = 3;
        return ::sd_bus_message_append_basic(reply, 'u', &version);
    }

    static int menu_prop_text_direction(sd_bus*, const char*, const char*,
                                        const char*, sd_bus_message* reply,
                                        void*, sd_bus_error*) {
        return ::sd_bus_message_append_basic(reply, 's', "ltr");
    }

    static int menu_prop_status(sd_bus*, const char*, const char*, const char*,
                                sd_bus_message* reply, void*, sd_bus_error*) {
        return ::sd_bus_message_append_basic(reply, 's', "normal");
    }

    static int menu_prop_icon_theme_path(sd_bus*, const char*, const char*,
                                         const char*, sd_bus_message* reply,
                                         void*, sd_bus_error*) {
        int r = ::sd_bus_message_open_container(reply, 'a', "s");
        if (r < 0) return r;
        return ::sd_bus_message_close_container(reply);
    }

    static bool is_known_menu_id(int32_t id) noexcept {
        return id >= kMenuRootId && id <= kMenuQuitId;
    }

    int append_item_properties(sd_bus_message* m,
                               int32_t id,
                               const TrayStatus& st,
                               const std::vector<std::string>& prop_names) const {
        int r = ::sd_bus_message_open_container(m, 'a', "{sv}");
        if (r < 0) return r;

        if (id == kMenuRootId) {
            if (wants_property(prop_names, "children-display")) {
                r = append_dict_string(m, "children-display", "submenu");
                if (r < 0) return r;
            }
        } else if (id == kMenuSep1Id || id == kMenuSep2Id) {
            if (wants_property(prop_names, "type")) {
                r = append_dict_string(m, "type", "separator");
                if (r < 0) return r;
            }
            if (wants_property(prop_names, "visible")) {
                r = append_dict_bool(m, "visible", true);
                if (r < 0) return r;
            }
        } else {
            std::string label;
            bool enabled = true;
            if (id == kMenuOpenUiId) {
                label = "Open JumpUp UI";
                enabled = static_cast<bool>(callbacks_.on_open_ui);
            } else if (id == kMenuStatusId) {
                label = format_status_menu_label(st);
                enabled = false;
            } else if (id == kMenuTogglePauseId) {
                label = st.paused ? "Resume All" : "Pause All";
                enabled = static_cast<bool>(callbacks_.on_toggle_pause);
            } else if (id == kMenuQuitId) {
                label = "Quit JumpUp";
                enabled = static_cast<bool>(callbacks_.on_quit);
            }

            if (wants_property(prop_names, "type")) {
                r = append_dict_string(m, "type", "standard");
                if (r < 0) return r;
            }
            if (wants_property(prop_names, "label")) {
                r = append_dict_string(m, "label", label);
                if (r < 0) return r;
            }
            if (wants_property(prop_names, "enabled")) {
                r = append_dict_bool(m, "enabled", enabled);
                if (r < 0) return r;
            }
            if (wants_property(prop_names, "visible")) {
                r = append_dict_bool(m, "visible", true);
                if (r < 0) return r;
            }
        }

        return ::sd_bus_message_close_container(m);
    }

    int append_layout_node(sd_bus_message* m,
                           int32_t id,
                           int32_t depth,
                           const TrayStatus& st,
                           const std::vector<std::string>& prop_names) const {
        int r = ::sd_bus_message_open_container(m, 'r', "ia{sv}av");
        if (r < 0) return r;
        r = ::sd_bus_message_append_basic(m, 'i', &id);
        if (r < 0) return r;
        r = append_item_properties(m, id, st, prop_names);
        if (r < 0) return r;

        r = ::sd_bus_message_open_container(m, 'a', "v");
        if (r < 0) return r;

        if (id == kMenuRootId && depth != 0) {
            const int32_t child_depth = depth > 0 ? (depth - 1) : -1;
            const int32_t children[] = {
                kMenuOpenUiId,
                kMenuStatusId,
                kMenuSep1Id,
                kMenuTogglePauseId,
                kMenuSep2Id,
                kMenuQuitId,
            };
            for (const int32_t child_id : children) {
                r = ::sd_bus_message_open_container(m, 'v', "(ia{sv}av)");
                if (r < 0) return r;
                r = append_layout_node(m, child_id, child_depth, st, prop_names);
                if (r < 0) return r;
                r = ::sd_bus_message_close_container(m);
                if (r < 0) return r;
            }
        }

        r = ::sd_bus_message_close_container(m);
        if (r < 0) return r;
        return ::sd_bus_message_close_container(m);
    }

    static int read_string_array(sd_bus_message* m,
                                 std::vector<std::string>& out) {
        int r = ::sd_bus_message_enter_container(m, 'a', "s");
        if (r < 0) return r;
        for (;;) {
            const char* s = nullptr;
            r = ::sd_bus_message_read_basic(m, 's', &s);
            if (r < 0) return r;
            if (r == 0) break;
            if (s != nullptr) {
                out.emplace_back(s);
            }
        }
        return ::sd_bus_message_exit_container(m);
    }

    static int menu_get_layout(sd_bus_message* m,
                               void* userdata,
                               sd_bus_error* ret_error) {
        int32_t parent_id = 0;
        int32_t recursion_depth = -1;
        int r = ::sd_bus_message_read(m, "ii", &parent_id, &recursion_depth);
        if (r < 0) return r;

        std::vector<std::string> prop_names;
        r = read_string_array(m, prop_names);
        if (r < 0) return r;

        if (!is_known_menu_id(parent_id)) {
            return ::sd_bus_error_set(
                ret_error, SD_BUS_ERROR_INVALID_ARGS, "Unknown menu item id");
        }

        const auto* self = static_cast<const LinuxSniTrayIndicator*>(userdata);
        uint32_t rev = 1;
        const TrayStatus st = self->snapshot_status(&rev);

        sd_bus_message* reply = nullptr;
        r = ::sd_bus_message_new_method_return(m, &reply);
        if (r < 0) return r;

        r = ::sd_bus_message_append_basic(reply, 'u', &rev);
        if (r >= 0) {
            r = self->append_layout_node(
                reply, parent_id, recursion_depth, st, prop_names);
        }
        if (r >= 0) {
            r = ::sd_bus_send(::sd_bus_message_get_bus(m), reply, nullptr);
        }
        ::sd_bus_message_unref(reply);
        return r < 0 ? r : 1;
    }

    static int menu_get_group_properties(sd_bus_message* m,
                                         void* userdata,
                                         sd_bus_error* ret_error) {
        (void)ret_error;
        std::vector<int32_t> ids;
        int r = ::sd_bus_message_enter_container(m, 'a', "i");
        if (r < 0) return r;
        for (;;) {
            int32_t id = 0;
            r = ::sd_bus_message_read_basic(m, 'i', &id);
            if (r < 0) return r;
            if (r == 0) break;
            ids.push_back(id);
        }
        r = ::sd_bus_message_exit_container(m);
        if (r < 0) return r;

        std::vector<std::string> prop_names;
        r = read_string_array(m, prop_names);
        if (r < 0) return r;

        const auto* self = static_cast<const LinuxSniTrayIndicator*>(userdata);
        const TrayStatus st = self->snapshot_status();

        sd_bus_message* reply = nullptr;
        r = ::sd_bus_message_new_method_return(m, &reply);
        if (r < 0) return r;

        r = ::sd_bus_message_open_container(reply, 'a', "(ia{sv})");
        if (r >= 0) {
            for (const int32_t id : ids) {
                if (!is_known_menu_id(id)) {
                    continue;
                }
                r = ::sd_bus_message_open_container(reply, 'r', "ia{sv}");
                if (r < 0) break;
                r = ::sd_bus_message_append_basic(reply, 'i', &id);
                if (r < 0) break;
                r = self->append_item_properties(reply, id, st, prop_names);
                if (r < 0) break;
                r = ::sd_bus_message_close_container(reply);
                if (r < 0) break;
            }
            if (r >= 0) {
                r = ::sd_bus_message_close_container(reply);
            }
        }
        if (r >= 0) {
            r = ::sd_bus_send(::sd_bus_message_get_bus(m), reply, nullptr);
        }
        ::sd_bus_message_unref(reply);
        return r < 0 ? r : 1;
    }

    static int menu_get_property(sd_bus_message* m,
                                 void* userdata,
                                 sd_bus_error* ret_error) {
        int32_t id = 0;
        const char* name = nullptr;
        int r = ::sd_bus_message_read(m, "is", &id, &name);
        if (r < 0) return r;

        if (!is_known_menu_id(id) || name == nullptr) {
            return ::sd_bus_error_set(
                ret_error, SD_BUS_ERROR_INVALID_ARGS, "Unknown menu property");
        }

        const auto* self = static_cast<const LinuxSniTrayIndicator*>(userdata);
        const TrayStatus st = self->snapshot_status();
        const std::string_view prop(name);

        sd_bus_message* reply = nullptr;
        r = ::sd_bus_message_new_method_return(m, &reply);
        if (r < 0) return r;

        if (id == kMenuRootId && prop == "children-display") {
            r = ::sd_bus_message_append(reply, "v", "s", "submenu");
        } else if ((id == kMenuSep1Id || id == kMenuSep2Id) && prop == "type") {
            r = ::sd_bus_message_append(reply, "v", "s", "separator");
        } else if (prop == "type") {
            r = ::sd_bus_message_append(reply, "v", "s", "standard");
        } else if (prop == "visible") {
            r = ::sd_bus_message_append(reply, "v", "b", 1);
        } else if (prop == "enabled") {
            int enabled = 0;
            if (id == kMenuOpenUiId) enabled = self->callbacks_.on_open_ui ? 1 : 0;
            if (id == kMenuTogglePauseId) {
                enabled = self->callbacks_.on_toggle_pause ? 1 : 0;
            }
            if (id == kMenuQuitId) enabled = self->callbacks_.on_quit ? 1 : 0;
            r = ::sd_bus_message_append(reply, "v", "b", enabled);
        } else if (prop == "label") {
            std::string label;
            if (id == kMenuOpenUiId) label = "Open JumpUp UI";
            else if (id == kMenuStatusId) label = format_status_menu_label(st);
            else if (id == kMenuTogglePauseId) {
                label = st.paused ? "Resume All" : "Pause All";
            } else if (id == kMenuQuitId) label = "Quit JumpUp";
            r = ::sd_bus_message_append(reply, "v", "s", label.c_str());
        } else {
            ::sd_bus_message_unref(reply);
            return ::sd_bus_error_set(
                ret_error, SD_BUS_ERROR_INVALID_ARGS, "Unknown menu property");
        }

        if (r >= 0) {
            r = ::sd_bus_send(::sd_bus_message_get_bus(m), reply, nullptr);
        }
        ::sd_bus_message_unref(reply);
        return r < 0 ? r : 1;
    }

    void dispatch_menu_event(int32_t id, const char* event_id) const {
        if (event_id == nullptr || std::strcmp(event_id, "clicked") != 0) {
            return;
        }
        if (id == kMenuOpenUiId && callbacks_.on_open_ui) {
            callbacks_.on_open_ui();
        } else if (id == kMenuTogglePauseId && callbacks_.on_toggle_pause) {
            callbacks_.on_toggle_pause();
        } else if (id == kMenuQuitId && callbacks_.on_quit) {
            callbacks_.on_quit();
        }
    }

    static int menu_event(sd_bus_message* m,
                          void* userdata,
                          sd_bus_error* ret_error) {
        (void)ret_error;
        int32_t id = 0;
        const char* event_id = nullptr;
        int r = ::sd_bus_message_read(m, "is", &id, &event_id);
        if (r < 0) return r;
        r = ::sd_bus_message_skip(m, "v");
        if (r < 0) return r;
        uint32_t timestamp = 0;
        r = ::sd_bus_message_read_basic(m, 'u', &timestamp);
        if (r < 0) return r;

        const auto* self = static_cast<const LinuxSniTrayIndicator*>(userdata);
        if (self != nullptr) {
            self->dispatch_menu_event(id, event_id);
        }
        return ::sd_bus_reply_method_return(m, "");
    }

    static int menu_event_group(sd_bus_message* m,
                                void* userdata,
                                sd_bus_error* ret_error) {
        (void)ret_error;
        std::vector<int32_t> not_found_ids;
        int r = ::sd_bus_message_enter_container(m, 'a', "(isvu)");
        if (r < 0) return r;

        const auto* self = static_cast<const LinuxSniTrayIndicator*>(userdata);
        for (;;) {
            r = ::sd_bus_message_enter_container(m, 'r', "isvu");
            if (r < 0) return r;
            if (r == 0) break;

            int32_t id = 0;
            const char* event_id = nullptr;
            r = ::sd_bus_message_read(m, "is", &id, &event_id);
            if (r < 0) return r;
            r = ::sd_bus_message_skip(m, "v");
            if (r < 0) return r;
            uint32_t timestamp = 0;
            r = ::sd_bus_message_read_basic(m, 'u', &timestamp);
            if (r < 0) return r;
            r = ::sd_bus_message_exit_container(m);
            if (r < 0) return r;

            if (!is_known_menu_id(id)) {
                not_found_ids.push_back(id);
            } else if (self != nullptr) {
                self->dispatch_menu_event(id, event_id);
            }
        }
        r = ::sd_bus_message_exit_container(m);
        if (r < 0) return r;

        sd_bus_message* reply = nullptr;
        r = ::sd_bus_message_new_method_return(m, &reply);
        if (r < 0) return r;
        r = ::sd_bus_message_open_container(reply, 'a', "i");
        if (r >= 0) {
            for (const int32_t bad : not_found_ids) {
                r = ::sd_bus_message_append_basic(reply, 'i', &bad);
                if (r < 0) break;
            }
            if (r >= 0) {
                r = ::sd_bus_message_close_container(reply);
            }
        }
        if (r >= 0) {
            r = ::sd_bus_send(::sd_bus_message_get_bus(m), reply, nullptr);
        }
        ::sd_bus_message_unref(reply);
        return r < 0 ? r : 1;
    }

    static int menu_about_to_show(sd_bus_message* m,
                                  void*,
                                  sd_bus_error*) {
        int32_t id = 0;
        const int r = ::sd_bus_message_read(m, "i", &id);
        if (r < 0) return r;
        const int need_update = 0;
        return ::sd_bus_reply_method_return(m, "b", need_update);
    }

    static int menu_about_to_show_group(sd_bus_message* m,
                                        void*,
                                        sd_bus_error*) {
        int r = ::sd_bus_message_skip(m, "ai");
        if (r < 0) return r;
        sd_bus_message* reply = nullptr;
        r = ::sd_bus_message_new_method_return(m, &reply);
        if (r < 0) return r;
        r = ::sd_bus_message_open_container(reply, 'a', "i");
        if (r >= 0) r = ::sd_bus_message_close_container(reply);
        if (r >= 0) r = ::sd_bus_message_open_container(reply, 'a', "i");
        if (r >= 0) r = ::sd_bus_message_close_container(reply);
        if (r >= 0) {
            r = ::sd_bus_send(::sd_bus_message_get_bus(m), reply, nullptr);
        }
        ::sd_bus_message_unref(reply);
        return r < 0 ? r : 1;
    }

    static const sd_bus_vtable* sni_vtable() {
        static const sd_bus_vtable table[] = {
            SD_BUS_VTABLE_START(0),
            SD_BUS_PROPERTY("Category", "s", &LinuxSniTrayIndicator::prop_category,
                            0, SD_BUS_VTABLE_PROPERTY_CONST),
            SD_BUS_PROPERTY("Id", "s", &LinuxSniTrayIndicator::prop_id,
                            0, SD_BUS_VTABLE_PROPERTY_CONST),
            SD_BUS_PROPERTY("Title", "s", &LinuxSniTrayIndicator::prop_title,
                            0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
            SD_BUS_PROPERTY("Status", "s", &LinuxSniTrayIndicator::prop_status,
                            0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
            SD_BUS_PROPERTY("WindowId", "u", &LinuxSniTrayIndicator::prop_window_id,
                            0, SD_BUS_VTABLE_PROPERTY_CONST),
            SD_BUS_PROPERTY("IconName", "s", &LinuxSniTrayIndicator::prop_icon_name,
                            0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
            SD_BUS_PROPERTY("IconThemePath", "s",
                            &LinuxSniTrayIndicator::prop_empty_string,
                            0, SD_BUS_VTABLE_PROPERTY_CONST),
            SD_BUS_PROPERTY("OverlayIconName", "s",
                            &LinuxSniTrayIndicator::prop_empty_string,
                            0, SD_BUS_VTABLE_PROPERTY_CONST),
            SD_BUS_PROPERTY("AttentionIconName", "s",
                            &LinuxSniTrayIndicator::prop_empty_string,
                            0, SD_BUS_VTABLE_PROPERTY_CONST),
            SD_BUS_PROPERTY("AttentionMovieName", "s",
                            &LinuxSniTrayIndicator::prop_empty_string,
                            0, SD_BUS_VTABLE_PROPERTY_CONST),
            SD_BUS_PROPERTY("ItemIsMenu", "b",
                            &LinuxSniTrayIndicator::prop_item_is_menu,
                            0, SD_BUS_VTABLE_PROPERTY_CONST),
            SD_BUS_PROPERTY("Menu", "o", &LinuxSniTrayIndicator::prop_menu_path,
                            0, SD_BUS_VTABLE_PROPERTY_CONST),
            SD_BUS_PROPERTY("ToolTip", "(sa(iiay)ss)",
                            &LinuxSniTrayIndicator::prop_tooltip,
                            0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
            SD_BUS_METHOD("Activate", "ii", "",
                          &LinuxSniTrayIndicator::method_activate,
                          SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_METHOD("SecondaryActivate", "ii", "",
                          &LinuxSniTrayIndicator::method_noop_ii,
                          SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_METHOD("ContextMenu", "ii", "",
                          &LinuxSniTrayIndicator::method_noop_ii,
                          SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_METHOD("Scroll", "is", "",
                          &LinuxSniTrayIndicator::method_noop_is,
                          SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_SIGNAL("NewTitle", "", 0),
            SD_BUS_SIGNAL("NewIcon", "", 0),
            SD_BUS_SIGNAL("NewAttentionIcon", "", 0),
            SD_BUS_SIGNAL("NewOverlayIcon", "", 0),
            SD_BUS_SIGNAL("NewToolTip", "", 0),
            SD_BUS_SIGNAL("NewStatus", "s", 0),
            SD_BUS_VTABLE_END
        };
        return table;
    }

    static const sd_bus_vtable* dbusmenu_vtable() {
        static const sd_bus_vtable table[] = {
            SD_BUS_VTABLE_START(0),
            SD_BUS_PROPERTY("Version", "u",
                            &LinuxSniTrayIndicator::menu_prop_version,
                            0, SD_BUS_VTABLE_PROPERTY_CONST),
            SD_BUS_PROPERTY("TextDirection", "s",
                            &LinuxSniTrayIndicator::menu_prop_text_direction,
                            0, SD_BUS_VTABLE_PROPERTY_CONST),
            SD_BUS_PROPERTY("Status", "s",
                            &LinuxSniTrayIndicator::menu_prop_status,
                            0, SD_BUS_VTABLE_PROPERTY_CONST),
            SD_BUS_PROPERTY("IconThemePath", "as",
                            &LinuxSniTrayIndicator::menu_prop_icon_theme_path,
                            0, SD_BUS_VTABLE_PROPERTY_CONST),
            SD_BUS_METHOD("GetLayout", "iias", "u(ia{sv}av)",
                          &LinuxSniTrayIndicator::menu_get_layout,
                          SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_METHOD("GetGroupProperties", "aias", "a(ia{sv})",
                          &LinuxSniTrayIndicator::menu_get_group_properties,
                          SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_METHOD("GetProperty", "is", "v",
                          &LinuxSniTrayIndicator::menu_get_property,
                          SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_METHOD("Event", "isvu", "",
                          &LinuxSniTrayIndicator::menu_event,
                          SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_METHOD("EventGroup", "a(isvu)", "ai",
                          &LinuxSniTrayIndicator::menu_event_group,
                          SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_METHOD("AboutToShow", "i", "b",
                          &LinuxSniTrayIndicator::menu_about_to_show,
                          SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_METHOD("AboutToShowGroup", "ai", "aiai",
                          &LinuxSniTrayIndicator::menu_about_to_show_group,
                          SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_SIGNAL("ItemsPropertiesUpdated", "a(ia{sv})a(ias)", 0),
            SD_BUS_SIGNAL("LayoutUpdated", "ui", 0),
            SD_BUS_SIGNAL("ItemActivationRequested", "iu", 0),
            SD_BUS_VTABLE_END
        };
        return table;
    }

    TrayCallbacks callbacks_{};
    mutable std::mutex lifecycle_mutex_{};
    mutable std::mutex state_mutex_{};
    TrayStatus status_{};
    uint32_t menu_revision_ = 1;
    int wake_read_fd_ = -1;
    int wake_write_fd_ = -1;
    std::string service_name_{};
    sd_bus_slot** reg_slot_ptr_ = nullptr;
    std::thread worker_thread_{};
    std::atomic<bool> running_{false};
    std::atomic<bool> stop_requested_{false};
    std::atomic<bool> status_dirty_{false};
};

#else

class NoopLinuxTrayIndicator final : public ITrayIndicator {
public:
    explicit NoopLinuxTrayIndicator(TrayCallbacks callbacks)
        : callbacks_(std::move(callbacks)) {}

    common::Result<void> start() override {
        return common::Result<void>::ok();
    }
    void update_status(const TrayStatus& status) override { (void)status; }
    void stop() override {}
    bool is_running() const noexcept override { return false; }

private:
    TrayCallbacks callbacks_{};
};

#endif

}  // namespace

std::unique_ptr<ITrayIndicator> create_tray_indicator(TrayCallbacks callbacks) {
#if JUMPUP_HAVE_SYSTEMD
    return std::make_unique<LinuxSniTrayIndicator>(std::move(callbacks));
#else
    return std::make_unique<NoopLinuxTrayIndicator>(std::move(callbacks));
#endif
}

}  // namespace jumpup::platform
