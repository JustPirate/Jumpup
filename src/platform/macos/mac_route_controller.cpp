#ifdef __APPLE__

#include "mac_common.hpp"
#include "mac_internal.hpp"

#include <utility>

namespace jumpup::platform::detail {

namespace {

class MacRouteController final : public IRouteController {
public:
    explicit MacRouteController(std::shared_ptr<mac::MacPfAnchorManager> mgr)
        : mgr_(std::move(mgr)) {}

    common::Result<WanRouteStatus> apply_wan_route(
        const WanRouteSpec& spec,
        std::vector<std::string>* /*warnings*/) override {
        return mgr_->apply_route(spec);
    }

    common::Result<void> remove_wan_route(std::string_view iface_native_id,
                                          uint32_t ifindex) override {
        return mgr_->remove_route(iface_native_id, ifindex);
    }

    common::Result<void> teardown() override { return mgr_->teardown(); }

    common::Result<std::vector<WanRouteStatus>> status() override {
        return mgr_->route_status();
    }

private:
    std::shared_ptr<mac::MacPfAnchorManager> mgr_;
};

}  // namespace

common::Result<std::unique_ptr<IRouteController>> create_mac_route_controller() {
    return common::Result<std::unique_ptr<IRouteController>>::ok(
        std::make_unique<MacRouteController>(mac::MacPfAnchorManager::shared()));
}

}  // namespace jumpup::platform::detail

#endif  // __APPLE__
