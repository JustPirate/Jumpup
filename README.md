<div align="center">

# ⚡ JumpUp

### Aggregate bandwidth across every internet connection you have.

**A Multi-WAN BitTorrent client for Linux that distributes peer connections across Ethernet, Wi-Fi, USB tethering, and 4G/5G — simultaneously.**

[![CI](https://github.com/JustPirate/Jumpup/actions/workflows/ci.yml/badge.svg)](https://github.com/JustPirate/Jumpup/actions/workflows/ci.yml)
![C++20](https://img.shields.io/badge/C%2B%2B-20-blue?logo=cplusplus&logoColor=white)
![Platform](https://img.shields.io/badge/Platform-Arch_Linux-1793D1?logo=archlinux&logoColor=white)
[![License: GPL-2.0](https://img.shields.io/badge/License-GPL--2.0-green)](LICENSE)
![Status](https://img.shields.io/badge/Status-Active_Development-orange)

---

**[Architecture](#-architecture)** · **[Quick Start](#-quick-start)** · **[Features](#-features)** · **[Documentation](#-documentation)** · **[Contributing](#-contributing)**

</div>

---

## 🎯 The Problem

You have multiple internet connections — Ethernet, Wi-Fi, a phone tethered over USB, maybe a 4G modem — but your BitTorrent client only uses one at a time. The rest sit idle.

## 💡 The Solution

JumpUp binds each BitTorrent peer connection to a different network interface using Linux kernel primitives. No VPN. No tunnel. No VPS. Just pure, direct, multi-path downloading.

```
    Peer A ──── enp3s0 (Ethernet 100 Mbps) ────┐
    Peer B ──── wlan0  (Wi-Fi 50 Mbps)     ────┤
    Peer C ──── usb0   (USB Tether 30 Mbps) ────┼──▶  JumpUp  ──▶  Your File
    Peer D ──── wwan0  (5G 80 Mbps)         ────┤      ⚡           (260 Mbps)
    Peer E ──── enp3s0 (Ethernet)           ────┘
```

> **How?** Each outgoing peer connection gets a socket mark (`SO_MARK`) that routes it through a specific interface via Linux Policy-Based Routing. Different peers download different pieces across different links concurrently.

---

## ✨ Features

<table>
<tr>
<td width="50%">

🔍 **Auto Interface Discovery**
Monitors `rtnetlink` for hotplug events — plug in a USB tether or connect to Wi-Fi and JumpUp picks it up instantly.

🏥 **Health Monitoring**
Continuous per-interface probes measure RTT, jitter, packet loss, and reachability. Unhealthy links get drained automatically.

📊 **Live Bandwidth Metering**
Reads kernel byte counters (`/sys/class/net/*/statistics/`) at 500ms intervals — real throughput, not estimates.

</td>
<td width="50%">

🔀 **Smart Peer Scheduling**
Dynamic weight-based algorithm assigns each new peer connection to the optimal WAN based on capacity, health, and load.

🛡️ **Anti-Leak Firewall**
`nftables` rules block traffic on disabled or unapproved interfaces. No data, DNS, DHT, or tracker leaks.

🔄 **Failover & Recovery**
Interface goes down? Connections drain instantly and redistribute. Comes back? Traffic ramps up gradually.

</td>
</tr>
</table>

**Bonus:** Optional [MPTCP + VPS tunnel](docs/MULTI_WAN_BITTORRENT_SPEC.md#architecture-b-true-multipath-bonding-mptcp--vps-tunnel) mode bonds multiple WANs into a single TCP stream for single-seeder swarms or CGNAT environments.

---

## 🏗 Architecture

JumpUp uses a **Hybrid Networking Architecture** — zero-overhead direct distribution by default, with optional MPTCP bonding when you need it.

```mermaid
flowchart TB
    subgraph Discovery & Health
        ND["🔍 net_discover<br/><small>rtnetlink / D-Bus</small>"]
        HM["🏥 health_mon<br/><small>RTT / loss / jitter</small>"]
        BW["📊 bw_meter<br/><small>kernel counters</small>"]
    end

    subgraph Routing & Scheduling
        RM["🛡️ route_mgr<br/><small>ip rule / nftables</small>"]
        PS["🔀 peer_sched<br/><small>weight-based assignment</small>"]
    end

    subgraph Engine
        TE["⚙️ libtorrent<br/><small>SO_MARK socket hook</small>"]
    end

    ND --> HM
    ND --> RM
    HM --> PS
    BW --> PS
    PS --> TE
    RM -->|"PBR tables"| K["🐧 Linux Kernel"]
    TE -->|"SO_MARK / SO_BINDTODEVICE"| K

    K --> E["enp3s0"]
    K --> W["wlan0"]
    K --> U["usb0"]
    K --> M["wwan0"]

    style K fill:#1793D1,color:#fff
    style TE fill:#2d5016,color:#fff
```

### Module Map

| Module | Description | Key APIs |
|:-------|:------------|:---------|
| **`net_discover`** | Real-time interface detection | `rtnetlink`, NetworkManager D-Bus |
| **`health_mon`** | Per-interface health state machine | `UP_HEALTHY` → `DEGRADED` → `DOWN` / `WARMUP` |
| **`bw_meter`** | Throughput measurement from kernel counters | `/sys/class/net/*/statistics/` |
| **`route`** | Policy-based routing & anti-leak firewall | `libmnl`, `libnftables`, `ip rule` |
| **`steer`** | Socket-steering shim & bridge | `LD_PRELOAD`, `SO_MARK`, `SO_BINDTODEVICE` |
| **`peer_sched`** | Dynamic score-based WAN assignment | Weighted scoring, tracker/DHT steering |
| **`piece_sched`** | Block completion latency & endgame tuning | `libtorrent` piece picker & slow-WAN cancel |
| **`recovery_mgr`** | Failover drainage & recovery ramp-up | Immediate abort on `DOWN`, `WARMUP` hysteresis |
| **`verifier`** | Hash verification & bad-peer quarantine | BEP 3 (SHA-1), BEP 52 (SHA-256), 2-strike ban |
| **`mptcp`** | Optional multipath TCP & VPS relay | Linux `IPPROTO_MPTCP`, `ip mptcp`, SOCKS5 |
| **`engine`** | Unified `libtorrent::session` wrapper | `JumpUpSessionPlugin`, per-WAN `listen_interfaces` |
| **`stats`** | Central telemetry & streaming | `StatsAggregator`, RFC 6455 WS, `AF_UNIX` / Pipes |
| **`ui`** | Embedded local Web Dashboard | HTTP/REST API, WebSocket SPA (`127.0.0.1:8080`) |
| **`config`** | User preferences & per-WAN policy | TOML (`/etc/jumpup/config.toml`) |
| **`diag`** | Structured logging & packet-mark audit | `journald`, rotating files, diagnostic snapshots |
| **`platform`** | OS abstraction layer (6 PAL interfaces) | Linux (verified) · Windows & macOS (`NOT TESTED` live) |
| **`app` (`jumpup`)** | Production daemon entrypoint | CLI (`--config`, `--ui-bind`, `--ui-port`), lifecycle |

---

## 🚀 Quick Start

### Prerequisites

**Arch Linux** (primary target):

```bash
sudo pacman -Syu --noconfirm --needed \
  git base-devel cmake ninja pkgconf gcc \
  boost boost-libs libtorrent-rasterbar tomlplusplus \
  iproute2 nftables libmnl libnftnl libnetfilter_conntrack libnl \
  openssl zlib gtest procps-ng python nodejs tcpdump util-linux
```

### Build

```bash
# Full build (with libtorrent engine)
cmake -B build -G Ninja \
  -DCMAKE_CXX_COMPILER=g++ \
  -DJUMPUP_ENABLE_ENGINE=ON \
  -DJUMPUP_BUILD_TESTS=ON

cmake --build build
```

<details>
<summary><b>🔧 More build options</b></summary>

#### Core modules only (no libtorrent/Boost)

```bash
cmake -B build -G Ninja -DJUMPUP_ENABLE_ENGINE=OFF
cmake --build build
```

#### Clang

```bash
cmake -B build -G Ninja -DCMAKE_CXX_COMPILER=clang++
cmake --build build
```

#### Makefile fallback

```bash
make test                       # GCC
CXX=clang++ make clean test     # Clang
```

#### AddressSanitizer + UndefinedBehaviorSanitizer

```bash
cmake -B build-asan -G Ninja \
  -DJUMPUP_ENABLE_SANITIZERS=ON \
  -DJUMPUP_BUILD_TESTS=ON
cmake --build build-asan
ctest --test-dir build-asan --output-on-failure
```

</details>

### Run (`jumpup` Daemon & Web UI)

```bash
# Inspect CLI flags and version
./build/jumpup --version
./build/jumpup --help

# Run with a TOML config and open the local Web UI (requires CAP_NET_ADMIN / root for PBR & nftables)
sudo LD_PRELOAD="$PWD/build/libjumpup_steer.so" ./build/jumpup \
  --config /etc/jumpup/config.toml \
  --ui-bind 127.0.0.1 \
  --ui-port 8080
```

Once running, open `http://127.0.0.1:8080` in a browser to manage torrents, inspect per-WAN peer assignments, toggle interfaces, and configure global/MPTCP settings.

### Test

```bash
# Unit & adapter tests (7 CTest suites, 224 GTest cases)
ctest --test-dir build --output-on-failure

# Phase 0–1 netns E2E tests (requires root / CAP_NET_ADMIN)
sudo bash tests/e2e/run_e2e.sh --tier all --build-dir build

# Phase 2–4 full-stack netns E2E tests (198 tests across Tiers 1–4, requires root / CAP_NET_ADMIN)
sudo bash tests/e2e_full/run_e2e_full.sh --tier all --build-dir build
```

---

## 🧪 Testing Strategy

JumpUp has a layered test suite — from fast unit tests to full multi-WAN simulations:

| Layer | Location | Scope | Requires |
|:------|:---------|:------|:---------|
| **Unit** | `tests/unit/` | Per-module logic (Google Test) | Nothing special |
| **Integration** | `tests/integration/` | Routing & netns verification | `CAP_NET_ADMIN` |
| **E2E** | `tests/e2e/` | Multi-WAN simulation in isolated namespaces | `CAP_NET_ADMIN` |
| **E2E Full** | `tests/e2e_full/` | Full stack with gateway services | `CAP_NET_ADMIN` |

> **Note:** Performance and real-hardware tests follow [REAL_WORLD_TEST_PLAN.md](docs/REAL_WORLD_TEST_PLAN.md). Results that cannot be verified on available hardware are marked `NOT TESTED`, never fabricated. Physical hardware benchmarks (`E1`–`E10`) and live Windows/macOS compilation & runtime execution remain **`NOT TESTED`** on the Arch Linux development host.

---

## 📋 Requirements

| Requirement | Minimum | Recommended |
|:------------|:--------|:------------|
| **OS** | Linux kernel 6.x | Arch Linux (x86_64) |
| **C++ Standard** | C++20 | — |
| **Compiler** | GCC 13 / Clang 17 | GCC 16+ / Clang 23+ |
| **Build System** | CMake 3.22 | CMake 4.5+ with Ninja |
| **libtorrent** | 2.0.10 | 2.1.3+ |
| **Boost** | 1.83 | 1.92+ |

---

## 📖 Documentation

| Document | Description |
|:---------|:------------|
| 📐 [Architecture Specification](docs/MULTI_WAN_BITTORRENT_SPEC.md) | Full technical design — 14 modules, data flow, scheduling algorithms |
| 📦 [Dependencies Manifest](docs/DEPENDENCIES.md) | Every package, exact version, license, verified with `pacman -Qi` |
| 🔬 [Networking Research](docs/NETWORKING_RESEARCH.md) | Verified Linux kernel constraints, socket binding behavior, PBR edge cases |
| 🧪 [Real World Test Plan](docs/REAL_WORLD_TEST_PLAN.md) | Multi-hardware test procedures with specific torrents and swarm conditions |
| 📊 [Phase 1 Findings](docs/PHASE1_FINDINGS.md) | Initial implementation results and validated assumptions |
| ✅ [Test Results](docs/TEST_RESULTS.md) | Recorded, repeatable test outcomes |
| 📏 [Project Rules](RULES.md) | Non-negotiable engineering integrity rules |

---

## 🤝 Contributing

Contributions are welcome! Before you start:

1. **Read [`RULES.md`](RULES.md)** — the project has strict integrity rules. No fabricated results, no unverified claims.
2. **Read the [Architecture Spec](docs/MULTI_WAN_BITTORRENT_SPEC.md)** — understand the design before changing it.
3. **Write tests** — every networking feature needs a real integration test.
4. **Use clean commits** — separate docs, implementation, and test changes.

```bash
# Fork, clone, then:
cmake -B build -G Ninja -DJUMPUP_BUILD_TESTS=ON
cmake --build build
ctest --test-dir build --output-on-failure  # All tests must pass
```

---

## 📄 License

This project is licensed under the **GNU General Public License v2.0** — see the [LICENSE](LICENSE) file for details.

JumpUp links against `libnftables` (GPL-2.0-only) and `libnftnl` (GPL-2.0-or-later), which require GPL-2.0-compatible distribution. See [DEPENDENCIES.md](docs/DEPENDENCIES.md#5-license-vetting-notes-rulesmd-27) for the full license analysis of all dependencies.

---

<div align="center">

**Built for Arch Linux** · **Powered by libtorrent** · **No VPS required**

*Use all your bandwidth. All of it.*

</div>
