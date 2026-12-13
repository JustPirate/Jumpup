#pragma once

#ifdef __APPLE__

#include "jumpup/common/types.hpp"
#include "jumpup/platform/types.hpp"

#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace jumpup::platform::detail::mac {

struct PfExecResult {
    int exit_code = -1;
    std::string stdout_text{};
    std::string stderr_text{};
};

[[nodiscard]] common::Result<PfExecResult> run_pfctl(
    const std::vector<std::string>& args,
    std::string_view stdin_data = {});

[[nodiscard]] bool is_valid_ip_literal(std::string_view text) noexcept;

class MacPfAnchorManager {
public:
    static std::shared_ptr<MacPfAnchorManager> shared();

    [[nodiscard]] common::Result<WanRouteStatus> apply_route(
        const WanRouteSpec& spec);

    [[nodiscard]] common::Result<void> remove_route(
        std::string_view iface_native_id, uint32_t ifindex);

    [[nodiscard]] common::Result<std::vector<WanRouteStatus>> route_status();

    [[nodiscard]] common::Result<AntileakStatus> sync_antileak(
        const AntileakPolicy& policy);

    [[nodiscard]] common::Result<void> disable_interface(
        std::string_view iface_native_id);

    [[nodiscard]] common::Result<AntileakStatus> antileak_status();

    [[nodiscard]] common::Result<void> teardown();

private:
    common::Result<void> commit_rules_locked();
    common::Result<void> ensure_pf_enabled_locked();
    [[nodiscard]] std::optional<uint32_t> resolve_effective_uid_locked() const noexcept;
    std::string render_rules_locked(uint32_t uid) const;

    std::mutex mutex_{};
    std::vector<WanRouteSpec> routes_{};
    AntileakPolicy policy_{};
    bool antileak_active_ = false;
    std::optional<std::string> pf_token_{};
};

}  // namespace jumpup::platform::detail::mac

#endif  // __APPLE__
