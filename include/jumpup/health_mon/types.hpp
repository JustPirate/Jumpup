#pragma once

#include "jumpup/common/types.hpp"
#include "jumpup/platform/types.hpp"

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>

namespace jumpup::health_mon {

struct InterfaceHealth {
    std::string ifname{};
    std::string native_id{};
    uint32_t ifindex = 0;
    common::WanState state = common::WanState::DOWN;
    double ewma_rtt_ms = 0.0;
    double ewma_jitter_ms = 0.0;
    double ewma_loss = 0.0;
    double last_rtt_ms = 0.0;
    double stability_score = 1.0;
    uint32_t consecutive_successes = 0;
    uint32_t consecutive_failures = 0;
    uint32_t consecutive_degraded = 0;
    uint64_t total_probes = 0;
    uint64_t total_failures = 0;
    uint64_t flap_count = 0;
    int last_err_no = 0;
    std::string last_error{};
    std::chrono::steady_clock::time_point last_probe_at{};
    std::chrono::steady_clock::time_point state_changed_at{};
    std::chrono::steady_clock::time_point warmup_until{};

    bool operator==(const InterfaceHealth&) const = default;
};

struct HealthTransitionEvent {
    std::string ifname{};
    std::string native_id{};
    common::WanState old_state = common::WanState::DOWN;
    common::WanState new_state = common::WanState::DOWN;
    std::string reason{};
    InterfaceHealth health{};
    std::chrono::steady_clock::time_point timestamp{};
};

[[nodiscard]] common::Result<platform::ProbeTarget> parse_probe_target_spec(
    std::string_view spec);

}  // namespace jumpup::health_mon
