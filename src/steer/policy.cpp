#include "jumpup/steer/policy.hpp"

#include <arpa/inet.h>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <cstdlib>
#include <cstring>
#include <netinet/in.h>
#include <tuple>

namespace jumpup::steer {

namespace {

std::string_view trim_ascii(std::string_view sv) noexcept {
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front())) != 0) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back())) != 0) {
        sv.remove_suffix(1);
    }
    return sv;
}

bool equals_ascii_ci(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        const auto ca = static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(a[i])));
        const auto cb = static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(b[i])));
        if (ca != cb) {
            return false;
        }
    }
    return true;
}

jumpup::common::Result<uint32_t> parse_mark(std::string_view raw) {
    raw = trim_ascii(raw);
    if (raw.empty()) {
        return jumpup::common::Result<uint32_t>::err(EINVAL, "mark must not be empty");
    }

    int base = 10;
    if (raw.size() >= 2 && raw[0] == '0' && (raw[1] == 'x' || raw[1] == 'X')) {
        base = 16;
        raw.remove_prefix(2);
        if (raw.empty()) {
            return jumpup::common::Result<uint32_t>::err(EINVAL, "hex mark missing digits");
        }
    }

    for (const char ch : raw) {
        const auto uch = static_cast<unsigned char>(ch);
        const bool ok = (base == 16) ? (std::isxdigit(uch) != 0) : (std::isdigit(uch) != 0);
        if (!ok) {
            return jumpup::common::Result<uint32_t>::err(EINVAL, "mark contains invalid characters");
        }
    }

    uint32_t value = 0;
    const auto [ptr, ec] = std::from_chars(raw.data(), raw.data() + raw.size(), value, base);
    if (ec != std::errc{} || ptr != raw.data() + raw.size()) {
        return jumpup::common::Result<uint32_t>::err(EINVAL, "mark failed integer parsing or overflowed uint32_t");
    }
    if (value == 0u) {
        return jumpup::common::Result<uint32_t>::err(EINVAL, "mark must be non-zero");
    }
    return jumpup::common::Result<uint32_t>::ok(value);
}

jumpup::common::Result<uint16_t> parse_port(std::string_view raw) {
    raw = trim_ascii(raw);
    if (raw.empty()) {
        return jumpup::common::Result<uint16_t>::err(EINVAL, "port must not be empty");
    }
    for (const char ch : raw) {
        if (std::isdigit(static_cast<unsigned char>(ch)) == 0) {
            return jumpup::common::Result<uint16_t>::err(EINVAL, "port must be numeric");
        }
    }
    uint32_t value = 0;
    const auto [ptr, ec] = std::from_chars(raw.data(), raw.data() + raw.size(), value, 10);
    if (ec != std::errc{} || ptr != raw.data() + raw.size() || value == 0u || value > 65535u) {
        return jumpup::common::Result<uint16_t>::err(EINVAL, "port must be in range 1..65535");
    }
    return jumpup::common::Result<uint16_t>::ok(static_cast<uint16_t>(value));
}

jumpup::common::Result<uint8_t> parse_prefix(std::string_view raw, uint8_t max_prefix) {
    raw = trim_ascii(raw);
    if (raw.empty()) {
        return jumpup::common::Result<uint8_t>::err(EINVAL, "CIDR prefix length must not be empty");
    }
    for (const char ch : raw) {
        if (std::isdigit(static_cast<unsigned char>(ch)) == 0) {
            return jumpup::common::Result<uint8_t>::err(EINVAL, "CIDR prefix length must be numeric");
        }
    }
    uint32_t value = 0;
    const auto [ptr, ec] = std::from_chars(raw.data(), raw.data() + raw.size(), value, 10);
    if (ec != std::errc{} || ptr != raw.data() + raw.size() || value > max_prefix) {
        return jumpup::common::Result<uint8_t>::err(EINVAL, "CIDR prefix length out of range");
    }
    return jumpup::common::Result<uint8_t>::ok(static_cast<uint8_t>(value));
}

void mask_bytes(std::array<uint8_t, 16>& bytes, std::size_t total_bytes, uint8_t prefix_len) noexcept {
    std::size_t bit_idx = 0;
    for (std::size_t i = 0; i < total_bytes; ++i) {
        if (bit_idx >= prefix_len) {
            bytes[i] = 0;
        } else if (bit_idx + 8 > prefix_len) {
            const uint8_t keep = static_cast<uint8_t>(prefix_len - bit_idx);
            const uint8_t mask = static_cast<uint8_t>(0xFFu << (8u - keep));
            bytes[i] &= mask;
        }
        bit_idx += 8;
    }
}

bool is_ipv4_mapped_ipv6(const std::array<uint8_t, 16>& bytes) noexcept {
    for (std::size_t i = 0; i < 10; ++i) {
        if (bytes[i] != 0) {
            return false;
        }
    }
    return bytes[10] == 0xFFu && bytes[11] == 0xFFu;
}

bool prefix_matches(const std::array<uint8_t, 16>& addr,
                    const std::array<uint8_t, 16>& net,
                    uint8_t prefix_len) noexcept {
    const std::size_t full_bytes = prefix_len / 8u;
    const uint8_t rem_bits = static_cast<uint8_t>(prefix_len % 8u);
    for (std::size_t i = 0; i < full_bytes; ++i) {
        if (addr[i] != net[i]) {
            return false;
        }
    }
    if (rem_bits != 0u) {
        const uint8_t mask = static_cast<uint8_t>(0xFFu << (8u - rem_bits));
        if ((addr[full_bytes] & mask) != (net[full_bytes] & mask)) {
            return false;
        }
    }
    return true;
}

jumpup::common::Result<void> parse_ipv4_bytes(std::string_view ip_str,
                                              std::array<uint8_t, 16>& out) {
    if (ip_str.empty() || ip_str.size() >= INET_ADDRSTRLEN) {
        return jumpup::common::Result<void>::err(EINVAL, "invalid IPv4 address string");
    }
    char buf[INET_ADDRSTRLEN]{};
    std::memcpy(buf, ip_str.data(), ip_str.size());
    struct in_addr in {};
    if (::inet_pton(AF_INET, buf, &in) != 1) {
        return jumpup::common::Result<void>::err(EINVAL, "failed to parse IPv4 address");
    }
    out.fill(0);
    std::memcpy(out.data(), &in, 4);
    return jumpup::common::Result<void>::ok();
}

jumpup::common::Result<void> parse_ipv6_bytes(std::string_view ip_str,
                                              std::array<uint8_t, 16>& out) {
    if (ip_str.empty() || ip_str.size() >= INET6_ADDRSTRLEN) {
        return jumpup::common::Result<void>::err(EINVAL, "invalid IPv6 address string");
    }
    char buf[INET6_ADDRSTRLEN]{};
    std::memcpy(buf, ip_str.data(), ip_str.size());
    struct in6_addr in6 {};
    if (::inet_pton(AF_INET6, buf, &in6) != 1) {
        return jumpup::common::Result<void>::err(EINVAL, "failed to parse IPv6 address");
    }
    std::memcpy(out.data(), &in6, 16);
    return jumpup::common::Result<void>::ok();
}

void normalize_ipv6_rule_if_mapped(SteerRule& rule) noexcept {
    if (rule.family != AddressFamily::IPv6) {
        return;
    }
    if (rule.prefix_len >= 96u && is_ipv4_mapped_ipv6(rule.addr_bytes)) {
        std::array<uint8_t, 16> v4{};
        v4[0] = rule.addr_bytes[12];
        v4[1] = rule.addr_bytes[13];
        v4[2] = rule.addr_bytes[14];
        v4[3] = rule.addr_bytes[15];
        rule.addr_bytes = v4;
        rule.family = AddressFamily::IPv4;
        rule.prefix_len = static_cast<uint8_t>(rule.prefix_len - 96u);
        mask_bytes(rule.addr_bytes, 4, rule.prefix_len);
    }
}

jumpup::common::Result<SteerRule> parse_lhs(std::string_view lhs) {
    lhs = trim_ascii(lhs);
    if (lhs.empty()) {
        return jumpup::common::Result<SteerRule>::err(EINVAL, "rule target must not be empty");
    }

    SteerRule rule{};
    if (lhs == "*") {
        rule.kind = MatchKind::Wildcard;
        rule.family = AddressFamily::Any;
        return jumpup::common::Result<SteerRule>::ok(rule);
    }

    if (lhs.front() == '[') {
        const auto close_pos = lhs.find(']');
        if (close_pos == std::string_view::npos || close_pos == 1) {
            return jumpup::common::Result<SteerRule>::err(EINVAL, "malformed bracketed IPv6 target");
        }
        const std::string_view inner = lhs.substr(1, close_pos - 1);
        const std::string_view suffix = lhs.substr(close_pos + 1);

        bool has_port = false;
        uint16_t port = 0;
        if (!suffix.empty()) {
            if (suffix.front() != ':') {
                return jumpup::common::Result<SteerRule>::err(EINVAL, "unexpected trailing characters after ']'");
            }
            const std::string_view port_sv = suffix.substr(1);
            if (port_sv != "*") {
                const auto p = parse_port(port_sv);
                if (!p) {
                    return jumpup::common::Result<SteerRule>::err(p.error());
                }
                has_port = true;
                port = p.value();
            }
        }

        const auto slash_pos = inner.find('/');
        if (slash_pos != std::string_view::npos) {
            const auto ip_sv = inner.substr(0, slash_pos);
            const auto pref_sv = inner.substr(slash_pos + 1);
            const auto ip_res = parse_ipv6_bytes(ip_sv, rule.addr_bytes);
            if (!ip_res) {
                return jumpup::common::Result<SteerRule>::err(ip_res.error());
            }
            const auto pref_res = parse_prefix(pref_sv, 128u);
            if (!pref_res) {
                return jumpup::common::Result<SteerRule>::err(pref_res.error());
            }
            rule.family = AddressFamily::IPv6;
            rule.prefix_len = pref_res.value();
            mask_bytes(rule.addr_bytes, 16, rule.prefix_len);
            rule.port = port;
            rule.kind = has_port ? MatchKind::CidrPort : MatchKind::CidrAnyPort;
            normalize_ipv6_rule_if_mapped(rule);
        } else {
            const auto ip_res = parse_ipv6_bytes(inner, rule.addr_bytes);
            if (!ip_res) {
                return jumpup::common::Result<SteerRule>::err(ip_res.error());
            }
            rule.family = AddressFamily::IPv6;
            rule.prefix_len = 128u;
            rule.port = port;
            rule.kind = has_port ? MatchKind::ExactIpPort : MatchKind::ExactIpAnyPort;
            normalize_ipv6_rule_if_mapped(rule);
        }
        return jumpup::common::Result<SteerRule>::ok(rule);
    }

    const auto slash_pos = lhs.find('/');
    if (slash_pos != std::string_view::npos) {
        const std::string_view before_slash = lhs.substr(0, slash_pos);
        const std::string_view after_slash = lhs.substr(slash_pos + 1);
        if (before_slash.find(':') != std::string_view::npos) {
            // Unbracketed IPv6 CIDR (e.g. fd00::/64)
            const auto ip_res = parse_ipv6_bytes(before_slash, rule.addr_bytes);
            if (!ip_res) {
                return jumpup::common::Result<SteerRule>::err(ip_res.error());
            }
            const auto pref_res = parse_prefix(after_slash, 128u);
            if (!pref_res) {
                return jumpup::common::Result<SteerRule>::err(pref_res.error());
            }
            rule.family = AddressFamily::IPv6;
            rule.prefix_len = pref_res.value();
            mask_bytes(rule.addr_bytes, 16, rule.prefix_len);
            rule.kind = MatchKind::CidrAnyPort;
            normalize_ipv6_rule_if_mapped(rule);
            return jumpup::common::Result<SteerRule>::ok(rule);
        }

        // IPv4 CIDR with optional :port or :*
        std::string_view pref_sv = after_slash;
        bool has_port = false;
        uint16_t port = 0;
        const auto colon_pos = after_slash.find(':');
        if (colon_pos != std::string_view::npos) {
            pref_sv = after_slash.substr(0, colon_pos);
            const std::string_view port_sv = after_slash.substr(colon_pos + 1);
            if (port_sv != "*") {
                const auto p = parse_port(port_sv);
                if (!p) {
                    return jumpup::common::Result<SteerRule>::err(p.error());
                }
                has_port = true;
                port = p.value();
            }
        }
        const auto ip_res = parse_ipv4_bytes(before_slash, rule.addr_bytes);
        if (!ip_res) {
            return jumpup::common::Result<SteerRule>::err(ip_res.error());
        }
        const auto pref_res = parse_prefix(pref_sv, 32u);
        if (!pref_res) {
            return jumpup::common::Result<SteerRule>::err(pref_res.error());
        }
        rule.family = AddressFamily::IPv4;
        rule.prefix_len = pref_res.value();
        mask_bytes(rule.addr_bytes, 4, rule.prefix_len);
        rule.port = port;
        rule.kind = has_port ? MatchKind::CidrPort : MatchKind::CidrAnyPort;
        return jumpup::common::Result<SteerRule>::ok(rule);
    }

    // No '/', no '[': count colons to distinguish IPv4, IPv4:port, or bare IPv6.
    std::size_t colon_count = 0;
    std::size_t first_colon = std::string_view::npos;
    for (std::size_t i = 0; i < lhs.size(); ++i) {
        if (lhs[i] == ':') {
            if (colon_count == 0) {
                first_colon = i;
            }
            ++colon_count;
        }
    }

    if (colon_count == 0) {
        const auto ip_res = parse_ipv4_bytes(lhs, rule.addr_bytes);
        if (!ip_res) {
            return jumpup::common::Result<SteerRule>::err(ip_res.error());
        }
        rule.family = AddressFamily::IPv4;
        rule.prefix_len = 32u;
        rule.kind = MatchKind::ExactIpAnyPort;
        return jumpup::common::Result<SteerRule>::ok(rule);
    }

    if (colon_count == 1) {
        const std::string_view ip_sv = lhs.substr(0, first_colon);
        const std::string_view port_sv = lhs.substr(first_colon + 1);
        const auto ip_res = parse_ipv4_bytes(ip_sv, rule.addr_bytes);
        if (!ip_res) {
            return jumpup::common::Result<SteerRule>::err(ip_res.error());
        }
        bool has_port = false;
        uint16_t port = 0;
        if (port_sv != "*") {
            const auto p = parse_port(port_sv);
            if (!p) {
                return jumpup::common::Result<SteerRule>::err(p.error());
            }
            has_port = true;
            port = p.value();
        }
        rule.family = AddressFamily::IPv4;
        rule.prefix_len = 32u;
        rule.port = port;
        rule.kind = has_port ? MatchKind::ExactIpPort : MatchKind::ExactIpAnyPort;
        return jumpup::common::Result<SteerRule>::ok(rule);
    }

    // >= 2 colons: bare IPv6 address without port
    const auto ip_res = parse_ipv6_bytes(lhs, rule.addr_bytes);
    if (!ip_res) {
        return jumpup::common::Result<SteerRule>::err(ip_res.error());
    }
    rule.family = AddressFamily::IPv6;
    rule.prefix_len = 128u;
    rule.kind = MatchKind::ExactIpAnyPort;
    normalize_ipv6_rule_if_mapped(rule);
    return jumpup::common::Result<SteerRule>::ok(rule);
}

}  // namespace

std::optional<SteerMode> parse_steer_mode(std::string_view raw) noexcept {
    raw = trim_ascii(raw);
    if (equals_ascii_ci(raw, "mark")) {
        return SteerMode::Mark;
    }
    if (equals_ascii_ci(raw, "bind")) {
        return SteerMode::Bind;
    }
    if (equals_ascii_ci(raw, "both")) {
        return SteerMode::Both;
    }
    return std::nullopt;
}

std::string_view to_string(SteerMode mode) noexcept {
    switch (mode) {
        case SteerMode::Mark:
            return "mark";
        case SteerMode::Bind:
            return "bind";
        case SteerMode::Both:
            return "both";
    }
    return "both";
}

bool parse_env_bool(const char* raw, bool default_value) noexcept {
    if (raw == nullptr) {
        return default_value;
    }
    const std::string_view sv = trim_ascii(raw);
    if (sv.empty()) {
        return default_value;
    }
    if (sv == "1" || equals_ascii_ci(sv, "true") ||
        equals_ascii_ci(sv, "yes") || equals_ascii_ci(sv, "on")) {
        return true;
    }
    if (sv == "0" || equals_ascii_ci(sv, "false") ||
        equals_ascii_ci(sv, "no") || equals_ascii_ci(sv, "off")) {
        return false;
    }
    return default_value;
}

SteerConfig build_steer_config(const char* disable_env,
                               const char* mode_env,
                               const char* fallback_env,
                               const char* log_env) {
    SteerConfig cfg{};
    cfg.disabled = parse_env_bool(disable_env, false);
    cfg.allow_unpriv_fallback = parse_env_bool(fallback_env, false);
    if (log_env != nullptr) {
        const std::string_view log_sv = trim_ascii(log_env);
        cfg.log_path.assign(log_sv);
    }
    if (mode_env != nullptr) {
        const std::string_view mode_sv = trim_ascii(mode_env);
        if (!mode_sv.empty()) {
            const auto parsed = parse_steer_mode(mode_sv);
            if (parsed) {
                cfg.mode = *parsed;
            } else {
                cfg.mode = SteerMode::Both;
                cfg.mode_warning = "unrecognized JUMPUP_STEER_MODE '";
                cfg.mode_warning.append(mode_sv);
                cfg.mode_warning.append("', defaulting to 'both'");
            }
        }
    }
    return cfg;
}

SteerConfig load_steer_config_from_env() {
    return build_steer_config(std::getenv("JUMPUP_STEER_DISABLE"),
                              std::getenv("JUMPUP_STEER_MODE"),
                              std::getenv("JUMPUP_ALLOW_UNPRIV_FALLBACK"),
                              std::getenv("JUMPUP_STEER_LOG"));
}

jumpup::common::Result<SteerPolicy> SteerPolicy::parse(std::string_view raw) {
    std::vector<SteerRule> rules;

    std::size_t start = 0;
    while (start <= raw.size()) {
        const std::size_t semi = raw.find(';', start);
        const std::string_view seg_raw =
            (semi == std::string_view::npos) ? raw.substr(start) : raw.substr(start, semi - start);
        const std::string_view seg = trim_ascii(seg_raw);

        if (!seg.empty()) {
            const auto eq = seg.find('=');
            if (eq == std::string_view::npos || eq == 0 || eq + 1 >= seg.size()) {
                return jumpup::common::Result<SteerPolicy>::err(
                    EINVAL, "policy entry must have form '<target>=<mark>:<iface>'");
            }
            const std::string_view lhs = seg.substr(0, eq);
            const std::string_view rhs = seg.substr(eq + 1);
            if (rhs.find('=') != std::string_view::npos) {
                return jumpup::common::Result<SteerPolicy>::err(
                    EINVAL, "policy entry must contain a single '='");
            }

            const auto colon = rhs.find(':');
            if (colon == std::string_view::npos || colon == 0 || colon + 1 >= rhs.size()) {
                return jumpup::common::Result<SteerPolicy>::err(
                    EINVAL, "policy RHS must have form '<mark>:<iface>'");
            }
            const std::string_view mark_sv = rhs.substr(0, colon);
            const std::string_view iface_sv = trim_ascii(rhs.substr(colon + 1));

            const auto mark_res = parse_mark(mark_sv);
            if (!mark_res) {
                return jumpup::common::Result<SteerPolicy>::err(mark_res.error());
            }
            const auto iface_res = jumpup::common::validate_ifname(iface_sv);
            if (!iface_res) {
                return jumpup::common::Result<SteerPolicy>::err(iface_res.error());
            }

            auto rule_res = parse_lhs(lhs);
            if (!rule_res) {
                return jumpup::common::Result<SteerPolicy>::err(rule_res.error());
            }
            SteerRule rule = std::move(rule_res).value();
            rule.mark = mark_res.value();
            rule.iface.assign(iface_sv);
            rules.push_back(std::move(rule));
        }

        if (semi == std::string_view::npos) {
            break;
        }
        start = semi + 1;
    }

    return jumpup::common::Result<SteerPolicy>::ok(SteerPolicy(std::move(rules)));
}

std::optional<SteerDecision> SteerPolicy::match(const struct sockaddr* addr,
                                                socklen_t addrlen,
                                                HookKind hook) const noexcept {
    if ((hook != HookKind::Connect && hook != HookKind::Bind) ||
        rules_.empty() || addr == nullptr ||
        addrlen < static_cast<socklen_t>(sizeof(sa_family_t))) {
        return std::nullopt;
    }

    AddressFamily family = AddressFamily::Any;
    std::array<uint8_t, 16> bytes{};
    uint16_t port = 0;
    bool is_loopback = false;
    bool is_unspecified = false;

    if (addr->sa_family == AF_INET) {
        if (addrlen < static_cast<socklen_t>(sizeof(struct sockaddr_in))) {
            return std::nullopt;
        }
        struct sockaddr_in sin {};
        std::memcpy(&sin, addr, sizeof(sin));
        family = AddressFamily::IPv4;
        std::memcpy(bytes.data(), &sin.sin_addr, 4);
        port = ntohs(sin.sin_port);
        is_loopback = (bytes[0] == 127u);
        is_unspecified = (bytes[0] == 0u && bytes[1] == 0u && bytes[2] == 0u && bytes[3] == 0u);
    } else if (addr->sa_family == AF_INET6) {
        if (addrlen < static_cast<socklen_t>(sizeof(struct sockaddr_in6))) {
            return std::nullopt;
        }
        struct sockaddr_in6 sin6 {};
        std::memcpy(&sin6, addr, sizeof(sin6));
        std::array<uint8_t, 16> raw6{};
        std::memcpy(raw6.data(), &sin6.sin6_addr, 16);
        port = ntohs(sin6.sin6_port);

        if (is_ipv4_mapped_ipv6(raw6)) {
            family = AddressFamily::IPv4;
            bytes[0] = raw6[12];
            bytes[1] = raw6[13];
            bytes[2] = raw6[14];
            bytes[3] = raw6[15];
            is_loopback = (bytes[0] == 127u);
            is_unspecified =
                (bytes[0] == 0u && bytes[1] == 0u && bytes[2] == 0u && bytes[3] == 0u);
        } else {
            family = AddressFamily::IPv6;
            bytes = raw6;
            bool all_zero = true;
            for (std::size_t i = 0; i < 15; ++i) {
                if (bytes[i] != 0u) {
                    all_zero = false;
                    break;
                }
            }
            is_unspecified = (all_zero && bytes[15] == 0u);
            is_loopback = (all_zero && bytes[15] == 1u);
        }
    } else {
        return std::nullopt;
    }

    const SteerRule* best_rule = nullptr;
    std::tuple<uint8_t, uint8_t> best_score{0, 0};

    for (const auto& rule : rules_) {
        if (rule.kind == MatchKind::Wildcard) {
            if (hook == HookKind::Connect) {
                if (is_loopback || is_unspecified) {
                    continue;
                }
            } else {
                // HookKind::Bind: only wildcard-steer unspecified IP with non-zero port.
                // Specific local IPs (e.g. T3-07) and 0.0.0.0:0 / [::]:0 pre-connect binds
                // bypass wildcard in bind().
                if (is_loopback || !is_unspecified || port == 0u) {
                    continue;
                }
            }
        } else {
            if (rule.family != family) {
                continue;
            }
            if ((rule.kind == MatchKind::ExactIpPort || rule.kind == MatchKind::CidrPort) &&
                rule.port != port) {
                continue;
            }
            const std::size_t addr_len = (family == AddressFamily::IPv4) ? 4u : 16u;
            if (rule.kind == MatchKind::ExactIpPort || rule.kind == MatchKind::ExactIpAnyPort) {
                if (std::memcmp(bytes.data(), rule.addr_bytes.data(), addr_len) != 0) {
                    continue;
                }
            } else {
                if (!prefix_matches(bytes, rule.addr_bytes, rule.prefix_len)) {
                    continue;
                }
            }
        }

        const auto score =
            std::make_tuple(static_cast<uint8_t>(rule.kind), rule.prefix_len);
        if (best_rule == nullptr || score > best_score) {
            best_rule = &rule;
            best_score = score;
        }
    }

    if (best_rule == nullptr) {
        return std::nullopt;
    }

    return SteerDecision{best_rule->mark, best_rule->iface, best_rule->kind};
}

}  // namespace jumpup::steer
