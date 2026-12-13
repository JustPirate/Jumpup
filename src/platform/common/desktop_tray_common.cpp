#include "jumpup/platform/tray.hpp"

#include <utility>

namespace jumpup::platform {

#if !defined(__linux__) && !defined(_WIN32) && !defined(__APPLE__)
namespace {

class NoopTrayIndicator final : public ITrayIndicator {
public:
    explicit NoopTrayIndicator(TrayCallbacks callbacks)
        : callbacks_(std::move(callbacks)) {}

    common::Result<void> start() override {
        return common::Result<void>::ok();
    }

    void update_status(const TrayStatus& status) override {
        (void)status;
    }

    void stop() override {}

    bool is_running() const noexcept override { return false; }

private:
    TrayCallbacks callbacks_{};
};

}  // namespace

std::unique_ptr<ITrayIndicator> create_tray_indicator(TrayCallbacks callbacks) {
    return std::make_unique<NoopTrayIndicator>(std::move(callbacks));
}
#endif

}  // namespace jumpup::platform
