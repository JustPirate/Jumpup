#pragma once

#include "jumpup/common/types.hpp"
#include "jumpup/platform/types.hpp"
#include "jumpup/route/types.hpp"

#include <chrono>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace jumpup::nethelper {

inline constexpr uint32_t kProtocolVersion = 1u;
inline constexpr std::size_t kMaxMessageBytes = 65536u;
inline constexpr std::size_t kMaxJsonDepth = 32u;
inline constexpr std::size_t kMaxPreserveFwmarks = 32u;
inline constexpr std::size_t kMaxAntileakIfaces = 64u;
inline constexpr std::size_t kMaxMptcpEndpoints = 32u;
inline constexpr std::size_t kMaxMptcpSubflows = 32u;
inline constexpr const char* kDefaultSocketPath = "/run/jumpup/nethelper.sock";
inline constexpr const char* kDefaultSocketGroup = "jumpup";
inline constexpr uint32_t kDefaultSocketMode = 0660u;
inline constexpr std::chrono::milliseconds kDefaultRpcTimeout{5000};
inline constexpr std::chrono::milliseconds kPkexecPingTimeout{60000};

// -----------------------------------------------------------------------------
// Self-contained RFC 8259 JSON AST, Parser, and Serializer (zero Boost/libnftables)
// -----------------------------------------------------------------------------

class JsonValue;
using JsonArray = std::vector<JsonValue>;
using JsonObject = std::map<std::string, JsonValue, std::less<>>;

class JsonValue {
public:
    enum class Kind : uint8_t {
        Null = 0,
        Bool = 1,
        Int64 = 2,
        UInt64 = 3,
        Double = 4,
        String = 5,
        Array = 6,
        Object = 7
    };

    using Variant = std::variant<std::nullptr_t,
                                 bool,
                                 int64_t,
                                 uint64_t,
                                 double,
                                 std::string,
                                 JsonArray,
                                 JsonObject>;

    JsonValue() noexcept : value_(nullptr) {}
    JsonValue(std::nullptr_t) noexcept : value_(nullptr) {}
    JsonValue(bool b) noexcept : value_(b) {}

    template <typename T>
        requires(std::integral<T> && !std::same_as<std::remove_cvref_t<T>, bool>)
    JsonValue(T v) noexcept {
        if constexpr (std::is_signed_v<T>) {
            value_ = static_cast<int64_t>(v);
        } else {
            value_ = static_cast<uint64_t>(v);
        }
    }

    JsonValue(double d) noexcept : value_(d) {}
    JsonValue(float f) noexcept : value_(static_cast<double>(f)) {}
    JsonValue(const char* s)
        : value_(s != nullptr ? Variant(std::string(s)) : Variant(nullptr)) {}
    JsonValue(std::string_view s) : value_(std::string(s)) {}
    JsonValue(std::string s) : value_(std::move(s)) {}
    JsonValue(JsonArray arr) : value_(std::move(arr)) {}
    JsonValue(JsonObject obj) : value_(std::move(obj)) {}

    [[nodiscard]] static JsonValue array() { return JsonValue(JsonArray{}); }
    [[nodiscard]] static JsonValue object() { return JsonValue(JsonObject{}); }

    [[nodiscard]] Kind kind() const noexcept {
        return static_cast<Kind>(value_.index());
    }

    [[nodiscard]] bool is_null() const noexcept {
        return std::holds_alternative<std::nullptr_t>(value_);
    }
    [[nodiscard]] bool is_bool() const noexcept {
        return std::holds_alternative<bool>(value_);
    }
    [[nodiscard]] bool is_int64() const noexcept {
        return std::holds_alternative<int64_t>(value_);
    }
    [[nodiscard]] bool is_uint64() const noexcept {
        return std::holds_alternative<uint64_t>(value_);
    }
    [[nodiscard]] bool is_double() const noexcept {
        return std::holds_alternative<double>(value_);
    }
    [[nodiscard]] bool is_number() const noexcept {
        return is_int64() || is_uint64() || is_double();
    }
    [[nodiscard]] bool is_string() const noexcept {
        return std::holds_alternative<std::string>(value_);
    }
    [[nodiscard]] bool is_array() const noexcept {
        return std::holds_alternative<JsonArray>(value_);
    }
    [[nodiscard]] bool is_object() const noexcept {
        return std::holds_alternative<JsonObject>(value_);
    }

    [[nodiscard]] std::optional<bool> as_bool() const noexcept;
    [[nodiscard]] std::optional<int64_t> as_int64() const noexcept;
    [[nodiscard]] std::optional<uint64_t> as_uint64() const noexcept;
    [[nodiscard]] std::optional<double> as_double() const noexcept;
    [[nodiscard]] const std::string* as_string() const noexcept;
    [[nodiscard]] const JsonArray* as_array() const noexcept;
    [[nodiscard]] JsonArray* as_array() noexcept;
    [[nodiscard]] const JsonObject* as_object() const noexcept;
    [[nodiscard]] JsonObject* as_object() noexcept;

    [[nodiscard]] const JsonValue* find(std::string_view key) const noexcept;
    [[nodiscard]] JsonValue* find(std::string_view key) noexcept;

    bool operator==(const JsonValue& other) const = default;

private:
    Variant value_{nullptr};
};

[[nodiscard]] common::Result<JsonValue> parse_json(
    std::string_view input,
    std::size_t max_depth = kMaxJsonDepth);

[[nodiscard]] std::string dump_json(const JsonValue& value);

// -----------------------------------------------------------------------------
// Nethelper IPC Protocol Types & Validation
// -----------------------------------------------------------------------------

enum class Operation : uint8_t {
    Ping = 0,
    ApplyWanRoute,
    RemoveWanRoute,
    SyncAntileak,
    Teardown,
    Status,
    MptcpSyncFwmarkRule,
    MptcpRemoveFwmarkRule,
    MptcpSyncEndpoints,
    MptcpFlushEndpoints
};

[[nodiscard]] std::string_view to_string(Operation op) noexcept;
[[nodiscard]] common::Result<Operation> parse_operation(std::string_view name);

[[nodiscard]] constexpr bool is_mutating_operation(Operation op) noexcept {
    switch (op) {
        case Operation::Ping:
        case Operation::Status:
            return false;
        case Operation::ApplyWanRoute:
        case Operation::RemoveWanRoute:
        case Operation::SyncAntileak:
        case Operation::Teardown:
        case Operation::MptcpSyncFwmarkRule:
        case Operation::MptcpRemoveFwmarkRule:
        case Operation::MptcpSyncEndpoints:
        case Operation::MptcpFlushEndpoints:
            return true;
    }
    return true;
}

struct PingResult {
    uint32_t protocol_version = kProtocolVersion;
    uint32_t pid = 0;
    uint32_t euid = 0;
    bool has_cap_net_admin = false;

    bool operator==(const PingResult&) const = default;
};

struct ApplyWanRouteResult {
    platform::WanRouteStatus route_status{};
    std::vector<std::string> warnings{};

    bool operator==(const ApplyWanRouteResult&) const = default;
};

struct RemoveWanRouteRequest {
    std::string ifname{};
    uint32_t ifindex = 0;

    bool operator==(const RemoveWanRouteRequest&) const = default;
};

struct MptcpFwmarkRuleSpec {
    uint32_t fwmark = 0;
    uint32_t table_id = 0;
    uint32_t priority = 20000;
    bool ipv4 = true;
    bool ipv6 = false;

    bool operator==(const MptcpFwmarkRuleSpec&) const = default;
};

struct MptcpRemoveFwmarkRuleSpec {
    uint32_t fwmark = 0;
    uint32_t priority = 20000;

    bool operator==(const MptcpRemoveFwmarkRuleSpec&) const = default;
};

struct MptcpEndpointItem {
    std::string ifname{};
    std::string ip{};
    bool is_ipv6 = false;
    uint8_t id = 0;
    uint32_t table_id = 0;

    bool operator==(const MptcpEndpointItem&) const = default;
};

struct MptcpEndpointSyncSpec {
    std::vector<MptcpEndpointItem> endpoints{};
    uint8_t max_subflows = 0;

    bool operator==(const MptcpEndpointSyncSpec&) const = default;
};

using RequestParams = std::variant<std::monostate,
                                   platform::WanRouteSpec,
                                   RemoveWanRouteRequest,
                                   platform::AntileakPolicy,
                                   MptcpFwmarkRuleSpec,
                                   MptcpRemoveFwmarkRuleSpec,
                                   MptcpEndpointSyncSpec>;

struct RequestMessage {
    uint64_t id = 0;
    Operation op = Operation::Ping;
    RequestParams params{};

    bool operator==(const RequestMessage&) const = default;
};

struct ResponseMessage {
    uint64_t id = 0;
    bool ok = false;
    JsonValue result{};
    common::Error error{};

    bool operator==(const ResponseMessage&) const = default;
};

// Strict validation helpers (shared by client serialization & server dispatch).
[[nodiscard]] common::Result<void> validate_wan_route_spec(
    const platform::WanRouteSpec& spec);
[[nodiscard]] common::Result<void> validate_remove_wan_route_request(
    const RemoveWanRouteRequest& req);
[[nodiscard]] common::Result<void> validate_antileak_policy(
    const platform::AntileakPolicy& policy);
[[nodiscard]] common::Result<void> validate_mptcp_fwmark_rule_spec(
    const MptcpFwmarkRuleSpec& spec);
[[nodiscard]] common::Result<void> validate_mptcp_remove_fwmark_rule_spec(
    const MptcpRemoveFwmarkRuleSpec& spec);
[[nodiscard]] common::Result<void> validate_mptcp_endpoint_sync_spec(
    const MptcpEndpointSyncSpec& spec);
[[nodiscard]] common::Result<void> validate_request(const RequestMessage& req);

// NDJSON line serialization & parsing (rejects > kMaxMessageBytes, NUL, depth > kMaxJsonDepth).
[[nodiscard]] common::Result<std::string> serialize_request_line(
    const RequestMessage& req);
[[nodiscard]] common::Result<RequestMessage> parse_request_line(
    std::string_view line);

[[nodiscard]] common::Result<std::string> serialize_response_line(
    const ResponseMessage& resp);
[[nodiscard]] common::Result<ResponseMessage> parse_response_line(
    std::string_view line);

// Typed JSON marshaling for RPC payloads.
[[nodiscard]] JsonValue to_json(const PingResult& res);
[[nodiscard]] common::Result<PingResult> parse_ping_result(const JsonValue& v);

[[nodiscard]] JsonValue to_json(const ApplyWanRouteResult& res);
[[nodiscard]] common::Result<ApplyWanRouteResult> parse_apply_wan_route_result(
    const JsonValue& v);

[[nodiscard]] JsonValue to_json(const route::AntileakPolicy& policy);
[[nodiscard]] common::Result<route::AntileakPolicy> parse_route_antileak_policy(
    const JsonValue& v);

[[nodiscard]] JsonValue to_json(const route::RouteSystemStatus& status);
[[nodiscard]] common::Result<route::RouteSystemStatus> parse_route_system_status(
    const JsonValue& v);

}  // namespace jumpup::nethelper
