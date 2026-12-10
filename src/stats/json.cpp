#include "jumpup/stats/json.hpp"

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <limits>
#include <locale>
#include <sstream>
#include <utility>

namespace jumpup::stats {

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
                auto str_res = parse_string();
                if (!str_res) {
                    return common::Result<JsonValue>::err(str_res.error());
                }
                return common::Result<JsonValue>::ok(
                    JsonValue(std::move(str_res.value())));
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
                EINVAL, "expected '\"' starting JSON string");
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
            if (uch != '\\') {
                out.push_back(static_cast<char>(uch));
                ++pos_;
                continue;
            }
            ++pos_;
            if (pos_ >= input_.size()) {
                return common::Result<std::string>::err(
                    EINVAL, "unterminated escape sequence in JSON string");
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
                            input_[pos_] != '\\' || input_[pos_ + 1u] != 'u') {
                            return common::Result<std::string>::err(
                                EINVAL, "unpaired high UTF-16 surrogate in JSON");
                        }
                        pos_ += 2u;
                        uint32_t low = 0;
                        if (!parse_hex4(low) || low < 0xDC00u ||
                            low > 0xDFFFu) {
                            return common::Result<std::string>::err(
                                EINVAL, "invalid low UTF-16 surrogate in JSON");
                        }
                        cp = 0x10000u + (((cp - 0xD800u) << 10) |
                                         (low - 0xDC00u));
                    } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
                        return common::Result<std::string>::err(
                            EINVAL, "unexpected low UTF-16 surrogate in JSON");
                    }
                    append_utf8(cp, out);
                    break;
                }
                default:
                    return common::Result<std::string>::err(
                        EINVAL, "invalid escape character in JSON string");
            }
        }
        return common::Result<std::string>::err(
            EINVAL, "unterminated JSON string");
    }

    common::Result<JsonValue> parse_number() {
        const std::size_t start = pos_;
        bool is_negative = false;
        if (input_[pos_] == '-') {
            is_negative = true;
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
                    EINVAL, "leading zeros are disallowed in JSON numbers");
            }
        } else if (is_digit(input_[pos_])) {
            while (pos_ < input_.size() && is_digit(input_[pos_])) {
                ++pos_;
            }
        } else {
            return common::Result<JsonValue>::err(
                EINVAL, "invalid JSON number mantissa");
        }

        bool is_float = false;
        if (pos_ < input_.size() && input_[pos_] == '.') {
            is_float = true;
            ++pos_;
            if (pos_ >= input_.size() || !is_digit(input_[pos_])) {
                return common::Result<JsonValue>::err(
                    EINVAL, "expected digit after '.' in JSON number");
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
                    EINVAL, "expected digit in JSON number exponent");
            }
            while (pos_ < input_.size() && is_digit(input_[pos_])) {
                ++pos_;
            }
        }

        const std::string_view token = input_.substr(start, pos_ - start);
        if (!is_float) {
            if (is_negative) {
                int64_t val = 0;
                const auto [ptr, ec] = std::from_chars(
                    token.data(), token.data() + token.size(), val, 10);
                if (ec == std::errc{} && ptr == token.data() + token.size()) {
                    return common::Result<JsonValue>::ok(JsonValue(val));
                }
            } else {
                uint64_t val = 0;
                const auto [ptr, ec] = std::from_chars(
                    token.data(), token.data() + token.size(), val, 10);
                if (ec == std::errc{} && ptr == token.data() + token.size()) {
                    return common::Result<JsonValue>::ok(JsonValue(val));
                }
            }
        }

        double dval = 0.0;
        if (!parse_double_c_locale(token, dval)) {
            return common::Result<JsonValue>::err(
                EINVAL, "JSON numeric value out of finite double range");
        }
        return common::Result<JsonValue>::ok(JsonValue(dval));
    }

    common::Result<JsonValue> parse_array(std::size_t depth) {
        const std::size_t next_depth = depth + 1u;
        if (next_depth > max_depth_) {
            return common::Result<JsonValue>::err(
                EINVAL, "JSON nesting exceeds max_depth");
        }
        ++pos_;  // '['
        skip_ws();
        JsonArray arr;
        if (pos_ < input_.size() && input_[pos_] == ']') {
            ++pos_;
            return common::Result<JsonValue>::ok(JsonValue(std::move(arr)));
        }

        while (true) {
            skip_ws();
            auto elem = parse_value(next_depth);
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
                return common::Result<JsonValue>::ok(
                    JsonValue(std::move(arr)));
            }
            if (input_[pos_] != ',') {
                return common::Result<JsonValue>::err(
                    EINVAL, "expected ',' or ']' in JSON array");
            }
            ++pos_;
        }
    }

    common::Result<JsonValue> parse_object(std::size_t depth) {
        const std::size_t next_depth = depth + 1u;
        if (next_depth > max_depth_) {
            return common::Result<JsonValue>::err(
                EINVAL, "JSON nesting exceeds max_depth");
        }
        ++pos_;  // '{'
        skip_ws();
        JsonObject obj;
        if (pos_ < input_.size() && input_[pos_] == '}') {
            ++pos_;
            return common::Result<JsonValue>::ok(JsonValue(std::move(obj)));
        }

        while (true) {
            skip_ws();
            if (pos_ >= input_.size() || input_[pos_] != '"') {
                return common::Result<JsonValue>::err(
                    EINVAL, "expected string key in JSON object");
            }
            auto key_res = parse_string();
            if (!key_res) {
                return common::Result<JsonValue>::err(key_res.error());
            }
            skip_ws();
            if (pos_ >= input_.size() || input_[pos_] != ':') {
                return common::Result<JsonValue>::err(
                    EINVAL, "expected ':' after JSON object key");
            }
            ++pos_;
            skip_ws();
            auto val_res = parse_value(next_depth);
            if (!val_res) {
                return val_res;
            }
            obj.insert_or_assign(std::move(key_res.value()),
                                 std::move(val_res.value()));
            skip_ws();
            if (pos_ >= input_.size()) {
                return common::Result<JsonValue>::err(
                    EINVAL, "unterminated JSON object");
            }
            if (input_[pos_] == '}') {
                ++pos_;
                return common::Result<JsonValue>::ok(
                    JsonValue(std::move(obj)));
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

void append_escaped_string(std::string_view s, std::string& out) {
    static constexpr char kHex[] = "0123456789abcdef";
    out.push_back('"');
    for (const char raw_ch : s) {
        const unsigned char ch = static_cast<unsigned char>(raw_ch);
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
                    out.append("\\u00");
                    out.push_back(kHex[(ch >> 4) & 0x0Fu]);
                    out.push_back(kHex[ch & 0x0Fu]);
                } else {
                    out.push_back(static_cast<char>(ch));
                }
                break;
        }
    }
    out.push_back('"');
}

void append_double(double d, std::string& out) {
    if (!std::isfinite(d) || d == 0.0) {
        out.append("0.0");
        return;
    }
#if defined(__cpp_lib_to_chars) && __cpp_lib_to_chars >= 201611L
    char buf[64]{};
    const auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), d);
    if (ec == std::errc{}) {
        const std::string_view sv(buf, static_cast<std::size_t>(ptr - buf));
        out.append(sv);
        if (sv.find('.') == std::string_view::npos &&
            sv.find('e') == std::string_view::npos &&
            sv.find('E') == std::string_view::npos) {
            out.append(".0");
        }
        return;
    }
#endif
    std::ostringstream oss;
    oss.imbue(std::locale::classic());
    oss.precision(15);
    oss << d;
    const std::string s = oss.str();
    out.append(s);
    if (s.find('.') == std::string::npos &&
        s.find('e') == std::string::npos &&
        s.find('E') == std::string::npos) {
        out.append(".0");
    }
}

void dump_into(const JsonValue& v, std::string& out) {
    switch (v.kind()) {
        case JsonValue::Kind::Null:
            out.append("null");
            return;
        case JsonValue::Kind::Bool:
            out.append(v.as_bool().value_or(false) ? "true" : "false");
            return;
        case JsonValue::Kind::Int64: {
            char buf[80]{};
            const int64_t iv = *v.as_int64();
            const auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), iv);
            if (ec == std::errc{}) {
                out.append(buf, static_cast<std::size_t>(ptr - buf));
            } else {
                out.push_back('0');
            }
            return;
        }
        case JsonValue::Kind::UInt64: {
            char buf[80]{};
            const uint64_t uv = *v.as_uint64();
            const auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), uv);
            if (ec == std::errc{}) {
                out.append(buf, static_cast<std::size_t>(ptr - buf));
            } else {
                out.push_back('0');
            }
            return;
        }
        case JsonValue::Kind::Double:
            append_double(*v.as_double(), out);
            return;
        case JsonValue::Kind::String:
            append_escaped_string(*v.as_string(), out);
            return;
        case JsonValue::Kind::Array: {
            out.push_back('[');
            const auto& arr = *v.as_array();
            for (std::size_t i = 0; i < arr.size(); ++i) {
                if (i > 0u) {
                    out.push_back(',');
                }
                dump_into(arr[i], out);
            }
            out.push_back(']');
            return;
        }
        case JsonValue::Kind::Object: {
            out.push_back('{');
            const auto& obj = *v.as_object();
            bool first = true;
            for (const auto& [k, val] : obj) {
                if (!first) {
                    out.push_back(',');
                }
                first = false;
                append_escaped_string(k, out);
                out.push_back(':');
                dump_into(val, out);
            }
            out.push_back('}');
            return;
        }
    }
}

JsonArray to_string_array(const std::vector<std::string>& items) {
    JsonArray arr;
    arr.reserve(items.size());
    for (const auto& item : items) {
        arr.emplace_back(item);
    }
    return arr;
}

JsonValue to_json_capabilities(const platform::PlatformCapabilities& caps) {
    JsonObject obj;
    obj.emplace("os", caps.os_name.empty()
                          ? std::string(platform::to_string(caps.os))
                          : caps.os_name);
    obj.emplace("pbr_supported", caps.pbr_supported);
    obj.emplace("antileak_supported", caps.antileak_supported);
    obj.emplace("fwmark_supported", caps.fwmark_supported);
    obj.emplace("per_connect_hook_supported", caps.per_connect_hook_supported);
    obj.emplace("socket_bind_supported", caps.socket_bind_supported);
    obj.emplace("mptcp_supported", caps.mptcp_supported);
    obj.emplace("requires_elevation_for_routes",
                caps.requires_elevation_for_routes);
    obj.emplace("requires_elevation_for_antileak",
                caps.requires_elevation_for_antileak);
    obj.emplace("has_elevation", caps.has_elevation);
    return JsonValue(std::move(obj));
}

JsonValue to_json_socket(const diag::SocketDiagEntry& s) {
    JsonObject obj;
    obj.emplace("proto", s.proto);
    obj.emplace("state", s.state);
    obj.emplace("local_addr", s.local_addr);
    obj.emplace("remote_addr", s.remote_addr);
    obj.emplace("fwmark", s.fwmark);
    obj.emplace("uid", s.uid);
    obj.emplace("inode", s.inode);
    obj.emplace("process", s.process);
    return JsonValue(std::move(obj));
}

JsonValue to_json_rule(const diag::RouteRuleDiagEntry& r) {
    JsonObject obj;
    obj.emplace("priority", r.priority);
    obj.emplace("selector", r.selector);
    obj.emplace("fwmark", r.fwmark.has_value() ? JsonValue(*r.fwmark)
                                             : JsonValue(nullptr));
    obj.emplace("table", r.table);
    obj.emplace("proto", r.proto.has_value() ? JsonValue(*r.proto)
                                           : JsonValue(nullptr));
    obj.emplace("raw_line", r.raw_line);
    return JsonValue(std::move(obj));
}

JsonValue to_json_route(const diag::RouteTableDiagEntry& r) {
    JsonObject obj;
    obj.emplace("destination", r.destination);
    obj.emplace("gateway", r.gateway.has_value() ? JsonValue(*r.gateway)
                                               : JsonValue(nullptr));
    obj.emplace("dev", r.dev);
    obj.emplace("table", r.table);
    obj.emplace("proto", r.proto.has_value() ? JsonValue(*r.proto)
                                           : JsonValue(nullptr));
    obj.emplace("metric", r.metric.has_value() ? JsonValue(*r.metric)
                                             : JsonValue(nullptr));
    obj.emplace("raw_line", r.raw_line);
    return JsonValue(std::move(obj));
}

JsonValue to_json_route_status(const platform::WanRouteStatus& rs) {
    JsonObject obj;
    obj.emplace("native_id", rs.native_id);
    obj.emplace("ifindex", rs.ifindex);
    obj.emplace("active", rs.active);
    obj.emplace("link_up", rs.link_up);
    obj.emplace("fwmark", rs.fwmark);
    obj.emplace("table_id", rs.table_id);
    obj.emplace("rp_filter", rs.rp_filter.has_value()
                                 ? JsonValue(*rs.rp_filter)
                                 : JsonValue(nullptr));
    obj.emplace("ipv4_rules", static_cast<uint64_t>(rs.ipv4_rules));
    obj.emplace("ipv6_rules", static_cast<uint64_t>(rs.ipv6_rules));
    obj.emplace("ipv4_routes", static_cast<uint64_t>(rs.ipv4_routes));
    obj.emplace("ipv6_routes", static_cast<uint64_t>(rs.ipv6_routes));
    obj.emplace("warnings", to_string_array(rs.warnings));
    return JsonValue(std::move(obj));
}

JsonValue to_json_firewall(const diag::FirewallDiagSummary& fw) {
    JsonObject obj;
    obj.emplace("available", fw.available);
    obj.emplace("active", fw.active);
    obj.emplace("enforced", fw.enforced);
    obj.emplace("backend_name", fw.backend_name);
    obj.emplace("detail", fw.detail);
    return JsonValue(std::move(obj));
}

JsonValue to_json_peer_strike(const verifier::PeerStrikeRecord& p) {
    JsonObject obj;
    obj.emplace("remote_ip", p.remote_ip);
    obj.emplace("strike_count", p.strike_count);
    obj.emplace("ban_count", p.ban_count);
    obj.emplace("quarantined", p.quarantined);
    return JsonValue(std::move(obj));
}

JsonValue to_json_wan_block_latency(const piece_sched::WanBlockLatencyStats& w) {
    JsonObject obj;
    obj.emplace("ifname", w.ifname);
    obj.emplace("ewma_block_latency_ms", w.ewma_block_latency_ms);
    obj.emplace("completed_blocks", w.completed_blocks);
    obj.emplace("timed_out_blocks", w.timed_out_blocks);
    obj.emplace("pending_blocks", w.pending_blocks);
    obj.emplace("healthy", w.healthy);
    return JsonValue(std::move(obj));
}

JsonValue to_json_wan_recovery(const recovery_mgr::WanRecoverySnapshot& w) {
    JsonObject obj;
    obj.emplace("ifname", w.ifname);
    obj.emplace("native_id", w.native_id);
    obj.emplace("health_state", std::string(common::to_string(w.health_state)));
    obj.emplace("present", w.present);
    obj.emplace("config_enabled", w.config_enabled);
    obj.emplace("metered_cap_reached", w.metered_cap_reached);
    obj.emplace("has_had_outage", w.has_had_outage);
    obj.emplace("in_warmup", w.in_warmup);
    obj.emplace("current_warmup_factor", w.current_warmup_factor);
    obj.emplace("known_ips", to_string_array(w.known_ips));
    return JsonValue(std::move(obj));
}

JsonValue to_json_scheduler_wan(const peer_sched::WanSchedulerSnapshot& w) {
    JsonObject obj;
    obj.emplace("ifname", w.ifname);
    obj.emplace("native_id", w.native_id);
    obj.emplace("ifindex", w.ifindex);
    obj.emplace("fwmark", w.fwmark);
    obj.emplace("state", std::string(common::to_string(w.state)));
    obj.emplace("enabled", w.enabled);
    obj.emplace("is_eligible_wan", w.is_eligible_wan);
    obj.emplace("is_metered", w.is_metered);
    obj.emplace("metered_cap_reached", w.metered_cap_reached);
    obj.emplace("outbound_only", w.outbound_only);
    obj.emplace("raw_score", w.raw_score);
    obj.emplace("score", w.score);
    obj.emplace("ewma_dl_capacity_mbps", w.ewma_dl_capacity_mbps);
    obj.emplace("ewma_rtt_ms", w.ewma_rtt_ms);
    obj.emplace("ewma_loss", w.ewma_loss);
    obj.emplace("stability_score", w.stability_score);
    obj.emplace("ul_utilization", w.ul_utilization);
    obj.emplace("cost_weight", w.cost_weight);
    obj.emplace("max_peers", w.max_peers);
    obj.emplace("target_peers", w.target_peers);
    obj.emplace("connecting_peers", w.connecting_peers);
    obj.emplace("established_peers", w.established_peers);
    obj.emplace("active_peers", w.active_peers);
    return JsonValue(std::move(obj));
}

}  // namespace

common::Result<JsonValue> parse_json(std::string_view input,
                                     std::size_t max_depth) {
    JsonParser parser(input, max_depth);
    return parser.parse();
}

std::string dump_json(const JsonValue& v) {
    std::string out;
    out.reserve(256);
    dump_into(v, out);
    return out;
}

int64_t to_unix_ms(std::chrono::system_clock::time_point tp) noexcept {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               tp.time_since_epoch())
        .count();
}

std::string format_iso8601_utc(std::chrono::system_clock::time_point tp) {
    const int64_t total_ms = to_unix_ms(tp);
    int64_t sec = total_ms / 1000;
    int64_t ms = total_ms % 1000;
    if (ms < 0) {
        ms += 1000;
        --sec;
    }
    const std::time_t tt = static_cast<std::time_t>(sec);
    std::tm tm_utc{};
#if defined(_WIN32)
    if (::gmtime_s(&tm_utc, &tt) != 0) {
        return "1970-01-01T00:00:00.000Z";
    }
#else
    if (::gmtime_r(&tt, &tm_utc) == nullptr) {
        return "1970-01-01T00:00:00.000Z";
    }
#endif
    char buf[80]{};
    std::snprintf(buf, sizeof(buf),
                  "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ",
                  tm_utc.tm_year + 1900,
                  tm_utc.tm_mon + 1,
                  tm_utc.tm_mday,
                  tm_utc.tm_hour,
                  tm_utc.tm_min,
                  tm_utc.tm_sec,
                  static_cast<int>(ms));
    return std::string(buf);
}

JsonValue to_json(const MptcpStatusSnapshot& s) {
    JsonObject obj;
    obj.emplace("supported", s.supported);
    obj.emplace("enabled", s.enabled);
    obj.emplace("tunnel_active", s.tunnel_active);
    obj.emplace("vps_host", s.vps_host);
    obj.emplace("vps_port", s.vps_port);
    obj.emplace("path_manager", s.path_manager);
    obj.emplace("fwmark", s.fwmark);
    return JsonValue(std::move(obj));
}

JsonValue to_json(const GlobalStatusSnapshot& s, uint64_t sequence) {
    JsonObject obj;
    obj.emplace("sequence", sequence);
    obj.emplace("platform", s.platform);
    obj.emplace("capabilities", to_json_capabilities(s.capabilities));
    obj.emplace("active_torrents", s.active_torrents);
    obj.emplace("total_torrents", s.total_torrents);
    obj.emplace("active_peers", s.active_peers);
    obj.emplace("dl_rate", s.dl_rate);
    obj.emplace("ul_rate", s.ul_rate);
    obj.emplace("verified_bytes", s.verified_bytes);
    obj.emplace("total_rx_bytes", s.total_rx_bytes);
    obj.emplace("total_tx_bytes", s.total_tx_bytes);
    obj.emplace("all_wans_down_paused", s.all_wans_down_paused);
    obj.emplace("mptcp", to_json(s.mptcp));
    return JsonValue(std::move(obj));
}

JsonValue to_json(const InterfaceTelemetrySnapshot& s) {
    JsonObject obj;
    obj.emplace("ifname", s.ifname);
    obj.emplace("name", s.ifname);
    obj.emplace("native_id", s.native_id);
    obj.emplace("ifindex", s.ifindex);
    obj.emplace("type", std::string(platform::to_string(s.type)));
    obj.emplace("mac_addr", s.mac_addr);
    obj.emplace("gateway_v4", s.gateway_v4);
    obj.emplace("gateway_v6", s.gateway_v6);
    obj.emplace("ipv4_addrs", to_string_array(s.ipv4_addrs));
    obj.emplace("ipv6_addrs", to_string_array(s.ipv6_addrs));
    obj.emplace("admin_up", s.admin_up);
    obj.emplace("carrier_up", s.carrier_up);
    obj.emplace("mtu", s.mtu);
    obj.emplace("is_eligible_wan", s.is_eligible_wan);
    obj.emplace("enabled", s.enabled);
    obj.emplace("state", std::string(common::to_string(s.state)));
    obj.emplace("ewma_rtt_ms", s.ewma_rtt_ms);
    obj.emplace("ewma_jitter_ms", s.ewma_jitter_ms);
    obj.emplace("ewma_loss", s.ewma_loss);
    obj.emplace("stability_score", s.stability_score);
    obj.emplace("rx_bps", s.rx_bps);
    obj.emplace("tx_bps", s.tx_bps);
    obj.emplace("total_rx_bytes", s.total_rx_bytes);
    obj.emplace("total_tx_bytes", s.total_tx_bytes);
    obj.emplace("torrent_rx_bytes", s.torrent_rx_bytes);
    obj.emplace("torrent_tx_bytes", s.torrent_tx_bytes);
    obj.emplace("torrent_rx_bps", s.torrent_rx_bps);
    obj.emplace("torrent_tx_bps", s.torrent_tx_bps);
    obj.emplace("background_rx_bps", s.background_rx_bps);
    obj.emplace("background_tx_bps", s.background_tx_bps);
    obj.emplace("ewma_dl_capacity_mbps", s.ewma_dl_capacity_mbps);
    obj.emplace("ewma_ul_capacity_mbps", s.ewma_ul_capacity_mbps);
    obj.emplace("dl_utilization", s.dl_utilization);
    obj.emplace("ul_utilization", s.ul_utilization);
    obj.emplace("metered", s.metered);
    obj.emplace("is_metered", s.metered);
    obj.emplace("metered_cap_mb", s.metered_cap_mb);
    obj.emplace("metered_limit_bytes", s.metered_limit_bytes);
    obj.emplace("metered_bytes_used", s.metered_bytes_used);
    obj.emplace("metered_cap_reached", s.metered_cap_reached);
    obj.emplace("cost_weight", s.cost_weight);
    obj.emplace("max_peers", s.max_peers);
    obj.emplace("target_peers", s.target_peers);
    obj.emplace("outbound_only", s.outbound_only);
    obj.emplace("active_peers", s.active_peers);
    obj.emplace("connecting_peers", s.connecting_peers);
    obj.emplace("established_peers", s.established_peers);
    obj.emplace("score", s.score);
    obj.emplace("ewma_block_latency_ms", s.ewma_block_latency_ms);
    obj.emplace("fwmark", s.fwmark);
    obj.emplace("table_id", s.table_id);
    return JsonValue(std::move(obj));
}

JsonValue to_json(const TorrentTelemetrySnapshot& s) {
    JsonObject obj;
    obj.emplace("id", s.id);
    obj.emplace("infohash", s.infohash);
    obj.emplace("name", s.name);
    obj.emplace("state", s.state);
    obj.emplace("save_dir", s.save_dir);
    obj.emplace("progress", s.progress);
    obj.emplace("total_bytes", s.total_bytes);
    obj.emplace("verified_bytes", s.verified_bytes);
    obj.emplace("dl_rate", s.dl_rate);
    obj.emplace("ul_rate", s.ul_rate);
    obj.emplace("active_peers", s.active_peers);
    JsonObject peers_obj;
    for (const auto& [wan, cnt] : s.peers_by_wan) {
        peers_obj.emplace(wan, cnt);
    }
    obj.emplace("peers_by_wan", std::move(peers_obj));
    obj.emplace("eta_sec", s.eta_sec);
    obj.emplace("paused", s.paused);
    obj.emplace("hash_fail_count", s.hash_fail_count);
    return JsonValue(std::move(obj));
}

JsonValue to_json(const TorrentTrackerSnapshot& t) {
    JsonObject obj;
    obj.emplace("url", t.url);
    obj.emplace("tier", t.tier);
    obj.emplace("status", t.status);
    obj.emplace("peers", t.peers);
    obj.emplace("next_announce_sec", t.next_announce_sec);
    obj.emplace("message", t.message);
    return JsonValue(std::move(obj));
}

JsonValue to_json(const TorrentPeerSnapshot& p) {
    JsonObject obj;
    obj.emplace("remote_endpoint", p.remote_endpoint);
    obj.emplace("local_endpoint", p.local_endpoint);
    obj.emplace("wan_ifname", p.wan_ifname);
    obj.emplace("client", p.client);
    obj.emplace("proto", p.proto);
    obj.emplace("flags", p.flags);
    obj.emplace("dl_rate", p.dl_rate);
    obj.emplace("ul_rate", p.ul_rate);
    obj.emplace("progress", p.progress);
    return JsonValue(std::move(obj));
}

JsonValue to_json(const TorrentFileSnapshot& f) {
    JsonObject obj;
    obj.emplace("index", f.index);
    obj.emplace("path", f.path);
    obj.emplace("size_bytes", f.size_bytes);
    obj.emplace("progress", f.progress);
    obj.emplace("priority", f.priority);
    return JsonValue(std::move(obj));
}

JsonValue to_json(const TorrentDetailsSnapshot& d) {
    JsonObject obj;
    obj.emplace("summary", to_json(d.summary));

    JsonArray trackers;
    trackers.reserve(d.trackers.size());
    for (const auto& t : d.trackers) {
        trackers.push_back(to_json(t));
    }
    obj.emplace("trackers", std::move(trackers));

    JsonArray peers;
    peers.reserve(d.peers.size());
    for (const auto& p : d.peers) {
        peers.push_back(to_json(p));
    }
    obj.emplace("peers", std::move(peers));

    JsonArray files;
    files.reserve(d.files.size());
    for (const auto& f : d.files) {
        files.push_back(to_json(f));
    }
    obj.emplace("files", std::move(files));

    return JsonValue(std::move(obj));
}

JsonValue to_json(const diag::AlertEntry& a) {
    JsonObject obj;
    obj.emplace("id", a.id);
    obj.emplace("timestamp_ms", to_unix_ms(a.timestamp));
    obj.emplace("timestamp", format_iso8601_utc(a.timestamp));
    obj.emplace("severity", std::string(diag::to_string(a.severity)));
    obj.emplace("component", a.component);
    obj.emplace("code", a.code);
    obj.emplace("message", a.message);
    obj.emplace("ifname", a.ifname);
    return JsonValue(std::move(obj));
}

JsonValue to_json(const SystemSnapshot& s) {
    JsonObject obj;
    obj.emplace("sequence", s.sequence);
    obj.emplace("timestamp_ms", to_unix_ms(s.timestamp));
    obj.emplace("timestamp", format_iso8601_utc(s.timestamp));
    obj.emplace("status", to_json(s.status, s.sequence));

    JsonArray ifaces;
    ifaces.reserve(s.interfaces.size());
    for (const auto& iface : s.interfaces) {
        ifaces.push_back(to_json(iface));
    }
    obj.emplace("interfaces", std::move(ifaces));

    JsonArray torrents;
    torrents.reserve(s.torrents.size());
    for (const auto& t : s.torrents) {
        torrents.push_back(to_json(t));
    }
    obj.emplace("torrents", std::move(torrents));

    JsonArray alerts;
    alerts.reserve(s.alerts.size());
    for (const auto& a : s.alerts) {
        alerts.push_back(to_json(a));
    }
    obj.emplace("alerts", std::move(alerts));

    obj.emplace("mptcp", to_json(s.mptcp));
    return JsonValue(std::move(obj));
}

JsonValue to_json(const DiagnosticsTelemetrySnapshot& s) {
    JsonObject obj;
    obj.emplace("timestamp_ms", to_unix_ms(s.system.timestamp));
    obj.emplace("timestamp", format_iso8601_utc(s.system.timestamp));
    obj.emplace("libtorrent_version", s.libtorrent_version);

    JsonArray sockets;
    sockets.reserve(s.system.sockets.size());
    for (const auto& sk : s.system.sockets) {
        sockets.push_back(to_json_socket(sk));
    }
    obj.emplace("sockets", std::move(sockets));

    JsonArray rules;
    rules.reserve(s.system.rules.size());
    for (const auto& r : s.system.rules) {
        rules.push_back(to_json_rule(r));
    }
    obj.emplace("rules", std::move(rules));

    JsonArray routes;
    routes.reserve(s.system.routes.size());
    for (const auto& rt : s.system.routes) {
        routes.push_back(to_json_route(rt));
    }
    obj.emplace("routes", std::move(routes));

    JsonArray route_statuses;
    route_statuses.reserve(s.system.route_statuses.size());
    for (const auto& rs : s.system.route_statuses) {
        route_statuses.push_back(to_json_route_status(rs));
    }
    obj.emplace("route_statuses", std::move(route_statuses));

    obj.emplace("firewall", to_json_firewall(s.system.firewall));

    JsonArray recent_alerts;
    recent_alerts.reserve(s.system.recent_alerts.size());
    for (const auto& a : s.system.recent_alerts) {
        recent_alerts.push_back(to_json(a));
    }
    obj.emplace("recent_alerts", std::move(recent_alerts));

    obj.emplace("warnings", to_string_array(s.system.warnings));
    obj.emplace("quarantined_ips", to_string_array(s.quarantined_ips));

    JsonArray strikes;
    strikes.reserve(s.peer_strikes.size());
    for (const auto& st : s.peer_strikes) {
        strikes.push_back(to_json_peer_strike(st));
    }
    obj.emplace("peer_strikes", std::move(strikes));

    JsonArray blk;
    blk.reserve(s.wan_block_latency.size());
    for (const auto& w : s.wan_block_latency) {
        blk.push_back(to_json_wan_block_latency(w));
    }
    obj.emplace("wan_block_latency", std::move(blk));

    JsonArray rec;
    rec.reserve(s.wan_recovery.size());
    for (const auto& w : s.wan_recovery) {
        rec.push_back(to_json_wan_recovery(w));
    }
    obj.emplace("wan_recovery", std::move(rec));

    JsonArray sched;
    sched.reserve(s.scheduler_wans.size());
    for (const auto& w : s.scheduler_wans) {
        sched.push_back(to_json_scheduler_wan(w));
    }
    obj.emplace("scheduler_wans", std::move(sched));

    return JsonValue(std::move(obj));
}

JsonValue to_json(const config::InterfacePolicyConfig& p) {
    JsonObject obj;
    obj.emplace("enabled", p.enabled);
    obj.emplace("is_metered", p.is_metered);
    obj.emplace("metered", p.is_metered);
    obj.emplace("metered_limit_bytes", p.metered_limit_bytes);
    obj.emplace("metered_cap_mb", p.metered_cap_mb());
    obj.emplace("cost_weight", p.cost_weight);
    obj.emplace("max_peers", p.max_peers);
    obj.emplace("target_peers", p.target_peers);
    obj.emplace("outbound_only", p.outbound_only);
    obj.emplace("fwmark", p.fwmark.has_value() ? JsonValue(*p.fwmark)
                                             : JsonValue(nullptr));
    obj.emplace("table_id", p.table_id.has_value() ? JsonValue(*p.table_id)
                                                 : JsonValue(nullptr));
    return JsonValue(std::move(obj));
}

JsonValue to_json(const config::GeneralConfig& g) {
    JsonObject general;
    general.emplace("save_dir", g.save_dir);
    general.emplace("log_level", g.log_level);
    general.emplace("log_dir", g.log_dir);
    general.emplace("listen_port", g.listen_port);
    general.emplace("enable_tcp", g.enable_tcp);
    general.emplace("enable_utp", g.enable_utp);
    general.emplace("enable_dht", g.enable_dht);
    general.emplace("dht_bootstrap_nodes",
                    to_string_array(g.dht_bootstrap_nodes));
    general.emplace("strict_unmarked", g.strict_unmarked);
    general.emplace("block_dns_leaks", g.block_dns_leaks);
    general.emplace("max_download_rate_bps", g.max_download_rate_bps);
    general.emplace("max_upload_rate_bps", g.max_upload_rate_bps);
    general.emplace("max_connections", g.max_connections);
    general.emplace("max_connections_per_torrent",
                    g.max_connections_per_torrent);
    general.emplace("enable_pex", g.enable_pex);
    general.emplace("enable_lsd", g.enable_lsd);
    general.emplace("enable_upnp", g.enable_upnp);
    general.emplace("enable_natpmp", g.enable_natpmp);
    general.emplace("onboarding_completed", g.onboarding_completed);
    general.emplace("enable_notifications", g.enable_notifications);
    general.emplace("disk_warn_free_bytes", g.disk_warn_free_bytes);
    general.emplace("pause_on_disk_full", g.pause_on_disk_full);
    return JsonValue(std::move(general));
}

JsonValue to_json(const config::JumpUpConfig& c) {
    JsonValue general = to_json(c.general);

    JsonObject ui;
    ui.emplace("bind", c.ui.bind);
    ui.emplace("port", c.ui.port);
    ui.emplace("auth_enabled", c.ui.auth_enabled);
    ui.emplace("auth_required", config::is_ui_auth_required(c.ui));
    ui.emplace("auth_username", c.ui.auth_username);
    ui.emplace("has_token", !c.ui.auth_token.empty());
    ui.emplace("has_password", !c.ui.auth_password_hash.empty());
    ui.emplace("enable_tray", c.ui.enable_tray);
    ui.emplace("allowed_origins", to_string_array(c.ui.allowed_origins));

    JsonObject health;
    health.emplace("probe_targets", to_string_array(c.health.probe_targets));
    health.emplace("probe_interval_ms", c.health.probe_interval_ms);
    health.emplace("probe_timeout_ms", c.health.probe_timeout_ms);
    health.emplace("degraded_rtt_ms", c.health.degraded_rtt_ms);
    health.emplace("degraded_loss", c.health.degraded_loss);
    health.emplace("down_failures", c.health.down_failures);
    health.emplace("recovery_successes", c.health.recovery_successes);

    JsonObject scheduler;
    scheduler.emplace("tick_interval_ms", c.scheduler.tick_interval_ms);
    scheduler.emplace("warmup_duration_sec", c.scheduler.warmup_duration_sec);
    scheduler.emplace("ewma_alpha", c.scheduler.ewma_alpha);
    scheduler.emplace("initial_capacity_mbps",
                      c.scheduler.initial_capacity_mbps);

    JsonObject interfaces;
    for (const auto& [name, policy] : c.interfaces) {
        interfaces.emplace(name, to_json(policy));
    }

    JsonObject mptcp;
    mptcp.emplace("enabled", c.mptcp.enabled);
    mptcp.emplace("vps_host", c.mptcp.vps_host);
    mptcp.emplace("vps_port", c.mptcp.vps_port);
    mptcp.emplace("path_manager", c.mptcp.path_manager);
    mptcp.emplace("fwmark", c.mptcp.fwmark);

    JsonObject root;
    root.emplace("general", std::move(general));
    root.emplace("ui", std::move(ui));
    root.emplace("health", std::move(health));
    root.emplace("scheduler", std::move(scheduler));
    root.emplace("interfaces", std::move(interfaces));
    root.emplace("mptcp", std::move(mptcp));
    return JsonValue(std::move(root));
}

}  // namespace jumpup::stats
