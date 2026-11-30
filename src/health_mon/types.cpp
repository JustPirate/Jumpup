#include "jumpup/health_mon/types.hpp"

#include <cctype>
#include <charconv>
#include <string>
#include <system_error>

namespace jumpup::health_mon {

namespace {

std::string_view trim_view(std::string_view sv) noexcept {
    while (!sv.empty() &&
           std::isspace(static_cast<unsigned char>(sv.front())) != 0) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() &&
           std::isspace(static_cast<unsigned char>(sv.back())) != 0) {
        sv.remove_suffix(1);
    }
    return sv;
}

std::string to_lower_copy(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (const char ch : sv) {
        out.push_back(static_cast<char>(
            std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

bool is_ipv4_literal(std::string_view s) noexcept {
    if (s.empty()) {
        return false;
    }
    int parts = 0;
    std::size_t pos = 0;
    while (pos <= s.size()) {
        const std::size_t dot = s.find('.', pos);
        const std::string_view part =
            (dot == std::string_view::npos)
                ? s.substr(pos)
                : s.substr(pos, dot - pos);
        if (part.empty() || part.size() > 3u) {
            return false;
        }
        for (const char ch : part) {
            if (ch < '0' || ch > '9') {
                return false;
            }
        }
        if (part.size() > 1u && part.front() == '0') {
            return false;
        }
        unsigned int val = 0;
        const auto [ptr, ec] =
            std::from_chars(part.data(), part.data() + part.size(), val);
        if (ec != std::errc{} || ptr != part.data() + part.size() ||
            val > 255u) {
            return false;
        }
        ++parts;
        if (dot == std::string_view::npos) {
            break;
        }
        pos = dot + 1u;
    }
    return parts == 4;
}

bool is_ipv6_literal(std::string_view s) noexcept {
    if (s.size() < 2u || s.find(':') == std::string_view::npos) {
        return false;
    }
    const std::size_t pct = s.find('%');
    const std::string_view addr =
        (pct == std::string_view::npos) ? s : s.substr(0, pct);
    if (addr.empty()) {
        return false;
    }
    for (const char ch : addr) {
        const bool is_hex = (ch >= '0' && ch <= '9') ||
                            (ch >= 'a' && ch <= 'f') ||
                            (ch >= 'A' && ch <= 'F');
        if (!is_hex && ch != ':' && ch != '.') {
            return false;
        }
    }
    return true;
}

platform::AddressFamily detect_host_family(std::string_view host) noexcept {
    if (is_ipv4_literal(host)) {
        return platform::AddressFamily::IPv4;
    }
    if (is_ipv6_literal(host)) {
        return platform::AddressFamily::IPv6;
    }
    return platform::AddressFamily::Any;
}

common::Result<uint16_t> parse_port(std::string_view sv) {
    if (sv.empty()) {
        return common::Result<uint16_t>::err(
            std::errc::invalid_argument, "probe target port must not be empty");
    }
    for (const char ch : sv) {
        if (ch < '0' || ch > '9') {
            return common::Result<uint16_t>::err(
                std::errc::invalid_argument, "invalid probe target port");
        }
    }
    uint32_t port = 0;
    const auto [ptr, ec] =
        std::from_chars(sv.data(), sv.data() + sv.size(), port);
    if (ec != std::errc{} || ptr != sv.data() + sv.size() || port == 0u ||
        port > 65535u) {
        return common::Result<uint16_t>::err(
            std::errc::invalid_argument,
            "probe target port must be in 1..65535");
    }
    return common::Result<uint16_t>::ok(static_cast<uint16_t>(port));
}

common::Result<std::pair<std::string, std::optional<uint16_t>>> split_host_port(
    std::string_view authority) {
    if (authority.empty()) {
        return common::Result<std::pair<std::string, std::optional<uint16_t>>>::
            err(std::errc::invalid_argument, "probe target host is empty");
    }

    if (authority.front() == '[') {
        const std::size_t close = authority.find(']');
        if (close == std::string_view::npos || close == 1u) {
            return common::Result<
                std::pair<std::string, std::optional<uint16_t>>>::
                err(std::errc::invalid_argument,
                    "malformed bracketed IPv6 host");
        }
        std::string host(authority.substr(1u, close - 1u));
        std::string_view rest = authority.substr(close + 1u);
        if (rest.empty()) {
            return common::Result<
                std::pair<std::string, std::optional<uint16_t>>>::
                ok({std::move(host), std::nullopt});
        }
        if (rest.front() != ':') {
            return common::Result<
                std::pair<std::string, std::optional<uint16_t>>>::
                err(std::errc::invalid_argument,
                    "unexpected trailing characters after IPv6 host");
        }
        const auto port_res = parse_port(rest.substr(1u));
        if (!port_res) {
            return common::Result<
                std::pair<std::string, std::optional<uint16_t>>>::
                err(port_res.error());
        }
        return common::Result<std::pair<std::string, std::optional<uint16_t>>>::
            ok({std::move(host), port_res.value()});
    }

    const std::size_t first_colon = authority.find(':');
    if (first_colon == std::string_view::npos) {
        return common::Result<std::pair<std::string, std::optional<uint16_t>>>::
            ok({std::string(authority), std::nullopt});
    }

    const std::size_t second_colon = authority.find(':', first_colon + 1u);
    if (second_colon != std::string_view::npos) {
        // Unbracketed IPv6 literal without port.
        if (!is_ipv6_literal(authority)) {
            return common::Result<
                std::pair<std::string, std::optional<uint16_t>>>::
                err(std::errc::invalid_argument,
                    "ambiguous colons in probe target");
        }
        return common::Result<std::pair<std::string, std::optional<uint16_t>>>::
            ok({std::string(authority), std::nullopt});
    }

    std::string host(authority.substr(0u, first_colon));
    if (host.empty()) {
        return common::Result<std::pair<std::string, std::optional<uint16_t>>>::
            err(std::errc::invalid_argument, "probe target host is empty");
    }
    const auto port_res = parse_port(authority.substr(first_colon + 1u));
    if (!port_res) {
        return common::Result<std::pair<std::string, std::optional<uint16_t>>>::
            err(port_res.error());
    }
    return common::Result<std::pair<std::string, std::optional<uint16_t>>>::ok(
        {std::move(host), port_res.value()});
}

platform::ProbeProtocol protocol_for_bare_port(uint16_t port) noexcept {
    if (port == 53u) {
        return platform::ProbeProtocol::DnsUdp;
    }
    if (port == 80u || port == 8080u || port == 19010u) {
        return platform::ProbeProtocol::HttpGet;
    }
    return platform::ProbeProtocol::TcpConnect;
}

}  // namespace

common::Result<platform::ProbeTarget> parse_probe_target_spec(
    std::string_view spec) {
    spec = trim_view(spec);
    if (spec.empty()) {
        return common::Result<platform::ProbeTarget>::err(
            std::errc::invalid_argument, "probe target spec must not be empty");
    }
    for (const char ch : spec) {
        if (std::isspace(static_cast<unsigned char>(ch)) != 0) {
            return common::Result<platform::ProbeTarget>::err(
                std::errc::invalid_argument,
                "probe target spec must not contain whitespace");
        }
    }

    platform::ProbeTarget out{};
    const std::size_t scheme_pos = spec.find("://");
    if (scheme_pos != std::string_view::npos) {
        const std::string scheme = to_lower_copy(spec.substr(0u, scheme_pos));
        std::string_view remainder = spec.substr(scheme_pos + 3u);
        if (remainder.empty()) {
            return common::Result<platform::ProbeTarget>::err(
                std::errc::invalid_argument,
                "probe target host must not be empty");
        }

        std::string_view authority = remainder;
        std::string_view tail{};
        if (const std::size_t slash = remainder.find('/');
            slash != std::string_view::npos) {
            authority = remainder.substr(0u, slash);
            tail = remainder.substr(slash);
        }

        const auto hp_res = split_host_port(authority);
        if (!hp_res) {
            return common::Result<platform::ProbeTarget>::err(hp_res.error());
        }
        out.host = hp_res.value().first;
        const std::optional<uint16_t> port_opt = hp_res.value().second;
        out.family = detect_host_family(out.host);

        if (scheme == "http" || scheme == "httpget") {
            out.protocol = platform::ProbeProtocol::HttpGet;
            out.port = port_opt.value_or(80u);
            out.path = tail.empty() ? "/" : std::string(tail);
        } else if (scheme == "httphead") {
            out.protocol = platform::ProbeProtocol::HttpHead;
            out.port = port_opt.value_or(80u);
            out.path = tail.empty() ? "/" : std::string(tail);
        } else if (scheme == "https") {
            out.protocol = platform::ProbeProtocol::TcpConnect;
            out.port = port_opt.value_or(443u);
        } else if (scheme == "tcp") {
            if (!port_opt.has_value()) {
                return common::Result<platform::ProbeTarget>::err(
                    std::errc::invalid_argument,
                    "tcp:// probe target requires explicit port");
            }
            out.protocol = platform::ProbeProtocol::TcpConnect;
            out.port = *port_opt;
        } else if (scheme == "dns") {
            out.protocol = platform::ProbeProtocol::DnsUdp;
            out.port = port_opt.value_or(53u);
            if (tail.size() > 1u) {
                out.dns_qname = std::string(tail.substr(1u));
            }
        } else if (scheme == "icmp") {
            if (port_opt.has_value()) {
                return common::Result<platform::ProbeTarget>::err(
                    std::errc::invalid_argument,
                    "icmp:// probe target must not specify a port");
            }
            out.protocol = platform::ProbeProtocol::IcmpEcho;
            out.port = 0u;
        } else {
            return common::Result<platform::ProbeTarget>::err(
                std::errc::invalid_argument,
                "unsupported probe target scheme: " + scheme);
        }
        return common::Result<platform::ProbeTarget>::ok(std::move(out));
    }

    const auto hp_res = split_host_port(spec);
    if (!hp_res) {
        return common::Result<platform::ProbeTarget>::err(hp_res.error());
    }
    out.host = hp_res.value().first;
    out.family = detect_host_family(out.host);
    if (hp_res.value().second.has_value()) {
        out.port = *hp_res.value().second;
        out.protocol = protocol_for_bare_port(out.port);
    } else {
        out.protocol = platform::ProbeProtocol::IcmpEcho;
        out.port = 0u;
    }

    return common::Result<platform::ProbeTarget>::ok(std::move(out));
}

}  // namespace jumpup::health_mon
