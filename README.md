# JumpUp

**Multi-WAN BitTorrent client for Linux that aggregates bandwidth across multiple internet connections.**

[![JumpUp CI](https://github.com/JustPirate/Jumpup/actions/workflows/ci.yml/badge.svg)](https://github.com/JustPirate/Jumpup/actions/workflows/ci.yml)

JumpUp distributes BitTorrent peer connections across all your available network interfaces — Ethernet, Wi-Fi, USB tethering, and 4G/5G modems — to maximize aggregate download throughput and resilience.

---

## How It Works

```
                    ┌──────────────────┐
                    │  BitTorrent Swarm │
                    └──┬────┬────┬─────┘
                       │    │    │
           ┌───────────┘    │    └───────────┐
           ▼                ▼                ▼
      ┌─────────┐    ┌──────────┐    ┌──────────┐
      │  enp3s0 │    │  wlan0   │    │   usb0   │
      │Ethernet │    │  Wi-Fi   │    │USB Tether│
      └────┬────┘    └────┬─────┘    └────┬─────┘
           │              │               │
           └──────────┬───┘───────────────┘
                      ▼
              ┌───────────────┐
              │    JumpUp     │
              │ Peer Scheduler│
              └───────────────┘
```

Each peer connection is independently bound to a specific WAN interface using Linux Policy-Based Routing (`ip rule`, `SO_MARK`, `SO_BINDTODEVICE`). Different peers download different pieces concurrently across different links — no VPS or tunnel required.

**Optional:** For single-seeder swarms or CGNAT environments, JumpUp can route traffic through an MPTCP-capable VPS to bond multiple WANs into a single TCP stream.

## Features

- **Automatic interface discovery** via `rtnetlink` — detects Ethernet, Wi-Fi, USB tethering, and WWAN interfaces
- **Health monitoring** — continuous per-interface reachability, RTT, jitter, and packet loss measurement
- **Dynamic peer scheduling** — assigns outgoing BitTorrent connections to the best available WAN
- **Bandwidth metering** — reads kernel byte counters to track real per-interface throughput
- **Failover & recovery** — drains connections from degraded interfaces, re-admits recovered ones
- **Anti-leak firewall** — `nftables` rules prevent traffic on disabled or unapproved interfaces
- **Optional MPTCP bonding** — aggregate bandwidth over a VPS tunnel when needed
- **Cross-platform backends** — Linux (primary), macOS, and Windows platform abstraction

## Architecture

JumpUp uses a **Hybrid Networking Architecture**:

| Mode | How | When |
|------|-----|------|
| **Peer-Level Distribution** (default) | Each peer connection bound to a different WAN via Linux PBR | Multi-peer swarms (most torrents) |
| **MPTCP VPS Tunnel** (optional) | MPTCP subflows across WANs, reassembled at a remote VPS | Single-seeder swarms, CGNAT, IP privacy |

### Core Modules

| Module | Purpose |
|--------|---------|
| `net_discover` | Interface detection via rtnetlink / D-Bus |
| `health_mon` | Per-interface health probes and state machine |
| `bw_meter` | Kernel byte counter bandwidth measurement |
| `route` | Policy-based routing and nftables anti-leak rules |
| `steer` | Peer connection scheduling and WAN assignment |
| `config` | TOML configuration management |
| `diag` | Structured logging and diagnostics |
| `platform` | OS abstraction (Linux / macOS / Windows) |

## Building

### Prerequisites (Arch Linux)

```bash
pacman -Syu --noconfirm --needed \
  git base-devel cmake ninja pkgconf gcc \
  boost boost-libs libtorrent-rasterbar \
  iproute2 nftables libmnl libnftnl libnetfilter_conntrack libnl \
  openssl zlib gtest procps-ng python tcpdump util-linux
```

### Build with CMake

```bash
cmake -B build -G Ninja \
  -DCMAKE_CXX_COMPILER=g++ \
  -DJUMPUP_ENABLE_ENGINE=ON \
  -DJUMPUP_BUILD_TESTS=ON

cmake --build build
ctest --test-dir build --output-on-failure
```

### Build without libtorrent/Boost (core modules only)

```bash
cmake -B build -G Ninja -DJUMPUP_ENABLE_ENGINE=OFF
cmake --build build
```

### Makefile fallback

```bash
make test                       # GCC
CXX=clang++ make clean test     # Clang
```

### Sanitizers (ASan + UBSan)

```bash
cmake -B build-asan -G Ninja \
  -DJUMPUP_ENABLE_SANITIZERS=ON \
  -DJUMPUP_BUILD_TESTS=ON

cmake --build build-asan
ctest --test-dir build-asan --output-on-failure
```

## Testing

| Level | Location | What |
|-------|----------|------|
| Unit tests | `tests/unit/` | Google Test suites for each module |
| Integration | `tests/integration/` | Linux network namespace (netns) tests |
| E2E | `tests/e2e/` | Multi-WAN simulation in isolated namespaces |
| E2E Full | `tests/e2e_full/` | Full-stack E2E with gateway services |

```bash
# Run unit tests
ctest --test-dir build --output-on-failure

# Run E2E self-test (requires CAP_NET_ADMIN)
sudo ./tests/e2e/run_e2e.sh --self-test --verbose
```

## Project Status

**Phase:** Active development — core modules implemented, architecture validated.

The project follows strict engineering rules (see [RULES.md](RULES.md)):
- No fabricated benchmarks or test results
- All performance claims require repeatable measurements
- Security-sensitive changes verified with packet captures

## Documentation

- [Architecture Specification](docs/MULTI_WAN_BITTORRENT_SPEC.md) — full technical design
- [Dependencies Manifest](docs/DEPENDENCIES.md) — verified packages and versions
- [Networking Research](docs/NETWORKING_RESEARCH.md) — Linux networking constraints and findings
- [Real World Test Plan](docs/REAL_WORLD_TEST_PLAN.md) — hardware test procedures
- [Phase 1 Findings](docs/PHASE1_FINDINGS.md) — initial implementation results
- [Test Results](docs/TEST_RESULTS.md) — recorded test outcomes

## Requirements

- **OS:** Arch Linux (x86_64), Linux kernel 6.x+
- **Language:** C++20
- **Compilers:** GCC 13+ or Clang 17+
- **Build:** CMake 3.22+ with Ninja

## License

See individual source files for license information.
