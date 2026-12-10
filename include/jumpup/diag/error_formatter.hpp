#pragma once

#include <string>
#include <string_view>

namespace jumpup::diag {

struct FriendlyError {
    std::string code{};     // Stable machine code, e.g. "permission_denied", "disk_full"
    std::string summary{};  // Plain-English 1-sentence problem description
    std::string hint{};     // Actionable remediation step for the user

    bool operator==(const FriendlyError&) const = default;
};

[[nodiscard]] FriendlyError translate_error(
    int err_no,
    std::string_view raw_message = {},
    std::string_view context = {}) noexcept;

[[nodiscard]] FriendlyError translate_ui_error(
    std::string_view code,
    std::string_view raw_message = {}) noexcept;

}  // namespace jumpup::diag
