#pragma once

#include "jumpup/common/types.hpp"
#include "jumpup/route/types.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace jumpup::route {

inline constexpr std::string_view kAntileakTableName = "jumpup_antileak";

struct AntileakState {
    bool table_present = false;
    bool has_output_hook = false;
    AntileakPolicy policy{};

    bool operator==(const AntileakState&) const = default;
};

[[nodiscard]] common::Result<std::string> build_antileak_apply_script(
    const AntileakPolicy& policy);

[[nodiscard]] std::string build_antileak_teardown_script();

[[nodiscard]] common::Result<AntileakState> parse_antileak_json(
    std::string_view json_text);

}  // namespace jumpup::route
