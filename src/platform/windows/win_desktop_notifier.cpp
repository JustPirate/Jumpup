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

#include "jumpup/platform/notifications.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

namespace jumpup::platform {

namespace {

constexpr std::size_t kMaxNotifyQueueDepth = 32;
constexpr UINT kNotifyIconId = 2u;
constexpr auto kNotifyLingerTimeout = std::chrono::seconds(8);

std::atomic<uint64_t> g_notify_window_seq{1};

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

class WinDesktopNotifier final : public INotificationSink {
public:
    WinDesktopNotifier() = default;

    ~WinDesktopNotifier() override {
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

    WinDesktopNotifier(const WinDesktopNotifier&) = delete;
    WinDesktopNotifier& operator=(const WinDesktopNotifier&) = delete;

    void notify(const DesktopNotification& notification) override {
        if (!has_interactive_desktop_tray()) {
            // Headless / Session 0 / no Explorer shell: skip without threads.
            return;
        }

        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_) {
            return;
        }
        if (!worker_started_) {
            worker_started_ = true;
            worker_thread_ =
                std::thread(&WinDesktopNotifier::worker_loop, this);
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
        const HINSTANCE hinst = ::GetModuleHandleW(nullptr);
        const uint64_t seq =
            g_notify_window_seq.fetch_add(1, std::memory_order_relaxed);
        const std::wstring class_name =
            L"JumpUpNotifyWindow_" + std::to_wstring(seq);

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = &::DefWindowProcW;
        wc.hInstance = hinst;
        wc.lpszClassName = class_name.c_str();
        const bool class_ok = (::RegisterClassExW(&wc) != 0);

        HWND hwnd = nullptr;
        HICON icon = ::LoadIconW(hinst, MAKEINTRESOURCEW(1));
        if (icon == nullptr) {
            icon = ::LoadIconW(nullptr, IDI_APPLICATION);
        }
        bool icon_added = false;

        auto ensure_window = [&]() -> bool {
            if (!class_ok) {
                return false;
            }
            if (hwnd == nullptr) {
                hwnd = ::CreateWindowExW(
                    0, class_name.c_str(), L"JumpUp Notify", WS_OVERLAPPED, 0, 0,
                    0, 0, nullptr, nullptr, hinst, nullptr);
            }
            return hwnd != nullptr;
        };

        auto remove_notify_icon = [&]() {
            if (icon_added && hwnd != nullptr) {
                NOTIFYICONDATAW del_nid{};
                del_nid.cbSize = sizeof(NOTIFYICONDATAW);
                del_nid.hWnd = hwnd;
                del_nid.uID = kNotifyIconId;
                (void)::Shell_NotifyIconW(NIM_DELETE, &del_nid);
                icon_added = false;
            }
            if (hwnd != nullptr) {
                ::DestroyWindow(hwnd);
                hwnd = nullptr;
            }
        };

        for (;;) {
            DesktopNotification item;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                if (icon_added) {
                    const bool has_work = cv_.wait_for(
                        lock, kNotifyLingerTimeout, [this]() {
                            return stopping_ || !queue_.empty();
                        });
                    if (!has_work && !stopping_ && queue_.empty()) {
                        lock.unlock();
                        remove_notify_icon();
                        continue;
                    }
                } else {
                    cv_.wait(lock, [this]() {
                        return stopping_ || !queue_.empty();
                    });
                }
                if (stopping_ && queue_.empty()) {
                    break;
                }
                item = std::move(queue_.front());
                queue_.pop_front();
            }

            if (!has_interactive_desktop_tray() || !ensure_window()) {
                continue;
            }

            NOTIFYICONDATAW nid{};
            nid.cbSize = sizeof(NOTIFYICONDATAW);
            nid.hWnd = hwnd;
            nid.uID = kNotifyIconId;
            nid.uFlags = NIF_ICON | NIF_TIP | NIF_INFO;
            nid.hIcon = icon;
            copy_utf8_to_wide_buf("JumpUp", nid.szTip,
                                   sizeof(nid.szTip) / sizeof(nid.szTip[0]));

            const std::string& title =
                item.title.empty() ? std::string("JumpUp") : item.title;
            const std::string& body =
                item.body.empty() ? title : item.body;
            copy_utf8_to_wide_buf(
                title, nid.szInfoTitle,
                sizeof(nid.szInfoTitle) / sizeof(nid.szInfoTitle[0]));
            copy_utf8_to_wide_buf(
                body, nid.szInfo,
                sizeof(nid.szInfo) / sizeof(nid.szInfo[0]));

            switch (item.urgency) {
                case NotificationUrgency::Low:
                    nid.dwInfoFlags = NIIF_INFO | NIIF_NOSOUND;
                    break;
                case NotificationUrgency::Critical:
                    nid.dwInfoFlags = NIIF_ERROR;
                    break;
                case NotificationUrgency::Normal:
                default:
                    nid.dwInfoFlags = NIIF_INFO;
                    break;
            }
            nid.uTimeout = (item.expire_timeout_ms > 0)
                               ? static_cast<UINT>(item.expire_timeout_ms)
                               : 5000u;

            if (!icon_added) {
                icon_added = (::Shell_NotifyIconW(NIM_ADD, &nid) != FALSE);
            } else {
                if (::Shell_NotifyIconW(NIM_MODIFY, &nid) == FALSE) {
                    icon_added = (::Shell_NotifyIconW(NIM_ADD, &nid) != FALSE);
                }
            }

            MSG msg{};
            while (hwnd != nullptr &&
                   ::PeekMessageW(&msg, hwnd, 0, 0, PM_REMOVE) != FALSE) {
                ::TranslateMessage(&msg);
                ::DispatchMessageW(&msg);
            }
        }

        remove_notify_icon();
        if (class_ok) {
            ::UnregisterClassW(class_name.c_str(), hinst);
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
    return std::make_unique<WinDesktopNotifier>();
}

}  // namespace jumpup::platform

#endif  // _WIN32
