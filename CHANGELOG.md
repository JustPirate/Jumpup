# Changelog

All notable changes to JumpUp will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

## [1.0.0] — 2026-12-26

### Added
- Public JumpUp showcase website (`website/`): self-contained static landing page with self-hosted assets/fonts, interactive routing schematic, Linux launch/privilege customizer, client-side Web Crypto `SHA256SUMS` verifier, `peer_sched` weight explorer, filterable evidence ledger, troubleshooting wizard, showcase tour media (`tools/generate_website_media.py`), and headless browser verification (`tests/website/verify_website.mjs`)
- Brand logo & cross-platform app icons (`docs/assets/jumpup-logo*.png`, `packaging/icons/jumpup.{svg,ico,icns}`, Web UI `.brand-mark`, `/icon-192.png` & `/icon-512.png` PWA manifest icons, and SNI `IconPixmap` fallback in `src/platform/linux/tray_sni.cpp`)
- `THIRD_PARTY_NOTICES.md` with explicit OpenSSL linking exception for non-`libnftables` targets and corresponding-source archive bundling in `.github/workflows/release.yml`
- Strict `0600`/`0700` file permissions in `config::save_config()` and `0600` POSIX permissions on `TelemetryStream` `AF_UNIX` sockets
- IPv4 non-usable WAN filtering (`0.0.0.0/8`, `127.0.0.0/8`, `169.254.0.0/16`, `224.0.0.0/4`, `255.255.255.255`) in `is_usable_wan_ipv4()`

### Changed
- Bumped repository base version from `0.1.0` to `1.0.0` across `CMakeLists.txt`, `vcpkg.json`, `jumpup`, `jumpup-nethelper`, packaging manifests (`PKGBUILD`, `debian/changelog`, `rpm/jumpup.spec`, `windows/jumpup.manifest`, `portable/build_portable.sh`, `appimage/build_appimage.sh`), and `.github/workflows/release.yml`
- Scoped `v1.0.0` General Availability (GA) to **Linux (`x86_64`)**; Windows and macOS builds remain designated **Beta / Preview** (`NOT TESTED` natively, unsigned / ad-hoc signed)
- Decoupled `jumpup` daemon binary from `jumpup_platform_linux_fw` / `libnftables` (`cmake/daemon.cmake`, `src/app/main.cpp`), routing all Linux `ip rule`/`nftables` operations through `jumpup-nethelper` (including direct `--stdio` spawn when elevated)
- Updated `packaging/desktop/jumpup.desktop.in` `OpenWebUI` action to invoke `jumpup-launch` instead of hardcoding `xdg-open http://127.0.0.1:8080`
- Switched Linux portable/AppImage CI builds (`release.yml`) to `debian:bookworm` (`glibc 2.36`) with pinned `appimagetool` `1.9.1` SHA-256 verification and `~ubuntu24.04` `.deb` versioning

### Fixed
- **`systemd-networkd` inspection & `netns` isolation (`2026-12-25`):** Fixed `/run/systemd/netif/links/<ifindex>` inspection when `IFNAME` is omitted on modern `systemd`, requiring a managed `ADMIN_STATE` (`OPER_STATE` preferred for detail) and guarding against foreign network namespace `/run` mislabeling
- **`save_dir` mount-recovery persistence (`2026-12-26`):** Restored torrents as paused (`save_path_missing`) when `save_dir` is unmounted/unavailable at startup, preserving `.fastresume` state and automatically resuming via `pump_loop()` once the storage path becomes available
- **Web UI link byte-rates & `DEGRADED` resume (`2026-12-26`):** Converted `bw_meter` bits/sec link telemetry to bytes/sec in dashboard charts and connection cards, expanded the WAN palette to 8 colors prioritizing active/eligible links, kept session-paused links visible, and cleared `all_wans_down_paused_` when a WAN recovers to `DEGRADED`
- **Cross-platform `libtorrent` & CI/packaging fixes:** Added `include/jumpup/common/lt_compat.hpp` compatibility helpers, isolated macOS `io_context` visibility/symbol leaks, and hardened Windows/macOS/Debian CI & CPack packaging flows
- **Audit Bugfix Pass (`BUG-01`–`BUG-50`, [docs/BUG_REPORT.md](docs/BUG_REPORT.md)):**
  - **Socket steering & DNS/RST anti-leak (`BUG-01`, `BUG-02`, `BUG-15`, `BUG-42`):** Added `sendto()`, `sendmsg()`, and `getaddrinfo()` hooks (`libjumpup_steer.so` now exports `9` symbols) plus `CrossIfaceSourceGuard` (`RouteManager`/`nftables_builder`) to block DNS leaks and orphaned cross-WAN kernel TCP `RST` packets in consumer mode; fixed `::ffff:a.b.c.d` MPTCP redirect and high-FD (`>= 65536`) `HookKind::Close` tracking.
  - **Thread-safety & lifecycle races (`BUG-03`–`BUG-09`, `BUG-17`–`BUG-20`, `BUG-32`, `BUG-33`, `BUG-40`):** Serialized `RecoveryManager::execute_actions()`, fixed `MptcpManager` probe/lifecycle/fwmark cleanup races, ordered `NetDiscover::start()` initial sync & cleared stale `cached_gateways_`, offloaded Linux/Windows tray callbacks so `stop()` from callbacks is safe and restartable, and fixed Windows WFP transaction staging (`WinAntiLeakController`) & watcher synchronization (`WinNetDiscovery`).
  - **UI, Auth, Config & Engine polish (`BUG-14`, `BUG-16`, `BUG-21`, `BUG-24`–`BUG-28`, `BUG-34`–`BUG-39`, `BUG-41`, `BUG-43`–`BUG-45`):** Required auth on `POST /api/v1/auth/logout`, fixed Windows `WSAPoll` `POLLHUP` ordering and UTF-8 filesystem paths, preserved onboarding step-2 inputs and stopped chart duplicate sampling on UI interactions, opened temp configs atomically with `0600`, guarded `pkexec` on headless launches, aligned `ui.bind` & `INT64_MAX` validation, and fixed `BwMeter` / `PeerScheduler` / `RouteManager::status()` / `ProbeTransport` / macOS PAL edge cases.
  - **CI, Packaging, E2E & Compiler/Doc Hygiene (`BUG-10`–`BUG-13`, `BUG-29`–`BUG-31`, `BUG-46`–`BUG-50`):** Fixed `ci.yml` `netns-e2e-selftest` build setup, `verify_packaging.sh` `makepkg` `root` drop, `CorruptPeerServer` IPv6 loopback fallback for macOS, `tests/e2e` `PATH`/spaced-path/doc assertions, Clang `-Wc99-extensions` in `desktop_notifier.cpp`, GCC `_FORTIFY_SOURCE` `-Wunused-result` in `tray_sni.cpp`, and synchronized stale architecture documentation.

## [0.1.0] — Pre-Release Baseline

### Added
- Project architecture specification with Hybrid Networking design (Architecture C)
- Core module implementations across Phases 1–4:
  - `net_discover` — interface detection via `rtnetlink` / NetworkManager D-Bus
  - `health_mon` — per-interface health probes and state machine (`UP_HEALTHY`, `WARMUP`, `DEGRADED`, `DOWN`, `DISABLED_BY_USER`)
  - `bw_meter` — kernel byte counter bandwidth measurement (`/sys/class/net`)
  - `route` — policy-based routing manager (`ip rule`, tables `200+`) with `libmnl` and `libnftables` anti-leak firewall
  - `steer` — `LD_PRELOAD` socket-steering shim (`libjumpup_steer.so`) and in-process `SteerPolicyBridge`
  - `peer_sched` — dynamic score-based WAN peer scheduler with tracker/DHT steering
  - `piece_sched` — per-WAN block latency tracker and endgame slow-WAN cancellation
  - `recovery_mgr` — instant `DOWN` socket drainage and `UP_HEALTHY` warmup ramp-up
  - `verifier` — BEP 3 (SHA-1) / BEP 52 (SHA-256) piece hash verification and bad-peer quarantine
  - `mptcp` — optional Linux `IPPROTO_MPTCP` endpoint management and SOCKS5/VPS tunnel fallback (`E8` physical VPS benchmark `NOT TESTED`)
  - `engine` — unified `libtorrent::session` lifecycle wrapper (`JumpUpSessionPlugin`)
  - `stats` — central telemetry aggregator, RFC 6455 WebSocket stream, and `AF_UNIX` / Named Pipe IPC
  - `ui` — embedded HTTP/REST/WebSocket server and modular qBittorrent-style SPA dashboard (`src/ui/assets/{index.html,dashboard.css,dashboard.js}` synced into `src/ui/dashboard_assets.hpp` via `tools/sync_dashboard_assets.py`, with torrent status filters, inspector pane, bulk controls, add/settings modals, destructive confirmation dialogs, and headless browser harness `tests/ui/verify_dashboard_browser.mjs`)
  - `config` — TOML configuration management and `dht_bootstrap_nodes` validation
  - `diag` — structured logging, alerts, and packet-mark diagnostics
  - `platform` — 6-interface OS abstraction layer (Linux verified; Windows & macOS PAL backends, `CMakePresets.json`, and CI workflows added, live Windows/macOS builds & runtime `NOT TESTED`)
  - `app` (`jumpup`) — production daemon entrypoint (`--config`, `--ui-bind`, `--ui-port`, `--version`, `--help`)
  - `nethelper` (`jumpup-nethelper`) — privileged `CAP_NET_ADMIN` helper isolating `ip rule`, `nftables` anti-leak, and `ip mptcp` behind `AF_UNIX` / `systemd` socket activation / Polkit (`pkexec --stdio`) with automatic teardown on client exit
  - `packaging` — `jumpup-launch` POSIX launcher (`http://jumpup.localhost:<port>` / Chromium `--app` or `xdg-open`), `.desktop` entry (with `OpenWebUI` invoking `jumpup-launch`), SVG icon, `systemd` user/system units, Polkit policy, CMake install rules, `jumpup_packaging_tests`, and `tests/integration/test_nethelper_netns.sh`
- Eliminated manual `LD_PRELOAD` requirement by linking `libjumpup_steer.so` with `BUILD_RPATH`/`INSTALL_RPATH` and enabling `SteerMode::Bind` unprivileged fallback steering
- Removed temporary M3.3 `jumpup_ui_preview` binary and `preview_mode` simulation plumbing (`MOCK.md` Priority 1)
- CMake build system with Ninja support and `CMakePresets.json` / MinGW-w64 toolchain
- Makefile fallback build (Phase 0+1)
- AddressSanitizer and UndefinedBehaviorSanitizer support
- Google Test unit/adapter/daemon/packaging/nethelper suites (`10` CTest targets with `JUMPUP_ENABLE_ENGINE=ON`, adding `jumpup_nethelper_tests`, `jumpup_packaging_tests`, and `jumpup_no_preload_steer_tests` to the prior 7-suite / 224-case Phase 0–4 baseline)
- Network namespace (`netns`) integration tests (`tests/integration/test_nethelper_netns.sh` unprivileged multi-protocol privilege-separation gate plus `3/3` Phase 0–2 scripts), `tests/e2e/` (`164/164`), and `tests/e2e_full/` (`198/198`)
- GitHub Actions CI pipeline (GCC, Clang, ASan+UBSan, `Engine=OFF`, `netns` E2E, plus Windows MSVC/MinGW-w64 & macOS AppleClang portable CI jobs)
- Comprehensive documentation:
  - Architecture specification (`MULTI_WAN_BITTORRENT_SPEC.md`)
  - Dependencies manifest with verified versions (`DEPENDENCIES.md`)
  - Networking research findings (`NETWORKING_RESEARCH.md`)
  - Real-world test plan (`REAL_WORLD_TEST_PLAN.md`)
  - Phase 1 findings (`PHASE1_FINDINGS.md`)
- Project rules for engineering integrity (`RULES.md`)
- GPL-2.0 license
- Contributing guidelines
- Code of Conduct (Contributor Covenant v2.1)
- Security policy

[Unreleased]: https://github.com/JustPirate/Jumpup/compare/v1.0.0...HEAD
[1.0.0]: https://github.com/JustPirate/Jumpup/compare/v0.1.0...v1.0.0
[0.1.0]: https://github.com/JustPirate/Jumpup/releases/tag/v0.1.0
