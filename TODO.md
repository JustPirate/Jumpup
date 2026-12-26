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
| **Windows & macOS Readiness (§15)** | Cross-platform Engine=ON presets, steering, desktop UX, native installers, CI, & verification kit | **CODE/DOCS AUTHORED ON LINUX; NATIVE RUNS `NOT TESTED`** | Authored & Linux-tested; Windows/macOS native builds, installers, GUI, & multi-WAN runtime **`NOT TESTED`** |
| **Phase 2** | Discovery, Health Monitor & Bandwidth Engine | **FINISHED** | 100% |
| **Phase 3** | Dynamic Peer Scheduler, Torrent Engine, Recovery, Config, UI, Daemon | **FINISHED** | 100% |
| **Phase 4** | Multipath Networking Module (`mptcp_mod` & optional VPS) | **FINISHED** | 100% |
| **Phase 5** | Real-World Hardware Benchmarking & Hardening | **In Progress (`E1`, `E1b`, `E3` PASSED; `E2`, `E4`–`E10` `NOT TESTED`)** | `E1`/`E1b`/`E3` verified `2026-12-25` (`debian-13.8.0-amd64-netinst.iso`); live 3-WAN observed `2026-12-26`; remaining formal ISO runs `NOT TESTED` |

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
    - [x] `tests/e2e/`: 164/164 passing (70 Tier 1, 70 Tier 2, 16 Tier 3, 8 Tier 4)
    - [x] `tests/e2e_full/`: 198/198 passing across F08–F23 (84 Tier 1 feature cases, 80 Tier 2 boundary cases, 24 Tier 3 pairwise combinations, 10 Tier 4 netns scenarios)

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

### 4. Phase 3: Dynamic Peer Scheduler, Core Engine, Recovery & UI (Finished)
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
- [x] **User Interface (`ui`)** *(Verified M3.3 & Section 8: `10/10` `jumpup_ui_tests`, `verify_dashboard_browser.mjs --run-spa-check`, `spa_e2e_check.mjs`, `gw_services.py ws-client`; modular assets `src/ui/assets/` synced via `tools/sync_dashboard_assets.py`; temporary `jumpup_ui_preview` & `preview_mode` removed)*
  - [x] Local Web Dashboard (HTTP / WebSocket)
  - [x] Real-time interface bandwidth graphs, health indicators, and toggle switches
  - [x] Torrent management table and peer WAN breakdown views
- [x] **Daemon Entrypoint & Full E2E Integration (`jumpup`)** *(Verified M3.4: `src/app/main.cpp`, `8/8` `jumpup_daemon_tests`, `198/198` `tests/e2e_full`)*

---

### 5. Phase 4: Multipath Networking Module (Finished)
- [x] **MPTCP & VPS Module (`mptcp_mod`)** *(Verified M4: `src/mptcp/mptcp.cpp`, `14/14` `jumpup_mptcp_tests`, `T1-F17-*`/`T2-F17-*`/`T3-14`/`T3-15`/`T4-05` in `tests/e2e_full`)*
  - [x] Linux `IPPROTO_MPTCP` socket management and `ip mptcp endpoint` integration
  - [x] Optional proxy/tunnel to remote VPS for single-seeder aggregation and CGNAT bypass *(SOCKS5/MPTCP relay verified in `netns`; physical remote VPS `E8` remains `NOT TESTED`)*
  - [x] Automatic fallback to direct multi-WAN steering when VPS is unreachable

---

### 6. Phase 5: Real-World Testing & Benchmarking (In Progress: `E1`, `E1b`, `E3` `PASSED`; Remaining `NOT TESTED`)
- [ ] **Real-World Test Suite (`docs/REAL_WORLD_TEST_PLAN.md` & `docs/TEST_RESULTS.md` §4)**
  - [x] **E1 / E1b:** Single-WAN baselines (`wlan0` Wi-Fi `37.853 Mbps` avg / `206.27s`; `enp0s20f0u2` USB tether `40.526 Mbps` avg / `201.64s`, `debian-13.8.0-amd64-netinst.iso`, `2026-12-25`) — **PASSED**
  - [ ] **E2:** Single-WAN Wired Ethernet baseline (`enp63s0`) — **`NOT TESTED`** (pending dedicated official-ISO run)
  - [x] **E3:** Two-Interface Operation (`wlan0 + enp0s20f0u2` `42.483 Mbps` avg / `59.436 Mbps` peak / `183.23s`, `debian-13.8.0-amd64-netinst.iso`, `2026-12-25`) — **PASSED** *(wired `wlan0 + enp63s0` variant pending)*
  - [ ] **E4:** Three-Interface Operation (`enp63s0 + wlan0 + enp0s20f0u2`) — **`NOT TESTED`** *(live 3-WAN peer distribution observed in progress on `2026-12-26`; formal completed official-ISO run pending)*
  - [ ] **E5 + E6:** Mid-Download Interface Failure & Recovery — **`NOT TESTED`** (stopped mid-run before completion on `2026-12-25`)
  - [ ] **Metered Cap Enforcement:** `Metered_cap_usb` (`50 MB` cap on `enp0s20f0u2`) — **`NOT TESTED`**
  - [ ] **E7:** TCP vs. uTP Comparison — **`NOT TESTED`**
  - [ ] **E8:** Remote MPTCP VPS Tunnel (kept as optional advanced feature) — **`NOT TESTED`** (no VPS configured)
  - [ ] **E9:** Multiple Simultaneous Torrents (3 official Linux ISOs) — **`NOT TESTED`**
  - [ ] **E10:** Long-Duration Stability (`>= 4 hours`) — **`NOT TESTED`** (pending sustained run)
- [x] **Step 3 Live Hardware Bugfixes & Regression Tests (`c3dee09`, `091bf16`, `8577243`, `87ce2e4`)**
  - [x] `c3dee09` / `091bf16`: Scope consumer non-`strict_unmarked` `nftables` `jumpup_antileak` drops to JumpUp `fwmark` (`0x1000..0xffff`) so host OS traffic on disabled interfaces is not blocked, and ignore unusable link-local WAN addresses across `platform`, `net_discover`, `health_mon`, and `engine`
  - [x] `8577243` / `87ce2e4`: Default `health.probe_targets` to port 443 endpoints (`1.1.1.1:443`, `8.8.8.8:443`, `9.9.9.9:443`) to avoid port-80 ISP interference

---

### 7. Cross-Platform Portability (`v1.0.0` GA: Linux `x86_64`; Windows & macOS Beta / Preview Tracked in §15)
- [x] Platform abstraction layer interface definitions (`include/jumpup/platform/interfaces.hpp`, `platform.hpp`, `types.hpp`)
- [x] Common platform dispatch mechanism (`src/platform/common/platform_dispatch.cpp`, `types.cpp`)
- [x] Linux PAL backend (`src/platform/linux/`: discovery, bw counters, probe transport, route controller, socket binder) — **Primary & verified GA platform for `v1.0.0` Linux `x86_64` release**
- [x] Windows PAL backend (`src/platform/windows/`: discovery, bw counters, probe transport, route controller, socket binder, antileak) — *Hardened in §15 (WFP path resolution, route cleanup, tray/notifications); native builds & runtime **`NOT TESTED`** on Linux host*
- [x] macOS PAL backend (`src/platform/macos/`: discovery, bw counters, probe transport, route controller, socket binder, antileak) — *Hardened in §15 (`pf` source-IP + UID scoping, IPv6 socket binding, tray/notifications); native builds & runtime **`NOT TESTED`** on Linux host*
- [x] Cross-platform Web Dashboard and configuration management *(Implemented portably via Winsock2/Named Pipes & POSIX sockets/`AF_UNIX`; verified on Linux; Windows/macOS builds **`NOT TESTED`**)*
- [x] CI / cross-compilation configurations *(`.github/workflows/ci.yml` Windows (`MSVC`/`MinGW-w64`) & macOS (`AppleClang`) jobs, `CMakePresets.json`, and `cmake/toolchains/mingw-w64-x86_64.cmake`; see §15 for `Engine=ON` presets, native installers, and verification kit — all native Windows/macOS runs **`NOT TESTED`** locally)*

---

### 8. Next UI & Cleanup Backlog (qBittorrent-Style UX & Mock Removal) (Finished)
- [x] **qBittorrent-Style Web UI Improvements (`src/ui/assets/`, `src/ui/dashboard_assets.hpp`, `src/ui/ui_server.cpp`)** *(Verified via `10/10` `jumpup_ui_tests`, `jumpup_ui_browser_harness` + `tests/ui/verify_dashboard_browser.mjs --run-spa-check`, and `tools/sync_dashboard_assets.py --check`)*
  - [x] Separate cluttered `Overview` tab into dedicated views/panels (Torrents front-and-center, WAN Interfaces, MPTCP/Settings, Alerts, Diagnostics)
  - [x] Add Torrent status filter sidebar (`All`, `Downloading`, `Seeding`, `Paused`, `Completed`, `Errored`), search box, and sortable columns
  - [x] Add bottom Torrent Detail Inspector pane (`General`, `Trackers`, `Peers` with per-WAN interface column, `Content` file list & priorities)
  - [x] Add bulk torrent controls (checkboxes, `Pause All`, `Resume All`, batch remove)
  - [x] Move Add-Torrent form into a modal dialog with drag-and-drop `.torrent` support
  - [x] Add confirmation dialog before destructive actions (`Delete downloaded files on remove`)
  - [x] Add global DL/UL speed limiters and global BitTorrent settings modal
- [x] **Remove Mock / Simulated Preview Code (`MOCK.md` Priority 1)**
  - [x] Remove `jumpup_ui_preview` (`src/tools/jumpup_ui_preview.cpp` deleted, removed from `cmake/ui.cmake`) and `preview_mode` plumbing across `stats`, `ui`, and tests now that M3.4 `jumpup` daemon is integrated

---

### 9. Category 2: Zero-Friction Launch & Privilege Separation
- [x] **Privileged Network Helper (`jumpup-nethelper`)**
  - [x] `jumpup_nethelper_proto`, `jumpup_nethelper_client`, `jumpup_nethelper_server`, and `jumpup-nethelper` binary (`cmake/nethelper.cmake`, `src/nethelper/`, `src/tools/jumpup_nethelper.cpp`) isolating `RouteManager` (`ip rule`, `nftables` anti-leak, `sysctl`) and `ip mptcp` behind `AF_UNIX` / `--systemd` / `--stdio` IPC with automatic teardown on disconnect
  - [x] Unprivileged `jumpup` helper discovery (`/run/jumpup/nethelper.sock`, `pkexec --stdio`, `--nethelper-sock`, `--no-pkexec`, exit code `77`), `SteerMode::Bind` fallback, `LinuxProbeTransport` & `MptcpManager` `SO_MARK` fallback, and `allow_strict_unmarked` guard
- [x] **Eliminate Manual `LD_PRELOAD`**
  - [x] Direct `-Wl,--no-as-needed` linkage of `libjumpup_steer.so` with `BUILD_RPATH` and `INSTALL_RPATH` (`$ORIGIN/<rel_libdir>`)
  - [x] Rate-limited stderr fallback warning in `src/steer/shim.cpp` and `jumpup_no_preload_steer_tests`
- [x] **Desktop, Launcher, Polkit, & `systemd` Packaging (`packaging/`, `cmake/packaging.cmake`)**
  - [x] `packaging/bin/jumpup-launch.in` (POSIX `sh` launcher with XDG TOML `[ui]` URL resolution, `systemd --user` / background launch, and `xdg-open`)
  - [x] `jumpup.desktop.in`, `jumpup.svg`, `org.jumpup.nethelper.policy.in`, `jumpup.service.in`, `jumpup-nethelper.socket`, `jumpup-nethelper.service.in`
  - [x] `jumpup_packaging_tests` (`tests/unit/test_packaging.cpp`) and `tests/integration/test_nethelper_netns.sh`

---

### 10. Category 3: Security Hardening for End Users (Finished)
- [x] **Web UI Authentication & CSRF Protection (`src/ui/ui_server.cpp`, `src/common/crypto.cpp`)**
  - [x] Token/PBKDF2 password authentication for Web UI HTTP & WebSocket endpoints (mandatory whenever `ui.bind` is configured outside loopback `127.0.0.1` / `::1`, with ephemeral `ui.token` / `local.token` generation and login rate limiting)
  - [x] `Host`/`Origin`/`Sec-Fetch-Site` validation and CSRF token protection on mutating REST endpoints and WebSocket upgrades
- [x] **Crash Recovery & Routing Safety (`src/tools/jumpup_nethelper.cpp`, `src/route/route_manager.cpp`)**
  - [x] Verified stale `nftables` (`table inet jumpup_antileak`) and `ip rule` cleanup on `jumpup-nethelper` startup/restart after unclean termination (`tests/integration/test_nethelper_netns.sh` and `jumpup_nethelper_tests`)

---

### 11. Category 4: Consumer UX & OS Integration Polish (Finished)
- [x] **In-UI First-Run Onboarding Wizard & Folder Picker (`src/ui/assets/`, `src/ui/ui_server.cpp`, `src/app/main.cpp`)**
  - [x] Web UI first-run setup flow (`/api/v1/onboarding/complete`) for download directory selection, detected WAN inspection, and metered/cellular link confirmation (preventing accidental mobile data usage)
  - [x] Visual Folder Browser modal (`/api/v1/fs/browse`, `/api/v1/fs/mkdir`, Quick Locations, free space, `+ Create Folder`) + local native desktop picker (`/api/v1/fs/pick-dir` via `zenity`/`kdialog`) on all Save Directory inputs, plus consistent `~/` expansion & `save_dir` validation across Onboarding, Settings, and Add Torrent *(verified in `UiTest.FolderBrowserAndSaveDirValidation` & `verify_dashboard_browser.mjs`)*
- [x] **OS & Desktop Integration (`packaging/`, `src/platform/linux/desktop_notifier.cpp`, `src/platform/linux/tray_sni.cpp`)**
  - [x] Registered `MimeType=x-scheme-handler/magnet;application/x-bittorrent;` in `jumpup.desktop` and implemented `magnet:` / `.torrent` / `file://` URI forwarding via `jumpup-launch` to the running daemon/UI
  - [x] Desktop notifications (`org.freedesktop.Notifications` / `notify-send`) for download completion, interface failover, and metered cap alerts, plus optional `StatusNotifierItem` system tray indicator (`enable_tray`)
- [x] **Consumer Edge-Case Resilience (`src/diag/error_formatter.cpp`, `src/engine/engine.cpp`, `src/ui/ui_server.cpp`)**
  - [x] Low-disk-space / disk-full alerts & auto-pause (`pause_on_disk_full`), clear zero-WAN offline banner (`all_wans_down_paused`), optional UPnP/NAT-PMP port mapping setting (`enable_upnp`, `enable_natpmp`), and human-friendly UI error messages instead of raw `errno` strings *(verified across `11/11` CTest suites, `sync_dashboard_assets.py --check`, `verify_dashboard_browser.mjs --run-spa-check`, and `test_nethelper_netns.sh`)*

---

### 12. Category 5: Real-World Hardware & Cross-Platform Validation (In Progress: `E1`, `E1b`, `E3` `PASSED`; Remaining `NOT TESTED`)
- [ ] **Physical Multi-WAN Hardware Benchmarks (`docs/REAL_WORLD_TEST_PLAN.md` & `docs/TEST_RESULTS.md` §4)**
  - [x] Verify `E1` (`wlan0`), `E1b` (`enp0s20f0u2`), and `E3` (`wlan0 + enp0s20f0u2`) on `debian-13.8.0-amd64-netinst.iso` (`2026-12-25`) plus live 3-WAN consumer observation on `enp63s0 + wlan0 + enp0s20f0u2` (`2026-12-26`)
  - [ ] Run formal official-ISO completions for `E2`, `E4`, `E5+E6`, `Metered_cap_usb`, `E7`, `E9`, and `E10` soak (`>= 4 hours`); `wwan0` and optional `E8` (remote MPTCP VPS) remain **`NOT TESTED`**
- [ ] **Alternative Network Stack Verification**
  - [ ] `NetworkManager+systemd-networkd` coexistence (`ju-sd0`) verified live on `2026-12-25`; standalone `systemd-networkd` (with `NetworkManager` disabled) and `mptcpd` remain **`NOT TESTED`**
- [x] **Windows & macOS Release Scope Decision**
  - [x] **`v1.0.0` GA release explicitly scoped to Linux (`x86_64`)**; Windows and macOS PAL & packaging builds remain designated **Beta / Preview** (`NOT TESTED` on native hardware, unsigned/ad-hoc signed)

---

### 13. Category 6: Distro Packaging & Release Distribution (Specs & CI Workflow Implemented; Native `.deb`/`.rpm`/`.AppImage` Binaries Built in CI, `NOT TESTED` Locally on Arch)
- [x] **Linux Native Packages** *(CMake `install()` & CPack rules in `cmake/packaging.cmake`, `cmake/cpack.cmake`, `cmake/CPackProjectConfig.cmake.in`)*
  - [x] Add Arch Linux `PKGBUILD` & `jumpup.install` (`packaging/arch/`, `-DCMAKE_INSTALL_LIBEXECDIR=lib`, `systemd` preset & `jumpup-nethelper.socket` `SocketMode=0666` non-enablement notes) *(local verification builds `.pkg.tar.zst` via `makepkg`)*
  - [x] Add Debian/Ubuntu `.deb` (`packaging/debian/{control,rules,changelog,copyright,postinst,prerm,postrm}` + CPack `DEB` config with `dh_installsystemd --no-enable --no-start` and `dh_shlibdeps --dpkg-shlibdeps-params=--ignore-missing-info`) and Fedora `.rpm` (`packaging/rpm/jumpup.spec` with `%autosetup -n Jumpup-%{version}` and `%systemd_post`/`%systemd_preun` presets) with required dependencies (`libtorrent-rasterbar`/`rb_libtorrent`, `libmnl`, `libnftables`/`nftables`, `tomlplusplus`, `polkit`) *(local verification covers syntax/manifest checks; live `.deb` via `dpkg-deb`/`dpkg-buildpackage` and `.rpm` via `rpmbuild` run in CI and are **`NOT TESTED`** locally on Arch)*
  - [x] Evaluate and package portable tarball (`packaging/portable/{build_portable.sh,install-helper.sh}`, `$ORIGIN/../lib` `RUNPATH`, `.tar.xz`) and AppImage (`packaging/appimage/{AppRun,build_appimage.sh}`, exit code `77` propagation, `--dir-only` `AppDir`), and document Polkit/FUSE/`jumpup-nethelper` setup constraints and `GPL-2.0-only` bundling obligations in `docs/PACKAGING.md` *(local verification builds `.tar.xz` and `AppDir`; final `.AppImage` via `appimagetool` runs in CI and is **`NOT TESTED`** locally on Arch)*
- [x] **Automated Release Pipeline**
  - [x] Add GitHub Releases CI workflow on version tags (`v*`) and `workflow_dispatch` (`.github/workflows/release.yml`) to build Arch `.pkg.tar.zst`, Ubuntu 24.04 `.deb`, Fedora `.rpm`, portable `.tar.xz`, and `.AppImage`, generate/verify `SHA256SUMS`, and publish GitHub Release artifacts *(YAML schema & workflow structure checked locally; end-to-end tag workflow execution **`NOT TESTED`** locally)*
- [ ] **CI-Only Binary Artifact Builds (Host Environment Gap)**
  - [ ] Live `.deb` (`dpkg-deb` / `dpkg-buildpackage`), `.rpm` (`rpmbuild`), and SquashFS `.AppImage` (`appimagetool`) binary generation & full `.github/workflows/release.yml` tag execution — **`NOT TESTED`** locally on Arch Linux (absent host tools; executed in Ubuntu/Fedora CI containers)

---

### 14. Category 7: Consumer Web UI & App-Window Polish (Finished)
- [x] **Browser Tab Identity & Standalone App Window (`src/ui/`, `packaging/bin/jumpup-launch.in`, `tools/sync_dashboard_assets.py`)** *(Verified via `jumpup_ui_tests`, `jumpup_packaging_tests`, `11/11` `ctest` suites, `tools/sync_dashboard_assets.py --check` (`7` source files; `24` text chunks + `2` PNG icon byte arrays), `verify_dashboard_browser.mjs --run-spa-check`, and live `jumpup-launch` checks)*
  - [x] Short live `<title>` in browser tabs (`JumpUp` when idle; `↓ <rate> · JumpUp` / `↑ <rate> · JumpUp` / `<N> active · JumpUp` when transferring) instead of truncated `JumpUp — Multi-WAN Mis...`
  - [x] Serve `GET /favicon.svg` (`packaging/icons/jumpup.svg`) and `GET /manifest.webmanifest` (`src/ui/assets/manifest.webmanifest`) from `UiServer`, embedded into `src/ui/dashboard_assets.hpp` via `tools/sync_dashboard_assets.py` and linked from `index.html`
  - [x] Launch in standalone app-window mode (`--app=...` on Brave/Chromium/Chrome in `PATH` when GUI display is present, with `--no-app` / `JUMPUP_LAUNCH_APP=0`, `xdg-open`, and stdout fallback) so `127.0.0.1:8080` is hidden like a native desktop app
  - [x] Support RFC 6761 `jumpup.localhost` (and valid `*.localhost` subdomains) in `jumpup-launch` (`BROWSER_URL`, keeping `UI_URL` numeric for readiness/API probes) and `UiServer` `Host`/`Origin`/`Sec-Fetch-Site`/CSRF/WebSocket validation
- [x] **Non-Tech Visual & Terminology Cleanup (`src/ui/assets/{index.html,dashboard.css,dashboard.js}`)**
  - [x] Replace technical header/tab jargon (`LINUX`, `PBR`, `ANTI-LEAK`, `FWMARK`, `MPTCP`, `LIVE #...`, `Mission Control`, `WAN Interfaces`) with consumer-friendly labels (`Protected · N Connections Active`, `Downloads`, `Connections`, `Settings`), keeping kernel/PBR details in **Diagnostics**
  - [x] Move `MPTCP TUNNEL` and `SHA-1 / SHA-256` sub-details out of `.hud-strip` into **Settings / Diagnostics**; surface `Free Disk Space` (`#kpi-disk-free`, retained across WebSocket ticks)
  - [x] Show friendly interface labels (`USB Tethering`, `Wi-Fi`, `Ethernet`, `Cellular`) with raw interface names (`enp0s20f0u2`, `wlan0`, `enp63s0`) as muted subtitles, and human statuses (`Online`, `Paused`, `Offline`, `Slow`, `Connecting`) instead of `UP_HEALTHY` / `DISABLED_BY_USER`
  - [x] Standardize speed units on binary byte-rates (`B/s`, `KiB/s`, `MiB/s`, `GiB/s`) across the HUD, charts, connection cards/drawer, flow diagram, and torrent table/inspector (removing mixed `bit/s` / `kbit/s` / `Mbit/s`)
  - [x] Relocate the **Live Traffic Flow** panel to the **Connections** tab as a collapsible `#flow-section` to give the transfer list and chart more space

---

### 15. Windows & macOS Production Consumer Readiness Plan (Code/Packaging Authored on Linux Host; Native Windows & macOS Execution `NOT TESTED`)

> **Truthfulness Notice ([RULES.md](RULES.md) §1.1, §1.6, §3.13):** All C++ code, CMake/CPack definitions, `vcpkg.json`, icons, CI/Release workflows, and verification scripts below were authored and statically/unit-tested on the Arch Linux host. **Every native Windows (`MSVC` / `MinGW-w64`) and macOS (`AppleClang`) compilation, `ctest` run, `.exe`/`.zip`/`JumpUp.app`/`.dmg` packaging build, desktop GUI check, and live multi-WAN socket/firewall execution remains `NOT TESTED` until executed on native Windows/macOS machines or GitHub Actions runners.**

#### Step 1: Build Configuration & Dependencies (`vcpkg.json`, `CMakePresets.json`, `cmake/engine.cmake`)
- [x] Add `vcpkg.json` manifest with base dependencies (`tomlplusplus`, `gtest`) and `"features": { "engine": { "dependencies": ["libtorrent", "openssl"] } }` so `Engine=OFF` presets stay insulated (`-DVCPKG_MANIFEST_MODE=OFF`) *(JSON validated on Linux host; native `vcpkg` install **`NOT TESTED`**)*
- [x] Add `Engine=ON` presets in `CMakePresets.json`: `windows-msvc-engine` (`VCPKG_TARGET_TRIPLET=x64-windows`, `VCPKG_MANIFEST_FEATURES=engine`, `JUMPUP_ENABLE_ENGINE=ON`) and `macos-clang-engine` (`CMAKE_PREFIX_PATH="$env{HOMEBREW_PREFIX};/opt/homebrew;/usr/local"`, `JUMPUP_ENABLE_ENGINE=ON`) *(validated via `cmake --list-presets` & JSON parser on Linux host; native configure/build **`NOT TESTED`**)*
- [x] Add Windows Win32 definitions (`_WIN32_WINNT=0x0601`, `WIN32_LEAN_AND_MEAN`, `NOMINMAX`) and socket/IPHelper linkage (`ws2_32`, `iphlpapi`) in `cmake/engine.cmake`, `tests/unit/engine_tests.cmake`, and `tests/unit/m2_lt_tests.cmake` *(native MSVC engine build **`NOT TESTED`**)*
- [ ] Run native `windows-msvc-engine` (`vcpkg`) and `macos-clang-engine` (Homebrew: `cmake`, `ninja`, `pkg-config`, `boost`, `openssl@3`, `libtorrent-rasterbar`, `tomlplusplus`, `googletest`) configure, build, and `ctest` — **`NOT TESTED`**

#### Step 2: Multi-WAN Steering & Privilege Model (`src/platform/`, `src/config/`, `src/engine/`, `src/app/`)
- [x] Align canonical interface identity (`native_id` `{GUID}` on Windows, BSD `enX` on macOS vs friendly display `ifname`), accept sanitized display keys in `config::validate_interface_policy()` while preserving existing `EINVAL` rejections, resolve policies by both `ifname` and `native_id` across `net_discover`, `health_mon`, `bw_meter`, `stats`, `engine`, and `ui_server`, and use `native_id`-preferred URL routes in `dashboard.js` *(verified by Linux `ctest` & `verify_dashboard_browser.mjs`; native Windows/macOS adapter enumeration **`NOT TESTED`**)*
- [x] Gate `TorrentEngine::format_wan_listen_endpoints()` and `format_wan_outgoing_endpoints()` device-ID emission on `(deps_.socket_binder != nullptr && !caps.pbr_supported && caps.socket_bind_supported)` — emitting `{GUID}` on Windows (`IP_UNICAST_IF`/`IPV6_UNICAST_IF`) and BSD `enX` on macOS when usable IPv4 exists (`IP_BOUND_IF`), while falling back to normalized global IPv6 literals for IPv6-only macOS WANs (documenting the upstream `libtorrent` 2.1.3 `bind_to_device.hpp` IPv6 `IP_BOUND_IF` `EINVAL` limitation) *(verified with fake Windows/macOS `ISocketBinder` unit tests in `test_engine.cpp` on Linux; live Windows/macOS packet steering **`NOT TESTED`**)*
- [x] Fix unprivileged vs. optional elevated startup (`src/app/main.cpp`): supply `deps.socket_binder` unconditionally, degrade cleanly to per-socket steering when `!caps.has_elevation` on Windows/macOS without failing startup, fix `WinAntiLeakController::resolve_app_path_wide()` (`GetModuleFileNameW` absolute-path resolution for WFP) & `WinRouteController` managed-row cleanup, fix `MacPfAnchorManager` (`com.apple/jumpup_antileak` with `from <wan_ip>` source-matched `route-to` rules + mandatory `user <uid>` scoping via `--pf-uid` / `JUMPUP_PF_UID` / `SUDO_UID`), fix `MacSocketBinder` `AddressFamily::Any` IPv6 binding (`IPV6_BOUND_IF`), and localize `src/diag/error_formatter.cpp` messages per OS *(Linux `ctest` passing; live Windows WFP/IP Helper & macOS `pfctl`/`IP_BOUND_IF` **`NOT TESTED`**)*
- [ ] Verify live Windows `IP_UNICAST_IF` + optional Admin WFP (`netsh wfp show filters`) and macOS `en*` `IP_BOUND_IF` + optional `sudo --pf-uid` `pfctl -a com.apple/jumpup_antileak -sr` on real multi-WAN hardware — **`NOT TESTED`**

#### Step 3: Desktop & Web UI Integration (`src/platform/{windows,macos}/`, `src/ui/`, `packaging/{windows,macos}/`)
- [x] Implement native Win32 system tray & toast notifications (`src/platform/windows/win_tray.cpp` `Shell_NotifyIconW`, `win_desktop_notifier.cpp` `NIF_INFO`) and macOS AppKit `NSStatusBar` + notifications (`src/platform/macos/mac_tray.mm`, `mac_desktop_notifier.mm` with `NSBundle.mainBundle.bundleIdentifier` guard + `osascript`/degraded headless fallback) and `open_url_in_browser()` (`ShellExecuteW` / `open`) *(compiled/tested on Linux stubs; native Windows/macOS compilation & GUI rendering **`NOT TESTED`**)*
- [x] Implement Windows drive-root browsing (`GET /api/v1/fs/browse?path=__drives__`, `GetLogicalDriveStringsW`) and native folder pickers (`POST /api/v1/fs/pick-dir` via Win32 `IFileOpenDialog` `FOS_PICKFOLDERS` and macOS `osascript` `choose folder`), plus Windows `%APPDATA%\jumpup` / `%LOCALAPPDATA%\jumpup` token directory fallbacks *(Linux `ui_tests` passing; native Windows/macOS folder picker & drive-root runtime **`NOT TESTED`**)*
- [x] Implement native consumer launchers & `magnet:`/`.torrent` forwarding: `packaging/windows/jumpup_launch_win.cpp` (Win32 GUI subsystem, detached `jumpup.exe`, WinHTTP `/api/v1/torrents`, Edge/Chrome/Brave `--app=` `http://jumpup.localhost:<port>/`) and `packaging/macos/jumpup_launch_mac.mm` (ObjC++ `JumpUp.app` Apple Events `application:openURLs:` / `application:openFiles:`, `launchctl`/forked `jumpup`, Chrome/Brave/Edge `--app=`) *(native Windows/macOS compilation & desktop launch **`NOT TESTED`**)*
- [ ] Verify native Windows/macOS tray icon, toast notifications, `IFileOpenDialog`/`osascript` folder dialog, `jumpup.localhost` app-window launch, and `magnet:`/`.torrent` forwarding interactively on desktop sessions — **`NOT TESTED`**

#### Step 4: Native Installer Packaging (`packaging/`, `cmake/packaging.cmake`, `cmake/cpack.cmake`)
- [x] Generate multi-resolution app icons (`packaging/icons/jumpup.ico`, `packaging/icons/jumpup.icns`) and add Win32 version/icon resource & manifest (`packaging/windows/jumpup.rc.in`, `jumpup.manifest`), `install-portable.ps1`, and macOS bundle/service templates (`packaging/macos/Info.plist.in`, `org.jumpup.daemon.plist.in`) *(asset structure & cross-platform `test_packaging.cpp` checks verified on Linux)*
- [x] Generalize `cmake/packaging.cmake` and `cmake/cpack.cmake` for Windows (`NSIS;ZIP`, `RUNTIME_DEPENDENCY_SET` DLL bundling + `InstallRequiredSystemLibraries`, Start Menu/Desktop shortcuts, `HKCU` `magnet:`/`.torrent` registration) and macOS (`DragNDrop;TGZ`, `JumpUp.app` layout, `BundleUtilities` `fixup_bundle()` `.dylib` rewrite + `codesign`) *(native CPack `.exe`/`.zip`/`.dmg`/`.tar.gz` execution **`NOT TESTED`**)*
- [ ] Build and inspect native Windows `.exe`/`.zip` and macOS `.dmg`/`.tar.gz` (`otool -L`, `codesign --verify --deep --strict`, interactive install/uninstall) — **`NOT TESTED`**

#### Step 5: CI & Release Automation (`.github/workflows/ci.yml`, `.github/workflows/release.yml`)
- [x] Add `build-windows-msvc-engine` and `build-macos-engine` jobs (`Engine=ON` + `ctest` + `cpack` smoke checks) to `.github/workflows/ci.yml` alongside existing `Engine=OFF` jobs *(YAML validated with PyYAML on Linux; GitHub Actions runner execution **`NOT TESTED`**)*
- [x] Add `build-windows` (`NSIS;ZIP`) and `build-macos` (`DragNDrop;TGZ`) jobs to `.github/workflows/release.yml` feeding `publish-release` (`SHA256SUMS`) *(YAML validated with PyYAML on Linux; remote release workflow run **`NOT TESTED`**)*
- [ ] Verify green `ci.yml` (`build-windows-msvc-engine`, `build-macos-engine`) and `release.yml` runs on GitHub Actions runners — **`NOT TESTED`**

#### Step 6: Hands-On Verification on User's Windows & macOS Machines (`tests/windows/`, `tests/macos/`)
- [x] Create user-runnable verification kits (`tests/windows/verify_windows.ps1` + `tests/windows/README.md`, `tests/macos/verify_macos.sh` + `tests/macos/README.md`) and update `docs/PACKAGING.md` & `docs/REAL_WORLD_TEST_PLAN.md` *(`bash -n tests/macos/verify_macos.sh` validated on Linux)*
- [ ] **Windows Machine Verification (`NOT TESTED`):** Run `powershell -ExecutionPolicy Bypass -File tests\windows\verify_windows.ps1` (build, `ctest`, `ZIP;NSIS` DLL check, `jumpup.localhost` / `__drives__` / `{GUID}` UI smoke), then run `-RunElevatedChecks` (Admin WFP filter & cleanup) and `-RunMultiWanLive -DownloadTorrentPath <iso.torrent>` across 2+ real WAN adapters
- [ ] **macOS Machine Verification (`NOT TESTED`):** Run `bash tests/macos/verify_macos.sh` (Homebrew build, `ctest`, `JumpUp.app` + `.dmg` `otool -L`/`codesign` check, `jumpup.localhost` UI smoke), then run `--run-picker`, `--run-elevated` (`sudo` + `--pf-uid`), and `--run-multiwan --torrent <iso.torrent>` across 2+ real `en*` WAN interfaces

---

### 16. Post-Audit Bugfix Pass (`BUG-01`–`BUG-50`, `2026-12-17`)
- [x] Audited all `303/303` non-`.git` files and cataloged `50` findings (`15` High, `16` Medium, `19` Low) in `docs/BUG_REPORT.md`
- [x] Resolved `BUG-01`–`BUG-50` plus cross-WAN kernel `RST` protection (`CrossIfaceSourceGuard` under `BUG-15`) and added regression unit coverage across `12` test suites (`jumpup_unit_tests` `189/189`)
- [x] Re-verified on Arch Linux (`GCC 16.2.1` & `Clang 23.1.7` `129/129` targets `0` warnings, `10/10` CTest suites `-E jumpup_nethelper_tests`, `11/11` `jumpup_nethelper_tests` `-RealBinaryStartupRecoveryAcrossModes`, `4/4` `netns` integration scripts, `6/6` targeted `tests/e2e`, `6/6` targeted `tests/e2e_full`, `verify_dashboard_browser.mjs --run-spa-check`, and `tests/packaging/verify_packaging.sh`; Windows/macOS and `.deb`/`.rpm`/`.AppImage` remain `NOT TESTED` natively)

---

### 17. `v1.0.0` Release Preparation (`Linux x86_64` GA; Windows/macOS Beta / Preview)
- [x] Bump repository base version from `0.1.0` to `1.0.0` across `CMakeLists.txt`, `vcpkg.json`, `jumpup`, `jumpup-nethelper`, packaging manifests (`PKGBUILD`, `debian/changelog`, `rpm/jumpup.spec`, `windows/jumpup.manifest`, `portable/build_portable.sh`, `appimage/build_appimage.sh`), and `.github/workflows/release.yml`
- [x] Finalize `CHANGELOG.md` (`## [1.0.0] — 2026-12-26`) and align `docs/PACKAGING.md`, `PRODUCT.md`, and `TODO.md` for `v1.0.0` Linux `x86_64` GA readiness (retaining live `v0.1.0` GitHub Release downloads & 9 `SHA256SUMS` digests until `v1.0.0` CI artifacts are published; zero fabricated `v1.0.0` hashes)
- [x] Run final `1.0.0` local verification gates (`ctest`, `tests/packaging/verify_packaging.sh`, `tests/website/verify_website.mjs`, `tests/ui/verify_dashboard_browser.mjs --run-spa-check`) and record observed outputs in `docs/TEST_RESULTS.md` §8 (`PASS` on `2026-12-26`)
- [ ] Post-tag CI & unexecuted verification items remaining explicitly **`NOT TESTED`** locally:
  - Hardware & stack gaps: `E2`, `E4` (formal official-ISO completion), `E5+E6`, `Metered`, `E7`, `E8` (remote MPTCP VPS), `E9`, `E10` (`>= 4h` soak), `wwan0`, standalone `systemd-networkd` (with `NetworkManager` disabled), and `mptcpd`
  - CI & native cross-platform gaps: `.deb` (`dpkg-buildpackage`), `.rpm` (`rpmbuild`), SquashFS `.AppImage` (`appimagetool`), `v1.0.0` `.github/workflows/release.yml` artifact publishing, and native Windows/macOS builds, installers, and runtime tests
