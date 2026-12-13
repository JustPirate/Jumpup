#ifdef __APPLE__

#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>

#include "jumpup/platform/tray.hpp"

#include <atomic>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <utility>

namespace jumpup::platform {

namespace {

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

struct SharedTrayState {
    std::mutex mutex{};
    bool active = false;
    TrayCallbacks callbacks{};
    TrayStatus status{};
    NSStatusItem* status_item = nil;
    NSMenuItem* open_item = nil;
    NSMenuItem* status_item_row = nil;
    NSMenuItem* toggle_pause_item = nil;
    NSMenuItem* quit_item = nil;
    id target = nil;
};

}  // namespace

}  // namespace jumpup::platform

@interface JumpUpMacTrayTarget : NSObject
@property(nonatomic, assign)
    std::weak_ptr<jumpup::platform::SharedTrayState> stateRef;
- (void)onOpenUi:(id)sender;
- (void)onTogglePause:(id)sender;
- (void)onQuit:(id)sender;
@end

@implementation JumpUpMacTrayTarget

- (void)onOpenUi:(id)sender {
    (void)sender;
    auto st = self.stateRef.lock();
    if (!st) {
        return;
    }
    std::function<void()> cb;
    {
        std::lock_guard<std::mutex> lock(st->mutex);
        if (!st->active) {
            return;
        }
        cb = st->callbacks.on_open_ui;
    }
    if (cb) {
        cb();
    }
}

- (void)onTogglePause:(id)sender {
    (void)sender;
    auto st = self.stateRef.lock();
    if (!st) {
        return;
    }
    std::function<void()> cb;
    {
        std::lock_guard<std::mutex> lock(st->mutex);
        if (!st->active) {
            return;
        }
        cb = st->callbacks.on_toggle_pause;
    }
    if (cb) {
        cb();
    }
}

- (void)onQuit:(id)sender {
    (void)sender;
    auto st = self.stateRef.lock();
    if (!st) {
        return;
    }
    std::function<void()> cb;
    {
        std::lock_guard<std::mutex> lock(st->mutex);
        if (!st->active) {
            return;
        }
        cb = st->callbacks.on_quit;
    }
    if (cb) {
        cb();
    }
}

@end

namespace jumpup::platform {

namespace {

NSString* nsstring_from_utf8(const std::string& s, NSString* fallback = @"") {
    if (s.empty()) {
        return fallback;
    }
    NSString* ns = [[NSString alloc] initWithBytes:s.data()
                                            length:s.size()
                                          encoding:NSUTF8StringEncoding];
    return ns != nil ? ns : fallback;
}

void apply_tray_status_on_main(const std::shared_ptr<SharedTrayState>& state) {
    @autoreleasepool {
        TrayStatus st;
        NSStatusItem* item = nil;
        NSMenuItem* status_row = nil;
        NSMenuItem* toggle_row = nil;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (!state->active || state->status_item == nil) {
                return;
            }
            st = state->status;
            item = state->status_item;
            status_row = state->status_item_row;
            toggle_row = state->toggle_pause_item;
        }

        if (item.button != nil) {
            const std::string tip =
                st.tooltip.empty() ? format_status_label(st) : st.tooltip;
            item.button.toolTip = nsstring_from_utf8(tip, @"JumpUp");
            if (item.button.image == nil) {
                item.button.title = st.needs_attention ? @"JumpUp!" : @"JumpUp";
            }
        }
        if (status_row != nil) {
            status_row.title =
                nsstring_from_utf8(format_status_label(st), @"JumpUp");
        }
        if (toggle_row != nil) {
            toggle_row.title = st.paused ? @"Resume All" : @"Pause All";
        }
    }
}

class MacTrayIndicator final : public ITrayIndicator {
public:
    explicit MacTrayIndicator(TrayCallbacks callbacks)
        : state_(std::make_shared<SharedTrayState>()) {
        state_->callbacks = std::move(callbacks);
    }

    ~MacTrayIndicator() override { stop(); }

    MacTrayIndicator(const MacTrayIndicator&) = delete;
    MacTrayIndicator& operator=(const MacTrayIndicator&) = delete;

    common::Result<void> start() override {
        std::lock_guard<std::mutex> lock(lifecycle_mutex_);
        if (running_.load(std::memory_order_acquire)) {
            return common::Result<void>::ok();
        }
        if (!has_macos_gui_session() || ![NSThread isMainThread]) {
            // Headless CI / SSH / non-main-thread: degrade cleanly with is_running() == false.
            return common::Result<void>::ok();
        }

        @autoreleasepool {
            NSApplication* app = [NSApplication sharedApplication];
            if (app == nil) {
                return common::Result<void>::ok();
            }
            if ([app activationPolicy] == NSApplicationActivationPolicyProhibited) {
                if (![app setActivationPolicy:NSApplicationActivationPolicyAccessory]) {
                    return common::Result<void>::ok();
                }
            }

            NSStatusBar* bar = [NSStatusBar systemStatusBar];
            if (bar == nil) {
                return common::Result<void>::ok();
            }
            NSStatusItem* item =
                [bar statusItemWithLength:NSVariableStatusItemLength];
            if (item == nil) {
                return common::Result<void>::ok();
            }

            if (item.button != nil) {
                if (@available(macOS 11.0, *)) {
                    NSImage* sym = [NSImage
                        imageWithSystemSymbolName:@"arrow.up.arrow.down.circle"
                         accessibilityDescription:@"JumpUp"];
                    if (sym != nil) {
                        [sym setTemplate:YES];
                        item.button.image = sym;
                    }
                }
                if (item.button.image == nil) {
                    item.button.title = @"JumpUp";
                }
                item.button.toolTip = @"JumpUp Multi-WAN BitTorrent Client";
            }

            JumpUpMacTrayTarget* target = [[JumpUpMacTrayTarget alloc] init];
            target.stateRef = state_;

            NSMenu* menu = [[NSMenu alloc] initWithTitle:@"JumpUp"];
            [menu setAutoenablesItems:NO];

            NSMenuItem* open_item = [[NSMenuItem alloc]
                initWithTitle:@"Open JumpUp"
                       action:@selector(onOpenUi:)
                keyEquivalent:@""];
            [open_item setTarget:target];
            [open_item setEnabled:(state_->callbacks.on_open_ui ? YES : NO)];
            [menu addItem:open_item];

            NSMenuItem* status_row = [[NSMenuItem alloc]
                initWithTitle:@"JumpUp"
                       action:nil
                keyEquivalent:@""];
            [status_row setEnabled:NO];
            [menu addItem:status_row];

            [menu addItem:[NSMenuItem separatorItem]];

            NSMenuItem* toggle_row = [[NSMenuItem alloc]
                initWithTitle:@"Pause All"
                       action:@selector(onTogglePause:)
                keyEquivalent:@""];
            [toggle_row setTarget:target];
            [toggle_row
                setEnabled:(state_->callbacks.on_toggle_pause ? YES : NO)];
            [menu addItem:toggle_row];

            [menu addItem:[NSMenuItem separatorItem]];

            NSMenuItem* quit_row = [[NSMenuItem alloc]
                initWithTitle:@"Quit"
                       action:@selector(onQuit:)
                keyEquivalent:@""];
            [quit_row setTarget:target];
            [quit_row setEnabled:(state_->callbacks.on_quit ? YES : NO)];
            [menu addItem:quit_row];

            [item setMenu:menu];

            {
                std::lock_guard<std::mutex> slock(state_->mutex);
                state_->active = true;
                state_->status_item = item;
                state_->open_item = open_item;
                state_->status_item_row = status_row;
                state_->toggle_pause_item = toggle_row;
                state_->quit_item = quit_row;
                state_->target = target;
            }
            running_.store(true, std::memory_order_release);
            apply_tray_status_on_main(state_);
        }

        return common::Result<void>::ok();
    }

    void update_status(const TrayStatus& status) override {
        {
            std::lock_guard<std::mutex> slock(state_->mutex);
            state_->status = status;
            if (!state_->active) {
                return;
            }
        }
        auto state_copy = state_;
        if ([NSThread isMainThread]) {
            apply_tray_status_on_main(state_copy);
        } else {
            dispatch_async(dispatch_get_main_queue(), ^{
                apply_tray_status_on_main(state_copy);
            });
        }
    }

    void stop() override {
        std::lock_guard<std::mutex> lock(lifecycle_mutex_);
        NSStatusItem* to_remove = nil;
        {
            std::lock_guard<std::mutex> slock(state_->mutex);
            state_->active = false;
            to_remove = state_->status_item;
            state_->status_item = nil;
            state_->open_item = nil;
            state_->status_item_row = nil;
            state_->toggle_pause_item = nil;
            state_->quit_item = nil;
            state_->target = nil;
        }
        running_.store(false, std::memory_order_release);

        if (to_remove != nil) {
            if ([NSThread isMainThread]) {
                @autoreleasepool {
                    [[NSStatusBar systemStatusBar] removeStatusItem:to_remove];
                }
            } else {
                dispatch_async(dispatch_get_main_queue(), ^{
                    @autoreleasepool {
                        [[NSStatusBar systemStatusBar]
                            removeStatusItem:to_remove];
                    }
                });
            }
        }
    }

    bool is_running() const noexcept override {
        return running_.load(std::memory_order_acquire);
    }

private:
    std::shared_ptr<SharedTrayState> state_{};
    std::mutex lifecycle_mutex_{};
    std::atomic<bool> running_{false};
};

}  // namespace

namespace detail {

bool pump_macos_tray_events(int timeout_ms) noexcept {
    if (![NSThread isMainThread] || NSApp == nil) {
        return false;
    }
    @autoreleasepool {
        NSDate* until =
            (timeout_ms > 0)
                ? [NSDate dateWithTimeIntervalSinceNow:
                              static_cast<double>(timeout_ms) / 1000.0]
                : [NSDate distantPast];
        NSEvent* ev = [NSApp nextEventMatchingMask:NSEventMaskAny
                                         untilDate:until
                                            inMode:NSDefaultRunLoopMode
                                           dequeue:YES];
        if (ev != nil) {
            [NSApp sendEvent:ev];
            while ((ev = [NSApp nextEventMatchingMask:NSEventMaskAny
                                            untilDate:[NSDate distantPast]
                                               inMode:NSDefaultRunLoopMode
                                              dequeue:YES]) != nil) {
                [NSApp sendEvent:ev];
            }
        }
        [NSApp updateWindows];
    }
    return true;
}

}  // namespace detail

std::unique_ptr<ITrayIndicator> create_tray_indicator(TrayCallbacks callbacks) {
    return std::make_unique<MacTrayIndicator>(std::move(callbacks));
}

}  // namespace jumpup::platform

#endif  // __APPLE__
