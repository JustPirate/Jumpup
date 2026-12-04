#ifdef __APPLE__

#include "mac_common.hpp"
#include "mac_internal.hpp"

#include <utility>

namespace jumpup::platform::detail {

namespace {

class MacAntiLeakController final : public IAntiLeakController {
public:
    explicit MacAntiLeakController(
        std::shared_ptr<mac::MacPfAnchorManager> mgr)
        : mgr_(std::move(mgr)) {}

    common::Result<AntileakStatus> sync_antileak(
        const AntileakPolicy& policy) override {
        return mgr_->sync_antileak(policy);
    }

    common::Result<void> disable_interface(
        std::string_view iface_native_id) override {
        return mgr_->disable_interface(iface_native_id);
    }

    common::Result<void> teardown() override { return mgr_->teardown(); }

    common::Result<AntileakStatus> status() override {
        return mgr_->antileak_status();
    }

private:
    std::shared_ptr<mac::MacPfAnchorManager> mgr_;
};

}  // namespace

common::Result<std::unique_ptr<IAntiLeakController>>
create_mac_antileak_controller() {
    return common::Result<std::unique_ptr<IAntiLeakController>>::ok(
        std::make_unique<MacAntiLeakController>(
            mac::MacPfAnchorManager::shared()));
}

}  // namespace jumpup::platform::detail

#endif  // __APPLE__
