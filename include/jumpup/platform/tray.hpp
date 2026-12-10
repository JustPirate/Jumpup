#pragma once

#include "jumpup/common/types.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace jumpup::platform {

struct TrayStatus {
    std::string title{"JumpUp"};
    std::string tooltip{"JumpUp Multi-WAN BitTorrent Client"};
    std::string icon_name{"jumpup"};
    uint32_t active_wans = 0;
    uint32_t total_wans = 0;
    uint32_t active_torrents = 0;
    uint64_t download_rate_bps = 0;
    uint64_t upload_rate_bps = 0;
    bool paused = false;
    bool needs_attention = false;

    bool operator==(const TrayStatus&) const = default;
};

struct TrayCallbacks {
    std::function<void()> on_open_ui{};
    std::function<void()> on_toggle_pause{};
    std::function<void()> on_quit{};
};

class ITrayIndicator {
public:
    virtual ~ITrayIndicator() = default;

    [[nodiscard]] virtual common::Result<void> start() = 0;
    virtual void update_status(const TrayStatus& status) = 0;
    virtual void stop() = 0;
    [[nodiscard]] virtual bool is_running() const noexcept = 0;
};

// Creates the platform system tray indicator.
// On Linux, uses sd-bus StatusNotifierItem (/StatusNotifierItem) +
// com.canonical.dbusmenu (/MenuBar), degrading to a zero-thread no-op when
// DBUS_SESSION_BUS_ADDRESS is empty.
// On non-Linux platforms, returns a non-null no-op stub.
[[nodiscard]] std::unique_ptr<ITrayIndicator> create_tray_indicator(
    TrayCallbacks callbacks = {});

}  // namespace jumpup::platform
