#include "jumpup/route/types.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <charconv>
#include <cstring>
#include <limits>
#include <netinet/in.h>
#include <sstream>

namespace jumpup::route {

namespace {

common::Result<uint32_t> parse_strict_u32(std::string_view text,
                                          bool allow_hex,
                                          std::string_view label) {
    if (text.empty()) {
        return common::Result<uint32_t>::err(
            EINVAL, std::string(label) + " must not be empty");
    }
    int base = 10;
    std::string_view digits = text;
    if (allow_hex && text.size() >= 2 && text[0] == '0' &&
        (text[1] == 'x' || text[1] == 'X')) {
        base = 16;
        digits = text.substr(2);
        if (digits.empty()) {
            return common::Result<uint32_t>::err(
                EINVAL, std::string(label) + " hex literal has no digits");
        }
    }
    // Reject '+' or '-' or leading whitespace which from_chars might not accept
    // or might behave unexpectedly on; from_chars for unsigned rejects '-',
    // '+' and whitespace, so checking first char is digit/hex digit is extra clear.
    const char first = digits.front();
    const bool is_dec = (first >= '0' && first <= '9');
    const bool is_hex = is_dec || (base == 16 && ((first >= 'a' && first <= 'f') ||
                                                  (first >= 'A' && first <= 'F')));
    if (!is_hex) {
        return common::Result<uint32_t>::err(
            EINVAL, std::string("invalid ") + std::string(label) + ": '" +
                        std::string(text) + "'");
    }

    uint64_t parsed = 0;
    const char* begin = digits.data();
    const char* end = digits.data() + digits.size();
    const auto [ptr, ec] = std::from_chars(begin, end, parsed, base);
    if (ec == std::errc::result_out_of_range ||
        parsed > std::numeric_limits<uint32_t>::max()) {
        return common::Result<uint32_t>::err(
            ERANGE, std::string(label) + " exceeds uint32_t range: '" +
                        std::string(text) + "'");
    }
    if (ec != std::errc{} || ptr != end) {
        return common::Result<uint32_t>::err(
            EINVAL, std::string("invalid ") + std::string(label) + ": '" +
                        std::string(text) + "'");
    }
    return common::Result<uint32_t>::ok(static_cast<uint32_t>(parsed));
}

}  // namespace

std::size_t IpAddress::byte_length() const noexcept {
    if (family == AF_INET) {
        return 4;
    }
    if (family == AF_INET6) {
        return 16;
    }
    return 0;
}

std::string IpAddress::to_string() const {
    char buf[INET6_ADDRSTRLEN]{};
    if (family == AF_INET || family == AF_INET6) {
        if (::inet_ntop(family, bytes.data(), buf, sizeof(buf)) != nullptr) {
            return std::string(buf);
        }
    }
    return {};
}

IpAddress CidrAddress::network_address() const noexcept {
    IpAddress net = addr;
    const std::size_t total_bytes = addr.byte_length();
    if (total_bytes == 0) {
        return net;
    }
    const std::size_t max_bits = total_bytes * 8;
    const std::size_t keep_bits =
        prefix_len > max_bits ? max_bits : static_cast<std::size_t>(prefix_len);
    const std::size_t full_bytes = keep_bits / 8;
    const std::size_t rem_bits = keep_bits % 8;

    if (full_bytes < total_bytes) {
        if (rem_bits > 0) {
            const uint8_t mask = static_cast<uint8_t>(0xFFu << (8u - rem_bits));
            net.bytes[full_bytes] &= mask;
            for (std::size_t i = full_bytes + 1; i < total_bytes; ++i) {
                net.bytes[i] = 0;
            }
        } else {
            for (std::size_t i = full_bytes; i < total_bytes; ++i) {
                net.bytes[i] = 0;
            }
        }
    }
    return net;
}

CidrAddress CidrAddress::network_cidr() const noexcept {
    return CidrAddress{network_address(), prefix_len};
}

std::string CidrAddress::to_string() const {
    return addr.to_string() + "/" + std::to_string(prefix_len);
}

common::Result<IpAddress> parse_ip(std::string_view text, int expected_family) {
    if (text.empty() || text.find('\0') != std::string_view::npos) {
        return common::Result<IpAddress>::err(
            EINVAL, "IP address must not be empty or contain NUL");
    }
    if (expected_family != 0 && expected_family != AF_INET &&
        expected_family != AF_INET6) {
        return common::Result<IpAddress>::err(EINVAL,
                                              "unsupported address family");
    }

    const std::string ip_str(text);
    IpAddress out{};

    if (expected_family == 0 || expected_family == AF_INET) {
        struct in_addr v4{};
        if (::inet_pton(AF_INET, ip_str.c_str(), &v4) == 1) {
            out.family = AF_INET;
            std::memcpy(out.bytes.data(), &v4, sizeof(v4));
            return common::Result<IpAddress>::ok(out);
        }
    }
    if (expected_family == 0 || expected_family == AF_INET6) {
        struct in6_addr v6{};
        if (::inet_pton(AF_INET6, ip_str.c_str(), &v6) == 1) {
            out.family = AF_INET6;
            std::memcpy(out.bytes.data(), &v6, sizeof(v6));
            return common::Result<IpAddress>::ok(out);
        }
    }

    return common::Result<IpAddress>::err(
        EINVAL, "invalid IP address: '" + ip_str + "'");
}

common::Result<CidrAddress> parse_cidr(std::string_view text,
                                       int expected_family) {
    const std::size_t slash = text.find('/');
    if (slash == std::string_view::npos || slash == 0 ||
        slash + 1 >= text.size()) {
        return common::Result<CidrAddress>::err(
            EINVAL, "CIDR must be in <address>/<prefix> form: '" +
                        std::string(text) + "'");
    }
    const std::string_view addr_part = text.substr(0, slash);
    const std::string_view prefix_part = text.substr(slash + 1);

    const auto ip_res = parse_ip(addr_part, expected_family);
    if (!ip_res) {
        return common::Result<CidrAddress>::err(ip_res.error());
    }

    const auto prefix_res =
        parse_strict_u32(prefix_part, /*allow_hex=*/false, "CIDR prefix");
    if (!prefix_res) {
        return common::Result<CidrAddress>::err(prefix_res.error());
    }

    const uint32_t max_prefix =
        ip_res.value().family == AF_INET ? 32u : 128u;
    if (prefix_res.value() > max_prefix) {
        return common::Result<CidrAddress>::err(
            ERANGE, "CIDR prefix out of range: '" + std::string(text) + "'");
    }

    return common::Result<CidrAddress>::ok(CidrAddress{
        ip_res.value(), static_cast<uint8_t>(prefix_res.value())});
}

common::Result<uint32_t> parse_fwmark(std::string_view text) {
    const auto val =
        parse_strict_u32(text, /*allow_hex=*/true, "fwmark");
    if (!val) {
        return val;
    }
    if (val.value() == 0u) {
        return common::Result<uint32_t>::err(
            EINVAL, "fwmark must be non-zero");
    }
    return val;
}

common::Result<common::RouteTableId> parse_table_id(std::string_view text) {
    const auto val =
        parse_strict_u32(text, /*allow_hex=*/false, "table ID");
    if (!val) {
        return val;
    }
    if (common::is_reserved_table_id(val.value())) {
        return common::Result<common::RouteTableId>::err(
            EINVAL, "routing table ID is reserved by Linux: " +
                        std::string(text));
    }
    return val;
}

common::Result<uint32_t> parse_rule_priority(std::string_view text) {
    const auto val =
        parse_strict_u32(text, /*allow_hex=*/false, "rule priority");
    if (!val) {
        return val;
    }
    if (val.value() == 0u || val.value() >= common::kMainRulePriority) {
        return common::Result<uint32_t>::err(
            ERANGE, "rule priority must be in [1, 32765]: " +
                        std::string(text));
    }
    return val;
}

common::Result<uint32_t> parse_uid(std::string_view text) {
    return parse_strict_u32(text, /*allow_hex=*/false, "uid");
}

std::string format_hex_u32(uint32_t value) {
    std::ostringstream oss;
    oss << "0x" << std::hex << value;
    return oss.str();
}

}  // namespace jumpup::route
