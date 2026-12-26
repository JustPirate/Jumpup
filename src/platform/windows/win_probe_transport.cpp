#ifdef _WIN32

#include "win_common.hpp"
#include "win_internal.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace jumpup::platform::detail {

namespace {

class WinSocketGuard {
public:
    explicit WinSocketGuard(SOCKET s = INVALID_SOCKET) noexcept : sock_(s) {}
    ~WinSocketGuard() {
        if (sock_ != INVALID_SOCKET) {
            ::closesocket(sock_);
        }
    }
    WinSocketGuard(const WinSocketGuard&) = delete;
    WinSocketGuard& operator=(const WinSocketGuard&) = delete;
    [[nodiscard]] SOCKET get() const noexcept { return sock_; }

private:
    SOCKET sock_;
};

int remaining_ms(std::chrono::steady_clock::time_point deadline) noexcept {
    const auto now = std::chrono::steady_clock::now();
    if (now >= deadline) {
        return 0;
    }
    const auto ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now)
            .count();
    return static_cast<int>(std::clamp<long long>(ms, 1, 600000));
}

double elapsed_ms(std::chrono::steady_clock::time_point start) noexcept {
    return std::chrono::duration<double, std::milli>(
               std::chrono::steady_clock::now() - start)
        .count();
}

common::Result<void> resolve_target_addr(const ProbeTarget& target,
                                         uint16_t port,
                                         sockaddr_storage& out_ss,
                                         int& out_len,
                                         AddressFamily& out_family) {
    std::memset(&out_ss, 0, sizeof(out_ss));
    const std::string host_str(target.host);

    if (target.family != AddressFamily::IPv6) {
        sockaddr_in sa4{};
        if (::inet_pton(AF_INET, host_str.c_str(), &sa4.sin_addr) == 1) {
            sa4.sin_family = AF_INET;
            sa4.sin_port = ::htons(port);
            std::memcpy(&out_ss, &sa4, sizeof(sa4));
            out_len = static_cast<int>(sizeof(sa4));
            out_family = AddressFamily::IPv4;
            return common::Result<void>::ok();
        }
    }
    if (target.family != AddressFamily::IPv4) {
        sockaddr_in6 sa6{};
        if (::inet_pton(AF_INET6, host_str.c_str(), &sa6.sin6_addr) == 1) {
            sa6.sin6_family = AF_INET6;
            sa6.sin6_port = ::htons(port);
            std::memcpy(&out_ss, &sa6, sizeof(sa6));
            out_len = static_cast<int>(sizeof(sa6));
            out_family = AddressFamily::IPv6;
            return common::Result<void>::ok();
        }
    }

    addrinfo hints{};
    hints.ai_family = (target.family == AddressFamily::IPv4)
                          ? AF_INET
                          : ((target.family == AddressFamily::IPv6) ? AF_INET6
                                                                    : AF_UNSPEC);
    hints.ai_socktype =
        (target.protocol == ProbeProtocol::DnsUdp) ? SOCK_DGRAM : SOCK_STREAM;

    const std::string port_str = std::to_string(port);
    addrinfo* res = nullptr;
    const int gai = ::getaddrinfo(host_str.c_str(), port_str.c_str(), &hints, &res);
    if (gai != 0 || res == nullptr) {
        if (res != nullptr) {
            ::freeaddrinfo(res);
        }
        return common::Result<void>::err(
            EINVAL, "getaddrinfo failed for probe target");
    }
    std::memcpy(&out_ss, res->ai_addr, res->ai_addrlen);
    out_len = static_cast<int>(res->ai_addrlen);
    out_family =
        (res->ai_family == AF_INET6) ? AddressFamily::IPv6 : AddressFamily::IPv4;
    ::freeaddrinfo(res);
    return common::Result<void>::ok();
}

common::Result<std::vector<uint8_t>> build_dns_query(std::string_view qname,
                                                     uint16_t txid) {
    if (qname.empty() || qname.size() > 253u) {
        return common::Result<std::vector<uint8_t>>::err(
            EINVAL, "invalid DNS query name length");
    }
    std::vector<uint8_t> pkt;
    pkt.reserve(32 + qname.size());
    pkt.push_back(static_cast<uint8_t>((txid >> 8) & 0xFFu));
    pkt.push_back(static_cast<uint8_t>(txid & 0xFFu));
    pkt.push_back(0x01u);
    pkt.push_back(0x00u);
    pkt.push_back(0x00u);
    pkt.push_back(0x01u);
    pkt.push_back(0x00u);
    pkt.push_back(0x00u);
    pkt.push_back(0x00u);
    pkt.push_back(0x00u);
    pkt.push_back(0x00u);
    pkt.push_back(0x00u);

    std::size_t pos = 0;
    while (pos < qname.size()) {
        const std::size_t dot = qname.find('.', pos);
        const std::size_t end =
            (dot == std::string_view::npos) ? qname.size() : dot;
        const std::size_t label_len = end - pos;
        if (label_len == 0u || label_len > 63u) {
            return common::Result<std::vector<uint8_t>>::err(
                EINVAL, "invalid DNS label length");
        }
        pkt.push_back(static_cast<uint8_t>(label_len));
        for (std::size_t i = pos; i < end; ++i) {
            pkt.push_back(static_cast<uint8_t>(qname[i]));
        }
        pos = (dot == std::string_view::npos) ? qname.size() : (dot + 1u);
    }
    pkt.push_back(0x00u);
    pkt.push_back(0x00u);
    pkt.push_back(0x01u);
    pkt.push_back(0x00u);
    pkt.push_back(0x01u);
    return common::Result<std::vector<uint8_t>>::ok(std::move(pkt));
}

uint16_t parse_http_status_line(std::string_view resp) noexcept {
    const std::size_t space = resp.find(' ');
    if (space == std::string_view::npos || space + 4 > resp.size() ||
        resp.rfind("HTTP/", 0) != 0) {
        return 0;
    }
    uint16_t code = 0;
    const char* start = resp.data() + space + 1;
    const auto [ptr, ec] = std::from_chars(start, start + 3, code, 10);
    if (ec != std::errc{} || ptr != start + 3) {
        return 0;
    }
    return code;
}

class WinProbeTransport final : public IProbeTransport {
public:
    WinProbeTransport() {
        auto b = create_win_socket_binder();
        if (b) {
            binder_ = std::move(b.value());
        }
    }

    common::Result<ProbeSample> probe(const ProbeTarget& target,
                                      std::string_view iface_native_id,
                                      uint32_t fwmark,
                                      std::chrono::milliseconds timeout,
                                      std::string_view source_ip) override {
        if (const auto wsa = win::ensure_winsock_initialized(); !wsa) {
            return common::Result<ProbeSample>::err(wsa.error());
        }
        if (target.host.empty()) {
            return common::Result<ProbeSample>::err(
                EINVAL, "probe target host must not be empty");
        }
        if (timeout.count() <= 0) {
            return common::Result<ProbeSample>::err(
                EINVAL, "probe timeout must be positive");
        }
        if (!iface_native_id.empty()) {
            const auto valid =
                validate_native_id(iface_native_id, PlatformOs::Windows);
            if (!valid) {
                return common::Result<ProbeSample>::err(valid.error());
            }
        }

        uint16_t port = target.port;
        if (port == 0u) {
            switch (target.protocol) {
                case ProbeProtocol::HttpHead:
                case ProbeProtocol::HttpGet:
                    port = 80u;
                    break;
                case ProbeProtocol::DnsUdp:
                    port = 53u;
                    break;
                case ProbeProtocol::IcmpEcho:
                    port = 0u;
                    break;
                case ProbeProtocol::TcpConnect:
                    return common::Result<ProbeSample>::err(
                        EINVAL, "TcpConnect probe requires non-zero port");
            }
        }

        sockaddr_storage ss{};
        int ss_len = 0;
        AddressFamily resolved_family = AddressFamily::IPv4;
        const auto res =
            resolve_target_addr(target, port, ss, ss_len, resolved_family);
        if (!res) {
            return common::Result<ProbeSample>::err(res.error());
        }

        const auto start = std::chrono::steady_clock::now();
        const auto deadline = start + timeout;

        if (target.protocol == ProbeProtocol::IcmpEcho) {
            return run_icmp_probe(resolved_family, ss, iface_native_id,
                                  source_ip, timeout, start);
        }

        const int af =
            (resolved_family == AddressFamily::IPv6) ? AF_INET6 : AF_INET;
        const int sock_type = (target.protocol == ProbeProtocol::DnsUdp)
                                  ? SOCK_DGRAM
                                  : SOCK_STREAM;
        WinSocketGuard sock(::socket(af, sock_type, 0));
        if (sock.get() == INVALID_SOCKET) {
            const DWORD werr = static_cast<DWORD>(::WSAGetLastError());
            return common::Result<ProbeSample>::err(
                win::win32_error_to_errno(werr), "socket(probe) failed");
        }

        if (binder_ && (!iface_native_id.empty() || !source_ip.empty())) {
            const auto bres = binder_->bind_socket_to_interface(
                static_cast<NativeSocket>(sock.get()), resolved_family,
                iface_native_id, fwmark, source_ip);
            if (!bres) {
                return common::Result<ProbeSample>::err(bres.error());
            }
        }

        u_long nonblock = 1;
        if (::ioctlsocket(sock.get(), FIONBIO, &nonblock) != 0) {
            const DWORD werr = static_cast<DWORD>(::WSAGetLastError());
            return common::Result<ProbeSample>::err(
                win::win32_error_to_errno(werr), "ioctlsocket(FIONBIO) failed");
        }

        if (target.protocol == ProbeProtocol::DnsUdp) {
            return run_dns_probe(sock.get(), target.dns_qname, ss, ss_len,
                                 start, deadline);
        }

        if (::connect(sock.get(), reinterpret_cast<const sockaddr*>(&ss),
                      ss_len) != 0) {
            const int werr = ::WSAGetLastError();
            if (werr != WSAEWOULDBLOCK && werr != WSAEINPROGRESS) {
                ProbeSample s{};
                s.success = false;
                s.rtt_ms = elapsed_ms(start);
                s.err_no = win::win32_error_to_errno(static_cast<DWORD>(werr));
                s.error_message = "Winsock connect failed";
                s.timestamp = std::chrono::steady_clock::now();
                return common::Result<ProbeSample>::ok(std::move(s));
            }
            WSAPOLLFD pfd{};
            pfd.fd = sock.get();
            pfd.events = POLLOUT;
            const int pr = ::WSAPoll(&pfd, 1, remaining_ms(deadline));
            if (pr <= 0) {
                ProbeSample s{};
                s.success = false;
                s.rtt_ms = elapsed_ms(start);
                s.err_no = (pr == 0) ? ETIMEDOUT
                                     : win::win32_error_to_errno(
                                           static_cast<DWORD>(
                                               ::WSAGetLastError()));
                s.error_message =
                    (pr == 0) ? "probe connect timeout" : "WSAPoll failed";
                s.timestamp = std::chrono::steady_clock::now();
                return common::Result<ProbeSample>::ok(std::move(s));
            }
            int so_err = 0;
            int opt_len = sizeof(so_err);
            ::getsockopt(sock.get(), SOL_SOCKET, SO_ERROR,
                         reinterpret_cast<char*>(&so_err), &opt_len);
            if (so_err != 0 || (pfd.revents & POLLERR) != 0) {
                ProbeSample s{};
                s.success = false;
                s.rtt_ms = elapsed_ms(start);
                s.err_no = win::win32_error_to_errno(
                    static_cast<DWORD>(so_err != 0 ? so_err : WSAECONNREFUSED));
                s.error_message = "probe connect SO_ERROR";
                s.timestamp = std::chrono::steady_clock::now();
                return common::Result<ProbeSample>::ok(std::move(s));
            }
        }

        if (target.protocol == ProbeProtocol::TcpConnect) {
            ProbeSample s{};
            s.success = true;
            s.rtt_ms = elapsed_ms(start);
            s.timestamp = std::chrono::steady_clock::now();
            return common::Result<ProbeSample>::ok(std::move(s));
        }

        return run_http_probe(sock.get(), target, start, deadline);
    }

private:
    common::Result<ProbeSample> run_icmp_probe(
        AddressFamily family,
        const sockaddr_storage& dst_ss,
        std::string_view iface_native_id,
        std::string_view source_ip,
        std::chrono::milliseconds timeout,
        std::chrono::steady_clock::time_point start) {
        const DWORD timeout_ms =
            static_cast<DWORD>(std::clamp<long long>(timeout.count(), 1, 600000));
        char payload[16] = "JumpUpProbe";

        auto resolve_iface_source =
            [&](ADDRESS_FAMILY af, IN_ADDR* out_v4,
                IN6_ADDR* out_v6) -> common::Result<bool> {
            if (iface_native_id.empty()) {
                return common::Result<bool>::ok(false);
            }
            const auto luid_res = win::guid_string_to_luid(iface_native_id);
            if (!luid_res) {
                return common::Result<bool>::err(luid_res.error());
            }
            PMIB_UNICASTIPADDRESS_TABLE table = nullptr;
            const NETIO_STATUS st =
                ::GetUnicastIpAddressTable(af, &table);
            if (st != NO_ERROR || table == nullptr) {
                return common::Result<bool>::err(
                    win::win32_error_to_errno(st),
                    "GetUnicastIpAddressTable failed");
            }
            struct TableGuard {
                PMIB_UNICASTIPADDRESS_TABLE ptr;
                ~TableGuard() {
                    if (ptr != nullptr) {
                        ::FreeMibTable(ptr);
                    }
                }
            } guard{table};
            for (ULONG i = 0; i < table->NumEntries; ++i) {
                const auto& row = table->Table[i];
                if (row.InterfaceLuid.Value != luid_res.value().Value ||
                    row.Address.si_family != af ||
                    row.DadState != IpDadStatePreferred) {
                    continue;
                }
                if (af == AF_INET && out_v4 != nullptr) {
                    *out_v4 = row.Address.Ipv4.sin_addr;
                    return common::Result<bool>::ok(true);
                }
                if (af == AF_INET6 && out_v6 != nullptr) {
                    if (IN6_IS_ADDR_LINKLOCAL(&row.Address.Ipv6.sin6_addr)) {
                        continue;
                    }
                    *out_v6 = row.Address.Ipv6.sin6_addr;
                    return common::Result<bool>::ok(true);
                }
            }
            return common::Result<bool>::err(
                EADDRNOTAVAIL,
                "interface has no matching preferred address for ICMP probe");
        };

        if (family == AddressFamily::IPv4) {
            IPAddr src_addr = 0;
            if (!source_ip.empty()) {
                in_addr sa4{};
                const std::string src_str(source_ip);
                if (::inet_pton(AF_INET, src_str.c_str(), &sa4) != 1) {
                    return common::Result<ProbeSample>::err(
                        EINVAL,
                        "ICMPv4 probe source_ip is not a valid IPv4 address");
                }
                src_addr = sa4.s_addr;
            } else if (!iface_native_id.empty()) {
                in_addr sa4{};
                const auto found = resolve_iface_source(AF_INET, &sa4, nullptr);
                if (!found) {
                    return common::Result<ProbeSample>::err(found.error());
                }
                src_addr = sa4.s_addr;
            }

            HANDLE h = ::IcmpCreateFile();
            if (h == INVALID_HANDLE_VALUE) {
                return common::Result<ProbeSample>::err(
                    win::win32_error_to_errno(::GetLastError()),
                    "IcmpCreateFile failed");
            }
            struct IcmpGuard {
                HANDLE handle;
                ~IcmpGuard() { ::IcmpCloseHandle(handle); }
            } guard{h};

            const auto* dst4 = reinterpret_cast<const sockaddr_in*>(&dst_ss);
            // Include 2 * sizeof(ULONG_PTR) padding for kernel IO_STATUS_BLOCK
            // without requiring <winternl.h>.
            const DWORD reply_sz = static_cast<DWORD>(
                sizeof(ICMP_ECHO_REPLY) + sizeof(payload) + 8 +
                sizeof(ULONG_PTR) * 2u);
            std::vector<uint8_t> reply_buf(reply_sz, 0u);

            const DWORD replies = ::IcmpSendEcho2Ex(
                h, nullptr, nullptr, nullptr, src_addr, dst4->sin_addr.s_addr,
                payload, static_cast<WORD>(sizeof(payload)), nullptr,
                reply_buf.data(), reply_sz, timeout_ms);
            if (replies > 0) {
                const auto* r =
                    reinterpret_cast<const ICMP_ECHO_REPLY*>(reply_buf.data());
                if (r->Status == IP_SUCCESS) {
                    ProbeSample s{};
                    s.success = true;
                    s.rtt_ms = static_cast<double>(r->RoundTripTime);
                    s.timestamp = std::chrono::steady_clock::now();
                    return common::Result<ProbeSample>::ok(std::move(s));
                }
            }
            ProbeSample s{};
            s.success = false;
            s.rtt_ms = elapsed_ms(start);
            s.err_no = win::win32_error_to_errno(::GetLastError());
            s.error_message = "IcmpSendEcho2Ex failed or timed out";
            s.timestamp = std::chrono::steady_clock::now();
            return common::Result<ProbeSample>::ok(std::move(s));
        }

        sockaddr_in6 src6{};
        src6.sin6_family = AF_INET6;
        if (!source_ip.empty()) {
            const std::string src_str(source_ip);
            if (::inet_pton(AF_INET6, src_str.c_str(), &src6.sin6_addr) != 1) {
                return common::Result<ProbeSample>::err(
                    EINVAL,
                    "ICMPv6 probe source_ip is not a valid IPv6 address");
            }
        } else if (!iface_native_id.empty()) {
            const auto found =
                resolve_iface_source(AF_INET6, nullptr, &src6.sin6_addr);
            if (!found) {
                return common::Result<ProbeSample>::err(found.error());
            }
        }

        HANDLE h6 = ::Icmp6CreateFile();
        if (h6 == INVALID_HANDLE_VALUE) {
            return common::Result<ProbeSample>::err(
                win::win32_error_to_errno(::GetLastError()),
                "Icmp6CreateFile failed");
        }
        struct Icmp6Guard {
            HANDLE handle;
            ~Icmp6Guard() { ::IcmpCloseHandle(handle); }
        } guard6{h6};

        sockaddr_in6 dst6{};
        std::memcpy(&dst6, &dst_ss, sizeof(dst6));

        const DWORD reply_sz = static_cast<DWORD>(
            sizeof(ICMPV6_ECHO_REPLY) + sizeof(payload) + 8 +
            sizeof(ULONG_PTR) * 2u);
        std::vector<uint8_t> reply_buf(reply_sz, 0u);
        const DWORD replies = ::Icmp6SendEcho2(
            h6, nullptr, nullptr, nullptr, &src6, &dst6, payload,
            static_cast<WORD>(sizeof(payload)), nullptr, reply_buf.data(),
            reply_sz, timeout_ms);
        if (replies > 0 &&
            ::Icmp6ParseReplies(reply_buf.data(), reply_sz) > 0) {
            const auto* r6 =
                reinterpret_cast<const ICMPV6_ECHO_REPLY*>(reply_buf.data());
            if (r6->Status == IP_SUCCESS) {
                ProbeSample s{};
                s.success = true;
                s.rtt_ms = static_cast<double>(r6->RoundTripTime);
                s.timestamp = std::chrono::steady_clock::now();
                return common::Result<ProbeSample>::ok(std::move(s));
            }
        }
        ProbeSample s{};
        s.success = false;
        s.rtt_ms = elapsed_ms(start);
        s.err_no = win::win32_error_to_errno(::GetLastError());
        s.error_message = "Icmp6SendEcho2 failed or timed out";
        s.timestamp = std::chrono::steady_clock::now();
        return common::Result<ProbeSample>::ok(std::move(s));
    }

    common::Result<ProbeSample> run_http_probe(
        SOCKET s,
        const ProbeTarget& target,
        std::chrono::steady_clock::time_point start,
        std::chrono::steady_clock::time_point deadline) {
        const char* method =
            (target.protocol == ProbeProtocol::HttpHead) ? "HEAD" : "GET";
        const std::string path = target.path.empty() ? "/" : target.path;
        std::string req;
        req.append(method);
        req.push_back(' ');
        req.append(path);
        req.append(" HTTP/1.1\r\nHost: ");
        req.append(target.host);
        req.append("\r\nUser-Agent: JumpUp/0.1\r\nConnection: close\r\n\r\n");

        std::size_t sent = 0;
        while (sent < req.size()) {
            const int n = ::send(s, req.data() + sent,
                                 static_cast<int>(req.size() - sent), 0);
            if (n > 0) {
                sent += static_cast<std::size_t>(n);
                continue;
            }
            const int werr = ::WSAGetLastError();
            if (werr == WSAEWOULDBLOCK) {
                WSAPOLLFD pfd{};
                pfd.fd = s;
                pfd.events = POLLOUT;
                if (::WSAPoll(&pfd, 1, remaining_ms(deadline)) <= 0) {
                    ProbeSample sample{};
                    sample.success = false;
                    sample.rtt_ms = elapsed_ms(start);
                    sample.err_no = ETIMEDOUT;
                    sample.error_message = "HTTP probe send timeout";
                    sample.timestamp = std::chrono::steady_clock::now();
                    return common::Result<ProbeSample>::ok(std::move(sample));
                }
                continue;
            }
            ProbeSample sample{};
            sample.success = false;
            sample.rtt_ms = elapsed_ms(start);
            sample.err_no = win::win32_error_to_errno(static_cast<DWORD>(werr));
            sample.error_message = "HTTP probe send failed";
            sample.timestamp = std::chrono::steady_clock::now();
            return common::Result<ProbeSample>::ok(std::move(sample));
        }

        std::string resp;
        char buf[1024]{};
        while (resp.size() < 4096u) {
            WSAPOLLFD pfd{};
            pfd.fd = s;
            pfd.events = POLLIN;
            const int pr = ::WSAPoll(&pfd, 1, remaining_ms(deadline));
            if (pr <= 0) {
                ProbeSample sample{};
                sample.success = false;
                sample.rtt_ms = elapsed_ms(start);
                sample.err_no = ETIMEDOUT;
                sample.error_message = "HTTP probe recv timeout";
                sample.timestamp = std::chrono::steady_clock::now();
                return common::Result<ProbeSample>::ok(std::move(sample));
            }
            const int nr = ::recv(s, buf, sizeof(buf), 0);
            if (nr > 0) {
                resp.append(buf, static_cast<std::size_t>(nr));
                if (resp.find("\r\n") != std::string::npos ||
                    resp.find('\n') != std::string::npos) {
                    break;
                }
                continue;
            }
            if (nr == 0) {
                break;
            }
            const int werr = ::WSAGetLastError();
            if (werr == WSAEWOULDBLOCK) {
                continue;
            }
            break;
        }

        const uint16_t status = parse_http_status_line(resp);
        ProbeSample sample{};
        sample.rtt_ms = elapsed_ms(start);
        sample.http_status = status;
        sample.timestamp = std::chrono::steady_clock::now();
        sample.success = (status >= 200u && status < 400u);
        if (!sample.success) {
            sample.err_no = EPROTO;
            sample.error_message = status > 0u
                                       ? ("HTTP status " + std::to_string(status))
                                       : "malformed HTTP response";
        }
        return common::Result<ProbeSample>::ok(std::move(sample));
    }

    common::Result<ProbeSample> run_dns_probe(
        SOCKET s,
        std::string_view qname,
        const sockaddr_storage& ss,
        int ss_len,
        std::chrono::steady_clock::time_point start,
        std::chrono::steady_clock::time_point deadline) {
        const uint16_t txid = static_cast<uint16_t>(
            txid_seq_.fetch_add(1, std::memory_order_relaxed));
        const auto pkt_res =
            build_dns_query(qname.empty() ? "example.com" : qname, txid);
        if (!pkt_res) {
            return common::Result<ProbeSample>::err(pkt_res.error());
        }
        if (::connect(s, reinterpret_cast<const sockaddr*>(&ss), ss_len) != 0) {
            const int werr = ::WSAGetLastError();
            ProbeSample sample{};
            sample.success = false;
            sample.rtt_ms = elapsed_ms(start);
            sample.err_no = win::win32_error_to_errno(static_cast<DWORD>(werr));
            sample.error_message = "DNS UDP connect failed";
            sample.timestamp = std::chrono::steady_clock::now();
            return common::Result<ProbeSample>::ok(std::move(sample));
        }
        const auto& pkt = pkt_res.value();
        if (::send(s, reinterpret_cast<const char*>(pkt.data()),
                   static_cast<int>(pkt.size()), 0) < 0) {
            const int werr = ::WSAGetLastError();
            ProbeSample sample{};
            sample.success = false;
            sample.rtt_ms = elapsed_ms(start);
            sample.err_no = win::win32_error_to_errno(static_cast<DWORD>(werr));
            sample.error_message = "DNS UDP send failed";
            sample.timestamp = std::chrono::steady_clock::now();
            return common::Result<ProbeSample>::ok(std::move(sample));
        }

        uint8_t rx[512]{};
        while (true) {
            WSAPOLLFD pfd{};
            pfd.fd = s;
            pfd.events = POLLIN;
            const int pr = ::WSAPoll(&pfd, 1, remaining_ms(deadline));
            if (pr <= 0) {
                ProbeSample sample{};
                sample.success = false;
                sample.rtt_ms = elapsed_ms(start);
                sample.err_no = ETIMEDOUT;
                sample.error_message = "DNS UDP probe timeout";
                sample.timestamp = std::chrono::steady_clock::now();
                return common::Result<ProbeSample>::ok(std::move(sample));
            }
            const int nr = ::recv(s, reinterpret_cast<char*>(rx), sizeof(rx), 0);
            if (nr < 0) {
                const int werr = ::WSAGetLastError();
                if (werr == WSAEWOULDBLOCK) {
                    continue;
                }
                ProbeSample sample{};
                sample.success = false;
                sample.rtt_ms = elapsed_ms(start);
                sample.err_no =
                    win::win32_error_to_errno(static_cast<DWORD>(werr));
                sample.error_message = "DNS UDP recv failed";
                sample.timestamp = std::chrono::steady_clock::now();
                return common::Result<ProbeSample>::ok(std::move(sample));
            }
            if (nr >= 12) {
                const uint16_t rx_txid = static_cast<uint16_t>(
                    (static_cast<uint16_t>(rx[0]) << 8) | rx[1]);
                if (rx_txid == txid && (rx[2] & 0x80u) != 0u) {
                    ProbeSample sample{};
                    sample.success = true;
                    sample.rtt_ms = elapsed_ms(start);
                    sample.timestamp = std::chrono::steady_clock::now();
                    return common::Result<ProbeSample>::ok(std::move(sample));
                }
            }
        }
    }

    std::unique_ptr<ISocketBinder> binder_{};
    std::atomic<uint16_t> txid_seq_{1};
};

}  // namespace

common::Result<std::unique_ptr<IProbeTransport>> create_win_probe_transport() {
    if (const auto wsa = win::ensure_winsock_initialized(); !wsa) {
        return common::Result<std::unique_ptr<IProbeTransport>>::err(
            wsa.error());
    }
    return common::Result<std::unique_ptr<IProbeTransport>>::ok(
        std::make_unique<WinProbeTransport>());
}

}  // namespace jumpup::platform::detail

#endif  // _WIN32
