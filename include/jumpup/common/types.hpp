#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>

namespace jumpup::common {

// -----------------------------------------------------------------------------
// Error & Result (C++20 native, no exceptions across C/Netlink boundaries)
// -----------------------------------------------------------------------------

struct Error {
    int err_no = 0;
    std::string message{};

    [[nodiscard]] static Error from_errno(int err_no, std::string_view context = {});
    [[nodiscard]] static Error from_errc(std::errc ec, std::string_view context = {});

    [[nodiscard]] std::error_code as_error_code() const noexcept {
        return std::error_code(err_no, std::generic_category());
    }

    bool operator==(const Error&) const = default;
};

using EngineError = Error;

namespace detail {
[[noreturn]] void abort_result_contract_violation() noexcept;
}  // namespace detail

template <typename T>
class [[nodiscard]] Result {
public:
    static Result ok(T value) {
        return Result(std::in_place_index<0>, std::move(value));
    }

    static Result err(Error error) {
        return Result(std::in_place_index<1>, std::move(error));
    }

    static Result err(int err_no, std::string message) {
        return err(Error{err_no, std::move(message)});
    }

    static Result err(std::errc ec, std::string message) {
        return err(Error{static_cast<int>(ec), std::move(message)});
    }

    [[nodiscard]] bool has_value() const noexcept {
        return std::holds_alternative<T>(storage_);
    }

    [[nodiscard]] explicit operator bool() const noexcept {
        return has_value();
    }

    T& value() & noexcept {
        if (!has_value()) {
            abort_on_contract_violation();
        }
        return *std::get_if<T>(&storage_);
    }

    const T& value() const & noexcept {
        if (!has_value()) {
            abort_on_contract_violation();
        }
        return *std::get_if<T>(&storage_);
    }

    T&& value() && noexcept {
        if (!has_value()) {
            abort_on_contract_violation();
        }
        return std::move(*std::get_if<T>(&storage_));
    }

    const T&& value() const && noexcept {
        if (!has_value()) {
            abort_on_contract_violation();
        }
        return std::move(*std::get_if<T>(&storage_));
    }

    template <typename U>
    [[nodiscard]] T value_or(U&& default_value) const & {
        if (has_value()) {
            return *std::get_if<T>(&storage_);
        }
        return static_cast<T>(std::forward<U>(default_value));
    }

    template <typename U>
    [[nodiscard]] T value_or(U&& default_value) && {
        if (has_value()) {
            return std::move(*std::get_if<T>(&storage_));
        }
        return static_cast<T>(std::forward<U>(default_value));
    }

    Error& error() & noexcept {
        if (has_value()) {
            abort_on_contract_violation();
        }
        return *std::get_if<Error>(&storage_);
    }

    const Error& error() const & noexcept {
        if (has_value()) {
            abort_on_contract_violation();
        }
        return *std::get_if<Error>(&storage_);
    }

    Error&& error() && noexcept {
        if (has_value()) {
            abort_on_contract_violation();
        }
        return std::move(*std::get_if<Error>(&storage_));
    }

private:
    template <std::size_t I, typename... Args>
    explicit Result(std::in_place_index_t<I> idx, Args&&... args)
        : storage_(idx, std::forward<Args>(args)...) {}

    [[noreturn]] static void abort_on_contract_violation() noexcept {
        detail::abort_result_contract_violation();
    }

    std::variant<T, Error> storage_;
};

template <>
class [[nodiscard]] Result<void> {
public:
    static Result ok() noexcept {
        return Result(std::nullopt);
    }

    static Result err(Error error) {
        return Result(std::move(error));
    }

    static Result err(int err_no, std::string message) {
        return err(Error{err_no, std::move(message)});
    }

    static Result err(std::errc ec, std::string message) {
        return err(Error{static_cast<int>(ec), std::move(message)});
    }

    [[nodiscard]] bool has_value() const noexcept {
        return !error_.has_value();
    }

    [[nodiscard]] explicit operator bool() const noexcept {
        return has_value();
    }

    void value() const noexcept {
        if (!has_value()) {
            abort_on_contract_violation();
        }
    }

    const Error& error() const & noexcept {
        if (has_value()) {
            abort_on_contract_violation();
        }
        return *error_;
    }

    Error&& error() && noexcept {
        if (has_value()) {
            abort_on_contract_violation();
        }
        return std::move(*error_);
    }

private:
    explicit Result(std::optional<Error> error) noexcept
        : error_(std::move(error)) {}

    [[noreturn]] static void abort_on_contract_violation() noexcept {
        detail::abort_result_contract_violation();
    }

    std::optional<Error> error_;
};

// -----------------------------------------------------------------------------
// Policy-Based Routing (PBR) Constants & Types
// -----------------------------------------------------------------------------

using RouteTableId = uint32_t;

inline constexpr uint32_t kMarkBase = 0x1000u;
inline constexpr uint32_t kMarkMax = 0xFFFFu;
inline constexpr int kMaxMarkIfindex = static_cast<int>(kMarkMax - kMarkBase);  // 61439
inline constexpr uint32_t kMarkMask = 0xFFFFFFFFu;

inline constexpr RouteTableId kRouteTableBase = 1000u;

// Custom Netlink rtm_protocol / FRA_PROTOCOL ownership tag.
// Verified unused in <linux/rtnetlink.h> and /usr/share/iproute2/rt_protos
// (avoids 188 which is RTPROT_OSPF).
inline constexpr uint8_t kJumpUpRouteProto = 208u;

inline constexpr uint32_t kMainRulePriority = 32766u;
inline constexpr uint32_t kFwmarkRulePrioBase = 10000u;
inline constexpr uint32_t kSrcRulePrioBase = 15000u;

// Linux IFNAMSIZ is 16 (15 characters + NUL terminator).
inline constexpr std::size_t kMaxIfNameLen = 15;

// -----------------------------------------------------------------------------
// WAN Domain Model
// -----------------------------------------------------------------------------

enum class WanState : uint8_t {
    UP_HEALTHY,
    DEGRADED,
    DOWN,
    WARMUP,
    DISABLED_BY_USER
};

[[nodiscard]] std::string_view to_string(WanState state) noexcept;

[[nodiscard]] constexpr bool is_active_wan_state(WanState state) noexcept {
    switch (state) {
        case WanState::UP_HEALTHY:
        case WanState::WARMUP:
        case WanState::DEGRADED:
            return true;
        case WanState::DOWN:
        case WanState::DISABLED_BY_USER:
            return false;
    }
    return false;
}

[[nodiscard]] constexpr bool is_schedulable_wan_state(WanState state) noexcept {
    switch (state) {
        case WanState::UP_HEALTHY:
        case WanState::WARMUP:
            return true;
        case WanState::DEGRADED:
        case WanState::DOWN:
        case WanState::DISABLED_BY_USER:
            return false;
    }
    return false;
}

struct MarkAllocation {
    int ifindex = 0;
    uint32_t fwmark = 0;
    RouteTableId table_id = 0;

    bool operator==(const MarkAllocation&) const = default;
};

struct WanInterface {
    std::string ifname{};
    int ifindex = 0;
    uint32_t fwmark = 0;
    RouteTableId table_id = 0;
    std::string ipv4_addr{};
    uint8_t ipv4_prefix = 0;
    std::string ipv4_gateway{};
    std::string ipv6_addr{};
    uint8_t ipv6_prefix = 0;
    std::string ipv6_gateway{};
    WanState state = WanState::DOWN;
    bool is_metered = false;
    bool outbound_only = false;
    double weight = 1.0;
    uint32_t mtu = 0;

    bool operator==(const WanInterface&) const = default;
};

// -----------------------------------------------------------------------------
// Deterministic PBR Allocators
// -----------------------------------------------------------------------------

[[nodiscard]] Result<uint32_t> mark_for_ifindex(int ifindex);

[[nodiscard]] constexpr bool is_jumpup_mark(uint32_t mark) noexcept {
    return mark > kMarkBase && mark <= kMarkMax;
}

[[nodiscard]] constexpr bool is_reserved_table_id(uint32_t table_id) noexcept {
    return table_id == 0u || table_id == 252u || table_id == 253u ||
           table_id == 254u || table_id == 255u;
}

[[nodiscard]] Result<RouteTableId> table_for_ifindex(int ifindex);

[[nodiscard]] Result<uint32_t> fwmark_rule_priority(uint32_t slot);
[[nodiscard]] Result<uint32_t> src_rule_priority(uint32_t slot);

// -----------------------------------------------------------------------------
// Interface Name Validation & Kernel Path Helpers
// -----------------------------------------------------------------------------

[[nodiscard]] Result<void> validate_ifname(std::string_view ifname);
[[nodiscard]] bool is_valid_ifname(std::string_view ifname) noexcept;

[[nodiscard]] Result<std::string> rp_filter_sysctl_path(std::string_view ifname);
[[nodiscard]] std::string rp_filter_all_sysctl_path();
[[nodiscard]] std::string rp_filter_default_sysctl_path();
[[nodiscard]] Result<std::string> sysfs_net_stat_path(std::string_view ifname,
                                                      std::string_view stat_name);

}  // namespace jumpup::common
