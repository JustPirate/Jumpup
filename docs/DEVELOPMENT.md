# JumpUp Developer & Architecture Reference

This document contains the detailed module map, privilege-separation internals, developer build variants, test suites, and package-distribution notes moved out of the top-level [README](../README.md).

---

## Module Map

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

## How Launching & Privilege Separation Work

- `jumpup` runs `libtorrent`, peer/piece scheduling, health probing, and the local Web UI **unprivileged** (no `root`, no `CAP_NET_ADMIN`, and no manual `LD_PRELOAD` — `libjumpup_steer.so` is linked with `INSTALL_RPATH`).
- Privileged routing (`ip rule`), `nftables` anti-leak rules, and `ip mptcp` operations are delegated to `jumpup-nethelper` over `/run/jumpup/nethelper.sock` (via `jumpup-nethelper.socket`, configured with `SocketGroup=jumpup` and `SocketMode=0660`). `jumpup-nethelper` verifies `jumpup` group membership (or `root` / explicit `--allow-uid`) via `SO_PEERCRED` before accepting requests, and `pkexec` (Polkit) remains the interactive fallback when the socket is not enabled or accessible.
- `jumpup-launch` reads `[ui]` `bind` and `port` from `$XDG_CONFIG_HOME/jumpup/config.toml` or `~/.config/jumpup/config.toml` (normalizing wildcard binds to `jumpup.localhost`, default `http://jumpup.localhost:8080`), starts `jumpup.service` (or `jumpup --non-interactive` in the background if `systemd --user` is unavailable, logging to `${XDG_STATE_HOME:-~/.local/state}/jumpup/launcher.log`), waits until the Web UI responds, and opens it as a standalone app window (`--app=...` via Chromium/Brave/Chrome, falling back to `xdg-open`).

### Configuration Precedence

JumpUp resolves TOML configuration in the following order:

1. Explicit `--config <path>` (when passed on the CLI)
2. `$XDG_CONFIG_HOME/jumpup/config.toml` (or `~/.config/jumpup/config.toml` when `XDG_CONFIG_HOME` is unset)
3. `/etc/jumpup/config.toml` (system-wide fallback)

On first run without an existing configuration file, `jumpup` automatically creates `~/.config/jumpup/config.toml` (and initializes your default download directory). Any settings changed in the Web UI are saved back to your user config file, even if a read-only `/etc/jumpup/config.toml` is present.

---

## Developer & Test-Only Dependencies

Running the unit, integration, and browser/SPA test suites additionally requires:

```bash
sudo pacman -Syu --noconfirm --needed \
  gtest procps-ng python nodejs tcpdump util-linux
```

See [DEPENDENCIES.md](DEPENDENCIES.md) for optional diagnostic tools (`clang`, `wireshark-cli`, `sysstat`, `iperf3`) and exact package/license records.

---

## Developer Builds & Variants

```bash
# Full developer build (with libtorrent engine and unit tests)
cmake -B build -G Ninja \
  -DCMAKE_CXX_COMPILER=g++ \
  -DJUMPUP_ENABLE_ENGINE=ON \
  -DJUMPUP_BUILD_TESTS=ON

cmake --build build
```

### Core modules only (no libtorrent/Boost)

```bash
cmake -B build -G Ninja -DJUMPUP_ENABLE_ENGINE=OFF
cmake --build build
```

### Clang

```bash
cmake -B build -G Ninja -DCMAKE_CXX_COMPILER=clang++
cmake --build build
```

### Makefile fallback

```bash
make test                       # GCC
CXX=clang++ make clean test     # Clang
```

### AddressSanitizer + UndefinedBehaviorSanitizer

```bash
cmake -B build-asan -G Ninja \
  -DJUMPUP_ENABLE_SANITIZERS=ON \
  -DJUMPUP_BUILD_TESTS=ON
cmake --build build-asan
ctest --test-dir build-asan --output-on-failure
```

---

## Running from the Build Tree (Developer CLI)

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

---

## Test Suites & Strategy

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

| Layer | Location | Scope | Requires |
|:------|:---------|:------|:---------|
| **Unit** | `tests/unit/` | Per-module logic (Google Test) | Nothing special |
| **Integration** | `tests/integration/` | Routing & netns verification | `CAP_NET_ADMIN` |
| **E2E** | `tests/e2e/` | Multi-WAN simulation in isolated namespaces | `CAP_NET_ADMIN` |
| **E2E Full** | `tests/e2e_full/` | Full stack with gateway services | `CAP_NET_ADMIN` |

> **Note:** Performance and real-hardware tests follow [REAL_WORLD_TEST_PLAN.md](REAL_WORLD_TEST_PLAN.md). Results that cannot be verified on available hardware are marked `NOT TESTED`, never fabricated. On Linux, controlled hardware benchmarks `E1`, `E1b`, and `E3` (`debian-13.8.0-amd64-netinst.iso`) passed (`2026-12-25`); `E2`, `E4`–`E10`, and live Windows/macOS compilation & runtime execution remain **`NOT TESTED`** on the Arch Linux development host.

---

## Requirements

| Requirement | Minimum | Recommended |
|:------------|:--------|:------------|
| **OS** | Linux kernel 6.x | Arch Linux (x86_64) |
| **C++ Standard** | C++20 | — |
| **Compiler** | GCC 13 / Clang 17 | GCC 16+ / Clang 23+ |
| **Build System** | CMake 3.22 | CMake 4.5+ with Ninja |
| **libtorrent** | 2.0.10 | 2.1.3+ |
| **Boost** | 1.83 | 1.92+ |
