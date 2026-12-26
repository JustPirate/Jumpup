#include "jumpup/nethelper/protocol.hpp"

#include "jumpup/route/types.hpp"

#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <limits>
#include <locale>
#include <sstream>
#include <sys/socket.h>

namespace jumpup::nethelper {

// -----------------------------------------------------------------------------
// JsonValue Accessors
// -----------------------------------------------------------------------------

std::optional<bool> JsonValue::as_bool() const noexcept {
    if (const auto* p = std::get_if<bool>(&value_)) {
        return *p;
    }
    return std::nullopt;
}

std::optional<int64_t> JsonValue::as_int64() const noexcept {
    if (const auto* p = std::get_if<int64_t>(&value_)) {
        return *p;
    }
    if (const auto* p = std::get_if<uint64_t>(&value_)) {
        if (*p <= static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
            return static_cast<int64_t>(*p);
        }
    }
    return std::nullopt;
}

std::optional<uint64_t> JsonValue::as_uint64() const noexcept {
    if (const auto* p = std::get_if<uint64_t>(&value_)) {
        return *p;
    }
    if (const auto* p = std::get_if<int64_t>(&value_)) {
        if (*p >= 0) {
            return static_cast<uint64_t>(*p);
        }
    }
    return std::nullopt;
}

std::optional<double> JsonValue::as_double() const noexcept {
    if (const auto* p = std::get_if<double>(&value_)) {
        return *p;
    }
    if (const auto* p = std::get_if<int64_t>(&value_)) {
        return static_cast<double>(*p);
    }
    if (const auto* p = std::get_if<uint64_t>(&value_)) {
        return static_cast<double>(*p);
    }
    return std::nullopt;
}

const std::string* JsonValue::as_string() const noexcept {
    return std::get_if<std::string>(&value_);
}

const JsonArray* JsonValue::as_array() const noexcept {
    return std::get_if<JsonArray>(&value_);
}

JsonArray* JsonValue::as_array() noexcept {
    return std::get_if<JsonArray>(&value_);
}

const JsonObject* JsonValue::as_object() const noexcept {
    return std::get_if<JsonObject>(&value_);
}

JsonObject* JsonValue::as_object() noexcept {
    return std::get_if<JsonObject>(&value_);
}

const JsonValue* JsonValue::find(std::string_view key) const noexcept {
    const auto* obj = as_object();
    if (obj == nullptr) {
        return nullptr;
    }
    const auto it = obj->find(key);
    if (it == obj->end()) {
        return nullptr;
    }
    return &it->second;
}

JsonValue* JsonValue::find(std::string_view key) noexcept {
    auto* obj = as_object();
    if (obj == nullptr) {
        return nullptr;
    }
    const auto it = obj->find(key);
    if (it == obj->end()) {
        return nullptr;
    }
    return &it->second;
}

namespace {

constexpr bool is_json_ws(char ch) noexcept {
    return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r';
}

constexpr bool is_digit(char ch) noexcept {
    return ch >= '0' && ch <= '9';
}

bool has_nul(std::string_view s) noexcept {
    return s.find('\0') != std::string_view::npos;
}

int hex_digit_value(char ch) noexcept {
    if (ch >= '0' && ch <= '9') {
        return ch - '0';
    }
    if (ch >= 'a' && ch <= 'f') {
        return 10 + (ch - 'a');
    }
    if (ch >= 'A' && ch <= 'F') {
        return 10 + (ch - 'A');
    }
    return -1;
}

void append_utf8(uint32_t cp, std::string& out) {
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | ((cp >> 6) & 0x1Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | ((cp >> 12) & 0x0Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
        out.push_back(static_cast<char>(0xF0u | ((cp >> 18) & 0x07u)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

bool parse_double_c_locale(std::string_view token, double& out) {
#if defined(__cpp_lib_to_chars) && __cpp_lib_to_chars >= 201611L
    const auto [ptr, ec] =
        std::from_chars(token.data(), token.data() + token.size(), out);
    if (ec != std::errc{} || ptr != token.data() + token.size()) {
        return false;
    }
    return std::isfinite(out);
#else
    std::istringstream iss{std::string(token)};
    iss.imbue(std::locale::classic());
    iss >> out;
    if (!iss || !iss.eof()) {
        return false;
    }
    return std::isfinite(out);
#endif
}

class JsonParser {
public:
    JsonParser(std::string_view input, std::size_t max_depth) noexcept
        : input_(input), max_depth_(max_depth) {}

    common::Result<JsonValue> parse() {
        skip_ws();
        auto val = parse_value(0);
        if (!val) {
            return val;
        }
        skip_ws();
        if (pos_ != input_.size()) {
            return common::Result<JsonValue>::err(
                EINVAL, "unexpected trailing characters after JSON value");
        }
        return val;
    }

private:
    void skip_ws() noexcept {
        while (pos_ < input_.size() && is_json_ws(input_[pos_])) {
            ++pos_;
        }
    }

    bool parse_hex4(uint32_t& out) noexcept {
        if (pos_ + 4u > input_.size()) {
            return false;
        }
        uint32_t v = 0;
        for (std::size_t i = 0; i < 4u; ++i) {
            const int d = hex_digit_value(input_[pos_ + i]);
            if (d < 0) {
                return false;
            }
            v = (v << 4) | static_cast<uint32_t>(d);
        }
        pos_ += 4u;
        out = v;
        return true;
    }

    common::Result<JsonValue> parse_value(std::size_t depth) {
        if (pos_ >= input_.size()) {
            return common::Result<JsonValue>::err(
                EINVAL, "unexpected end of JSON input");
        }
        const char ch = input_[pos_];
        switch (ch) {
            case 'n':
                return parse_null();
            case 't':
                return parse_true();
            case 'f':
                return parse_false();
            case '"': {
                auto s = parse_string();
                if (!s) {
                    return common::Result<JsonValue>::err(s.error());
                }
                return common::Result<JsonValue>::ok(
                    JsonValue(std::move(s.value())));
            }
            case '[':
                return parse_array(depth);
            case '{':
                return parse_object(depth);
            default:
                if (ch == '-' || is_digit(ch)) {
                    return parse_number();
                }
                return common::Result<JsonValue>::err(
                    EINVAL, "unexpected character in JSON value");
        }
    }

    common::Result<JsonValue> parse_null() {
        if (input_.substr(pos_, 4) == "null") {
            pos_ += 4;
            return common::Result<JsonValue>::ok(JsonValue(nullptr));
        }
        return common::Result<JsonValue>::err(EINVAL, "invalid JSON literal");
    }

    common::Result<JsonValue> parse_true() {
        if (input_.substr(pos_, 4) == "true") {
            pos_ += 4;
            return common::Result<JsonValue>::ok(JsonValue(true));
        }
        return common::Result<JsonValue>::err(EINVAL, "invalid JSON literal");
    }

    common::Result<JsonValue> parse_false() {
        if (input_.substr(pos_, 5) == "false") {
            pos_ += 5;
            return common::Result<JsonValue>::ok(JsonValue(false));
        }
        return common::Result<JsonValue>::err(EINVAL, "invalid JSON literal");
    }

    common::Result<std::string> parse_string() {
        if (pos_ >= input_.size() || input_[pos_] != '"') {
            return common::Result<std::string>::err(
                EINVAL, "expected '\"' for JSON string");
        }
        ++pos_;
        std::string out;
        while (pos_ < input_.size()) {
            const unsigned char uch = static_cast<unsigned char>(input_[pos_]);
            if (uch == '"') {
                ++pos_;
                return common::Result<std::string>::ok(std::move(out));
            }
            if (uch < 0x20u) {
                return common::Result<std::string>::err(
                    EINVAL, "unescaped control character in JSON string");
            }
            if (uch == '\\') {
                ++pos_;
                if (pos_ >= input_.size()) {
                    return common::Result<std::string>::err(
                        EINVAL, "unterminated escape in JSON string");
                }
                const char esc = input_[pos_++];
                switch (esc) {
                    case '"':
                        out.push_back('"');
                        break;
                    case '\\':
                        out.push_back('\\');
                        break;
                    case '/':
                        out.push_back('/');
                        break;
                    case 'b':
                        out.push_back('\b');
                        break;
                    case 'f':
                        out.push_back('\f');
                        break;
                    case 'n':
                        out.push_back('\n');
                        break;
                    case 'r':
                        out.push_back('\r');
                        break;
                    case 't':
                        out.push_back('\t');
                        break;
                    case 'u': {
                        uint32_t cp = 0;
                        if (!parse_hex4(cp)) {
                            return common::Result<std::string>::err(
                                EINVAL, "invalid \\uXXXX escape in JSON string");
                        }
                        if (cp >= 0xD800u && cp <= 0xDBFFu) {
                            if (pos_ + 2u > input_.size() ||
                                input_[pos_] != '\\' ||
                                input_[pos_ + 1u] != 'u') {
                                return common::Result<std::string>::err(
                                    EINVAL,
                                    "unpaired high surrogate in JSON string");
                            }
                            pos_ += 2u;
                            uint32_t low = 0;
                            if (!parse_hex4(low) || low < 0xDC00u ||
                                low > 0xDFFFu) {
                                return common::Result<std::string>::err(
                                    EINVAL,
                                    "invalid low surrogate in JSON string");
                            }
                            const uint32_t full =
                                0x10000u +
                                (((cp - 0xD800u) << 10) | (low - 0xDC00u));
                            append_utf8(full, out);
                        } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
                            return common::Result<std::string>::err(
                                EINVAL,
                                "unexpected low surrogate in JSON string");
                        } else {
                            append_utf8(cp, out);
                        }
                        break;
                    }
                    default:
                        return common::Result<std::string>::err(
                            EINVAL, "invalid escape character in JSON string");
                }
                continue;
            }
            out.push_back(static_cast<char>(uch));
            ++pos_;
        }
        return common::Result<std::string>::err(
            EINVAL, "unterminated JSON string");
    }

    common::Result<JsonValue> parse_number() {
        const std::size_t start = pos_;
        bool is_neg = false;
        if (input_[pos_] == '-') {
            is_neg = true;
            ++pos_;
            if (pos_ >= input_.size()) {
                return common::Result<JsonValue>::err(
                    EINVAL, "invalid JSON number after '-'");
            }
        }
        if (input_[pos_] == '0') {
            ++pos_;
            if (pos_ < input_.size() && is_digit(input_[pos_])) {
                return common::Result<JsonValue>::err(
                    EINVAL, "leading zero in JSON number");
            }
        } else if (is_digit(input_[pos_])) {
            while (pos_ < input_.size() && is_digit(input_[pos_])) {
                ++pos_;
            }
        } else {
            return common::Result<JsonValue>::err(
                EINVAL, "invalid JSON number");
        }

        bool is_float = false;
        if (pos_ < input_.size() && input_[pos_] == '.') {
            is_float = true;
            ++pos_;
            if (pos_ >= input_.size() || !is_digit(input_[pos_])) {
                return common::Result<JsonValue>::err(
                    EINVAL, "invalid fractional part in JSON number");
            }
            while (pos_ < input_.size() && is_digit(input_[pos_])) {
                ++pos_;
            }
        }
        if (pos_ < input_.size() &&
            (input_[pos_] == 'e' || input_[pos_] == 'E')) {
            is_float = true;
            ++pos_;
            if (pos_ < input_.size() &&
                (input_[pos_] == '+' || input_[pos_] == '-')) {
                ++pos_;
            }
            if (pos_ >= input_.size() || !is_digit(input_[pos_])) {
                return common::Result<JsonValue>::err(
                    EINVAL, "invalid exponent in JSON number");
            }
            while (pos_ < input_.size() && is_digit(input_[pos_])) {
                ++pos_;
            }
        }

        const std::string_view token = input_.substr(start, pos_ - start);
        if (!is_float) {
            if (is_neg) {
                int64_t v = 0;
                const auto [ptr, ec] = std::from_chars(
                    token.data(), token.data() + token.size(), v, 10);
                if (ec == std::errc{} && ptr == token.data() + token.size()) {
                    return common::Result<JsonValue>::ok(JsonValue(v));
                }
            } else {
                uint64_t v = 0;
                const auto [ptr, ec] = std::from_chars(
                    token.data(), token.data() + token.size(), v, 10);
                if (ec == std::errc{} && ptr == token.data() + token.size()) {
                    return common::Result<JsonValue>::ok(JsonValue(v));
                }
            }
        }

        double dv = 0.0;
        if (!parse_double_c_locale(token, dv)) {
            return common::Result<JsonValue>::err(
                ERANGE, "JSON number out of finite range");
        }
        return common::Result<JsonValue>::ok(JsonValue(dv));
    }

    common::Result<JsonValue> parse_array(std::size_t depth) {
        if (depth >= max_depth_) {
            return common::Result<JsonValue>::err(
                EINVAL, "JSON nesting depth exceeds maximum");
        }
        ++pos_;  // '['
        JsonArray arr;
        skip_ws();
        if (pos_ < input_.size() && input_[pos_] == ']') {
            ++pos_;
            return common::Result<JsonValue>::ok(JsonValue(std::move(arr)));
        }
        while (true) {
            skip_ws();
            auto elem = parse_value(depth + 1u);
            if (!elem) {
                return elem;
            }
            arr.push_back(std::move(elem.value()));
            skip_ws();
            if (pos_ >= input_.size()) {
                return common::Result<JsonValue>::err(
                    EINVAL, "unterminated JSON array");
            }
            if (input_[pos_] == ']') {
                ++pos_;
                return common::Result<JsonValue>::ok(JsonValue(std::move(arr)));
            }
            if (input_[pos_] != ',') {
                return common::Result<JsonValue>::err(
                    EINVAL, "expected ',' or ']' in JSON array");
            }
            ++pos_;
        }
    }

    common::Result<JsonValue> parse_object(std::size_t depth) {
        if (depth >= max_depth_) {
            return common::Result<JsonValue>::err(
                EINVAL, "JSON nesting depth exceeds maximum");
        }
        ++pos_;  // '{'
        JsonObject obj;
        skip_ws();
        if (pos_ < input_.size() && input_[pos_] == '}') {
            ++pos_;
            return common::Result<JsonValue>::ok(JsonValue(std::move(obj)));
        }
        while (true) {
            skip_ws();
            auto key = parse_string();
            if (!key) {
                return common::Result<JsonValue>::err(key.error());
            }
            skip_ws();
            if (pos_ >= input_.size() || input_[pos_] != ':') {
                return common::Result<JsonValue>::err(
                    EINVAL, "expected ':' after JSON object key");
            }
            ++pos_;
            skip_ws();
            auto val = parse_value(depth + 1u);
            if (!val) {
                return val;
            }
            obj.insert_or_assign(std::move(key.value()), std::move(val.value()));
            skip_ws();
            if (pos_ >= input_.size()) {
                return common::Result<JsonValue>::err(
                    EINVAL, "unterminated JSON object");
            }
            if (input_[pos_] == '}') {
                ++pos_;
                return common::Result<JsonValue>::ok(JsonValue(std::move(obj)));
            }
            if (input_[pos_] != ',') {
                return common::Result<JsonValue>::err(
                    EINVAL, "expected ',' or '}' in JSON object");
            }
            ++pos_;
        }
    }

    std::string_view input_;
    std::size_t max_depth_;
    std::size_t pos_ = 0;
};

void dump_string(std::string_view s, std::string& out) {
    out.push_back('"');
    for (const unsigned char ch : s) {
        switch (ch) {
            case '"':
                out.append("\\\"");
                break;
            case '\\':
                out.append("\\\\");
                break;
            case '\b':
                out.append("\\b");
                break;
            case '\f':
                out.append("\\f");
                break;
            case '\n':
                out.append("\\n");
                break;
            case '\r':
                out.append("\\r");
                break;
            case '\t':
                out.append("\\t");
                break;
            default:
                if (ch < 0x20u) {
                    char buf[7]{};
                    std::snprintf(buf, sizeof(buf), "\\u%04x",
                                  static_cast<unsigned int>(ch));
                    out.append(buf);
                } else {
                    out.push_back(static_cast<char>(ch));
                }
                break;
        }
    }
    out.push_back('"');
}

void dump_value(const JsonValue& v, std::string& out) {
    switch (v.kind()) {
        case JsonValue::Kind::Null:
            out.append("null");
            return;
        case JsonValue::Kind::Bool:
            out.append(v.as_bool().value_or(false) ? "true" : "false");
            return;
        case JsonValue::Kind::Int64:
            out.append(std::to_string(*v.as_int64()));
            return;
        case JsonValue::Kind::UInt64:
            out.append(std::to_string(*v.as_uint64()));
            return;
        case JsonValue::Kind::Double: {
            const double d = *v.as_double();
            if (!std::isfinite(d)) {
                out.append("0.0");
                return;
            }
            std::ostringstream oss;
            oss.imbue(std::locale::classic());
            oss << d;
            out.append(oss.str());
            return;
        }
        case JsonValue::Kind::String:
            dump_string(*v.as_string(), out);
            return;
        case JsonValue::Kind::Array: {
            const auto& arr = *v.as_array();
            out.push_back('[');
            for (std::size_t i = 0; i < arr.size(); ++i) {
                if (i > 0) {
                    out.push_back(',');
                }
                dump_value(arr[i], out);
            }
            out.push_back(']');
            return;
        }
        case JsonValue::Kind::Object: {
            const auto& obj = *v.as_object();
            out.push_back('{');
            bool first = true;
            for (const auto& [k, val] : obj) {
                if (!first) {
                    out.push_back(',');
                }
                first = false;
                dump_string(k, out);
                out.push_back(':');
                dump_value(val, out);
            }
            out.push_back('}');
            return;
        }
    }
}

common::Result<void> validate_non_lo_ifname(std::string_view ifname,
                                            std::string_view field) {
    if (has_nul(ifname)) {
        return common::Result<void>::err(
            EINVAL, std::string(field) + " contains NUL byte");
    }
    const auto valid = common::validate_ifname(ifname);
    if (!valid) {
        return common::Result<void>::err(
            EINVAL, std::string(field) + ": " + valid.error().message);
    }
    if (ifname == "lo") {
        return common::Result<void>::err(
            EINVAL, std::string(field) + " must not be 'lo'");
    }
    return common::Result<void>::ok();
}

common::Result<uint32_t> get_u32_field(const JsonValue& obj,
                                       std::string_view key,
                                       bool required,
                                       uint32_t default_val = 0) {
    const JsonValue* f = obj.find(key);
    if (f == nullptr || f->is_null()) {
        if (required) {
            return common::Result<uint32_t>::err(
                EINVAL, "missing required uint32 field '" + std::string(key) + "'");
        }
        return common::Result<uint32_t>::ok(default_val);
    }
    const auto u = f->as_uint64();
    if (!u.has_value()) {
        return common::Result<uint32_t>::err(
            EINVAL, "field '" + std::string(key) + "' must be non-negative integer");
    }
    if (*u > std::numeric_limits<uint32_t>::max()) {
        return common::Result<uint32_t>::err(
            ERANGE, "field '" + std::string(key) + "' exceeds uint32_t");
    }
    return common::Result<uint32_t>::ok(static_cast<uint32_t>(*u));
}

common::Result<std::optional<uint32_t>> get_opt_u32_field(const JsonValue& obj,
                                                          std::string_view key) {
    const JsonValue* f = obj.find(key);
    if (f == nullptr || f->is_null()) {
        return common::Result<std::optional<uint32_t>>::ok(std::nullopt);
    }
    const auto u = f->as_uint64();
    if (!u.has_value()) {
        return common::Result<std::optional<uint32_t>>::err(
            EINVAL, "field '" + std::string(key) + "' must be non-negative integer");
    }
    if (*u > std::numeric_limits<uint32_t>::max()) {
        return common::Result<std::optional<uint32_t>>::err(
            ERANGE, "field '" + std::string(key) + "' exceeds uint32_t");
    }
    return common::Result<std::optional<uint32_t>>::ok(
        static_cast<uint32_t>(*u));
}

common::Result<std::string> get_string_field(const JsonValue& obj,
                                             std::string_view key,
                                             bool required,
                                             std::string default_val = {}) {
    const JsonValue* f = obj.find(key);
    if (f == nullptr || f->is_null()) {
        if (required) {
            return common::Result<std::string>::err(
                EINVAL, "missing required string field '" + std::string(key) + "'");
        }
        return common::Result<std::string>::ok(std::move(default_val));
    }
    const auto* s = f->as_string();
    if (s == nullptr) {
        return common::Result<std::string>::err(
            EINVAL, "field '" + std::string(key) + "' must be a string");
    }
    if (has_nul(*s)) {
        return common::Result<std::string>::err(
            EINVAL, "field '" + std::string(key) + "' contains NUL byte");
    }
    return common::Result<std::string>::ok(*s);
}

common::Result<bool> get_bool_field(const JsonValue& obj,
                                    std::string_view key,
                                    bool required,
                                    bool default_val = false) {
    const JsonValue* f = obj.find(key);
    if (f == nullptr || f->is_null()) {
        if (required) {
            return common::Result<bool>::err(
                EINVAL, "missing required bool field '" + std::string(key) + "'");
        }
        return common::Result<bool>::ok(default_val);
    }
    const auto b = f->as_bool();
    if (!b.has_value()) {
        return common::Result<bool>::err(
            EINVAL, "field '" + std::string(key) + "' must be a boolean");
    }
    return common::Result<bool>::ok(*b);
}

JsonValue wan_route_status_to_json(const platform::WanRouteStatus& s) {
    JsonObject obj;
    obj.emplace("ifname", s.native_id);
    obj.emplace("ifindex", static_cast<uint64_t>(s.ifindex));
    obj.emplace("active", s.active);
    obj.emplace("link_up", s.link_up);
    obj.emplace("fwmark", static_cast<uint64_t>(s.fwmark));
    obj.emplace("table_id", static_cast<uint64_t>(s.table_id));
    if (s.rp_filter.has_value()) {
        obj.emplace("rp_filter", static_cast<int64_t>(*s.rp_filter));
    } else {
        obj.emplace("rp_filter", nullptr);
    }
    obj.emplace("ipv4_rules", static_cast<uint64_t>(s.ipv4_rules));
    obj.emplace("ipv6_rules", static_cast<uint64_t>(s.ipv6_rules));
    obj.emplace("ipv4_routes", static_cast<uint64_t>(s.ipv4_routes));
    obj.emplace("ipv6_routes", static_cast<uint64_t>(s.ipv6_routes));
    JsonArray warns;
    for (const auto& w : s.warnings) {
        warns.emplace_back(w);
    }
    obj.emplace("warnings", std::move(warns));
    return JsonValue(std::move(obj));
}

common::Result<platform::WanRouteStatus> parse_wan_route_status(
    const JsonValue& v) {
    if (!v.is_object()) {
        return common::Result<platform::WanRouteStatus>::err(
            EINVAL, "route_status must be an object");
    }
    platform::WanRouteStatus out{};
    auto ifname = get_string_field(v, "ifname", true);
    if (!ifname) {
        return common::Result<platform::WanRouteStatus>::err(ifname.error());
    }
    out.native_id = std::move(ifname.value());

    auto ifindex = get_u32_field(v, "ifindex", true);
    if (!ifindex) {
        return common::Result<platform::WanRouteStatus>::err(ifindex.error());
    }
    out.ifindex = ifindex.value();

    auto active = get_bool_field(v, "active", false, true);
    if (!active) {
        return common::Result<platform::WanRouteStatus>::err(active.error());
    }
    out.active = active.value();

    auto link_up = get_bool_field(v, "link_up", true);
    if (!link_up) {
        return common::Result<platform::WanRouteStatus>::err(link_up.error());
    }
    out.link_up = link_up.value();

    auto fwmark = get_u32_field(v, "fwmark", true);
    if (!fwmark) {
        return common::Result<platform::WanRouteStatus>::err(fwmark.error());
    }
    out.fwmark = fwmark.value();

    auto table_id = get_u32_field(v, "table_id", true);
    if (!table_id) {
        return common::Result<platform::WanRouteStatus>::err(table_id.error());
    }
    out.table_id = table_id.value();

    if (const JsonValue* rpf = v.find("rp_filter");
        rpf != nullptr && !rpf->is_null()) {
        const auto iv = rpf->as_int64();
        if (!iv.has_value() ||
            *iv < std::numeric_limits<int>::min() ||
            *iv > std::numeric_limits<int>::max()) {
            return common::Result<platform::WanRouteStatus>::err(
                EINVAL, "invalid rp_filter integer");
        }
        out.rp_filter = static_cast<int>(*iv);
    }

    auto v4_rules = get_u32_field(v, "ipv4_rules", false, 0);
    if (!v4_rules) {
        return common::Result<platform::WanRouteStatus>::err(v4_rules.error());
    }
    out.ipv4_rules = v4_rules.value();

    auto v6_rules = get_u32_field(v, "ipv6_rules", false, 0);
    if (!v6_rules) {
        return common::Result<platform::WanRouteStatus>::err(v6_rules.error());
    }
    out.ipv6_rules = v6_rules.value();

    auto v4_routes = get_u32_field(v, "ipv4_routes", false, 0);
    if (!v4_routes) {
        return common::Result<platform::WanRouteStatus>::err(v4_routes.error());
    }
    out.ipv4_routes = v4_routes.value();

    auto v6_routes = get_u32_field(v, "ipv6_routes", false, 0);
    if (!v6_routes) {
        return common::Result<platform::WanRouteStatus>::err(v6_routes.error());
    }
    out.ipv6_routes = v6_routes.value();

    if (const JsonValue* ws = v.find("warnings"); ws != nullptr && !ws->is_null()) {
        const auto* arr = ws->as_array();
        if (arr == nullptr) {
            return common::Result<platform::WanRouteStatus>::err(
                EINVAL, "warnings must be an array");
        }
        for (const auto& item : *arr) {
            const auto* s = item.as_string();
            if (s == nullptr || has_nul(*s)) {
                return common::Result<platform::WanRouteStatus>::err(
                    EINVAL, "warning item must be a valid string");
            }
            out.warnings.push_back(*s);
        }
    }
    return common::Result<platform::WanRouteStatus>::ok(std::move(out));
}

JsonObject encode_wan_route_spec(const platform::WanRouteSpec& spec) {
    JsonObject obj;
    obj.emplace("ifname", spec.native_id);
    if (!spec.display_name.empty()) {
        obj.emplace("display_name", spec.display_name);
    }
    if (spec.ifindex != 0u) {
        obj.emplace("ifindex", static_cast<uint64_t>(spec.ifindex));
    }
    if (spec.ipv4_cidr.has_value()) {
        obj.emplace("ipv4_cidr",
                    spec.ipv4_cidr->address + "/" +
                        std::to_string(spec.ipv4_cidr->prefix_len));
    }
    if (spec.gateway_v4.has_value()) {
        obj.emplace("gateway_v4", *spec.gateway_v4);
    }
    if (spec.ipv6_cidr.has_value()) {
        obj.emplace("ipv6_cidr",
                    spec.ipv6_cidr->address + "/" +
                        std::to_string(spec.ipv6_cidr->prefix_len));
    }
    if (spec.gateway_v6.has_value()) {
        obj.emplace("gateway_v6", *spec.gateway_v6);
    }
    if (spec.fwmark.has_value()) {
        obj.emplace("fwmark", static_cast<uint64_t>(*spec.fwmark));
    }
    if (spec.table_id.has_value()) {
        obj.emplace("table_id", static_cast<uint64_t>(*spec.table_id));
    }
    if (spec.priority.has_value()) {
        obj.emplace("priority", static_cast<uint64_t>(*spec.priority));
    }
    if (spec.metric.has_value()) {
        obj.emplace("metric", static_cast<uint64_t>(*spec.metric));
    }
    if (spec.uid.has_value()) {
        obj.emplace("uid", static_cast<uint64_t>(*spec.uid));
    }
    if (!spec.preserve_fwmarks.empty()) {
        JsonArray marks;
        marks.reserve(spec.preserve_fwmarks.size());
        for (const uint32_t m : spec.preserve_fwmarks) {
            marks.emplace_back(static_cast<uint64_t>(m));
        }
        obj.emplace("preserve_fwmarks", std::move(marks));
    }
    return obj;
}

common::Result<platform::WanRouteSpec> decode_wan_route_spec(
    const JsonValue& params) {
    if (!params.is_object()) {
        return common::Result<platform::WanRouteSpec>::err(
            EINVAL, "params must be an object");
    }
    platform::WanRouteSpec spec{};

    auto ifname = get_string_field(params, "ifname", true);
    if (!ifname) {
        return common::Result<platform::WanRouteSpec>::err(ifname.error());
    }
    spec.native_id = std::move(ifname.value());

    auto disp = get_string_field(params, "display_name", false, spec.native_id);
    if (!disp) {
        return common::Result<platform::WanRouteSpec>::err(disp.error());
    }
    spec.display_name = std::move(disp.value());

    auto ifindex = get_u32_field(params, "ifindex", false, 0);
    if (!ifindex) {
        return common::Result<platform::WanRouteSpec>::err(ifindex.error());
    }
    spec.ifindex = ifindex.value();

    if (const JsonValue* v4 = params.find("ipv4_cidr");
        v4 != nullptr && !v4->is_null()) {
        const auto* s = v4->as_string();
        if (s == nullptr || has_nul(*s)) {
            return common::Result<platform::WanRouteSpec>::err(
                EINVAL, "ipv4_cidr must be a string");
        }
        const auto parsed = route::parse_cidr(*s, AF_INET);
        if (!parsed) {
            return common::Result<platform::WanRouteSpec>::err(parsed.error());
        }
        spec.ipv4_cidr = platform::IpPrefix{parsed.value().addr.to_string(),
                                            parsed.value().prefix_len};
    }

    if (const JsonValue* gw4 = params.find("gateway_v4");
        gw4 != nullptr && !gw4->is_null()) {
        const auto* s = gw4->as_string();
        if (s == nullptr || has_nul(*s)) {
            return common::Result<platform::WanRouteSpec>::err(
                EINVAL, "gateway_v4 must be a string");
        }
        spec.gateway_v4 = *s;
    }

    if (const JsonValue* v6 = params.find("ipv6_cidr");
        v6 != nullptr && !v6->is_null()) {
        const auto* s = v6->as_string();
        if (s == nullptr || has_nul(*s)) {
            return common::Result<platform::WanRouteSpec>::err(
                EINVAL, "ipv6_cidr must be a string");
        }
        const auto parsed = route::parse_cidr(*s, AF_INET6);
        if (!parsed) {
            return common::Result<platform::WanRouteSpec>::err(parsed.error());
        }
        spec.ipv6_cidr = platform::IpPrefix{parsed.value().addr.to_string(),
                                            parsed.value().prefix_len};
    }

    if (const JsonValue* gw6 = params.find("gateway_v6");
        gw6 != nullptr && !gw6->is_null()) {
        const auto* s = gw6->as_string();
        if (s == nullptr || has_nul(*s)) {
            return common::Result<platform::WanRouteSpec>::err(
                EINVAL, "gateway_v6 must be a string");
        }
        spec.gateway_v6 = *s;
    }

    auto fwmark = get_opt_u32_field(params, "fwmark");
    if (!fwmark) {
        return common::Result<platform::WanRouteSpec>::err(fwmark.error());
    }
    spec.fwmark = fwmark.value();

    auto table_id = get_opt_u32_field(params, "table_id");
    if (!table_id) {
        return common::Result<platform::WanRouteSpec>::err(table_id.error());
    }
    spec.table_id = table_id.value();

    auto priority = get_opt_u32_field(params, "priority");
    if (!priority) {
        return common::Result<platform::WanRouteSpec>::err(priority.error());
    }
    spec.priority = priority.value();

    auto metric = get_opt_u32_field(params, "metric");
    if (!metric) {
        return common::Result<platform::WanRouteSpec>::err(metric.error());
    }
    spec.metric = metric.value();

    auto uid = get_opt_u32_field(params, "uid");
    if (!uid) {
        return common::Result<platform::WanRouteSpec>::err(uid.error());
    }
    spec.uid = uid.value();

    if (const JsonValue* pm = params.find("preserve_fwmarks");
        pm != nullptr && !pm->is_null()) {
        const auto* arr = pm->as_array();
        if (arr == nullptr) {
            return common::Result<platform::WanRouteSpec>::err(
                EINVAL, "preserve_fwmarks must be an array");
        }
        if (arr->size() > kMaxPreserveFwmarks) {
            return common::Result<platform::WanRouteSpec>::err(
                EINVAL, "preserve_fwmarks exceeds maximum of 32 items");
        }
        spec.preserve_fwmarks.reserve(arr->size());
        for (const auto& elem : *arr) {
            const auto u = elem.as_uint64();
            if (!u.has_value() || *u == 0u ||
                *u > std::numeric_limits<uint32_t>::max()) {
                return common::Result<platform::WanRouteSpec>::err(
                    EINVAL, "preserve_fwmarks entries must be non-zero uint32");
            }
            spec.preserve_fwmarks.push_back(static_cast<uint32_t>(*u));
        }
    }

    const auto valid = validate_wan_route_spec(spec);
    if (!valid) {
        return common::Result<platform::WanRouteSpec>::err(valid.error());
    }
    return common::Result<platform::WanRouteSpec>::ok(std::move(spec));
}

JsonObject encode_remove_wan_route(const RemoveWanRouteRequest& req) {
    JsonObject obj;
    if (!req.ifname.empty()) {
        obj.emplace("ifname", req.ifname);
    }
    if (req.ifindex > 0u) {
        obj.emplace("ifindex", static_cast<uint64_t>(req.ifindex));
    }
    return obj;
}

common::Result<RemoveWanRouteRequest> decode_remove_wan_route(
    const JsonValue& params) {
    if (!params.is_object()) {
        return common::Result<RemoveWanRouteRequest>::err(
            EINVAL, "params must be an object");
    }
    RemoveWanRouteRequest req{};
    auto ifname = get_string_field(params, "ifname", false);
    if (!ifname) {
        return common::Result<RemoveWanRouteRequest>::err(ifname.error());
    }
    req.ifname = std::move(ifname.value());

    auto ifindex = get_u32_field(params, "ifindex", false, 0);
    if (!ifindex) {
        return common::Result<RemoveWanRouteRequest>::err(ifindex.error());
    }
    req.ifindex = ifindex.value();

    const auto valid = validate_remove_wan_route_request(req);
    if (!valid) {
        return common::Result<RemoveWanRouteRequest>::err(valid.error());
    }
    return common::Result<RemoveWanRouteRequest>::ok(std::move(req));
}

JsonObject encode_antileak_policy(const platform::AntileakPolicy& policy) {
    JsonObject obj;
    JsonArray allow_arr;
    allow_arr.reserve(policy.allowed_wans.size());
    for (const auto& w : policy.allowed_wans) {
        allow_arr.emplace_back(w.native_id);
    }
    obj.emplace("allow_ifaces", std::move(allow_arr));

    JsonArray deny_arr;
    deny_arr.reserve(policy.denied_native_ids.size());
    for (const auto& d : policy.denied_native_ids) {
        deny_arr.emplace_back(d);
    }
    obj.emplace("deny_ifaces", std::move(deny_arr));

    JsonArray extra_arr;
    extra_arr.reserve(policy.extra_bindings.size());
    for (const auto& eb : policy.extra_bindings) {
        JsonObject item;
        item.emplace("fwmark", static_cast<uint64_t>(eb.fwmark));
        item.emplace("ifname", eb.native_id);
        extra_arr.emplace_back(std::move(item));
    }
    obj.emplace("extra_bindings", std::move(extra_arr));

    obj.emplace("strict_unmarked", policy.strict_unmarked);
    obj.emplace("block_dns_leaks", policy.block_dns_leaks);
    if (policy.uid.has_value()) {
        obj.emplace("uid", static_cast<uint64_t>(*policy.uid));
    } else {
        obj.emplace("uid", nullptr);
    }
    return obj;
}

common::Result<platform::AntileakPolicy> decode_antileak_policy(
    const JsonValue& params) {
    if (!params.is_object()) {
        return common::Result<platform::AntileakPolicy>::err(
            EINVAL, "params must be an object");
    }
    platform::AntileakPolicy policy{};

    if (const JsonValue* allow = params.find("allow_ifaces");
        allow != nullptr && !allow->is_null()) {
        const auto* arr = allow->as_array();
        if (arr == nullptr) {
            return common::Result<platform::AntileakPolicy>::err(
                EINVAL, "allow_ifaces must be an array");
        }
        if (arr->size() > kMaxAntileakIfaces) {
            return common::Result<platform::AntileakPolicy>::err(
                EINVAL, "allow_ifaces exceeds maximum of 64 items");
        }
        policy.allowed_wans.reserve(arr->size());
        for (const auto& item : *arr) {
            const auto* s = item.as_string();
            if (s == nullptr || has_nul(*s)) {
                return common::Result<platform::AntileakPolicy>::err(
                    EINVAL, "allow_ifaces entries must be valid strings");
            }
            platform::AllowedWanBinding wb{};
            wb.native_id = *s;
            wb.display_name = *s;
            policy.allowed_wans.push_back(std::move(wb));
        }
    }

    if (const JsonValue* deny = params.find("deny_ifaces");
        deny != nullptr && !deny->is_null()) {
        const auto* arr = deny->as_array();
        if (arr == nullptr) {
            return common::Result<platform::AntileakPolicy>::err(
                EINVAL, "deny_ifaces must be an array");
        }
        if (arr->size() > kMaxAntileakIfaces) {
            return common::Result<platform::AntileakPolicy>::err(
                EINVAL, "deny_ifaces exceeds maximum of 64 items");
        }
        policy.denied_native_ids.reserve(arr->size());
        for (const auto& item : *arr) {
            const auto* s = item.as_string();
            if (s == nullptr || has_nul(*s)) {
                return common::Result<platform::AntileakPolicy>::err(
                    EINVAL, "deny_ifaces entries must be valid strings");
            }
            policy.denied_native_ids.push_back(*s);
        }
    }

    if (const JsonValue* extra = params.find("extra_bindings");
        extra != nullptr && !extra->is_null()) {
        const auto* arr = extra->as_array();
        if (arr == nullptr) {
            return common::Result<platform::AntileakPolicy>::err(
                EINVAL, "extra_bindings must be an array");
        }
        if (arr->size() > kMaxAntileakIfaces) {
            return common::Result<platform::AntileakPolicy>::err(
                EINVAL, "extra_bindings exceeds maximum of 64 items");
        }
        policy.extra_bindings.reserve(arr->size());
        for (const auto& item : *arr) {
            if (!item.is_object()) {
                return common::Result<platform::AntileakPolicy>::err(
                    EINVAL, "extra_bindings entries must be objects");
            }
            auto fwmark = get_u32_field(item, "fwmark", true);
            if (!fwmark) {
                return common::Result<platform::AntileakPolicy>::err(
                    fwmark.error());
            }
            auto ifname = get_string_field(item, "ifname", true);
            if (!ifname) {
                return common::Result<platform::AntileakPolicy>::err(
                    ifname.error());
            }
            platform::AllowedWanBinding eb{};
            eb.fwmark = fwmark.value();
            eb.native_id = std::move(ifname.value());
            eb.display_name = eb.native_id;
            policy.extra_bindings.push_back(std::move(eb));
        }
    }

    auto strict = get_bool_field(params, "strict_unmarked", false, false);
    if (!strict) {
        return common::Result<platform::AntileakPolicy>::err(strict.error());
    }
    policy.strict_unmarked = strict.value();

    auto dns = get_bool_field(params, "block_dns_leaks", false, true);
    if (!dns) {
        return common::Result<platform::AntileakPolicy>::err(dns.error());
    }
    policy.block_dns_leaks = dns.value();

    auto uid = get_opt_u32_field(params, "uid");
    if (!uid) {
        return common::Result<platform::AntileakPolicy>::err(uid.error());
    }
    policy.uid = uid.value();

    const auto valid = validate_antileak_policy(policy);
    if (!valid) {
        return common::Result<platform::AntileakPolicy>::err(valid.error());
    }
    return common::Result<platform::AntileakPolicy>::ok(std::move(policy));
}

JsonObject encode_mptcp_fwmark_rule(const MptcpFwmarkRuleSpec& spec) {
    JsonObject obj;
    obj.emplace("fwmark", static_cast<uint64_t>(spec.fwmark));
    obj.emplace("table_id", static_cast<uint64_t>(spec.table_id));
    obj.emplace("priority", static_cast<uint64_t>(spec.priority));
    obj.emplace("ipv4", spec.ipv4);
    obj.emplace("ipv6", spec.ipv6);
    return obj;
}

common::Result<MptcpFwmarkRuleSpec> decode_mptcp_fwmark_rule(
    const JsonValue& params) {
    if (!params.is_object()) {
        return common::Result<MptcpFwmarkRuleSpec>::err(
            EINVAL, "params must be an object");
    }
    MptcpFwmarkRuleSpec spec{};
    auto fwmark = get_u32_field(params, "fwmark", true);
    if (!fwmark) {
        return common::Result<MptcpFwmarkRuleSpec>::err(fwmark.error());
    }
    spec.fwmark = fwmark.value();

    auto table_id = get_u32_field(params, "table_id", true);
    if (!table_id) {
        return common::Result<MptcpFwmarkRuleSpec>::err(table_id.error());
    }
    spec.table_id = table_id.value();

    auto prio = get_u32_field(params, "priority", true);
    if (!prio) {
        return common::Result<MptcpFwmarkRuleSpec>::err(prio.error());
    }
    spec.priority = prio.value();

    auto v4 = get_bool_field(params, "ipv4", false, false);
    if (!v4) {
        return common::Result<MptcpFwmarkRuleSpec>::err(v4.error());
    }
    spec.ipv4 = v4.value();

    auto v6 = get_bool_field(params, "ipv6", false, false);
    if (!v6) {
        return common::Result<MptcpFwmarkRuleSpec>::err(v6.error());
    }
    spec.ipv6 = v6.value();

    const auto valid = validate_mptcp_fwmark_rule_spec(spec);
    if (!valid) {
        return common::Result<MptcpFwmarkRuleSpec>::err(valid.error());
    }
    return common::Result<MptcpFwmarkRuleSpec>::ok(spec);
}

JsonObject encode_mptcp_remove_fwmark_rule(
    const MptcpRemoveFwmarkRuleSpec& spec) {
    JsonObject obj;
    obj.emplace("fwmark", static_cast<uint64_t>(spec.fwmark));
    obj.emplace("priority", static_cast<uint64_t>(spec.priority));
    return obj;
}

common::Result<MptcpRemoveFwmarkRuleSpec> decode_mptcp_remove_fwmark_rule(
    const JsonValue& params) {
    if (!params.is_object()) {
        return common::Result<MptcpRemoveFwmarkRuleSpec>::err(
            EINVAL, "params must be an object");
    }
    MptcpRemoveFwmarkRuleSpec spec{};
    auto fwmark = get_u32_field(params, "fwmark", true);
    if (!fwmark) {
        return common::Result<MptcpRemoveFwmarkRuleSpec>::err(fwmark.error());
    }
    spec.fwmark = fwmark.value();

    auto prio = get_u32_field(params, "priority", true);
    if (!prio) {
        return common::Result<MptcpRemoveFwmarkRuleSpec>::err(prio.error());
    }
    spec.priority = prio.value();

    const auto valid = validate_mptcp_remove_fwmark_rule_spec(spec);
    if (!valid) {
        return common::Result<MptcpRemoveFwmarkRuleSpec>::err(valid.error());
    }
    return common::Result<MptcpRemoveFwmarkRuleSpec>::ok(spec);
}

JsonObject encode_mptcp_endpoints(const MptcpEndpointSyncSpec& spec) {
    JsonObject obj;
    obj.emplace("max_subflows", static_cast<uint64_t>(spec.max_subflows));
    JsonArray eps;
    eps.reserve(spec.endpoints.size());
    for (const auto& ep : spec.endpoints) {
        JsonObject item;
        item.emplace("ifname", ep.ifname);
        item.emplace("ip", ep.ip);
        item.emplace("is_ipv6", ep.is_ipv6);
        item.emplace("id", static_cast<uint64_t>(ep.id));
        item.emplace("table_id", static_cast<uint64_t>(ep.table_id));
        eps.emplace_back(std::move(item));
    }
    obj.emplace("endpoints", std::move(eps));
    return obj;
}

common::Result<MptcpEndpointSyncSpec> decode_mptcp_endpoints(
    const JsonValue& params) {
    if (!params.is_object()) {
        return common::Result<MptcpEndpointSyncSpec>::err(
            EINVAL, "params must be an object");
    }
    MptcpEndpointSyncSpec spec{};

    auto max_sf = get_u32_field(params, "max_subflows", true);
    if (!max_sf) {
        return common::Result<MptcpEndpointSyncSpec>::err(max_sf.error());
    }
    if (max_sf.value() > kMaxMptcpSubflows) {
        return common::Result<MptcpEndpointSyncSpec>::err(
            ERANGE, "max_subflows must be in [0, 32]");
    }
    spec.max_subflows = static_cast<uint8_t>(max_sf.value());

    const JsonValue* eps_val = params.find("endpoints");
    if (eps_val == nullptr || !eps_val->is_array()) {
        return common::Result<MptcpEndpointSyncSpec>::err(
            EINVAL, "endpoints must be an array");
    }
    const auto* arr = eps_val->as_array();
    if (arr->size() > kMaxMptcpEndpoints) {
        return common::Result<MptcpEndpointSyncSpec>::err(
            EINVAL, "endpoints exceeds maximum of 32 items");
    }
    spec.endpoints.reserve(arr->size());
    for (const auto& item : *arr) {
        if (!item.is_object()) {
            return common::Result<MptcpEndpointSyncSpec>::err(
                EINVAL, "endpoint entry must be an object");
        }
        MptcpEndpointItem ep{};
        auto ifname = get_string_field(item, "ifname", true);
        if (!ifname) {
            return common::Result<MptcpEndpointSyncSpec>::err(ifname.error());
        }
        ep.ifname = std::move(ifname.value());

        auto ip = get_string_field(item, "ip", true);
        if (!ip) {
            return common::Result<MptcpEndpointSyncSpec>::err(ip.error());
        }
        ep.ip = std::move(ip.value());

        auto is_v6 = get_bool_field(item, "is_ipv6", false, false);
        if (!is_v6) {
            return common::Result<MptcpEndpointSyncSpec>::err(is_v6.error());
        }
        ep.is_ipv6 = is_v6.value();

        auto id = get_u32_field(item, "id", false, 0);
        if (!id) {
            return common::Result<MptcpEndpointSyncSpec>::err(id.error());
        }
        if (id.value() > 255u) {
            return common::Result<MptcpEndpointSyncSpec>::err(
                ERANGE, "endpoint id must be in [0, 255]");
        }
        ep.id = static_cast<uint8_t>(id.value());

        auto tid = get_u32_field(item, "table_id", false, 0);
        if (!tid) {
            return common::Result<MptcpEndpointSyncSpec>::err(tid.error());
        }
        ep.table_id = tid.value();

        spec.endpoints.push_back(std::move(ep));
    }

    const auto valid = validate_mptcp_endpoint_sync_spec(spec);
    if (!valid) {
        return common::Result<MptcpEndpointSyncSpec>::err(valid.error());
    }
    return common::Result<MptcpEndpointSyncSpec>::ok(std::move(spec));
}

}  // namespace

common::Result<JsonValue> parse_json(std::string_view input,
                                     std::size_t max_depth) {
    if (input.size() > kMaxMessageBytes) {
        return common::Result<JsonValue>::err(
            EMSGSIZE, "JSON message exceeds 65536 byte limit");
    }
    if (has_nul(input)) {
        return common::Result<JsonValue>::err(
            EINVAL, "JSON message contains NUL byte");
    }
    JsonParser parser(input, max_depth);
    return parser.parse();
}

std::string dump_json(const JsonValue& value) {
    std::string out;
    dump_value(value, out);
    return out;
}

std::string_view to_string(Operation op) noexcept {
    switch (op) {
        case Operation::Ping:
            return "ping";
        case Operation::ApplyWanRoute:
            return "apply_wan_route";
        case Operation::RemoveWanRoute:
            return "remove_wan_route";
        case Operation::SyncAntileak:
            return "sync_antileak";
        case Operation::Teardown:
            return "teardown";
        case Operation::Status:
            return "status";
        case Operation::MptcpSyncFwmarkRule:
            return "mptcp_sync_fwmark_rule";
        case Operation::MptcpRemoveFwmarkRule:
            return "mptcp_remove_fwmark_rule";
        case Operation::MptcpSyncEndpoints:
            return "mptcp_sync_endpoints";
        case Operation::MptcpFlushEndpoints:
            return "mptcp_flush_endpoints";
    }
    return "unknown";
}

common::Result<Operation> parse_operation(std::string_view name) {
    if (has_nul(name)) {
        return common::Result<Operation>::err(EINVAL, "operation contains NUL");
    }
    if (name == "ping") return common::Result<Operation>::ok(Operation::Ping);
    if (name == "apply_wan_route") {
        return common::Result<Operation>::ok(Operation::ApplyWanRoute);
    }
    if (name == "remove_wan_route") {
        return common::Result<Operation>::ok(Operation::RemoveWanRoute);
    }
    if (name == "sync_antileak") {
        return common::Result<Operation>::ok(Operation::SyncAntileak);
    }
    if (name == "teardown") {
        return common::Result<Operation>::ok(Operation::Teardown);
    }
    if (name == "status") {
        return common::Result<Operation>::ok(Operation::Status);
    }
    if (name == "mptcp_sync_fwmark_rule") {
        return common::Result<Operation>::ok(Operation::MptcpSyncFwmarkRule);
    }
    if (name == "mptcp_remove_fwmark_rule") {
        return common::Result<Operation>::ok(Operation::MptcpRemoveFwmarkRule);
    }
    if (name == "mptcp_sync_endpoints") {
        return common::Result<Operation>::ok(Operation::MptcpSyncEndpoints);
    }
    if (name == "mptcp_flush_endpoints") {
        return common::Result<Operation>::ok(Operation::MptcpFlushEndpoints);
    }
    return common::Result<Operation>::err(
        ENOSYS, "unsupported operation: '" + std::string(name) + "'");
}

// -----------------------------------------------------------------------------
// Strict Validation Helpers
// -----------------------------------------------------------------------------

common::Result<void> validate_wan_route_spec(
    const platform::WanRouteSpec& spec) {
    if (const auto r = validate_non_lo_ifname(spec.native_id, "ifname"); !r) {
        return r;
    }
    if (has_nul(spec.display_name)) {
        return common::Result<void>::err(EINVAL,
                                         "display_name contains NUL byte");
    }
    if (!spec.ipv4_cidr.has_value() && !spec.ipv6_cidr.has_value()) {
        return common::Result<void>::err(
            EINVAL, "at least one of ipv4_cidr or ipv6_cidr is required");
    }
    if (spec.ipv4_cidr.has_value()) {
        if (has_nul(spec.ipv4_cidr->address)) {
            return common::Result<void>::err(
                EINVAL, "ipv4_cidr address contains NUL byte");
        }
        const std::string cidr_text =
            spec.ipv4_cidr->address + "/" +
            std::to_string(spec.ipv4_cidr->prefix_len);
        const auto parsed = route::parse_cidr(cidr_text, AF_INET);
        if (!parsed) {
            return common::Result<void>::err(parsed.error());
        }
        if (parsed.value().prefix_len == 0u ||
            parsed.value().prefix_len > 32u) {
            return common::Result<void>::err(
                EINVAL, "ipv4_cidr prefix_len must be in [1, 32]");
        }
    }
    if (spec.gateway_v4.has_value()) {
        if (!spec.ipv4_cidr.has_value()) {
            return common::Result<void>::err(
                EINVAL, "gateway_v4 requires ipv4_cidr");
        }
        if (has_nul(*spec.gateway_v4)) {
            return common::Result<void>::err(
                EINVAL, "gateway_v4 contains NUL byte");
        }
        const auto parsed = route::parse_ip(*spec.gateway_v4, AF_INET);
        if (!parsed) {
            return common::Result<void>::err(parsed.error());
        }
    }
    if (spec.ipv6_cidr.has_value()) {
        if (has_nul(spec.ipv6_cidr->address)) {
            return common::Result<void>::err(
                EINVAL, "ipv6_cidr address contains NUL byte");
        }
        const std::string cidr_text =
            spec.ipv6_cidr->address + "/" +
            std::to_string(spec.ipv6_cidr->prefix_len);
        const auto parsed = route::parse_cidr(cidr_text, AF_INET6);
        if (!parsed) {
            return common::Result<void>::err(parsed.error());
        }
        if (parsed.value().prefix_len == 0u ||
            parsed.value().prefix_len > 128u) {
            return common::Result<void>::err(
                EINVAL, "ipv6_cidr prefix_len must be in [1, 128]");
        }
    }
    if (spec.gateway_v6.has_value()) {
        if (!spec.ipv6_cidr.has_value()) {
            return common::Result<void>::err(
                EINVAL, "gateway_v6 requires ipv6_cidr");
        }
        if (has_nul(*spec.gateway_v6)) {
            return common::Result<void>::err(
                EINVAL, "gateway_v6 contains NUL byte");
        }
        const auto parsed = route::parse_ip(*spec.gateway_v6, AF_INET6);
        if (!parsed) {
            return common::Result<void>::err(parsed.error());
        }
    }
    if (spec.table_id.has_value() &&
        common::is_reserved_table_id(*spec.table_id)) {
        return common::Result<void>::err(
            EINVAL, "table_id must not be reserved (0, 252-255)");
    }
    if (spec.fwmark.has_value() && *spec.fwmark == 0u) {
        return common::Result<void>::err(EINVAL, "fwmark must be non-zero");
    }
    if (spec.priority.has_value() &&
        (*spec.priority == 0u ||
         *spec.priority >= common::kMainRulePriority)) {
        return common::Result<void>::err(
            ERANGE, "priority must be in [1, 32765]");
    }
    if (spec.preserve_fwmarks.size() > kMaxPreserveFwmarks) {
        return common::Result<void>::err(
            EINVAL, "preserve_fwmarks exceeds maximum of 32 items");
    }
    for (const uint32_t m : spec.preserve_fwmarks) {
        if (m == 0u) {
            return common::Result<void>::err(
                EINVAL, "preserve_fwmarks must contain only non-zero marks");
        }
    }
    return common::Result<void>::ok();
}

common::Result<void> validate_remove_wan_route_request(
    const RemoveWanRouteRequest& req) {
    if (!req.ifname.empty()) {
        return validate_non_lo_ifname(req.ifname, "ifname");
    }
    if (req.ifindex == 0u) {
        return common::Result<void>::err(
            EINVAL, "either ifname or positive ifindex is required");
    }
    return common::Result<void>::ok();
}

common::Result<void> validate_antileak_policy(
    const platform::AntileakPolicy& policy) {
    if (policy.allowed_wans.size() > kMaxAntileakIfaces) {
        return common::Result<void>::err(
            EINVAL, "allow_ifaces exceeds maximum of 64 items");
    }
    for (const auto& w : policy.allowed_wans) {
        if (const auto r = validate_non_lo_ifname(w.native_id, "allow_ifaces");
            !r) {
            return r;
        }
    }
    if (policy.denied_native_ids.size() > kMaxAntileakIfaces) {
        return common::Result<void>::err(
            EINVAL, "deny_ifaces exceeds maximum of 64 items");
    }
    for (const auto& d : policy.denied_native_ids) {
        if (const auto r = validate_non_lo_ifname(d, "deny_ifaces"); !r) {
            return r;
        }
    }
    if (policy.extra_bindings.size() > kMaxAntileakIfaces) {
        return common::Result<void>::err(
            EINVAL, "extra_bindings exceeds maximum of 64 items");
    }
    for (const auto& eb : policy.extra_bindings) {
        if (eb.fwmark == 0u) {
            return common::Result<void>::err(
                EINVAL, "extra_binding fwmark must be non-zero");
        }
        if (const auto r =
                validate_non_lo_ifname(eb.native_id, "extra_bindings.ifname");
            !r) {
            return r;
        }
    }
    return common::Result<void>::ok();
}

common::Result<void> validate_mptcp_fwmark_rule_spec(
    const MptcpFwmarkRuleSpec& spec) {
    if (spec.fwmark == 0u) {
        return common::Result<void>::err(EINVAL, "fwmark must be non-zero");
    }
    if (common::is_reserved_table_id(spec.table_id)) {
        return common::Result<void>::err(
            EINVAL, "table_id must not be reserved (0, 252-255)");
    }
    if (spec.priority == 0u || spec.priority >= common::kMainRulePriority) {
        return common::Result<void>::err(
            ERANGE, "priority must be in [1, 32765]");
    }
    if (!spec.ipv4 && !spec.ipv6) {
        return common::Result<void>::err(
            EINVAL, "at least one of ipv4 or ipv6 must be true");
    }
    return common::Result<void>::ok();
}

common::Result<void> validate_mptcp_remove_fwmark_rule_spec(
    const MptcpRemoveFwmarkRuleSpec& spec) {
    if (spec.fwmark == 0u) {
        return common::Result<void>::err(EINVAL, "fwmark must be non-zero");
    }
    if (spec.priority == 0u || spec.priority >= common::kMainRulePriority) {
        return common::Result<void>::err(
            ERANGE, "priority must be in [1, 32765]");
    }
    return common::Result<void>::ok();
}

common::Result<void> validate_mptcp_endpoint_sync_spec(
    const MptcpEndpointSyncSpec& spec) {
    if (spec.max_subflows > kMaxMptcpSubflows) {
        return common::Result<void>::err(
            ERANGE, "max_subflows must be in [0, 32]");
    }
    if (spec.endpoints.size() > kMaxMptcpEndpoints) {
        return common::Result<void>::err(
            EINVAL, "endpoints exceeds maximum of 32 items");
    }
    for (const auto& ep : spec.endpoints) {
        if (const auto r = validate_non_lo_ifname(ep.ifname, "endpoint.ifname");
            !r) {
            return r;
        }
        if (has_nul(ep.ip)) {
            return common::Result<void>::err(
                EINVAL, "endpoint.ip contains NUL byte");
        }
        const auto parsed =
            route::parse_ip(ep.ip, ep.is_ipv6 ? AF_INET6 : AF_INET);
        if (!parsed) {
            return common::Result<void>::err(parsed.error());
        }
        if (ep.table_id != 0u && common::is_reserved_table_id(ep.table_id)) {
            return common::Result<void>::err(
                EINVAL, "endpoint.table_id must not be reserved");
        }
    }
    return common::Result<void>::ok();
}

common::Result<void> validate_request(const RequestMessage& req) {
    switch (req.op) {
        case Operation::Ping:
        case Operation::Teardown:
        case Operation::Status:
        case Operation::MptcpFlushEndpoints:
            return common::Result<void>::ok();
        case Operation::ApplyWanRoute: {
            const auto* p = std::get_if<platform::WanRouteSpec>(&req.params);
            if (p == nullptr) {
                return common::Result<void>::err(
                    EINVAL, "apply_wan_route requires WanRouteSpec params");
            }
            return validate_wan_route_spec(*p);
        }
        case Operation::RemoveWanRoute: {
            const auto* p = std::get_if<RemoveWanRouteRequest>(&req.params);
            if (p == nullptr) {
                return common::Result<void>::err(
                    EINVAL,
                    "remove_wan_route requires RemoveWanRouteRequest params");
            }
            return validate_remove_wan_route_request(*p);
        }
        case Operation::SyncAntileak: {
            const auto* p = std::get_if<platform::AntileakPolicy>(&req.params);
            if (p == nullptr) {
                return common::Result<void>::err(
                    EINVAL, "sync_antileak requires AntileakPolicy params");
            }
            return validate_antileak_policy(*p);
        }
        case Operation::MptcpSyncFwmarkRule: {
            const auto* p = std::get_if<MptcpFwmarkRuleSpec>(&req.params);
            if (p == nullptr) {
                return common::Result<void>::err(
                    EINVAL,
                    "mptcp_sync_fwmark_rule requires MptcpFwmarkRuleSpec params");
            }
            return validate_mptcp_fwmark_rule_spec(*p);
        }
        case Operation::MptcpRemoveFwmarkRule: {
            const auto* p =
                std::get_if<MptcpRemoveFwmarkRuleSpec>(&req.params);
            if (p == nullptr) {
                return common::Result<void>::err(
                    EINVAL,
                    "mptcp_remove_fwmark_rule requires MptcpRemoveFwmarkRuleSpec params");
            }
            return validate_mptcp_remove_fwmark_rule_spec(*p);
        }
        case Operation::MptcpSyncEndpoints: {
            const auto* p = std::get_if<MptcpEndpointSyncSpec>(&req.params);
            if (p == nullptr) {
                return common::Result<void>::err(
                    EINVAL,
                    "mptcp_sync_endpoints requires MptcpEndpointSyncSpec params");
            }
            return validate_mptcp_endpoint_sync_spec(*p);
        }
    }
    return common::Result<void>::err(EINVAL, "invalid operation");
}

// -----------------------------------------------------------------------------
// NDJSON Line Serialization & Parsing
// -----------------------------------------------------------------------------

common::Result<std::string> serialize_request_line(const RequestMessage& req) {
    const auto valid = validate_request(req);
    if (!valid) {
        return common::Result<std::string>::err(valid.error());
    }

    JsonObject root;
    root.emplace("id", req.id);
    root.emplace("op", std::string(to_string(req.op)));

    switch (req.op) {
        case Operation::Ping:
        case Operation::Teardown:
        case Operation::Status:
        case Operation::MptcpFlushEndpoints:
            root.emplace("params", JsonObject{});
            break;
        case Operation::ApplyWanRoute:
            root.emplace("params",
                         encode_wan_route_spec(
                             std::get<platform::WanRouteSpec>(req.params)));
            break;
        case Operation::RemoveWanRoute:
            root.emplace("params",
                         encode_remove_wan_route(
                             std::get<RemoveWanRouteRequest>(req.params)));
            break;
        case Operation::SyncAntileak:
            root.emplace("params",
                         encode_antileak_policy(
                             std::get<platform::AntileakPolicy>(req.params)));
            break;
        case Operation::MptcpSyncFwmarkRule:
            root.emplace("params",
                         encode_mptcp_fwmark_rule(
                             std::get<MptcpFwmarkRuleSpec>(req.params)));
            break;
        case Operation::MptcpRemoveFwmarkRule:
            root.emplace("params",
                         encode_mptcp_remove_fwmark_rule(
                             std::get<MptcpRemoveFwmarkRuleSpec>(req.params)));
            break;
        case Operation::MptcpSyncEndpoints:
            root.emplace("params",
                         encode_mptcp_endpoints(
                             std::get<MptcpEndpointSyncSpec>(req.params)));
            break;
    }

    std::string line = dump_json(JsonValue(std::move(root)));
    line.push_back('\n');
    if (line.size() > kMaxMessageBytes) {
        return common::Result<std::string>::err(
            EMSGSIZE, "serialized request exceeds 65536 byte limit");
    }
    return common::Result<std::string>::ok(std::move(line));
}

common::Result<RequestMessage> parse_request_line(std::string_view line) {
    if (!line.empty() && line.back() == '\n') {
        line.remove_suffix(1u);
    }
    if (!line.empty() && line.back() == '\r') {
        line.remove_suffix(1u);
    }
    if (line.size() + 1u > kMaxMessageBytes) {
        return common::Result<RequestMessage>::err(
            EMSGSIZE, "request line exceeds 65536 byte limit");
    }
    auto parsed = parse_json(line, kMaxJsonDepth);
    if (!parsed) {
        return common::Result<RequestMessage>::err(parsed.error());
    }
    if (!parsed.value().is_object()) {
        return common::Result<RequestMessage>::err(
            EINVAL, "request must be a JSON object");
    }
    const auto& root = parsed.value();

    const JsonValue* id_val = root.find("id");
    if (id_val == nullptr || !id_val->as_uint64().has_value()) {
        return common::Result<RequestMessage>::err(
            EINVAL, "request requires non-negative integer 'id'");
    }
    auto op_str = get_string_field(root, "op", true);
    if (!op_str) {
        return common::Result<RequestMessage>::err(op_str.error());
    }
    auto op = parse_operation(op_str.value());
    if (!op) {
        return common::Result<RequestMessage>::err(op.error());
    }

    const JsonValue* params_val = root.find("params");
    JsonValue empty_obj = JsonValue::object();
    if (params_val == nullptr) {
        params_val = &empty_obj;
    } else if (!params_val->is_object()) {
        return common::Result<RequestMessage>::err(
            EINVAL, "request 'params' must be a JSON object");
    }

    RequestMessage req{};
    req.id = *id_val->as_uint64();
    req.op = op.value();

    switch (req.op) {
        case Operation::Ping:
        case Operation::Teardown:
        case Operation::Status:
        case Operation::MptcpFlushEndpoints:
            req.params = std::monostate{};
            break;
        case Operation::ApplyWanRoute: {
            auto p = decode_wan_route_spec(*params_val);
            if (!p) {
                return common::Result<RequestMessage>::err(p.error());
            }
            req.params = std::move(p.value());
            break;
        }
        case Operation::RemoveWanRoute: {
            auto p = decode_remove_wan_route(*params_val);
            if (!p) {
                return common::Result<RequestMessage>::err(p.error());
            }
            req.params = std::move(p.value());
            break;
        }
        case Operation::SyncAntileak: {
            auto p = decode_antileak_policy(*params_val);
            if (!p) {
                return common::Result<RequestMessage>::err(p.error());
            }
            req.params = std::move(p.value());
            break;
        }
        case Operation::MptcpSyncFwmarkRule: {
            auto p = decode_mptcp_fwmark_rule(*params_val);
            if (!p) {
                return common::Result<RequestMessage>::err(p.error());
            }
            req.params = p.value();
            break;
        }
        case Operation::MptcpRemoveFwmarkRule: {
            auto p = decode_mptcp_remove_fwmark_rule(*params_val);
            if (!p) {
                return common::Result<RequestMessage>::err(p.error());
            }
            req.params = p.value();
            break;
        }
        case Operation::MptcpSyncEndpoints: {
            auto p = decode_mptcp_endpoints(*params_val);
            if (!p) {
                return common::Result<RequestMessage>::err(p.error());
            }
            req.params = std::move(p.value());
            break;
        }
    }

    return common::Result<RequestMessage>::ok(std::move(req));
}

common::Result<std::string> serialize_response_line(
    const ResponseMessage& resp) {
    JsonObject root;
    root.emplace("id", resp.id);
    root.emplace("ok", resp.ok);
    if (resp.ok) {
        root.emplace("result",
                     resp.result.is_null() ? JsonValue::object() : resp.result);
    } else {
        JsonObject err_obj;
        err_obj.emplace("errno",
                        static_cast<int64_t>(
                            resp.error.err_no != 0 ? resp.error.err_no : EIO));
        err_obj.emplace("message", resp.error.message);
        root.emplace("error", std::move(err_obj));
    }

    std::string line = dump_json(JsonValue(std::move(root)));
    line.push_back('\n');
    if (line.size() > kMaxMessageBytes) {
        return common::Result<std::string>::err(
            EMSGSIZE, "serialized response exceeds 65536 byte limit");
    }
    return common::Result<std::string>::ok(std::move(line));
}

common::Result<ResponseMessage> parse_response_line(std::string_view line) {
    if (!line.empty() && line.back() == '\n') {
        line.remove_suffix(1u);
    }
    if (!line.empty() && line.back() == '\r') {
        line.remove_suffix(1u);
    }
    if (line.size() + 1u > kMaxMessageBytes) {
        return common::Result<ResponseMessage>::err(
            EMSGSIZE, "response line exceeds 65536 byte limit");
    }
    auto parsed = parse_json(line, kMaxJsonDepth);
    if (!parsed) {
        return common::Result<ResponseMessage>::err(parsed.error());
    }
    if (!parsed.value().is_object()) {
        return common::Result<ResponseMessage>::err(
            EINVAL, "response must be a JSON object");
    }
    const auto& root = parsed.value();

    const JsonValue* id_val = root.find("id");
    if (id_val == nullptr || !id_val->as_uint64().has_value()) {
        return common::Result<ResponseMessage>::err(
            EINVAL, "response requires non-negative integer 'id'");
    }
    auto ok_val = get_bool_field(root, "ok", true);
    if (!ok_val) {
        return common::Result<ResponseMessage>::err(ok_val.error());
    }

    ResponseMessage resp{};
    resp.id = *id_val->as_uint64();
    resp.ok = ok_val.value();
    if (resp.ok) {
        if (const JsonValue* res = root.find("result"); res != nullptr) {
            resp.result = *res;
        } else {
            resp.result = JsonValue::object();
        }
    } else {
        const JsonValue* err_val = root.find("error");
        if (err_val == nullptr || !err_val->is_object()) {
            return common::Result<ResponseMessage>::err(
                EINVAL, "error response missing 'error' object");
        }
        const JsonValue* eno = err_val->find("errno");
        if (eno == nullptr || !eno->as_int64().has_value()) {
            return common::Result<ResponseMessage>::err(
                EINVAL, "error object missing integer 'errno'");
        }
        const int64_t eno_val = *eno->as_int64();
        if (eno_val < std::numeric_limits<int>::min() ||
            eno_val > std::numeric_limits<int>::max()) {
            return common::Result<ResponseMessage>::err(
                ERANGE, "error 'errno' exceeds int range");
        }
        auto msg = get_string_field(*err_val, "message", false);
        if (!msg) {
            return common::Result<ResponseMessage>::err(msg.error());
        }
        resp.error.err_no = static_cast<int>(eno_val);
        resp.error.message = std::move(msg.value());
    }

    return common::Result<ResponseMessage>::ok(std::move(resp));
}

// -----------------------------------------------------------------------------
// Typed Payload Marshaling
// -----------------------------------------------------------------------------

JsonValue to_json(const PingResult& res) {
    JsonObject obj;
    obj.emplace("protocol_version", static_cast<uint64_t>(res.protocol_version));
    obj.emplace("pid", static_cast<uint64_t>(res.pid));
    obj.emplace("euid", static_cast<uint64_t>(res.euid));
    obj.emplace("has_cap_net_admin", res.has_cap_net_admin);
    return JsonValue(std::move(obj));
}

common::Result<PingResult> parse_ping_result(const JsonValue& v) {
    if (!v.is_object()) {
        return common::Result<PingResult>::err(
            EINVAL, "ping result must be an object");
    }
    PingResult out{};
    auto pv = get_u32_field(v, "protocol_version", true);
    if (!pv) return common::Result<PingResult>::err(pv.error());
    out.protocol_version = pv.value();

    auto pid = get_u32_field(v, "pid", true);
    if (!pid) return common::Result<PingResult>::err(pid.error());
    out.pid = pid.value();

    auto euid = get_u32_field(v, "euid", true);
    if (!euid) return common::Result<PingResult>::err(euid.error());
    out.euid = euid.value();

    auto cap = get_bool_field(v, "has_cap_net_admin", true);
    if (!cap) return common::Result<PingResult>::err(cap.error());
    out.has_cap_net_admin = cap.value();

    return common::Result<PingResult>::ok(out);
}

JsonValue to_json(const ApplyWanRouteResult& res) {
    JsonObject obj;
    obj.emplace("route_status", wan_route_status_to_json(res.route_status));
    JsonArray warns;
    warns.reserve(res.warnings.size());
    for (const auto& w : res.warnings) {
        warns.emplace_back(w);
    }
    obj.emplace("warnings", std::move(warns));
    return JsonValue(std::move(obj));
}

common::Result<ApplyWanRouteResult> parse_apply_wan_route_result(
    const JsonValue& v) {
    if (!v.is_object()) {
        return common::Result<ApplyWanRouteResult>::err(
            EINVAL, "apply_wan_route result must be an object");
    }
    const JsonValue* st_val = v.find("route_status");
    if (st_val == nullptr) {
        return common::Result<ApplyWanRouteResult>::err(
            EINVAL, "apply_wan_route result missing 'route_status'");
    }
    auto st = parse_wan_route_status(*st_val);
    if (!st) {
        return common::Result<ApplyWanRouteResult>::err(st.error());
    }
    ApplyWanRouteResult out{};
    out.route_status = std::move(st.value());

    if (const JsonValue* ws = v.find("warnings"); ws != nullptr && !ws->is_null()) {
        const auto* arr = ws->as_array();
        if (arr == nullptr) {
            return common::Result<ApplyWanRouteResult>::err(
                EINVAL, "warnings must be an array");
        }
        for (const auto& item : *arr) {
            const auto* s = item.as_string();
            if (s == nullptr || has_nul(*s)) {
                return common::Result<ApplyWanRouteResult>::err(
                    EINVAL, "warning entry must be a string");
            }
            out.warnings.push_back(*s);
        }
    }
    return common::Result<ApplyWanRouteResult>::ok(std::move(out));
}

JsonValue to_json(const route::AntileakPolicy& policy) {
    JsonObject obj;
    JsonArray allowed;
    allowed.reserve(policy.allowed_bindings.size());
    for (const auto& b : policy.allowed_bindings) {
        JsonObject item;
        item.emplace("fwmark", static_cast<uint64_t>(b.fwmark));
        item.emplace("ifname", b.ifname);
        allowed.emplace_back(std::move(item));
    }
    obj.emplace("allowed_bindings", std::move(allowed));

    JsonArray denied;
    denied.reserve(policy.denied_ifaces.size());
    for (const auto& d : policy.denied_ifaces) {
        denied.emplace_back(d);
    }
    obj.emplace("denied_ifaces", std::move(denied));

    if (policy.uid.has_value()) {
        obj.emplace("uid", static_cast<uint64_t>(*policy.uid));
    } else {
        obj.emplace("uid", nullptr);
    }
    obj.emplace("strict_unmarked", policy.strict_unmarked);
    obj.emplace("block_dns_leaks", policy.block_dns_leaks);
    return JsonValue(std::move(obj));
}

common::Result<route::AntileakPolicy> parse_route_antileak_policy(
    const JsonValue& v) {
    if (!v.is_object()) {
        return common::Result<route::AntileakPolicy>::err(
            EINVAL, "antileak policy must be an object");
    }
    route::AntileakPolicy out{};
    if (const JsonValue* allowed = v.find("allowed_bindings");
        allowed != nullptr && !allowed->is_null()) {
        const auto* arr = allowed->as_array();
        if (arr == nullptr) {
            return common::Result<route::AntileakPolicy>::err(
                EINVAL, "allowed_bindings must be an array");
        }
        for (const auto& item : *arr) {
            if (!item.is_object()) {
                return common::Result<route::AntileakPolicy>::err(
                    EINVAL, "allowed_bindings entry must be an object");
            }
            auto fwmark = get_u32_field(item, "fwmark", true);
            if (!fwmark) {
                return common::Result<route::AntileakPolicy>::err(
                    fwmark.error());
            }
            auto ifname = get_string_field(item, "ifname", true);
            if (!ifname) {
                return common::Result<route::AntileakPolicy>::err(
                    ifname.error());
            }
            out.allowed_bindings.push_back(
                route::AllowedBinding{fwmark.value(), std::move(ifname.value())});
        }
    }
    if (const JsonValue* denied = v.find("denied_ifaces");
        denied != nullptr && !denied->is_null()) {
        const auto* arr = denied->as_array();
        if (arr == nullptr) {
            return common::Result<route::AntileakPolicy>::err(
                EINVAL, "denied_ifaces must be an array");
        }
        for (const auto& item : *arr) {
            const auto* s = item.as_string();
            if (s == nullptr || has_nul(*s)) {
                return common::Result<route::AntileakPolicy>::err(
                    EINVAL, "denied_ifaces entry must be a string");
            }
            out.denied_ifaces.push_back(*s);
        }
    }
    auto uid = get_opt_u32_field(v, "uid");
    if (!uid) {
        return common::Result<route::AntileakPolicy>::err(uid.error());
    }
    out.uid = uid.value();

    auto strict = get_bool_field(v, "strict_unmarked", false, false);
    if (!strict) {
        return common::Result<route::AntileakPolicy>::err(strict.error());
    }
    out.strict_unmarked = strict.value();

    auto dns = get_bool_field(v, "block_dns_leaks", false, false);
    if (!dns) {
        return common::Result<route::AntileakPolicy>::err(dns.error());
    }
    out.block_dns_leaks = dns.value();
    return common::Result<route::AntileakPolicy>::ok(std::move(out));
}

JsonValue to_json(const route::RouteSystemStatus& status) {
    JsonObject obj;
    obj.emplace("route_protocol", static_cast<uint64_t>(status.route_protocol));
    if (status.all_rp_filter.has_value()) {
        obj.emplace("all_rp_filter",
                    static_cast<int64_t>(*status.all_rp_filter));
    } else {
        obj.emplace("all_rp_filter", nullptr);
    }
    obj.emplace("rp_filter_conflict", status.rp_filter_conflict);

    JsonArray warns;
    warns.reserve(status.warnings.size());
    for (const auto& w : status.warnings) {
        warns.emplace_back(w);
    }
    obj.emplace("warnings", std::move(warns));

    JsonArray ifaces;
    ifaces.reserve(status.interfaces.size());
    for (const auto& iface : status.interfaces) {
        JsonObject item;
        item.emplace("ifname", iface.ifname);
        item.emplace("ifindex", static_cast<int64_t>(iface.ifindex));
        item.emplace("link_up", iface.link_up);
        item.emplace("table_id", static_cast<uint64_t>(iface.table_id));
        item.emplace("fwmark", static_cast<uint64_t>(iface.fwmark));
        if (iface.rp_filter.has_value()) {
            item.emplace("rp_filter", static_cast<int64_t>(*iface.rp_filter));
        } else {
            item.emplace("rp_filter", nullptr);
        }
        item.emplace("ipv4_rules", static_cast<uint64_t>(iface.ipv4_rules));
        item.emplace("ipv6_rules", static_cast<uint64_t>(iface.ipv6_rules));
        item.emplace("ipv4_routes", static_cast<uint64_t>(iface.ipv4_routes));
        item.emplace("ipv6_routes", static_cast<uint64_t>(iface.ipv6_routes));
        ifaces.emplace_back(std::move(item));
    }
    obj.emplace("interfaces", std::move(ifaces));
    obj.emplace("antileak_active", status.antileak_active);
    obj.emplace("antileak_policy", to_json(status.antileak_policy));
    return JsonValue(std::move(obj));
}

common::Result<route::RouteSystemStatus> parse_route_system_status(
    const JsonValue& v) {
    if (!v.is_object()) {
        return common::Result<route::RouteSystemStatus>::err(
            EINVAL, "status result must be an object");
    }
    route::RouteSystemStatus out{};

    auto proto = get_u32_field(v, "route_protocol", false,
                               common::kJumpUpRouteProto);
    if (!proto) {
        return common::Result<route::RouteSystemStatus>::err(proto.error());
    }
    if (proto.value() > 255u) {
        return common::Result<route::RouteSystemStatus>::err(
            ERANGE, "route_protocol exceeds uint8_t");
    }
    out.route_protocol = static_cast<uint8_t>(proto.value());

    if (const JsonValue* rpf = v.find("all_rp_filter");
        rpf != nullptr && !rpf->is_null()) {
        const auto iv = rpf->as_int64();
        if (!iv.has_value() ||
            *iv < std::numeric_limits<int>::min() ||
            *iv > std::numeric_limits<int>::max()) {
            return common::Result<route::RouteSystemStatus>::err(
                EINVAL, "invalid all_rp_filter integer");
        }
        out.all_rp_filter = static_cast<int>(*iv);
    }

    auto conflict = get_bool_field(v, "rp_filter_conflict", false, false);
    if (!conflict) {
        return common::Result<route::RouteSystemStatus>::err(conflict.error());
    }
    out.rp_filter_conflict = conflict.value();

    if (const JsonValue* ws = v.find("warnings"); ws != nullptr && !ws->is_null()) {
        const auto* arr = ws->as_array();
        if (arr == nullptr) {
            return common::Result<route::RouteSystemStatus>::err(
                EINVAL, "warnings must be an array");
        }
        for (const auto& item : *arr) {
            const auto* s = item.as_string();
            if (s == nullptr || has_nul(*s)) {
                return common::Result<route::RouteSystemStatus>::err(
                    EINVAL, "warning entry must be a string");
            }
            out.warnings.push_back(*s);
        }
    }

    if (const JsonValue* ifs = v.find("interfaces");
        ifs != nullptr && !ifs->is_null()) {
        const auto* arr = ifs->as_array();
        if (arr == nullptr) {
            return common::Result<route::RouteSystemStatus>::err(
                EINVAL, "interfaces must be an array");
        }
        for (const auto& item : *arr) {
            if (!item.is_object()) {
                return common::Result<route::RouteSystemStatus>::err(
                    EINVAL, "interface entry must be an object");
            }
            route::InterfaceRouteStatus ifs_entry{};
            auto ifname = get_string_field(item, "ifname", true);
            if (!ifname) {
                return common::Result<route::RouteSystemStatus>::err(
                    ifname.error());
            }
            ifs_entry.ifname = std::move(ifname.value());

            const JsonValue* idx_val = item.find("ifindex");
            if (idx_val == nullptr || !idx_val->as_int64().has_value()) {
                return common::Result<route::RouteSystemStatus>::err(
                    EINVAL, "interface missing integer ifindex");
            }
            const int64_t idx64 = *idx_val->as_int64();
            if (idx64 < 0 || idx64 > std::numeric_limits<int>::max()) {
                return common::Result<route::RouteSystemStatus>::err(
                    ERANGE, "interface ifindex out of range");
            }
            ifs_entry.ifindex = static_cast<int>(idx64);

            auto lu = get_bool_field(item, "link_up", false, false);
            if (!lu) {
                return common::Result<route::RouteSystemStatus>::err(lu.error());
            }
            ifs_entry.link_up = lu.value();

            auto tid = get_u32_field(item, "table_id", false, 0);
            if (!tid) {
                return common::Result<route::RouteSystemStatus>::err(
                    tid.error());
            }
            ifs_entry.table_id = tid.value();

            auto fw = get_u32_field(item, "fwmark", false, 0);
            if (!fw) {
                return common::Result<route::RouteSystemStatus>::err(
                    fw.error());
            }
            ifs_entry.fwmark = fw.value();

            if (const JsonValue* irpf = item.find("rp_filter");
                irpf != nullptr && !irpf->is_null()) {
                const auto iv = irpf->as_int64();
                if (!iv.has_value() ||
                    *iv < std::numeric_limits<int>::min() ||
                    *iv > std::numeric_limits<int>::max()) {
                    return common::Result<route::RouteSystemStatus>::err(
                        EINVAL, "invalid interface rp_filter");
                }
                ifs_entry.rp_filter = static_cast<int>(*iv);
            }

            auto r4 = get_u32_field(item, "ipv4_rules", false, 0);
            if (!r4) return common::Result<route::RouteSystemStatus>::err(r4.error());
            ifs_entry.ipv4_rules = r4.value();

            auto r6 = get_u32_field(item, "ipv6_rules", false, 0);
            if (!r6) return common::Result<route::RouteSystemStatus>::err(r6.error());
            ifs_entry.ipv6_rules = r6.value();

            auto rt4 = get_u32_field(item, "ipv4_routes", false, 0);
            if (!rt4) return common::Result<route::RouteSystemStatus>::err(rt4.error());
            ifs_entry.ipv4_routes = rt4.value();

            auto rt6 = get_u32_field(item, "ipv6_routes", false, 0);
            if (!rt6) return common::Result<route::RouteSystemStatus>::err(rt6.error());
            ifs_entry.ipv6_routes = rt6.value();

            out.interfaces.push_back(std::move(ifs_entry));
        }
    }

    auto al_act = get_bool_field(v, "antileak_active", false, false);
    if (!al_act) {
        return common::Result<route::RouteSystemStatus>::err(al_act.error());
    }
    out.antileak_active = al_act.value();

    if (const JsonValue* ap = v.find("antileak_policy");
        ap != nullptr && !ap->is_null()) {
        auto parsed_ap = parse_route_antileak_policy(*ap);
        if (!parsed_ap) {
            return common::Result<route::RouteSystemStatus>::err(
                parsed_ap.error());
        }
        out.antileak_policy = std::move(parsed_ap.value());
    }

    return common::Result<route::RouteSystemStatus>::ok(std::move(out));
}

}  // namespace jumpup::nethelper
