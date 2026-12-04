#pragma once

#include "jumpup/common/types.hpp"
#include "jumpup/config/config.hpp"
#include "jumpup/diag/alerts.hpp"
#include "jumpup/stats/stats.hpp"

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

namespace jumpup::stats {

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
    [[nodiscard]] bool is_number() const noexcept {
        return is_int64() || is_uint64() || is_double();
    }
    [[nodiscard]] bool is_double() const noexcept {
        return std::holds_alternative<double>(value_);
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

    [[nodiscard]] const Variant& variant() const noexcept { return value_; }

    bool operator==(const JsonValue& other) const = default;

private:
    Variant value_{nullptr};
};

// Strict RFC 8259 JSON parser.
[[nodiscard]] common::Result<JsonValue> parse_json(
    std::string_view input,
    std::size_t max_depth = 32);

// Deterministic JSON serializer (escapes control bytes; NaN/Inf -> 0.0).
[[nodiscard]] std::string dump_json(const JsonValue& v);

// Timestamp helpers.
[[nodiscard]] int64_t to_unix_ms(
    std::chrono::system_clock::time_point tp) noexcept;
[[nodiscard]] std::string format_iso8601_utc(
    std::chrono::system_clock::time_point tp);

// Canonical telemetry and configuration serializers (SPEC_M33 §4.1.1 & §5.2).
[[nodiscard]] JsonValue to_json(const MptcpStatusSnapshot& s);
[[nodiscard]] JsonValue to_json(const GlobalStatusSnapshot& s,
                                uint64_t sequence = 0);
[[nodiscard]] JsonValue to_json(const InterfaceTelemetrySnapshot& s);
[[nodiscard]] JsonValue to_json(const TorrentTelemetrySnapshot& s);
[[nodiscard]] JsonValue to_json(const TorrentTrackerSnapshot& t);
[[nodiscard]] JsonValue to_json(const TorrentPeerSnapshot& p);
[[nodiscard]] JsonValue to_json(const TorrentFileSnapshot& f);
[[nodiscard]] JsonValue to_json(const TorrentDetailsSnapshot& d);
[[nodiscard]] JsonValue to_json(const diag::AlertEntry& a);
[[nodiscard]] JsonValue to_json(const SystemSnapshot& s);
[[nodiscard]] JsonValue to_json(const DiagnosticsTelemetrySnapshot& s);
[[nodiscard]] JsonValue to_json(const config::GeneralConfig& g);
[[nodiscard]] JsonValue to_json(const config::InterfacePolicyConfig& p);
[[nodiscard]] JsonValue to_json(const config::JumpUpConfig& c);

}  // namespace jumpup::stats
