#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <linux/if_ether.h>
#include <linux/if_packet.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace {

volatile sig_atomic_t g_stop_requested = 0;

void handle_signal(int /*sig*/) {
    g_stop_requested = 1;
}

bool file_exists(const std::string& path) {
    if (path.empty()) {
        return false;
    }
    struct stat st {};
    return ::stat(path.c_str(), &st) == 0;
}

bool write_ready_file(const std::string& path) {
    if (path.empty()) {
        return true;
    }
    int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        std::fprintf(stderr, "e2e_af_packet_probe: failed to create ready-file '%s': %s\n",
                     path.c_str(), std::strerror(errno));
        return false;
    }
    const char msg[] = "ready\n";
    ssize_t wr = ::write(fd, msg, sizeof(msg) - 1);
    ::close(fd);
    return wr == static_cast<ssize_t>(sizeof(msg) - 1);
}

struct Counters {
    std::uint64_t ipv4_tcp = 0;
    std::uint64_t ipv4_udp = 0;
    std::uint64_t ipv6_tcp = 0;
    std::uint64_t ipv6_udp = 0;

    std::uint64_t total() const {
        return ipv4_tcp + ipv4_udp + ipv6_tcp + ipv6_udp;
    }
};

void classify_packet(const std::uint8_t* data, std::size_t len, Counters& counts) {
    if (len < sizeof(struct ethhdr)) {
        return;
    }
    std::uint16_t eth_proto = 0;
    std::memcpy(&eth_proto, data + offsetof(struct ethhdr, h_proto), sizeof(eth_proto));
    eth_proto = ntohs(eth_proto);
    std::size_t l3_off = sizeof(struct ethhdr);

    // Handle single/QinQ 802.1Q VLAN tags if present.
    for (int vlan_depth = 0; vlan_depth < 2 && (eth_proto == 0x8100 || eth_proto == 0x88A8); ++vlan_depth) {
        if (len < l3_off + 4) {
            return;
        }
        std::memcpy(&eth_proto, data + l3_off + 2, sizeof(eth_proto));
        eth_proto = ntohs(eth_proto);
        l3_off += 4;
    }

    if (eth_proto == ETH_P_IP) {
        if (len < l3_off + 20) {
            return;
        }
        std::uint8_t ver_ihl = data[l3_off];
        if ((ver_ihl >> 4) != 4) {
            return;
        }
        std::size_t ihl = static_cast<std::size_t>(ver_ihl & 0x0FU) * 4U;
        if (ihl < 20 || len < l3_off + ihl) {
            return;
        }
        std::uint8_t proto = data[l3_off + 9];
        if (proto == IPPROTO_TCP && len >= l3_off + ihl + 20) {
            ++counts.ipv4_tcp;
        } else if (proto == IPPROTO_UDP && len >= l3_off + ihl + 8) {
            ++counts.ipv4_udp;
        }
    } else if (eth_proto == ETH_P_IPV6) {
        if (len < l3_off + 40) {
            return;
        }
        if ((data[l3_off] >> 4) != 6) {
            return;
        }
        std::uint8_t nexthdr = data[l3_off + 6];
        std::size_t offset = l3_off + 40;
        for (int ext = 0; ext < 8; ++ext) {
            if (nexthdr == IPPROTO_TCP) {
                if (len >= offset + 20) {
                    ++counts.ipv6_tcp;
                }
                return;
            }
            if (nexthdr == IPPROTO_UDP) {
                if (len >= offset + 8) {
                    ++counts.ipv6_udp;
                }
                return;
            }
            if (nexthdr == IPPROTO_HOPOPTS || nexthdr == IPPROTO_ROUTING || nexthdr == IPPROTO_DSTOPTS) {
                if (len < offset + 2) {
                    return;
                }
                std::uint8_t next = data[offset];
                std::size_t hdr_len = (static_cast<std::size_t>(data[offset + 1]) + 1U) * 8U;
                if (len < offset + hdr_len) {
                    return;
                }
                nexthdr = next;
                offset += hdr_len;
            } else if (nexthdr == IPPROTO_FRAGMENT) {
                if (len < offset + 8) {
                    return;
                }
                std::uint16_t frag_off = 0;
                std::memcpy(&frag_off, data + offset + 2, sizeof(frag_off));
                frag_off = ntohs(frag_off) & 0xFFF8U;
                if (frag_off != 0) {
                    return;
                }
                nexthdr = data[offset];
                offset += 8;
            } else if (nexthdr == IPPROTO_AH) {
                if (len < offset + 2) {
                    return;
                }
                std::uint8_t next = data[offset];
                std::size_t hdr_len = (static_cast<std::size_t>(data[offset + 1]) + 2U) * 4U;
                if (len < offset + hdr_len) {
                    return;
                }
                nexthdr = next;
                offset += hdr_len;
            } else {
                return;
            }
        }
    }
}

void print_usage(const char* prog) {
    std::fprintf(stderr,
                 "Usage: %s --iface <name> [--outgoing-only] [--ready-file <path>] "
                 "[--stop-file <path>] [--duration-ms <ms>]\n",
                 prog);
}

}  // namespace

int main(int argc, char** argv) {
    std::string iface;
    bool outgoing_only = false;
    std::string ready_file;
    std::string stop_file;
    std::int64_t duration_ms = -1;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--iface" && i + 1 < argc) {
            iface = argv[++i];
        } else if (arg == "--outgoing-only") {
            outgoing_only = true;
        } else if (arg == "--ready-file" && i + 1 < argc) {
            ready_file = argv[++i];
        } else if (arg == "--stop-file" && i + 1 < argc) {
            stop_file = argv[++i];
        } else if (arg == "--duration-ms" && i + 1 < argc) {
            char* endp = nullptr;
            long long val = std::strtoll(argv[++i], &endp, 10);
            if (endp == nullptr || *endp != '\0' || val < 0) {
                std::fprintf(stderr, "e2e_af_packet_probe: invalid --duration-ms\n");
                return 2;
            }
            duration_ms = static_cast<std::int64_t>(val);
        } else if (arg == "--help" || arg == "-h") {
            print_usage(argv[0]);
            return 0;
        } else {
            std::fprintf(stderr, "e2e_af_packet_probe: unknown or incomplete argument '%s'\n", arg.c_str());
            print_usage(argv[0]);
            return 2;
        }
    }

    if (iface.empty()) {
        std::fprintf(stderr, "e2e_af_packet_probe: --iface is required\n");
        print_usage(argv[0]);
        return 2;
    }

    struct sigaction sa {};
    sa.sa_handler = handle_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGINT, &sa, nullptr);

    unsigned int ifindex = ::if_nametoindex(iface.c_str());
    if (ifindex == 0) {
        std::fprintf(stderr, "e2e_af_packet_probe: if_nametoindex('%s') failed: %s\n",
                     iface.c_str(), std::strerror(errno));
        return 1;
    }

    int fd = ::socket(AF_PACKET, SOCK_RAW | SOCK_NONBLOCK, htons(ETH_P_ALL));
    if (fd < 0) {
        std::fprintf(stderr, "e2e_af_packet_probe: socket(AF_PACKET) failed: %s\n",
                     std::strerror(errno));
        return 1;
    }

    struct sockaddr_ll sll {};
    sll.sll_family = AF_PACKET;
    sll.sll_protocol = htons(ETH_P_ALL);
    sll.sll_ifindex = static_cast<int>(ifindex);
    if (::bind(fd, reinterpret_cast<const struct sockaddr*>(&sll), sizeof(sll)) < 0) {
        std::fprintf(stderr, "e2e_af_packet_probe: bind('%s') failed: %s\n",
                     iface.c_str(), std::strerror(errno));
        ::close(fd);
        return 1;
    }

    if (!write_ready_file(ready_file)) {
        ::close(fd);
        return 1;
    }

    Counters counts;
    std::vector<std::uint8_t> buf(65536);
    const auto start = std::chrono::steady_clock::now();

    auto drain_packets = [&]() {
        for (;;) {
            struct sockaddr_ll rx_sll {};
            socklen_t rx_len = sizeof(rx_sll);
            ssize_t n = ::recvfrom(fd, buf.data(), buf.size(), 0,
                                   reinterpret_cast<struct sockaddr*>(&rx_sll), &rx_len);
            if (n < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
                    break;
                }
                break;
            }
            if (static_cast<unsigned int>(rx_sll.sll_ifindex) != ifindex) {
                continue;
            }
            if (outgoing_only && rx_sll.sll_pkttype != PACKET_OUTGOING) {
                continue;
            }
            classify_packet(buf.data(), static_cast<std::size_t>(n), counts);
        }
    };

    for (;;) {
        drain_packets();

        if (g_stop_requested) {
            break;
        }
        if (!stop_file.empty() && file_exists(stop_file)) {
            // Allow in-flight socket buffers to flush briefly before final drain.
            ::usleep(15000);
            drain_packets();
            break;
        }
        if (duration_ms >= 0) {
            auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - start).count();
            if (elapsed >= duration_ms) {
                break;
            }
        }

        struct pollfd pfd {};
        pfd.fd = fd;
        pfd.events = POLLIN;
        int wait_ms = 20;
        if (duration_ms >= 0) {
            auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - start).count();
            auto rem = duration_ms - elapsed;
            if (rem < wait_ms) {
                wait_ms = static_cast<int>(rem > 0 ? rem : 1);
            }
        }
        ::poll(&pfd, 1, wait_ms);
    }

    ::close(fd);

    std::printf("SUMMARY iface=%s total=%llu ipv4_tcp=%llu ipv4_udp=%llu ipv6_tcp=%llu ipv6_udp=%llu\n",
                iface.c_str(),
                static_cast<unsigned long long>(counts.total()),
                static_cast<unsigned long long>(counts.ipv4_tcp),
                static_cast<unsigned long long>(counts.ipv4_udp),
                static_cast<unsigned long long>(counts.ipv6_tcp),
                static_cast<unsigned long long>(counts.ipv6_udp));
    std::fflush(stdout);
    return 0;
}
