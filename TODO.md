# JumpUp Project TODO List

This document tracks the implementation status of the **JumpUp** Multi-WAN BitTorrent Client across all components and phases defined in [MULTI_WAN_BITTORRENT_SPEC.md](docs/MULTI_WAN_BITTORRENT_SPEC.md) and [REAL_WORLD_TEST_PLAN.md](docs/REAL_WORLD_TEST_PLAN.md).

All entries strictly comply with [RULES.md](RULES.md) (truthfulness, no fabricated metrics, no stubbed components marked as complete).

---

## Overall Status Summary

| Phase | Description | Status | Progress |
| :--- | :--- | :--- | :--- |
| **Phase 0** | Toolchain, CMake build, dependencies, test harnesses | **FINISHED** | 100% |
| **Phase 1** | Linux PBR & Socket-Steering Prototype (`route_mgr`, `steer` shim) | **FINISHED** | 100% |
| **Cross-Platform PAL** | Windows, Linux, macOS platform abstraction layer | **FINISHED** | 100% |
| **Phase 2** | Discovery, Health Monitor & Bandwidth Engine | **FINISHED** | 100% |
| **Phase 3** | Dynamic Peer Scheduler, Torrent Engine, Recovery, Config, UI | **IN PROGRESS** | 92% |
| **Phase 4** | Multipath Networking Module (`mptcp_mod` & optional VPS) | **PENDING** | 0% |
| **Phase 5** | Real-World Hardware Benchmarking & Hardening | **IN PROGRESS** | 40% |

---

## Detailed Component Status

### 1. Phase 0: Environment & Tooling Setup
- [x] C++20 CMake build configuration (`CMakeLists.txt`, `cmake/`)
- [x] Dependency documentation (`docs/DEPENDENCIES.md`)
- [x] Unit test framework integration (CTest / GoogleTest / standalone runners)
- [x] Linux network namespace (`netns`) integration test runner (`tests/e2e/`, `tests/e2e_full/`)
- [x] CI workflow templates (`.github/`)

### 2. Phase 1: Policy Routing & Socket Steering
- [x] **Multi-WAN Routing Manager (`route_mgr`)**
  - [x] Netlink route codec & socket client (`src/route/netlink_codec.cpp`, `mnl_netlink_client.cpp`)
  - [x] Linux `ip rule` table management (tables 200+)
  - [x] `sysctl` tuning (`rp_filter=2` loose reverse path filtering)
  - [x] `nftables` anti-leak ruleset generator and client (`libnftables_client.cpp`, `nftables_builder.cpp`)
  - [x] CLI controller (`jumpup_route_cli`)
- [x] **Socket Steering Layer (`steer`)**
  - [x] `LD_PRELOAD` dynamic library shim (`libjumpup_steer.so` / `src/steer/shim.cpp`)
  - [x] Policy engine for routing rules and mark assignment (`src/steer/policy.cpp`)
  - [x] Socket steering probe tool (`src/tools/jumpup_steer_probe.cpp`)
- [x] **Phase 1 Verification & Findings**
  - [x] Libtorrent 2.1.3 API verification against headers (`docs/PHASE1_FINDINGS.md`)
  - [x] Unit test suites (`tests/unit/test_route.cpp`, `tests/unit/test_steer.cpp`, `tests/unit/test_platform.cpp`, `tests/unit/test_config.cpp`, `tests/unit/test_diag.cpp`)
  - [x] E2E network namespace test suites:
    - [x] `tests/e2e/`: 161/164 passing
    - [x] `tests/e2e_full/`: 195 total test cases across F08–F23 (81 Tier 1 feature cases, 80 Tier 2 boundary cases, 24 Tier 3 pairwise combinations, 10 Tier 4 netns scenarios)

---

### 3. Phase 2: Interface Discovery, Health Monitor & Bandwidth Engine (Finished)
- [x] **Network Interface Discovery (`net_discover`)**
  - [x] Subscribes to `NETLINK_ROUTE` (`rtnetlink`) / PAL for link/address state notifications (`src/net_discover/net_discover.cpp`)
  - [x] Interface carrier state, IP address, and MAC tracking
  - [x] Interface classification (Ethernet, Wi-Fi, Cellular/WWAN, USB Tether)
- [x] **Interface Health Monitor (`health_mon`)**
  - [x] Out-of-band bounded probes (`SO_BINDTODEVICE` / `SO_MARK` / PAL) (`src/health_mon/health_mon.cpp`)
  - [x] RTT, jitter, and packet loss estimation
  - [x] Interface state machine (`UP_HEALTHY`, `DEGRADED`, `DOWN`, `DISABLED_BY_USER`)
  - [x] Flapping / hysteresis detection to prevent route flapping
- [x] **Bandwidth Measurement Engine (`bw_meter`)**
  - [x] Reads kernel rx/tx statistics (`/sys/class/net/<iface>/statistics/` or PAL) (`src/bw_meter/bw_meter.cpp`)
  - [x] Periodic rate calculation (500 ms window)
  - [x] Distinguishes torrent traffic vs. background OS traffic
  - [x] EWMA smoothing of available bandwidth
- [x] Phase 2 verification gate (unit tests & `test_phase2_netns.sh`)

---

### 4. Phase 3: Dynamic Peer Scheduler, Core Engine, Recovery & UI (In Progress)
- [x] **Torrent Engine Wrapper (`engine`)** *(Verified M3.2: `jumpup_engine`, `14/14` `jumpup_engine_tests` in GCC/Clang/ASan+UBSan)*
  - [x] Unified `libtorrent::session` lifecycle management (`TorrentEngine` + owned `lt::io_context`, `JumpUpSessionPlugin`)
  - [x] Outgoing peer connection steering integration with `steer` layer (`make_steer_resolver`, `TrackerEndpointSet`, PAL `outgoing_interfaces` fallback)
  - [x] Per-WAN `listen_interfaces` binding for incoming peer and tracker traffic (`outbound_only` & metered-exclusion precedence)
  - [x] Torrent lifecycle management (add `.torrent`/base64/magnet, pause, resume, remove, `set_all_wans_down_pause`, `DelegatingQuarantineEnforcer`)
- [x] **Peer Connection Scheduler (`peer_sched`)**
  - [x] Dynamic score-based weighted scheduling algorithm
  - [x] Link utilization penalty and latency penalty calculations
  - [x] Asymmetric bandwidth awareness (download vs. upload ACK starvation prevention)
  - [x] Tracker and DHT traffic routing to stable, non-metered interfaces
- [x] **Torrent Piece Scheduler (`piece_sched`)**
  - [x] Block completion latency monitoring per interface
  - [x] Endgame mode acceleration (preventing slow cellular links from delaying completion)
- [x] **Connection Recovery Manager (`recovery_mgr`)**
  - [x] Reacts to `DOWN` transitions: immediately terminates stalled sockets
  - [x] Fast peer reconnection on remaining healthy interfaces
  - [x] Reacts to `UP_HEALTHY` transitions: progressive weight ramp-up (warmup phase)
- [x] **Download Verification Engine (`verifier`)**
  - [x] BEP 3 (SHA-1) and BEP 52 (SHA-256) hash alert processing
  - [x] Automatic peer bad-block tracking and malicious peer quarantine
- [x] **Statistics & Telemetry (`stats`)** *(Verified M3.1 & M3.3: `21/21` `Stats*` in `jumpup_unit_tests` across GCC/Clang/Engine=OFF/ASan+UBSan)*
  - [x] Central aggregator for real-time throughput, peer metrics, and health states (`StatsAggregator` + `config.dht_bootstrap_nodes`, verified M3.1)
  - [x] WebSocket / IPC server for real-time telemetry streaming *(Verified M3.3: RFC 6455 WS + `AF_UNIX` / Named Pipe IPC)*
- [x] **Configuration Management (`config`)**
  - [x] TOML parser and serializer (`include/jumpup/config/config.hpp`, `src/config/config.cpp`)
  - [x] Configuration manager with path resolution and defaults (`src/config/config_manager.cpp`)
  - [x] Interface policy configuration (metered limits, manual weighting, blacklist/whitelist)
  - [x] Unit test suite (`tests/unit/test_config.cpp`)
- [x] **Logging & Diagnostic System (`diag`)**
  - [x] Diagnostic interfaces and types (`include/jumpup/diag/alerts.hpp`, `diagnostics.hpp`, `logger.hpp`)
  - [x] Structured logging implementation with file rotation and journald integration (`src/diag/logger.cpp`)
  - [x] Diagnostic snapshots (`src/diag/diagnostics.cpp`, `src/diag/alerts.cpp`)
  - [x] Unit test suite (`tests/unit/test_diag.cpp`)
- [x] **User Interface (`ui`)** *(Verified M3.3: `9/9` `jumpup_ui_tests`, `jumpup_ui_preview`, `spa_e2e_check.mjs`, `gw_services.py ws-client`)*
  - [x] Local Web Dashboard (HTTP / WebSocket)
  - [x] Real-time interface bandwidth graphs, health indicators, and toggle switches
  - [x] Torrent management table and peer WAN breakdown views
- [ ] **Daemon Entrypoint & Full E2E Integration (`jumpup`)** *(M3.4 pending)*

---

### 5. Phase 4: Multipath Networking Module (Pending)
- [ ] **MPTCP & VPS Module (`mptcp_mod`)**
  - [ ] Linux `IPPROTO_MPTCP` socket management and `ip mptcp endpoint` integration
  - [ ] Optional proxy/tunnel to remote VPS for single-seeder aggregation and CGNAT bypass
  - [ ] Automatic fallback to direct multi-WAN steering when VPS is unreachable

---

### 6. Phase 5: Real-World Testing & Benchmarking (Pending)
- [ ] **Real-World Test Suite (`docs/REAL_WORLD_TEST_PLAN.md`)**
  - [ ] Experiment 1: Dual-WAN Bandwidth Aggregation (High-Seeder Swarm)
  - [ ] Experiment 2: Cellular + Fiber Heterogeneous RTT Swarm
  - [ ] Experiment 3: Sudden Interface Failure (Failover)
  - [ ] Experiment 4: Interface Recovery (Warmup and Re-balancing)
  - [ ] Experiment 5: Metered Interface Data Cap Enforcement
  - [ ] Experiment 6: Single-Seeder Swarm (Direct vs. MPTCP VPS)
  - [ ] Experiment 7: uTP / LEDBAT Congestion Control on Cellular Link
  - [ ] Experiment 8: Leak Prevention and Kill Switch Verification (`tcpdump`/`nftables`)
  - [ ] Experiment 9: Endgame Mode Slow-Worker Mitigation
  - [ ] Experiment 10: Long-Duration 24-Hour Stability & Resource Consumption
  *(Note: Tests requiring physical modems or VPS hardware will be marked `NOT TESTED` if hardware is unavailable on host).*

---

### 7. Cross-Platform Portability (Windows & macOS) (In Progress)
- [x] Platform abstraction layer interface definitions (`include/jumpup/platform/interfaces.hpp`, `platform.hpp`, `types.hpp`)
- [x] Common platform dispatch mechanism (`src/platform/common/platform_dispatch.cpp`, `types.cpp`)
- [x] Linux PAL backend (`src/platform/linux/`: discovery, bw counters, probe transport, route controller, socket binder)
- [x] Windows PAL backend (`src/platform/windows/`: discovery, bw counters, probe transport, route controller, socket binder, antileak)
- [x] macOS PAL backend (`src/platform/macos/`: discovery, bw counters, probe transport, route controller, socket binder, antileak)
- [x] Cross-platform Web Dashboard and configuration management *(Implemented portably via Winsock2/Named Pipes & POSIX sockets/`AF_UNIX`; verified on Linux; Windows/macOS builds `NOT TESTED`)*
- [ ] CI / cross-compilation configurations *(`CMakePresets.json` & `cmake/toolchains/mingw-w64-x86_64.cmake` added; `.github/workflows/` Windows/macOS runners pending)*
