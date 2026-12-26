#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <windows.h>
#include <shellapi.h>

#include "jumpup/platform/tray.hpp"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace jumpup::platform {

namespace {

constexpr UINT kTrayIconId = 1u;
constexpr UINT kTrayCallbackMsg = WM_APP + 101u;
constexpr UINT kTrayUpdateMsg = WM_APP + 102u;

constexpr UINT kCmdOpenUi = 1001u;
constexpr UINT kCmdStatusInfo = 1002u;
constexpr UINT kCmdTogglePause = 1003u;
constexpr UINT kCmdQuit = 1004u;

std::atomic<uint64_t> g_tray_window_seq{1};

std::wstring utf8_to_wide_str(std::string_view utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int needed = ::MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring out(static_cast<std::size_t>(needed), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, utf8.data(),
                          static_cast<int>(utf8.size()), out.data(), needed);
    return out;
}

void copy_utf8_to_wide_buf(std::string_view utf8,
                           wchar_t* dst,
                           std::size_t dst_count) {
    if (dst == nullptr || dst_count == 0u) {
        return;
    }
    dst[0] = L'\0';
    const std::wstring wide = utf8_to_wide_str(utf8);
    if (wide.empty()) {
        return;
    }
    std::size_t copy_len = std::min(wide.size(), dst_count - 1u);
    if (copy_len > 0u && wide[copy_len - 1u] >= 0xD800u &&
        wide[copy_len - 1u] <= 0xDBFFu) {
        --copy_len;
    }
    for (std::size_t i = 0; i < copy_len; ++i) {
        dst[i] = wide[i];
    }
    dst[copy_len] = L'\0';
}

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

std::string format_status_label(const TrayStatus& st) {
    std::ostringstream oss;
    oss << "WANs: " << st.active_wans << "/" << st.total_wans
        << " | DL: " << format_rate_bps(st.download_rate_bps)
        << " | UL: " << format_rate_bps(st.upload_rate_bps);
    if (st.paused) {
        oss << " (Paused)";
    }
    return oss.str();
}

bool has_interactive_desktop_tray() noexcept {
    HWINSTA winsta = ::GetProcessWindowStation();
    if (winsta == nullptr) {
        return false;
    }
    USEROBJECTFLAGS uof{};
    DWORD needed = 0;
    if (!::GetUserObjectInformationW(winsta, UOI_FLAGS, &uof, sizeof(uof),
                                     &needed) ||
        (uof.dwFlags & WSF_VISIBLE) == 0u) {
        return false;
    }
    return ::FindWindowW(L"Shell_TrayWnd", nullptr) != nullptr;
}

class WinTrayIndicator final : public ITrayIndicator {
public:
    explicit WinTrayIndicator(TrayCallbacks callbacks)
        : callbacks_(std::move(callbacks)) {}

    ~WinTrayIndicator() override { stop(); }

    WinTrayIndicator(const WinTrayIndicator&) = delete;
    WinTrayIndicator& operator=(const WinTrayIndicator&) = delete;

    common::Result<void> start() override {
        std::lock_guard<std::mutex> lock(lifecycle_mutex_);
        if (running_.load(std::memory_order_acquire)) {
            return common::Result<void>::ok();
        }
        if (worker_thread_.joinable()) {
            worker_thread_.join();
        }
        stop_callback_dispatcher_locked();
        if (!has_interactive_desktop_tray()) {
            // Headless / Session 0 / no Explorer shell: degrade cleanly.
            return common::Result<void>::ok();
        }

        start_callback_dispatcher_locked();
        std::promise<bool> ready_promise;
        auto ready_future = ready_promise.get_future();

        worker_thread_ = std::thread(&WinTrayIndicator::worker_main, this,
                                     std::move(ready_promise));

        const bool started = ready_future.get();
        if (!started) {
            if (worker_thread_.joinable()) {
                worker_thread_.join();
            }
            stop_callback_dispatcher_locked();
            running_.store(false, std::memory_order_release);
        }
        return common::Result<void>::ok();
    }

    void update_status(const TrayStatus& status) override {
        HWND target_hwnd = nullptr;
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            status_ = status;
            target_hwnd = hwnd_;
        }
        if (target_hwnd != nullptr) {
            (void)::PostMessageW(target_hwnd, kTrayUpdateMsg, 0, 0);
        }
    }

    void stop() override {
        std::lock_guard<std::mutex> lock(lifecycle_mutex_);
        HWND target_hwnd = nullptr;
        {
            std::lock_guard<std::mutex> slock(state_mutex_);
            target_hwnd = hwnd_;
        }
        if (target_hwnd != nullptr) {
            (void)::PostMessageW(target_hwnd, WM_CLOSE, 0, 0);
        }
        if (worker_thread_.joinable()) {
            worker_thread_.join();
        }
        stop_callback_dispatcher_locked();
        running_.store(false, std::memory_order_release);
    }

    bool is_running() const noexcept override {
        return running_.load(std::memory_order_acquire);
    }

private:
    struct CallbackQueue {
        std::mutex mu{};
        std::condition_variable cv{};
        std::deque<std::function<void()>> tasks{};
        bool stop = false;
    };

    void start_callback_dispatcher_locked() {
        cb_queue_ = std::make_shared<CallbackQueue>();
        callback_thread_ = std::thread([q = cb_queue_]() {
            for (;;) {
                std::function<void()> fn;
                {
                    std::unique_lock<std::mutex> lk(q->mu);
                    q->cv.wait(lk, [&]() {
                        return q->stop || !q->tasks.empty();
                    });
                    if (q->stop && q->tasks.empty()) {
                        break;
                    }
                    fn = std::move(q->tasks.front());
                    q->tasks.pop_front();
                }
                if (fn) {
                    fn();
                }
            }
        });
    }

    void stop_callback_dispatcher_locked() noexcept {
        if (cb_queue_) {
            {
                std::lock_guard<std::mutex> lk(cb_queue_->mu);
                cb_queue_->stop = true;
                cb_queue_->tasks.clear();
            }
            cb_queue_->cv.notify_all();
            cb_queue_.reset();
        }
        if (callback_thread_.joinable()) {
            if (callback_thread_.get_id() != std::this_thread::get_id()) {
                callback_thread_.join();
            } else {
                callback_thread_.detach();
            }
        }
    }

    void post_callback(std::function<void()> fn) const {
        if (!fn || !cb_queue_) {
            return;
        }
        {
            std::lock_guard<std::mutex> lk(cb_queue_->mu);
            if (cb_queue_->stop) {
                return;
            }
            cb_queue_->tasks.push_back(std::move(fn));
        }
        cb_queue_->cv.notify_one();
    }

    TrayStatus snapshot_status() const {
        std::lock_guard<std::mutex> lock(state_mutex_);
        return status_;
    }

    void fill_notify_icon_data(NOTIFYICONDATAW& nid,
                               HWND hwnd,
                               HICON icon,
                               const TrayStatus& st) const {
        nid = NOTIFYICONDATAW{};
        nid.cbSize = sizeof(NOTIFYICONDATAW);
        nid.hWnd = hwnd;
        nid.uID = kTrayIconId;
        nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        nid.uCallbackMessage = kTrayCallbackMsg;
        nid.hIcon = icon;
        const std::string tip =
            st.tooltip.empty() ? format_status_label(st) : st.tooltip;
        copy_utf8_to_wide_buf(tip, nid.szTip,
                               sizeof(nid.szTip) / sizeof(nid.szTip[0]));
    }

    void show_context_menu(HWND hwnd) {
        const TrayStatus st = snapshot_status();
        HMENU menu = ::CreatePopupMenu();
        if (menu == nullptr) {
            return;
        }

        const UINT open_flags =
            MF_STRING | (callbacks_.on_open_ui ? 0u : MF_GRAYED);
        ::AppendMenuW(menu, open_flags, kCmdOpenUi, L"Open JumpUp");

        const std::wstring status_w =
            utf8_to_wide_str(format_status_label(st));
        ::AppendMenuW(menu, MF_STRING | MF_GRAYED, kCmdStatusInfo,
                      status_w.empty() ? L"JumpUp" : status_w.c_str());

        ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

        const UINT pause_flags =
            MF_STRING | (callbacks_.on_toggle_pause ? 0u : MF_GRAYED);
        ::AppendMenuW(menu, pause_flags, kCmdTogglePause,
                      st.paused ? L"Resume All" : L"Pause All");

        ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

        const UINT quit_flags =
            MF_STRING | (callbacks_.on_quit ? 0u : MF_GRAYED);
        ::AppendMenuW(menu, quit_flags, kCmdQuit, L"Quit");

        POINT pt{};
        ::GetCursorPos(&pt);
        ::SetForegroundWindow(hwnd);
        const UINT cmd = static_cast<UINT>(::TrackPopupMenu(
            menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, pt.x, pt.y, 0,
            hwnd, nullptr));
        ::PostMessageW(hwnd, WM_NULL, 0, 0);
        ::DestroyMenu(menu);

        if (cmd == kCmdOpenUi && callbacks_.on_open_ui) {
            post_callback(callbacks_.on_open_ui);
        } else if (cmd == kCmdTogglePause && callbacks_.on_toggle_pause) {
            post_callback(callbacks_.on_toggle_pause);
        } else if (cmd == kCmdQuit && callbacks_.on_quit) {
            post_callback(callbacks_.on_quit);
        }
    }

    LRESULT handle_message(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        if (taskbar_created_msg_ != 0u && msg == taskbar_created_msg_) {
            const TrayStatus st = snapshot_status();
            NOTIFYICONDATAW nid{};
            fill_notify_icon_data(nid, hwnd, icon_, st);
            icon_added_ = (::Shell_NotifyIconW(NIM_ADD, &nid) != FALSE);
            return 0;
        }

        switch (msg) {
            case kTrayUpdateMsg: {
                if (icon_added_) {
                    const TrayStatus st = snapshot_status();
                    NOTIFYICONDATAW nid{};
                    fill_notify_icon_data(nid, hwnd, icon_, st);
                    nid.uFlags = NIF_TIP;
                    (void)::Shell_NotifyIconW(NIM_MODIFY, &nid);
                }
                return 0;
            }
            case kTrayCallbackMsg: {
                const UINT ev = LOWORD(static_cast<DWORD_PTR>(lParam));
                if (ev == WM_RBUTTONUP || ev == WM_CONTEXTMENU) {
                    show_context_menu(hwnd);
                } else if (ev == WM_LBUTTONDBLCLK) {
                    if (callbacks_.on_open_ui) {
                        post_callback(callbacks_.on_open_ui);
                    }
                }
                return 0;
            }
            case WM_CLOSE:
                ::DestroyWindow(hwnd);
                return 0;
            case WM_DESTROY:
                ::PostQuitMessage(0);
                return 0;
            default:
                return ::DefWindowProcW(hwnd, msg, wParam, lParam);
        }
    }

    static LRESULT CALLBACK wnd_proc(HWND hwnd,
                                     UINT msg,
                                     WPARAM wParam,
                                     LPARAM lParam) {
        if (msg == WM_NCCREATE) {
            const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lParam);
            if (cs != nullptr) {
                ::SetWindowLongPtrW(
                    hwnd, GWLP_USERDATA,
                    reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            }
            return ::DefWindowProcW(hwnd, msg, wParam, lParam);
        }
        auto* self = reinterpret_cast<WinTrayIndicator*>(
            ::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (self != nullptr) {
            return self->handle_message(hwnd, msg, wParam, lParam);
        }
        return ::DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    void worker_main(std::promise<bool> ready_promise) {
        const HINSTANCE hinst = ::GetModuleHandleW(nullptr);
        const uint64_t seq =
            g_tray_window_seq.fetch_add(1, std::memory_order_relaxed);
        const std::wstring class_name =
            L"JumpUpTrayWindow_" + std::to_wstring(seq);

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = &WinTrayIndicator::wnd_proc;
        wc.hInstance = hinst;
        wc.lpszClassName = class_name.c_str();
        if (::RegisterClassExW(&wc) == 0) {
            ready_promise.set_value(false);
            return;
        }

        HWND hwnd = ::CreateWindowExW(
            0, class_name.c_str(), L"JumpUp Tray", WS_OVERLAPPED, 0, 0, 0, 0,
            nullptr, nullptr, hinst, this);
        if (hwnd == nullptr) {
            ::UnregisterClassW(class_name.c_str(), hinst);
            ready_promise.set_value(false);
            return;
        }

        HICON icon = ::LoadIconW(hinst, MAKEINTRESOURCEW(1));
        if (icon == nullptr) {
            icon = ::LoadIconW(nullptr, IDI_APPLICATION);
        }
        icon_ = icon;
        taskbar_created_msg_ = ::RegisterWindowMessageW(L"TaskbarCreated");

        NOTIFYICONDATAW nid{};
        fill_notify_icon_data(nid, hwnd, icon_, snapshot_status());
        if (::Shell_NotifyIconW(NIM_ADD, &nid) == FALSE) {
            ::DestroyWindow(hwnd);
            ::UnregisterClassW(class_name.c_str(), hinst);
            ready_promise.set_value(false);
            return;
        }
        icon_added_ = true;

        {
            std::lock_guard<std::mutex> slock(state_mutex_);
            hwnd_ = hwnd;
        }
        running_.store(true, std::memory_order_release);
        ready_promise.set_value(true);

        MSG msg{};
        while (::GetMessageW(&msg, nullptr, 0, 0) > 0) {
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
        }

        if (icon_added_) {
            NOTIFYICONDATAW del_nid{};
            del_nid.cbSize = sizeof(NOTIFYICONDATAW);
            del_nid.hWnd = hwnd;
            del_nid.uID = kTrayIconId;
            (void)::Shell_NotifyIconW(NIM_DELETE, &del_nid);
            icon_added_ = false;
        }

        {
            std::lock_guard<std::mutex> slock(state_mutex_);
            hwnd_ = nullptr;
        }
        ::UnregisterClassW(class_name.c_str(), hinst);
        running_.store(false, std::memory_order_release);
    }

    TrayCallbacks callbacks_{};
    std::mutex lifecycle_mutex_{};
    mutable std::mutex state_mutex_{};
    TrayStatus status_{};
    HWND hwnd_ = nullptr;
    HICON icon_ = nullptr;
    UINT taskbar_created_msg_ = 0;
    bool icon_added_ = false;
    std::shared_ptr<CallbackQueue> cb_queue_{};
    std::thread callback_thread_{};
    std::thread worker_thread_{};
    std::atomic<bool> running_{false};
};

}  // namespace

std::unique_ptr<ITrayIndicator> create_tray_indicator(TrayCallbacks callbacks) {
    return std::make_unique<WinTrayIndicator>(std::move(callbacks));
}

}  // namespace jumpup::platform

#endif  // _WIN32
