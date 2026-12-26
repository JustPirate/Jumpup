<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/assets/jumpup-logo.png" />
  <img src="docs/assets/jumpup-logo-transparent.png" alt="JumpUp" width="260" />
</picture>

# JumpUp

### Aggregate bandwidth across every internet connection you have.

**A Multi-WAN BitTorrent client for Linux that distributes peer connections across Ethernet, Wi-Fi, USB tethering, and 4G/5G — simultaneously.**

[![CI](https://github.com/JustPirate/Jumpup/actions/workflows/ci.yml/badge.svg)](https://github.com/JustPirate/Jumpup/actions/workflows/ci.yml)
![C++20](https://img.shields.io/badge/C%2B%2B-20-blue?logo=cplusplus&logoColor=white)
![Platform](https://img.shields.io/badge/Platform-Arch_Linux-1793D1?logo=archlinux&logoColor=white)
[![License: GPL-2.0](https://img.shields.io/badge/License-GPL--2.0-green)](LICENSE)
![Status](https://img.shields.io/badge/Status-Active_Development-orange)

---

**[Website](https://justpirate.github.io/Jumpup/)** · **[Screenshots](#-screenshots)** · **[Architecture](#-architecture)** · **[Quick Start](#-quick-start)** · **[Packages & Releases](#-packages--releases)** · **[Features](#-features)** · **[Documentation](#-documentation)** · **[Contributing](#-contributing)**

</div>

---

## 🎯 The Problem

You have multiple internet connections — Ethernet, Wi-Fi, a phone tethered over USB, maybe a 4G modem — but your BitTorrent client only uses one at a time. The rest sit idle.

## 💡 The Solution

JumpUp binds each BitTorrent peer connection to a different network interface using Linux kernel primitives. No VPN. No tunnel. No VPS. Just pure, direct, multi-path downloading.

```
    Peer A ──── enp3s0 (Ethernet)   ────┐
    Peer B ──── wlan0  (Wi-Fi)      ────┤
    Peer C ──── usb0   (USB Tether) ────┼──▶  JumpUp  ──▶  Your File
    Peer D ──── wwan0  (4G / 5G)    ────┤      ▲       (Multi-WAN Aggregation)
    Peer E ──── enp3s0 (Ethernet)   ────┘
```

> **How?** Each outgoing peer connection gets a socket mark (`SO_MARK`) that routes it through a specific interface via Linux Policy-Based Routing. Different peers download different pieces across different links concurrently.

---

## 🖼️ Screenshots

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="website/assets/media/ui-dashboard-dark-desktop.png" />
    <img src="website/assets/media/ui-dashboard-light-desktop.png" alt="JumpUp embedded local Web UI desktop dashboard showing multi-WAN throughput, interface status, and torrent queue" width="100%" />
  </picture>
</p>

<table>
<tr>
<td width="50%" align="center">
  <img src="website/assets/media/ui-inspector-peers-dark.png" alt="JumpUp Torrent Inspector Peers tab showing per-WAN TCP and uTP socket pinning" width="100%" />
  <br />
  <sub><b>Torrent Inspector — Peers</b> · Per-WAN TCP/uTP socket pinning</sub>
</td>
<td width="50%" align="center">
  <img src="website/assets/media/ui-wan-drawer-dark.png" alt="JumpUp Connections and Metered WAN policy drawer" width="100%" />
  <br />
  <sub><b>Connections &amp; Metered WAN Drawer</b> · Data caps, weights &amp; peer limits</sub>
</td>
</tr>
</table>

<details>
<summary><b>📱 Mobile view &amp; Product Tour preview</b></summary>
<br />
<table>
<tr>
<td width="30%" align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="website/assets/media/ui-dashboard-dark-mobile.png" />
    <img src="website/assets/media/ui-dashboard-light-mobile.png" alt="JumpUp embedded Web UI mobile dashboard view" width="240" />
  </picture>
  <br />
  <sub><b>Mobile Web UI</b> (adapts to light/dark theme)</sub>
</td>
<td width="70%" align="center">
  <img src="website/assets/media/jumpup-tour-poster.png" alt="JumpUp Guided Product Tour preview poster" width="100%" />
  <br />
  <sub><b>Guided Product Tour</b> · Interactive video &amp; storyboard on the <a href="https://justpirate.github.io/Jumpup/">project website</a></sub>
</td>
</tr>
</table>
</details>

> **Note:** UI screenshots are illustrative captures from `jumpup_ui_browser_harness` showing the authentic `src/ui/` layout and controls — distinct from recorded real-world multi-WAN hardware benchmarks in [docs/TEST_RESULTS.md](docs/TEST_RESULTS.md) (see [`RULES.md`](RULES.md) §1).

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
| **`nethelper`** | Privileged network helper (`jumpup-nethelper`) | `AF_UNIX` NDJSON IPC, `systemd` socket, Polkit (`CAP_NET_ADMIN`) |
| **`steer`** | In-process socket-steering shim & bridge | `SteerPolicyBridge`, `SO_MARK`, `SteerMode::Bind` (zero manual `LD_PRELOAD`) |
| **`peer_sched`** | Dynamic score-based WAN assignment | Weighted scoring, tracker/DHT steering |
| **`piece_sched`** | Block completion latency & endgame tuning | `libtorrent` piece picker & slow-WAN cancel |
| **`recovery_mgr`** | Failover drainage & recovery ramp-up | Immediate abort on `DOWN`, `WARMUP` hysteresis |
| **`verifier`** | Hash verification & bad-peer quarantine | BEP 3 (SHA-1), BEP 52 (SHA-256), 2-strike ban |
| **`mptcp`** | Optional multipath TCP & VPS relay | Linux `IPPROTO_MPTCP`, `ip mptcp`, SOCKS5 |
| **`engine`** | Unified `libtorrent::session` wrapper | `JumpUpSessionPlugin`, per-WAN `listen_interfaces` |
| **`stats`** | Central telemetry & streaming | `StatsAggregator`, RFC 6455 WS, `AF_UNIX` / Pipes |
| **`ui`** | Embedded local Web Dashboard | HTTP/REST API, WebSocket SPA (`127.0.0.1:8080`) |
| **`config`** | User preferences & per-WAN policy | TOML (`$XDG_CONFIG_HOME/jumpup/config.toml` / `~/.config/jumpup/config.toml`, `/etc/jumpup/config.toml` fallback) |
| **`diag`** | Structured logging & packet-mark audit | `journald`, rotating files, diagnostic snapshots |
| **`platform`** | OS abstraction layer (6 PAL interfaces) | Linux (verified) · Windows & macOS (`NOT TESTED` live) |
| **`app` (`jumpup`)** | Production daemon entrypoint | CLI (`--config`, `--ui-bind`, `--ui-port`), lifecycle |

---

## 🚀 Quick Start

### 1. User Prerequisites

**Arch Linux** (primary target — build & runtime dependencies):

```bash
sudo pacman -Syu --noconfirm --needed \
  git base-devel cmake ninja pkgconf gcc \
  boost boost-libs libtorrent-rasterbar tomlplusplus \
  iproute2 nftables libmnl libnftnl libnetfilter_conntrack libnl \
  openssl zlib polkit xdg-utils curl
```

- `polkit` provides `pkexec` as an interactive privilege-escalation fallback when `jumpup-nethelper.socket` is not enabled.
- `xdg-utils` provides `xdg-open` for `jumpup-launch` and the desktop application entry to open the Web UI.
- `curl` is used by `jumpup-launch` to check Web UI readiness before opening your browser.

### 2. Build & System Install

```bash
cmake -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX=/usr \
  -DJUMPUP_ENABLE_ENGINE=ON \
  -DJUMPUP_BUILD_TESTS=OFF

cmake --build build
sudo cmake --install build
```

> **Tip:** To inspect the installed layout before writing to `/usr`, stage into a temporary directory with `DESTDIR="$PWD/stage" cmake --install build`.

### 3. Enable Helper & Launch

```bash
# Enable the socket-activated privileged helper (recommended for zero-prompt launch)
sudo systemctl enable --now jumpup-nethelper.socket

# Launch JumpUp (starts the daemon if needed and opens http://jumpup.localhost:8080 in app-window mode)
jumpup-launch
```

You can also launch **JumpUp** directly from your desktop application menu, or open **`http://jumpup.localhost:8080`** (or `http://127.0.0.1:8080`) in your browser once running.

To start the unprivileged `jumpup` daemon automatically on login:

```bash
systemctl --user enable --now jumpup.service
```

#### How Launching & Privilege Separation Work

- `jumpup` runs `libtorrent`, peer/piece scheduling, health probing, and the local Web UI **unprivileged** (no `root`, no `CAP_NET_ADMIN`, and no manual `LD_PRELOAD` — `libjumpup_steer.so` is linked with `INSTALL_RPATH`).
- Privileged routing (`ip rule`), `nftables` anti-leak rules, and `ip mptcp` operations are delegated to `jumpup-nethelper` over `/run/jumpup/nethelper.sock` (via `jumpup-nethelper.socket`), or via Polkit (`pkexec`) if the socket unit is not enabled.
- `jumpup-launch` reads `[ui]` `bind` and `port` from `$XDG_CONFIG_HOME/jumpup/config.toml` or `~/.config/jumpup/config.toml` (normalizing wildcard binds to `jumpup.localhost`, default `http://jumpup.localhost:8080`), starts `jumpup.service` (or `jumpup --non-interactive` in the background if `systemd --user` is unavailable, logging to `${XDG_STATE_HOME:-~/.local/state}/jumpup/launcher.log`), waits until the Web UI responds, and opens it as a standalone app window (`--app=...` via Chromium/Brave/Chrome, falling back to `xdg-open`).

### 4. Configuration

JumpUp resolves TOML configuration in the following order:

1. Explicit `--config <path>` (when passed on the CLI)
2. `$XDG_CONFIG_HOME/jumpup/config.toml` (or `~/.config/jumpup/config.toml` when `XDG_CONFIG_HOME` is unset)
3. `/etc/jumpup/config.toml` (system-wide fallback)

On first run without an existing configuration file, `jumpup` automatically creates `~/.config/jumpup/config.toml` (and initializes your default download directory). Any settings changed in the Web UI are saved back to your user config file, even if a read-only `/etc/jumpup/config.toml` is present.

---

## 📦 Packages & Releases

The **v1.0 GA** release is scoped to **Linux (`x86_64`)**. Experimental **Windows (`x64`)** and **macOS** installers/builds are published as **Beta / Preview** (`NOT TESTED` on native hardware; unsigned/ad-hoc signed). Prebuilt release artifacts, corresponding source archives, and checksums (`SHA256SUMS`) are published on [GitHub Releases](https://github.com/JustPirate/Jumpup/releases) via [`.github/workflows/release.yml`](.github/workflows/release.yml).

- **Native Distro Packages (`Arch`, `Debian/Ubuntu`, `Fedora`):**
  - **Arch Linux** ([`packaging/arch/PKGBUILD`](packaging/arch/PKGBUILD)): Build with `makepkg` or install the `.pkg.tar.zst` package. Uses Polkit (`pkexec`) out of the box; `jumpup-nethelper.socket` (`SocketMode=0666`) is intentionally **not** auto-enabled on install (opt in with `sudo systemctl enable --now jumpup-nethelper.socket`).
  - **Debian / Ubuntu** ([`packaging/debian/`](packaging/debian/control)): `.deb` built in CI on `ubuntu:24.04` (`--no-enable --no-start` systemd security invariant).
  - **Fedora** ([`packaging/rpm/jumpup.spec`](packaging/rpm/jumpup.spec)): `.rpm` built in CI on `fedora:latest` following vendor systemd presets.
- **Portable Tarball & AppImage ([`packaging/portable/`](packaging/portable/build_portable.sh), [`packaging/appimage/`](packaging/appimage/build_appimage.sh)):**
  - Built on `debian:bookworm` (`glibc 2.36` baseline) in release CI.
  - `jumpup` requires `jumpup-nethelper` or `CAP_NET_ADMIN` (exiting with code `77` on `EPERM`). Because Polkit requires `/usr/share/polkit-1/actions/org.jumpup.nethelper.policy` and FUSE-mounted AppImages (`/tmp/.mount_*`) are inaccessible to `pkexec`/`root`, extract the tarball or run `--appimage-extract` and execute `sudo ./install-helper.sh` once (or run `jumpup-nethelper --socket ...` manually and pass `--nethelper-sock`).
- **Windows & macOS (Beta / Preview):**
  - Windows (`NSIS .exe`, portable `.zip`) and macOS (`.dmg`, `.tar.gz`) packaging definitions are provided as **Beta / Preview** builds (`NOT TESTED` locally on Linux; lack Authenticode / Apple Developer ID notarization, so SmartScreen/Gatekeeper warnings will appear).

See the full **[Packaging & Release Guide](docs/PACKAGING.md)** for build instructions, dependency mappings, Polkit/FUSE constraints, and `GPL-2.0-only` bundling notes.

---

## 🛠️ Testing & Developer Guide

### Developer & Test-Only Dependencies

Running the unit, integration, and browser/SPA test suites additionally requires:

```bash
sudo pacman -Syu --noconfirm --needed \
  gtest procps-ng python nodejs tcpdump util-linux
```

See [DEPENDENCIES.md](docs/DEPENDENCIES.md) for optional diagnostic tools (`clang`, `wireshark-cli`, `sysstat`, `iperf3`) and exact package/license records.

### Developer Builds & Variants

```bash
# Full developer build (with libtorrent engine and unit tests)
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

### Running from the Build Tree (Developer CLI)

```bash
# Inspect CLI flags and version
./build/jumpup --version
./build/jumpup --help

# Run unprivileged from the build tree (uses BUILD_RPATH for libjumpup_steer.so;
# prompts via Polkit if jumpup-nethelper.socket is not enabled,
# or pass --nethelper-sock /path/to/sock for a pre-started helper)
./build/jumpup --ui-bind 127.0.0.1 --ui-port 8080

# Non-interactive mode with an explicit config path
./build/jumpup --non-interactive --config ~/.config/jumpup/config.toml
```

### Test Suites

```bash
# Rootless unit, packaging, & nethelper tests
ctest --test-dir build --output-on-failure

# Isolated netns privilege-separation integration check (unprivileged jumpup + jumpup-nethelper)
bash tests/integration/test_nethelper_netns.sh

# Phase 0–1 netns E2E tests (requires root / CAP_NET_ADMIN)
sudo bash tests/e2e/run_e2e.sh --tier all --build-dir build

# Phase 2–4 full-stack netns E2E tests (requires root / CAP_NET_ADMIN)
sudo bash tests/e2e_full/run_e2e_full.sh --tier all --build-dir build
```

### Testing Strategy

JumpUp has a layered test suite — from fast unit tests to full multi-WAN simulations:

| Layer | Location | Scope | Requires |
|:------|:---------|:------|:---------|
| **Unit** | `tests/unit/` | Per-module logic (Google Test) | Nothing special |
| **Integration** | `tests/integration/` | Routing & netns verification | `CAP_NET_ADMIN` |
| **E2E** | `tests/e2e/` | Multi-WAN simulation in isolated namespaces | `CAP_NET_ADMIN` |
| **E2E Full** | `tests/e2e_full/` | Full stack with gateway services | `CAP_NET_ADMIN` |

> **Note:** Performance and real-hardware tests follow [REAL_WORLD_TEST_PLAN.md](docs/REAL_WORLD_TEST_PLAN.md). Results that cannot be verified on available hardware are marked `NOT TESTED`, never fabricated. On Linux, controlled hardware benchmarks `E1`, `E1b`, and `E3` (`debian-13.8.0-amd64-netinst.iso`) passed (`2026-12-25`); `E2`, `E4`–`E10`, and live Windows/macOS compilation & runtime execution remain **`NOT TESTED`** on the Arch Linux development host.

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
| 📤 [Packaging & Release Guide](docs/PACKAGING.md) | Arch/Debian/Fedora packages, portable tarball & AppImage helper setup, CI releases |
| 🔬 [Networking Research](docs/NETWORKING_RESEARCH.md) | Verified Linux kernel constraints, socket binding behavior, PBR edge cases |
| 🧪 [Real World Test Plan](docs/REAL_WORLD_TEST_PLAN.md) | Multi-hardware test procedures with specific torrents and swarm conditions |
| 📊 [Phase 1 Findings](docs/PHASE1_FINDINGS.md) | Initial implementation results and validated assumptions |
| ✅ [Test Results](docs/TEST_RESULTS.md) | Recorded, repeatable test outcomes |
| 🐛 [Bug Audit Report](docs/BUG_REPORT.md) | 50-bug recursive audit (`BUG-01`–`BUG-50`) and post-fix verification log |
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

This project is licensed under the **GNU General Public License v2.0 (`GPL-2.0-only`)** with an **OpenSSL Linking Exception** for non-`libnftables` targets — see [LICENSE](LICENSE) and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

`libnftables` (`GPL-2.0-only`) and `libnftnl` (`GPL-2.0-or-later`) are strictly isolated inside `jumpup-nethelper` (`jumpup_route`), which has zero OpenSSL linkage; the `jumpup` daemon communicates with `jumpup-nethelper` exclusively over IPC and is covered by the OpenSSL linking exception for `libtorrent-rasterbar` + OpenSSL 3 (`Apache-2.0`). See [DEPENDENCIES.md](docs/DEPENDENCIES.md#5-license-vetting-notes-rulesmd-27) for the full dependency license analysis.

---

<div align="center">

**Built for Arch Linux** · **Powered by libtorrent** · **No VPS required**

*Use all your bandwidth. All of it.*

</div>
