#include "linux_internal.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <atomic>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/ip_icmp.h>
#include <netinet/icmp6.h>
#include <poll.h>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

namespace jumpup::platform::detail {

namespace {

class SocketGuard {
public:
    explicit SocketGuard(int fd = -1) noexcept : fd_(fd) {}
    ~SocketGuard() {
        if (fd_ >= 0) {
            ::close(fd_);
        }
    }
    SocketGuard(const SocketGuard&) = delete;
    SocketGuard& operator=(const SocketGuard&) = delete;
    [[nodiscard]] int get() const noexcept { return fd_; }

private:
    int fd_;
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
                                         struct sockaddr_storage& out_ss,
                                         socklen_t& out_len,
                                         AddressFamily& out_family) {
    std::memset(&out_ss, 0, sizeof(out_ss));
    const std::string host_str(target.host);

    if (target.family != AddressFamily::IPv6) {
        struct sockaddr_in sa4 {};
        if (::inet_pton(AF_INET, host_str.c_str(), &sa4.sin_addr) == 1) {
            sa4.sin_family = AF_INET;
            sa4.sin_port = htons(port);
            std::memcpy(&out_ss, &sa4, sizeof(sa4));
            out_len = sizeof(sa4);
            out_family = AddressFamily::IPv4;
            return common::Result<void>::ok();
        }
    }

    if (target.family != AddressFamily::IPv4) {
        struct sockaddr_in6 sa6 {};
        if (::inet_pton(AF_INET6, host_str.c_str(), &sa6.sin6_addr) == 1) {
            sa6.sin6_family = AF_INET6;
            sa6.sin6_port = htons(port);
            std::memcpy(&out_ss, &sa6, sizeof(sa6));
            out_len = sizeof(sa6);
            out_family = AddressFamily::IPv6;
            return common::Result<void>::ok();
        }
    }

    struct addrinfo hints {};
    hints.ai_family = (target.family == AddressFamily::IPv4)
                          ? AF_INET
                          : ((target.family == AddressFamily::IPv6) ? AF_INET6
                                                                    : AF_UNSPEC);
    hints.ai_socktype =
        (target.protocol == ProbeProtocol::DnsUdp) ? SOCK_DGRAM : SOCK_STREAM;

    const std::string port_str = std::to_string(port);
    struct addrinfo* res = nullptr;
    const int gai = ::getaddrinfo(host_str.c_str(), port_str.c_str(), &hints, &res);
    if (gai != 0 || res == nullptr) {
        if (res != nullptr) {
            ::freeaddrinfo(res);
        }
        return common::Result<void>::err(
            EINVAL, std::string("failed to resolve probe target host: ") +
                        ::gai_strerror(gai));
    }

    std::memcpy(&out_ss, res->ai_addr, res->ai_addrlen);
    out_len = res->ai_addrlen;
    out_family =
        (res->ai_family == AF_INET6) ? AddressFamily::IPv6 : AddressFamily::IPv4;
    ::freeaddrinfo(res);
    return common::Result<void>::ok();
}

common::Result<void> nonblocking_connect_wait(
    int fd,
    const struct sockaddr* addr,
    socklen_t addr_len,
    std::chrono::steady_clock::time_point deadline,
    int& out_errno) {
    out_errno = 0;
    const int rc = ::connect(fd, addr, addr_len);
    if (rc == 0) {
        return common::Result<void>::ok();
    }
    if (errno != EINPROGRESS) {
        out_errno = errno;
        return common::Result<void>::err(
            common::Error::from_errno(out_errno, "connect"));
    }

    while (true) {
        const int rem = remaining_ms(deadline);
        if (rem <= 0) {
            out_errno = ETIMEDOUT;
            return common::Result<void>::err(ETIMEDOUT, "probe connect timeout");
        }
        struct pollfd pfd {};
        pfd.fd = fd;
        pfd.events = POLLOUT;
        const int pr = ::poll(&pfd, 1, rem);
        if (pr < 0) {
            if (errno == EINTR) {
                continue;
            }
            out_errno = errno;
            return common::Result<void>::err(
                common::Error::from_errno(out_errno, "poll(connect)"));
        }
        if (pr == 0) {
            out_errno = ETIMEDOUT;
            return common::Result<void>::err(ETIMEDOUT, "probe connect timeout");
        }
        int so_err = 0;
        socklen_t len = sizeof(so_err);
        if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &so_err, &len) != 0) {
            out_errno = errno;
            return common::Result<void>::err(
                common::Error::from_errno(out_errno, "getsockopt(SO_ERROR)"));
        }
        if (so_err != 0) {
            out_errno = so_err;
            return common::Result<void>::err(
                common::Error::from_errno(so_err, "connect SO_ERROR"));
        }
        return common::Result<void>::ok();
    }
}

common::Result<std::vector<uint8_t>> build_dns_query(std::string_view qname,
                                                     uint16_t txid) {
    if (qname.empty() || qname.size() > 253u) {
        return common::Result<std::vector<uint8_t>>::err(
            EINVAL, "invalid DNS query name length");
    }
    std::vector<uint8_t> pkt;
    pkt.reserve(32 + qname.size());

    // Header (12 bytes)
    pkt.push_back(static_cast<uint8_t>((txid >> 8) & 0xFFu));
    pkt.push_back(static_cast<uint8_t>(txid & 0xFFu));
    pkt.push_back(0x01u);  // RD = 1
    pkt.push_back(0x00u);
    pkt.push_back(0x00u);
    pkt.push_back(0x01u);  // QDCOUNT = 1
    pkt.push_back(0x00u);
    pkt.push_back(0x00u);  // ANCOUNT = 0
    pkt.push_back(0x00u);
    pkt.push_back(0x00u);  // NSCOUNT = 0
    pkt.push_back(0x00u);
    pkt.push_back(0x00u);  // ARCOUNT = 0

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
    pkt.push_back(0x00u);  // Root terminator
    pkt.push_back(0x00u);
    pkt.push_back(0x01u);  // QTYPE = A
    pkt.push_back(0x00u);
    pkt.push_back(0x01u);  // QCLASS = IN
    return common::Result<std::vector<uint8_t>>::ok(std::move(pkt));
}

uint16_t icmp_checksum(const uint8_t* data, std::size_t len) noexcept {
    uint32_t sum = 0;
    for (std::size_t i = 0; i + 1 < len; i += 2) {
        const uint16_t word =
            static_cast<uint16_t>((static_cast<uint16_t>(data[i]) << 8) |
                                  static_cast<uint16_t>(data[i + 1]));
        sum += word;
    }
    if ((len & 1u) != 0u) {
        sum += static_cast<uint32_t>(data[len - 1]) << 8;
    }
    while ((sum >> 16) != 0u) {
        sum = (sum & 0xFFFFu) + (sum >> 16);
    }
    return static_cast<uint16_t>(~sum & 0xFFFFu);
}

uint16_t parse_http_status_line(std::string_view resp) noexcept {
    const std::size_t space = resp.find(' ');
    if (space == std::string_view::npos || space + 4 > resp.size()) {
        return 0;
    }
    if (resp.rfind("HTTP/", 0) != 0) {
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

class LinuxProbeTransport final : public IProbeTransport {
public:
    LinuxProbeTransport() {
        auto binder_res = create_linux_socket_binder();
        if (binder_res) {
            binder_ = std::move(binder_res.value());
        }
    }

    common::Result<ProbeSample> probe(const ProbeTarget& target,
                                      std::string_view iface_native_id,
                                      uint32_t fwmark,
                                      std::chrono::milliseconds timeout,
                                      std::string_view source_ip) override {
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
                validate_native_id(iface_native_id, PlatformOs::Linux);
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

        struct sockaddr_storage ss {};
        socklen_t ss_len = 0;
        AddressFamily resolved_family = AddressFamily::IPv4;
        const auto res_addr =
            resolve_target_addr(target, port, ss, ss_len, resolved_family);
        if (!res_addr) {
            return common::Result<ProbeSample>::err(res_addr.error());
        }

        const int af =
            (resolved_family == AddressFamily::IPv6) ? AF_INET6 : AF_INET;
        const auto start = std::chrono::steady_clock::now();
        const auto deadline = start + timeout;

        if (target.protocol == ProbeProtocol::IcmpEcho) {
            return run_icmp_probe(af, resolved_family, ss, ss_len,
                                  iface_native_id, fwmark, source_ip, start,
                                  deadline);
        }

        const int sock_type = (target.protocol == ProbeProtocol::DnsUdp)
                                  ? (SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC)
                                  : (SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC);
        SocketGuard sock(::socket(af, sock_type, 0));
        if (sock.get() < 0) {
            return common::Result<ProbeSample>::err(
                common::Error::from_errno(errno, "socket(probe)"));
        }

        if (const auto bind_res = bind_probe_socket(
                sock.get(), resolved_family, iface_native_id, fwmark, source_ip);
            !bind_res) {
            return common::Result<ProbeSample>::err(bind_res.error());
        }

        if (target.protocol == ProbeProtocol::DnsUdp) {
            return run_dns_probe(sock.get(), target.dns_qname, ss, ss_len,
                                 start, deadline);
        }

        int conn_err = 0;
        const auto conn_res = nonblocking_connect_wait(
            sock.get(), reinterpret_cast<const struct sockaddr*>(&ss), ss_len,
            deadline, conn_err);
        if (!conn_res) {
            ProbeSample s{};
            s.success = false;
            s.rtt_ms = elapsed_ms(start);
            s.err_no = conn_err != 0 ? conn_err : conn_res.error().err_no;
            s.error_message = conn_res.error().message;
            s.timestamp = std::chrono::steady_clock::now();
            return common::Result<ProbeSample>::ok(std::move(s));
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
    common::Result<ProbeSample> run_http_probe(
        int fd,
        const ProbeTarget& target,
        std::chrono::steady_clock::time_point start,
        std::chrono::steady_clock::time_point deadline) {
        const char* method =
            (target.protocol == ProbeProtocol::HttpHead) ? "HEAD" : "GET";
        const std::string path = target.path.empty() ? "/" : target.path;
        std::string req;
        req.reserve(128 + target.host.size() + path.size());
        req.append(method);
        req.push_back(' ');
        req.append(path);
        req.append(" HTTP/1.1\r\nHost: ");
        req.append(target.host);
        req.append("\r\nUser-Agent: JumpUp/0.1\r\nConnection: close\r\n\r\n");

        std::size_t sent = 0;
        while (sent < req.size()) {
            const ssize_t n = ::send(fd, req.data() + sent, req.size() - sent,
                                     MSG_NOSIGNAL);
            if (n > 0) {
                sent += static_cast<std::size_t>(n);
                continue;
            }
            if (n < 0 && errno == EINTR) {
                continue;
            }
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                const int rem = remaining_ms(deadline);
                if (rem <= 0) {
                    ProbeSample s{};
                    s.success = false;
                    s.rtt_ms = elapsed_ms(start);
                    s.err_no = ETIMEDOUT;
                    s.error_message = "HTTP probe send timeout";
                    s.timestamp = std::chrono::steady_clock::now();
                    return common::Result<ProbeSample>::ok(std::move(s));
                }
                struct pollfd pfd {
                    fd, POLLOUT, 0
                };
                (void)::poll(&pfd, 1, rem);
                continue;
            }
            const int err = (n == 0) ? ECONNRESET : errno;
            ProbeSample s{};
            s.success = false;
            s.rtt_ms = elapsed_ms(start);
            s.err_no = err;
            s.error_message = common::Error::from_errno(err, "send").message;
            s.timestamp = std::chrono::steady_clock::now();
            return common::Result<ProbeSample>::ok(std::move(s));
        }

        std::string resp;
        char buf[1024]{};
        while (resp.size() < 4096u) {
            const int rem = remaining_ms(deadline);
            if (rem <= 0) {
                ProbeSample s{};
                s.success = false;
                s.rtt_ms = elapsed_ms(start);
                s.err_no = ETIMEDOUT;
                s.error_message = "HTTP probe recv timeout";
                s.timestamp = std::chrono::steady_clock::now();
                return common::Result<ProbeSample>::ok(std::move(s));
            }
            struct pollfd pfd {
                fd, POLLIN, 0
            };
            const int pr = ::poll(&pfd, 1, rem);
            if (pr < 0) {
                if (errno == EINTR) {
                    continue;
                }
                const int err = errno;
                ProbeSample s{};
                s.success = false;
                s.rtt_ms = elapsed_ms(start);
                s.err_no = err;
                s.error_message = common::Error::from_errno(err, "poll").message;
                s.timestamp = std::chrono::steady_clock::now();
                return common::Result<ProbeSample>::ok(std::move(s));
            }
            if (pr == 0) {
                ProbeSample s{};
                s.success = false;
                s.rtt_ms = elapsed_ms(start);
                s.err_no = ETIMEDOUT;
                s.error_message = "HTTP probe recv timeout";
                s.timestamp = std::chrono::steady_clock::now();
                return common::Result<ProbeSample>::ok(std::move(s));
            }

            const ssize_t nr = ::recv(fd, buf, sizeof(buf), 0);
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
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
                continue;
            }
            const int err = errno;
            ProbeSample s{};
            s.success = false;
            s.rtt_ms = elapsed_ms(start);
            s.err_no = err;
            s.error_message = common::Error::from_errno(err, "recv").message;
            s.timestamp = std::chrono::steady_clock::now();
            return common::Result<ProbeSample>::ok(std::move(s));
        }

        const uint16_t status = parse_http_status_line(resp);
        ProbeSample s{};
        s.rtt_ms = elapsed_ms(start);
        s.http_status = status;
        s.timestamp = std::chrono::steady_clock::now();
        if (status >= 200u && status < 400u) {
            s.success = true;
        } else if (status > 0u) {
            s.success = false;
            s.err_no = EPROTO;
            s.error_message = "HTTP status " + std::to_string(status);
        } else {
            s.success = false;
            s.err_no = EPROTO;
            s.error_message = "malformed or empty HTTP response";
        }
        return common::Result<ProbeSample>::ok(std::move(s));
    }

    common::Result<ProbeSample> run_dns_probe(
        int fd,
        std::string_view qname,
        const struct sockaddr_storage& ss,
        socklen_t ss_len,
        std::chrono::steady_clock::time_point start,
        std::chrono::steady_clock::time_point deadline) {
        const uint16_t txid =
            static_cast<uint16_t>(txid_seq_.fetch_add(1, std::memory_order_relaxed));
        const auto pkt_res =
            build_dns_query(qname.empty() ? "example.com" : qname, txid);
        if (!pkt_res) {
            return common::Result<ProbeSample>::err(pkt_res.error());
        }

        if (::connect(fd, reinterpret_cast<const struct sockaddr*>(&ss),
                      ss_len) != 0) {
            const int err = errno;
            ProbeSample s{};
            s.success = false;
            s.rtt_ms = elapsed_ms(start);
            s.err_no = err;
            s.error_message =
                common::Error::from_errno(err, "connect(dns_udp)").message;
            s.timestamp = std::chrono::steady_clock::now();
            return common::Result<ProbeSample>::ok(std::move(s));
        }

        const auto& pkt = pkt_res.value();
        if (::send(fd, pkt.data(), pkt.size(), MSG_NOSIGNAL) < 0) {
            const int err = errno;
            ProbeSample s{};
            s.success = false;
            s.rtt_ms = elapsed_ms(start);
            s.err_no = err;
            s.error_message =
                common::Error::from_errno(err, "send(dns_udp)").message;
            s.timestamp = std::chrono::steady_clock::now();
            return common::Result<ProbeSample>::ok(std::move(s));
        }

        uint8_t rx[512]{};
        while (true) {
            const int rem = remaining_ms(deadline);
            if (rem <= 0) {
                ProbeSample s{};
                s.success = false;
                s.rtt_ms = elapsed_ms(start);
                s.err_no = ETIMEDOUT;
                s.error_message = "DNS UDP probe timeout";
                s.timestamp = std::chrono::steady_clock::now();
                return common::Result<ProbeSample>::ok(std::move(s));
            }
            struct pollfd pfd {
                fd, POLLIN, 0
            };
            const int pr = ::poll(&pfd, 1, rem);
            if (pr < 0) {
                if (errno == EINTR) {
                    continue;
                }
                const int err = errno;
                ProbeSample s{};
                s.success = false;
                s.rtt_ms = elapsed_ms(start);
                s.err_no = err;
                s.error_message =
                    common::Error::from_errno(err, "poll(dns_udp)").message;
                s.timestamp = std::chrono::steady_clock::now();
                return common::Result<ProbeSample>::ok(std::move(s));
            }
            if (pr == 0) {
                ProbeSample s{};
                s.success = false;
                s.rtt_ms = elapsed_ms(start);
                s.err_no = ETIMEDOUT;
                s.error_message = "DNS UDP probe timeout";
                s.timestamp = std::chrono::steady_clock::now();
                return common::Result<ProbeSample>::ok(std::move(s));
            }

            const ssize_t nr = ::recv(fd, rx, sizeof(rx), 0);
            if (nr < 0) {
                if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
                    continue;
                }
                const int err = errno;
                ProbeSample s{};
                s.success = false;
                s.rtt_ms = elapsed_ms(start);
                s.err_no = err;
                s.error_message =
                    common::Error::from_errno(err, "recv(dns_udp)").message;
                s.timestamp = std::chrono::steady_clock::now();
                return common::Result<ProbeSample>::ok(std::move(s));
            }
            if (nr >= 12) {
                const uint16_t rx_txid = static_cast<uint16_t>(
                    (static_cast<uint16_t>(rx[0]) << 8) | rx[1]);
                const bool is_response = (rx[2] & 0x80u) != 0u;
                if (rx_txid == txid && is_response) {
                    ProbeSample s{};
                    s.success = true;
                    s.rtt_ms = elapsed_ms(start);
                    s.timestamp = std::chrono::steady_clock::now();
                    return common::Result<ProbeSample>::ok(std::move(s));
                }
            }
        }
    }

    common::Result<ProbeSample> run_icmp_probe(
        int af,
        AddressFamily resolved_family,
        const struct sockaddr_storage& ss,
        socklen_t ss_len,
        std::string_view iface_native_id,
        uint32_t fwmark,
        std::string_view source_ip,
        std::chrono::steady_clock::time_point start,
        std::chrono::steady_clock::time_point deadline) {
        const int proto = (af == AF_INET6) ? static_cast<int>(IPPROTO_ICMPV6)
                                           : static_cast<int>(IPPROTO_ICMP);
        bool is_raw = false;
        int fd = ::socket(af, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, proto);
        if (fd < 0 &&
            (errno == EACCES || errno == EPERM || errno == EPROTONOSUPPORT)) {
            fd = ::socket(af, SOCK_RAW | SOCK_NONBLOCK | SOCK_CLOEXEC, proto);
            is_raw = true;
        }
        if (fd < 0) {
            return common::Result<ProbeSample>::err(
                common::Error::from_errno(errno, "socket(icmp)"));
        }
        SocketGuard sock(fd);

        if (const auto bind_res = bind_probe_socket(
                sock.get(), resolved_family, iface_native_id, fwmark, source_ip);
            !bind_res) {
            return common::Result<ProbeSample>::err(bind_res.error());
        }

        const uint16_t seq =
            static_cast<uint16_t>(txid_seq_.fetch_add(1, std::memory_order_relaxed));
        const uint16_t pid_id = static_cast<uint16_t>(::getpid() & 0xFFFF);

        std::vector<uint8_t> pkt(16, 0);
        pkt[0] = (af == AF_INET6) ? ICMP6_ECHO_REQUEST : ICMP_ECHO;
        pkt[1] = 0;
        pkt[4] = static_cast<uint8_t>((pid_id >> 8) & 0xFFu);
        pkt[5] = static_cast<uint8_t>(pid_id & 0xFFu);
        pkt[6] = static_cast<uint8_t>((seq >> 8) & 0xFFu);
        pkt[7] = static_cast<uint8_t>(seq & 0xFFu);
        if (af == AF_INET) {
            const uint16_t csum = icmp_checksum(pkt.data(), pkt.size());
            pkt[2] = static_cast<uint8_t>((csum >> 8) & 0xFFu);
            pkt[3] = static_cast<uint8_t>(csum & 0xFFu);
        }

        if (::sendto(sock.get(), pkt.data(), pkt.size(), MSG_NOSIGNAL,
                     reinterpret_cast<const struct sockaddr*>(&ss),
                     ss_len) < 0) {
            const int err = errno;
            ProbeSample s{};
            s.success = false;
            s.rtt_ms = elapsed_ms(start);
            s.err_no = err;
            s.error_message =
                common::Error::from_errno(err, "sendto(icmp)").message;
            s.timestamp = std::chrono::steady_clock::now();
            return common::Result<ProbeSample>::ok(std::move(s));
        }

        uint8_t rx[512]{};
        while (true) {
            const int rem = remaining_ms(deadline);
            if (rem <= 0) {
                ProbeSample s{};
                s.success = false;
                s.rtt_ms = elapsed_ms(start);
                s.err_no = ETIMEDOUT;
                s.error_message = "ICMP echo probe timeout";
                s.timestamp = std::chrono::steady_clock::now();
                return common::Result<ProbeSample>::ok(std::move(s));
            }
            struct pollfd pfd {
                sock.get(), POLLIN, 0
            };
            const int pr = ::poll(&pfd, 1, rem);
            if (pr < 0) {
                if (errno == EINTR) {
                    continue;
                }
                const int err = errno;
                ProbeSample s{};
                s.success = false;
                s.rtt_ms = elapsed_ms(start);
                s.err_no = err;
                s.error_message =
                    common::Error::from_errno(err, "poll(icmp)").message;
                s.timestamp = std::chrono::steady_clock::now();
                return common::Result<ProbeSample>::ok(std::move(s));
            }
            if (pr == 0) {
                ProbeSample s{};
                s.success = false;
                s.rtt_ms = elapsed_ms(start);
                s.err_no = ETIMEDOUT;
                s.error_message = "ICMP echo probe timeout";
                s.timestamp = std::chrono::steady_clock::now();
                return common::Result<ProbeSample>::ok(std::move(s));
            }

            sockaddr_storage rx_from{};
            socklen_t rx_from_len = sizeof(rx_from);
            const ssize_t nr = ::recvfrom(
                sock.get(), rx, sizeof(rx), 0,
                reinterpret_cast<struct sockaddr*>(&rx_from), &rx_from_len);
            if (nr < 0) {
                if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
                    continue;
                }
                const int err = errno;
                ProbeSample s{};
                s.success = false;
                s.rtt_ms = elapsed_ms(start);
                s.err_no = err;
                s.error_message =
                    common::Error::from_errno(err, "recvfrom(icmp)").message;
                s.timestamp = std::chrono::steady_clock::now();
                return common::Result<ProbeSample>::ok(std::move(s));
            }

            if (af == AF_INET) {
                if (rx_from_len < static_cast<socklen_t>(sizeof(sockaddr_in)) ||
                    rx_from.ss_family != AF_INET) {
                    continue;
                }
                const auto* got = reinterpret_cast<const sockaddr_in*>(&rx_from);
                const auto* exp = reinterpret_cast<const sockaddr_in*>(&ss);
                if (got->sin_addr.s_addr != exp->sin_addr.s_addr) {
                    continue;
                }
            } else if (af == AF_INET6) {
                if (rx_from_len < static_cast<socklen_t>(sizeof(sockaddr_in6)) ||
                    rx_from.ss_family != AF_INET6) {
                    continue;
                }
                const auto* got6 = reinterpret_cast<const sockaddr_in6*>(&rx_from);
                const auto* exp6 = reinterpret_cast<const sockaddr_in6*>(&ss);
                if (std::memcmp(&got6->sin6_addr, &exp6->sin6_addr,
                                sizeof(in6_addr)) != 0) {
                    continue;
                }
            }

            std::size_t icmp_off = 0;
            if (is_raw && af == AF_INET && nr >= 20) {
                const std::size_t ihl = static_cast<std::size_t>(rx[0] & 0x0Fu) * 4u;
                if (ihl < 20u || static_cast<std::size_t>(nr) < ihl + 8u) {
                    continue;
                }
                icmp_off = ihl;
            }
            if (static_cast<std::size_t>(nr) < icmp_off + 8u) {
                continue;
            }
            const uint8_t expected_type =
                (af == AF_INET6) ? ICMP6_ECHO_REPLY : ICMP_ECHOREPLY;
            const uint8_t rx_type = rx[icmp_off];
            const uint16_t rx_id = static_cast<uint16_t>(
                (static_cast<uint16_t>(rx[icmp_off + 4]) << 8) |
                rx[icmp_off + 5]);
            const uint16_t rx_seq = static_cast<uint16_t>(
                (static_cast<uint16_t>(rx[icmp_off + 6]) << 8) |
                rx[icmp_off + 7]);
            if (rx_type == expected_type && rx_seq == seq &&
                (!is_raw || rx_id == pid_id)) {
                ProbeSample s{};
                s.success = true;
                s.rtt_ms = elapsed_ms(start);
                s.timestamp = std::chrono::steady_clock::now();
                return common::Result<ProbeSample>::ok(std::move(s));
            }
        }
    }

    common::Result<void> bind_probe_socket(int sock_fd,
                                           AddressFamily resolved_family,
                                           std::string_view iface_native_id,
                                           uint32_t fwmark,
                                           std::string_view source_ip) {
        if (!binder_ ||
            (iface_native_id.empty() && fwmark == 0u && source_ip.empty())) {
            return common::Result<void>::ok();
        }
        auto bind_res = binder_->bind_socket_to_interface(
            static_cast<NativeSocket>(sock_fd), resolved_family,
            iface_native_id, fwmark, source_ip);
        if (!bind_res &&
            (bind_res.error().err_no == EPERM ||
             bind_res.error().err_no == EACCES) &&
            fwmark != 0u &&
            (!iface_native_id.empty() || !source_ip.empty())) {
            bind_res = binder_->bind_socket_to_interface(
                static_cast<NativeSocket>(sock_fd), resolved_family,
                iface_native_id, /*fwmark=*/0u, source_ip);
        }
        return bind_res;
    }

    std::unique_ptr<ISocketBinder> binder_{};
    std::atomic<uint16_t> txid_seq_{1};
};

}  // namespace

common::Result<std::unique_ptr<IProbeTransport>> create_linux_probe_transport() {
    return common::Result<std::unique_ptr<IProbeTransport>>::ok(
        std::make_unique<LinuxProbeTransport>());
}

}  // namespace jumpup::platform::detail
