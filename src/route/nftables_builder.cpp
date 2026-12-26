#include "jumpup/route/nftables_builder.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <variant>
#include <vector>

namespace jumpup::route {

namespace {

constexpr std::size_t kMaxJsonDepth = 64;

struct JsonValue;
using JsonArray = std::vector<JsonValue>;
using JsonObject = std::map<std::string, JsonValue, std::less<>>;

struct JsonValue {
    using Storage = std::variant<std::nullptr_t,
                                 bool,
                                 uint64_t,
                                 int64_t,
                                 double,
                                 std::string,
                                 JsonArray,
                                 JsonObject>;
    Storage data{nullptr};

    [[nodiscard]] bool is_object() const noexcept {
        return std::holds_alternative<JsonObject>(data);
    }
    [[nodiscard]] bool is_array() const noexcept {
        return std::holds_alternative<JsonArray>(data);
    }
    [[nodiscard]] bool is_string() const noexcept {
        return std::holds_alternative<std::string>(data);
    }
    [[nodiscard]] bool is_number() const noexcept {
        return std::holds_alternative<uint64_t>(data) ||
               std::holds_alternative<int64_t>(data) ||
               std::holds_alternative<double>(data);
    }

    [[nodiscard]] const JsonObject* as_object() const noexcept {
        return std::get_if<JsonObject>(&data);
    }
    [[nodiscard]] const JsonArray* as_array() const noexcept {
        return std::get_if<JsonArray>(&data);
    }
    [[nodiscard]] const std::string* as_string() const noexcept {
        return std::get_if<std::string>(&data);
    }
    [[nodiscard]] std::optional<uint64_t> as_u64() const noexcept {
        if (const auto* u = std::get_if<uint64_t>(&data)) {
            return *u;
        }
        if (const auto* i = std::get_if<int64_t>(&data)) {
            if (*i >= 0) {
                return static_cast<uint64_t>(*i);
            }
            return std::nullopt;
        }
        if (const auto* d = std::get_if<double>(&data)) {
            // 2^64 is exact in IEEE-754 binary64; any double < kTwoPow64 and >= 0
            // converts to uint64_t without UB (float-cast-overflow).
            constexpr double kTwoPow64 = 18446744073709551616.0;
            if (std::isfinite(*d) && *d >= 0.0 && *d < kTwoPow64 &&
                std::trunc(*d) == *d) {
                return static_cast<uint64_t>(*d);
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] const JsonValue* get(std::string_view key) const noexcept {
        const auto* obj = as_object();
        if (obj == nullptr) {
            return nullptr;
        }
        const auto it = obj->find(key);
        return (it != obj->end()) ? &it->second : nullptr;
    }
};

class JsonParser {
public:
    explicit JsonParser(std::string_view input) : input_(input) {}

    common::Result<JsonValue> parse() {
        skip_ws();
        auto val = parse_value(0);
        if (!val) {
            return val;
        }
        skip_ws();
        if (pos_ != input_.size()) {
            return common::Result<JsonValue>::err(
                EINVAL, "unexpected trailing characters in nftables JSON");
        }
        return val;
    }

private:
    void skip_ws() noexcept {
        while (pos_ < input_.size() &&
               std::isspace(static_cast<unsigned char>(input_[pos_]))) {
            ++pos_;
        }
    }

    common::Result<JsonValue> parse_value(std::size_t depth) {
        skip_ws();
        if (pos_ >= input_.size()) {
            return common::Result<JsonValue>::err(
                EINVAL, "unexpected end of nftables JSON");
        }
        const char ch = input_[pos_];
        if (ch == '{') {
            return parse_object(depth);
        }
        if (ch == '[') {
            return parse_array(depth);
        }
        if (ch == '"') {
            auto s = parse_string();
            if (!s) {
                return common::Result<JsonValue>::err(s.error());
            }
            return common::Result<JsonValue>::ok(JsonValue{std::move(s.value())});
        }
        if (ch == 't') {
            if (input_.substr(pos_, 4) == "true") {
                pos_ += 4;
                return common::Result<JsonValue>::ok(JsonValue{true});
            }
            return common::Result<JsonValue>::err(EINVAL, "invalid JSON literal");
        }
        if (ch == 'f') {
            if (input_.substr(pos_, 5) == "false") {
                pos_ += 5;
                return common::Result<JsonValue>::ok(JsonValue{false});
            }
            return common::Result<JsonValue>::err(EINVAL, "invalid JSON literal");
        }
        if (ch == 'n') {
            if (input_.substr(pos_, 4) == "null") {
                pos_ += 4;
                return common::Result<JsonValue>::ok(JsonValue{nullptr});
            }
            return common::Result<JsonValue>::err(EINVAL, "invalid JSON literal");
        }
        if (ch == '-' || std::isdigit(static_cast<unsigned char>(ch))) {
            return parse_number();
        }
        return common::Result<JsonValue>::err(
            EINVAL, "unexpected token in nftables JSON");
    }

    common::Result<std::string> parse_string() {
        if (pos_ >= input_.size() || input_[pos_] != '"') {
            return common::Result<std::string>::err(EINVAL, "expected '\"'");
        }
        ++pos_;
        std::string out;
        while (pos_ < input_.size()) {
            const char ch = input_[pos_++];
            if (ch == '"') {
                return common::Result<std::string>::ok(std::move(out));
            }
            if (ch == '\\') {
                if (pos_ >= input_.size()) {
                    return common::Result<std::string>::err(
                        EINVAL, "unterminated escape in JSON string");
                }
                const char esc = input_[pos_++];
                switch (esc) {
                    case '"':
                    case '\\':
                    case '/':
                        out.push_back(esc);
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
                        if (pos_ + 4 > input_.size()) {
                            return common::Result<std::string>::err(
                                EINVAL, "invalid unicode escape in JSON");
                        }
                        uint32_t cp = 0;
                        for (int i = 0; i < 4; ++i) {
                            const char h = input_[pos_++];
                            cp <<= 4;
                            if (h >= '0' && h <= '9') {
                                cp |= static_cast<uint32_t>(h - '0');
                            } else if (h >= 'a' && h <= 'f') {
                                cp |= static_cast<uint32_t>(10 + (h - 'a'));
                            } else if (h >= 'A' && h <= 'F') {
                                cp |= static_cast<uint32_t>(10 + (h - 'A'));
                            } else {
                                return common::Result<std::string>::err(
                                    EINVAL, "invalid hex in \\u escape");
                            }
                        }
                        if (cp <= 0x7Fu) {
                            out.push_back(static_cast<char>(cp));
                        } else if (cp <= 0x7FFu) {
                            out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
                            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
                        } else {
                            out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
                            out.push_back(
                                static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
                            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
                        }
                        break;
                    }
                    default:
                        return common::Result<std::string>::err(
                            EINVAL, "unknown JSON escape sequence");
                }
            } else {
                out.push_back(ch);
            }
        }
        return common::Result<std::string>::err(EINVAL,
                                                "unterminated JSON string");
    }

    common::Result<JsonValue> parse_number() {
        const std::size_t start = pos_;
        const bool is_negative = (input_[pos_] == '-');
        if (is_negative) {
            ++pos_;
        }
        if (pos_ >= input_.size() ||
            !std::isdigit(static_cast<unsigned char>(input_[pos_]))) {
            return common::Result<JsonValue>::err(EINVAL, "invalid JSON number");
        }
        while (pos_ < input_.size() &&
               std::isdigit(static_cast<unsigned char>(input_[pos_]))) {
            ++pos_;
        }
        bool is_float = false;
        if (pos_ < input_.size() && input_[pos_] == '.') {
            is_float = true;
            ++pos_;
            if (pos_ >= input_.size() ||
                !std::isdigit(static_cast<unsigned char>(input_[pos_]))) {
                return common::Result<JsonValue>::err(
                    EINVAL, "invalid fractional JSON number");
            }
            while (pos_ < input_.size() &&
                   std::isdigit(static_cast<unsigned char>(input_[pos_]))) {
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
            if (pos_ >= input_.size() ||
                !std::isdigit(static_cast<unsigned char>(input_[pos_]))) {
                return common::Result<JsonValue>::err(
                    EINVAL, "invalid exponent in JSON number");
            }
            while (pos_ < input_.size() &&
                   std::isdigit(static_cast<unsigned char>(input_[pos_]))) {
                ++pos_;
            }
        }
        const std::string_view num_sv = input_.substr(start, pos_ - start);
        if (!is_float) {
            if (!is_negative) {
                uint64_t uval = 0;
                const auto [ptr, ec] = std::from_chars(
                    num_sv.data(), num_sv.data() + num_sv.size(), uval, 10);
                if (ec == std::errc{} && ptr == num_sv.data() + num_sv.size()) {
                    return common::Result<JsonValue>::ok(JsonValue{uval});
                }
            } else {
                int64_t ival = 0;
                const auto [ptr, ec] = std::from_chars(
                    num_sv.data(), num_sv.data() + num_sv.size(), ival, 10);
                if (ec == std::errc{} && ptr == num_sv.data() + num_sv.size()) {
                    return common::Result<JsonValue>::ok(JsonValue{ival});
                }
            }
        }
        const std::string num_str(num_sv);
        char* endptr = nullptr;
        errno = 0;
        const double val = std::strtod(num_str.c_str(), &endptr);
        if (errno != 0 || endptr != num_str.c_str() + num_str.size()) {
            return common::Result<JsonValue>::err(EINVAL,
                                                  "failed to parse JSON number");
        }
        return common::Result<JsonValue>::ok(JsonValue{val});
    }

    common::Result<JsonValue> parse_array(std::size_t depth) {
        if (depth >= kMaxJsonDepth) {
            return common::Result<JsonValue>::err(
                EINVAL, "nftables JSON exceeds maximum nesting depth");
        }
        ++pos_;  // skip '['
        JsonArray arr;
        skip_ws();
        if (pos_ < input_.size() && input_[pos_] == ']') {
            ++pos_;
            return common::Result<JsonValue>::ok(JsonValue{std::move(arr)});
        }
        while (true) {
            auto elem = parse_value(depth + 1);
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
                return common::Result<JsonValue>::ok(JsonValue{std::move(arr)});
            }
            if (input_[pos_] != ',') {
                return common::Result<JsonValue>::err(
                    EINVAL, "expected ',' or ']' in JSON array");
            }
            ++pos_;
        }
    }

    common::Result<JsonValue> parse_object(std::size_t depth) {
        if (depth >= kMaxJsonDepth) {
            return common::Result<JsonValue>::err(
                EINVAL, "nftables JSON exceeds maximum nesting depth");
        }
        ++pos_;  // skip '{'
        JsonObject obj;
        skip_ws();
        if (pos_ < input_.size() && input_[pos_] == '}') {
            ++pos_;
            return common::Result<JsonValue>::ok(JsonValue{std::move(obj)});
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
                    EINVAL, "expected ':' in JSON object");
            }
            ++pos_;
            auto val = parse_value(depth + 1);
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
                return common::Result<JsonValue>::ok(JsonValue{std::move(obj)});
            }
            if (input_[pos_] != ',') {
                return common::Result<JsonValue>::err(
                    EINVAL, "expected ',' or '}' in JSON object");
            }
            ++pos_;
        }
    }

    std::string_view input_;
    std::size_t pos_ = 0;
};

std::optional<std::string_view> meta_key_name(const JsonValue* val) {
    if (val == nullptr) {
        return std::nullopt;
    }
    const JsonValue* meta = val->get("meta");
    if (meta == nullptr) {
        return std::nullopt;
    }
    const JsonValue* key = meta->get("key");
    if (key == nullptr || !key->is_string()) {
        return std::nullopt;
    }
    return std::string_view(*key->as_string());
}

void extract_saddr_literals(const JsonValue* right,
                            int family,
                            std::vector<std::string>& out) {
    if (right == nullptr) {
        return;
    }
    auto try_push = [&](const std::string& s) {
        if (family == AF_INET) {
            struct in_addr addr4 {};
            if (::inet_pton(AF_INET, s.c_str(), &addr4) == 1) {
                out.push_back(s);
            }
        } else if (family == AF_INET6) {
            struct in6_addr addr6 {};
            if (::inet_pton(AF_INET6, s.c_str(), &addr6) == 1) {
                out.push_back(s);
            }
        }
    };
    if (const std::string* single = right->as_string()) {
        try_push(*single);
        return;
    }
    if (const JsonValue* set_arr = right->get("set");
        set_arr != nullptr && set_arr->is_array()) {
        for (const auto& elem : *set_arr->as_array()) {
            if (const std::string* item = elem.as_string()) {
                try_push(*item);
            }
        }
    }
}

void append_unique_saddrs(std::vector<std::string>& dst,
                          const std::vector<std::string>& src) {
    for (const auto& ip : src) {
        if (std::find(dst.begin(), dst.end(), ip) == dst.end()) {
            dst.push_back(ip);
        }
    }
}

}  // namespace

common::Result<std::string> build_antileak_apply_script(
    const AntileakPolicy& policy) {
    // Deduplicate and validate all interface names before emitting any nftables script.
    std::vector<AllowedBinding> unique_allowed;
    std::set<std::pair<uint32_t, std::string>> seen_allowed;
    for (const auto& binding : policy.allowed_bindings) {
        if (binding.fwmark == 0u) {
            return common::Result<std::string>::err(
                EINVAL, "allowed binding fwmark must be non-zero");
        }
        const auto valid = common::validate_ifname(binding.ifname);
        if (!valid) {
            return common::Result<std::string>::err(valid.error());
        }
        if (seen_allowed.emplace(binding.fwmark, binding.ifname).second) {
            unique_allowed.push_back(binding);
        }
    }

    std::vector<std::string> unique_denied;
    std::set<std::string> seen_denied;
    for (const auto& ifname : policy.denied_ifaces) {
        const auto valid = common::validate_ifname(ifname);
        if (!valid) {
            return common::Result<std::string>::err(valid.error());
        }
        if (seen_denied.insert(ifname).second) {
            unique_denied.push_back(ifname);
        }
    }

    std::ostringstream oss;
    oss << "add table inet " << kAntileakTableName << "\n";
    oss << "delete table inet " << kAntileakTableName << "\n";
    oss << "table inet " << kAntileakTableName << " {\n";
    oss << "    set allowed_marks {\n";
    oss << "        type mark . ifname\n";
    if (!unique_allowed.empty()) {
        oss << "        elements = { ";
        for (std::size_t i = 0; i < unique_allowed.size(); ++i) {
            if (i > 0) {
                oss << ", ";
            }
            oss << format_hex_u32(unique_allowed[i].fwmark) << " . \""
                << unique_allowed[i].ifname << "\"";
        }
        oss << " }\n";
    }
    oss << "    }\n";
    oss << "    chain output {\n";
    oss << "        type filter hook output priority filter; policy accept;\n";
    oss << "        oifname \"lo\" accept\n";
    for (const auto& denied : unique_denied) {
        if (policy.strict_unmarked) {
            if (policy.uid.has_value()) {
                oss << "        meta skuid " << *policy.uid << " oifname \""
                    << denied << "\" counter drop\n";
                if (policy.block_dns_leaks) {
                    for (const char* proto : {"udp", "tcp"}) {
                        oss << "        meta skuid " << *policy.uid
                            << " oifname \"" << denied << "\" " << proto
                            << " dport { 53, 853 } counter drop\n";
                    }
                }
            } else {
                oss << "        oifname \"" << denied << "\" counter drop\n";
                if (policy.block_dns_leaks) {
                    for (const char* proto : {"udp", "tcp"}) {
                        oss << "        oifname \"" << denied << "\" " << proto
                            << " dport { 53, 853 } counter drop\n";
                    }
                }
            }
        } else {
            oss << "        oifname \"" << denied
                << "\" meta mark & 0xffff0000 == 0x0 meta mark >= 0x1000 meta "
                   "mark <= 0xffff counter drop\n";
            if (policy.block_dns_leaks) {
                for (const char* proto : {"udp", "tcp"}) {
                    oss << "        oifname \"" << denied
                        << "\" meta mark & 0xffff0000 == 0x0 meta mark >= "
                           "0x1000 meta mark <= 0xffff "
                        << proto << " dport { 53, 853 } counter drop\n";
                }
            }
        }
    }
    if (!policy.strict_unmarked) {
        for (const auto& guard : policy.cross_saddr_guards) {
            if (!common::is_valid_ifname(guard.oifname) ||
                guard.oifname == "lo") {
                return common::Result<std::string>::err(
                    EINVAL, "invalid cross_saddr_guards interface name");
            }
            if (!guard.ipv4_saddrs.empty()) {
                oss << "        oifname \"" << guard.oifname
                    << "\" ip saddr { ";
                for (std::size_t i = 0; i < guard.ipv4_saddrs.size(); ++i) {
                    struct in_addr addr4 {};
                    if (::inet_pton(AF_INET, guard.ipv4_saddrs[i].c_str(),
                                    &addr4) != 1) {
                        return common::Result<std::string>::err(
                            EINVAL, "invalid cross_saddr IPv4 literal");
                    }
                    if (i > 0) {
                        oss << ", ";
                    }
                    oss << guard.ipv4_saddrs[i];
                }
                oss << " } counter drop\n";
            }
            if (!guard.ipv6_saddrs.empty()) {
                oss << "        oifname \"" << guard.oifname
                    << "\" ip6 saddr { ";
                for (std::size_t i = 0; i < guard.ipv6_saddrs.size(); ++i) {
                    struct in6_addr addr6 {};
                    if (::inet_pton(AF_INET6, guard.ipv6_saddrs[i].c_str(),
                                    &addr6) != 1) {
                        return common::Result<std::string>::err(
                            EINVAL, "invalid cross_saddr IPv6 literal");
                    }
                    if (i > 0) {
                        oss << ", ";
                    }
                    oss << guard.ipv6_saddrs[i];
                }
                oss << " } counter drop\n";
            }
        }
    }
    oss << "        meta mark . meta oifname @allowed_marks counter accept\n";
    oss << "        meta mark & 0xffff0000 == 0x0 meta mark >= 0x1000 meta mark <= 0xffff counter drop\n";
    if (policy.strict_unmarked) {
        if (policy.uid.has_value()) {
            oss << "        meta skuid " << *policy.uid
                << " oifname != \"lo\" counter drop\n";
            if (policy.block_dns_leaks) {
                for (const char* proto : {"udp", "tcp"}) {
                    oss << "        meta skuid " << *policy.uid
                        << " oifname != \"lo\" " << proto
                        << " dport { 53, 853 } counter drop\n";
                }
            }
        } else {
            oss << "        oifname != \"lo\" counter drop\n";
            if (policy.block_dns_leaks) {
                for (const char* proto : {"udp", "tcp"}) {
                    oss << "        oifname != \"lo\" " << proto
                        << " dport { 53, 853 } counter drop\n";
                }
            }
        }
    } else if (policy.block_dns_leaks && unique_allowed.empty()) {
        for (const char* proto : {"udp", "tcp"}) {
            oss << "        oifname != \"lo\" meta mark & 0xffff0000 == 0x0 "
                   "meta mark >= 0x1000 meta mark <= 0xffff "
                << proto << " dport { 53, 853 } counter drop\n";
        }
    }
    oss << "    }\n";
    oss << "}\n";

    return common::Result<std::string>::ok(oss.str());
}

std::string build_antileak_teardown_script() {
    std::ostringstream oss;
    oss << "add table inet " << kAntileakTableName << "\n";
    oss << "delete table inet " << kAntileakTableName << "\n";
    return oss.str();
}

common::Result<AntileakState> parse_antileak_json(std::string_view json_text) {
    JsonParser parser(json_text);
    auto root_res = parser.parse();
    if (!root_res) {
        return common::Result<AntileakState>::err(root_res.error());
    }
    const JsonValue& root = root_res.value();
    const JsonValue* arr_val = root.get("nftables");
    if (arr_val == nullptr || !arr_val->is_array()) {
        return common::Result<AntileakState>::err(
            EINVAL, "nftables JSON missing top-level 'nftables' array");
    }

    AntileakState state{};
    std::set<std::string> seen_denied;

    for (const auto& item : *arr_val->as_array()) {
        if (const JsonValue* tbl = item.get("table")) {
            const JsonValue* name = tbl->get("name");
            const JsonValue* family = tbl->get("family");
            if (name != nullptr && name->is_string() &&
                *name->as_string() == kAntileakTableName &&
                family != nullptr && family->is_string() &&
                *family->as_string() == "inet") {
                state.table_present = true;
            }
            continue;
        }

        if (const JsonValue* ch = item.get("chain")) {
            const JsonValue* hook = ch->get("hook");
            if (hook != nullptr && hook->is_string() &&
                *hook->as_string() == "output") {
                state.has_output_hook = true;
            }
            continue;
        }

        if (const JsonValue* set_obj = item.get("set")) {
            const JsonValue* name = set_obj->get("name");
            if (name != nullptr && name->is_string() &&
                *name->as_string() == "allowed_marks") {
                const JsonValue* elem_arr = set_obj->get("elem");
                if (elem_arr != nullptr && elem_arr->is_array()) {
                    for (const auto& elem : *elem_arr->as_array()) {
                        const JsonValue* concat = elem.get("concat");
                        if (concat == nullptr || !concat->is_array()) {
                            continue;
                        }
                        const auto& parts = *concat->as_array();
                        if (parts.size() != 2) {
                            continue;
                        }
                        const auto mark = parts[0].as_u64();
                        const auto* ifname = parts[1].as_string();
                        if (mark.has_value() && ifname != nullptr &&
                            *mark > 0 &&
                            *mark <= std::numeric_limits<uint32_t>::max() &&
                            common::is_valid_ifname(*ifname)) {
                            state.policy.allowed_bindings.push_back(
                                AllowedBinding{static_cast<uint32_t>(*mark),
                                               *ifname});
                        }
                    }
                }
            }
            continue;
        }

        if (const JsonValue* rule = item.get("rule")) {
            const JsonValue* expr_arr = rule->get("expr");
            if (expr_arr == nullptr || !expr_arr->is_array()) {
                continue;
            }
            bool has_drop = false;
            std::optional<std::string> oif_eq;
            bool has_oif_neq_lo = false;
            std::optional<uint32_t> skuid_eq;
            bool has_dns_dport = false;
            bool has_saddr_match = false;
            std::vector<std::string> rule_v4_saddrs;
            std::vector<std::string> rule_v6_saddrs;

            for (const auto& ex : *expr_arr->as_array()) {
                if (ex.get("drop") != nullptr) {
                    has_drop = true;
                    continue;
                }
                if (const JsonValue* match = ex.get("match")) {
                    const JsonValue* op = match->get("op");
                    const JsonValue* left = match->get("left");
                    const JsonValue* right = match->get("right");
                    if (op == nullptr || !op->is_string() || right == nullptr) {
                        continue;
                    }
                    if (left != nullptr) {
                        if (const JsonValue* payload = left->get("payload")) {
                            const JsonValue* proto = payload->get("protocol");
                            const JsonValue* field = payload->get("field");
                            if (proto != nullptr && proto->is_string() &&
                                field != nullptr && field->is_string()) {
                                const std::string& p = *proto->as_string();
                                const std::string& f = *field->as_string();
                                if ((p == "udp" || p == "tcp") &&
                                    f == "dport") {
                                    has_dns_dport = true;
                                } else if (p == "ip" && f == "saddr" &&
                                           (*op->as_string() == "==" ||
                                            *op->as_string() == "in")) {
                                    has_saddr_match = true;
                                    extract_saddr_literals(right, AF_INET,
                                                           rule_v4_saddrs);
                                } else if (p == "ip6" && f == "saddr" &&
                                           (*op->as_string() == "==" ||
                                            *op->as_string() == "in")) {
                                    has_saddr_match = true;
                                    extract_saddr_literals(right, AF_INET6,
                                                           rule_v6_saddrs);
                                }
                            }
                        }
                    }
                    const auto key = meta_key_name(left);
                    if (!key.has_value()) {
                        continue;
                    }
                    if (*key == "oifname" && *op->as_string() == "==" &&
                        right->is_string()) {
                        oif_eq = *right->as_string();
                    } else if (*key == "oifname" && *op->as_string() == "!=" &&
                               right->is_string() && *right->as_string() == "lo") {
                        has_oif_neq_lo = true;
                    } else if (*key == "skuid" && *op->as_string() == "==") {
                        if (const auto u = right->as_u64()) {
                            if (*u <= std::numeric_limits<uint32_t>::max()) {
                                skuid_eq = static_cast<uint32_t>(*u);
                            }
                        }
                    }
                }
            }

            if (has_drop && oif_eq.has_value() && !oif_eq->empty() &&
                *oif_eq != "lo" && common::is_valid_ifname(*oif_eq)) {
                if (has_saddr_match || !rule_v4_saddrs.empty() ||
                    !rule_v6_saddrs.empty()) {
                    if (!rule_v4_saddrs.empty() || !rule_v6_saddrs.empty()) {
                        auto it = std::find_if(
                            state.policy.cross_saddr_guards.begin(),
                            state.policy.cross_saddr_guards.end(),
                            [&](const CrossIfaceSourceGuard& g) {
                                return g.oifname == *oif_eq;
                            });
                        if (it == state.policy.cross_saddr_guards.end()) {
                            CrossIfaceSourceGuard guard{};
                            guard.oifname = *oif_eq;
                            append_unique_saddrs(guard.ipv4_saddrs,
                                                 rule_v4_saddrs);
                            append_unique_saddrs(guard.ipv6_saddrs,
                                                 rule_v6_saddrs);
                            state.policy.cross_saddr_guards.push_back(
                                std::move(guard));
                        } else {
                            append_unique_saddrs(it->ipv4_saddrs,
                                                 rule_v4_saddrs);
                            append_unique_saddrs(it->ipv6_saddrs,
                                                 rule_v6_saddrs);
                        }
                    }
                } else {
                    if (seen_denied.insert(*oif_eq).second) {
                        state.policy.denied_ifaces.push_back(*oif_eq);
                    }
                    if (has_dns_dport) {
                        state.policy.block_dns_leaks = true;
                        if (skuid_eq.has_value()) {
                            state.policy.uid = skuid_eq;
                        }
                    }
                }
            } else if (has_drop && has_oif_neq_lo) {
                if (has_dns_dport) {
                    state.policy.block_dns_leaks = true;
                } else {
                    state.policy.strict_unmarked = true;
                }
                if (skuid_eq.has_value()) {
                    state.policy.uid = skuid_eq;
                }
            }
        }
    }

    return common::Result<AntileakState>::ok(std::move(state));
}

}  // namespace jumpup::route
