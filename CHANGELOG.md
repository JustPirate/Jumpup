# Changelog

All notable changes to JumpUp will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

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
- Removed temporary M3.3 `jumpup_ui_preview` binary and `preview_mode` simulation plumbing (`MOCK.md` Priority 1)
- CMake build system with Ninja support and `CMakePresets.json` / MinGW-w64 toolchain
- Makefile fallback build (Phase 0+1)
- AddressSanitizer and UndefinedBehaviorSanitizer support
- Google Test unit/adapter/daemon suites (`7/7` CTest suites, `224` GTest cases)
- Network namespace (`netns`) integration tests (`3/3`), `tests/e2e/` (`164/164`), and `tests/e2e_full/` (`198/198`)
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

[Unreleased]: https://github.com/JustPirate/Jumpup/commits/main
