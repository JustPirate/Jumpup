#pragma once

#include "jumpup/common/types.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <vector>

namespace jumpup::steer {

enum class SteerMode : uint8_t {
    Mark,
    Bind,
    Both
};

[[nodiscard]] std::optional<SteerMode> parse_steer_mode(std::string_view raw) noexcept;
[[nodiscard]] std::string_view to_string(SteerMode mode) noexcept;

[[nodiscard]] bool parse_env_bool(const char* raw, bool default_value) noexcept;

struct SteerConfig {
    bool disabled = false;
    SteerMode mode = SteerMode::Both;
    bool allow_unpriv_fallback = false;
    std::string log_path{};
    std::string mode_warning{};

    bool operator==(const SteerConfig&) const = default;
};

[[nodiscard]] SteerConfig build_steer_config(const char* disable_env,
                                             const char* mode_env,
                                             const char* fallback_env,
                                             const char* log_env);
[[nodiscard]] SteerConfig load_steer_config_from_env();

enum class HookKind : uint8_t {
    Connect,
    Bind,
    Close,
    RedirectRegister
};

enum class AddressFamily : uint8_t {
    Any,
    IPv4,
    IPv6
};

enum class MatchKind : uint8_t {
    Wildcard = 1,
    CidrAnyPort = 2,
    CidrPort = 3,
    ExactIpAnyPort = 4,
    ExactIpPort = 5
};

struct SteerRule {
    MatchKind kind = MatchKind::Wildcard;
    AddressFamily family = AddressFamily::Any;
    std::array<uint8_t, 16> addr_bytes{};
    uint8_t prefix_len = 0;
    uint16_t port = 0;
    uint32_t mark = 0;
    std::string iface{};

    bool operator==(const SteerRule&) const = default;
};

struct SteerDecision {
    uint32_t mark = 0;
    std::string iface{};
    MatchKind matched_kind = MatchKind::Wildcard;

    bool operator==(const SteerDecision&) const = default;
};

class SteerPolicy {
public:
    SteerPolicy() = default;
    explicit SteerPolicy(std::vector<SteerRule> rules)
        : rules_(std::move(rules)) {}

    [[nodiscard]] static jumpup::common::Result<SteerPolicy> parse(std::string_view raw);

    [[nodiscard]] bool empty() const noexcept { return rules_.empty(); }
    [[nodiscard]] const std::vector<SteerRule>& rules() const noexcept { return rules_; }

    [[nodiscard]] std::optional<SteerDecision> match(const struct sockaddr* addr,
                                                     socklen_t addrlen,
                                                     HookKind hook) const noexcept;

private:
    std::vector<SteerRule> rules_{};
};

}  // namespace jumpup::steer
