# Product

<!-- impeccable:product-schema 1 -->

## Platform

web

## Users

- **Primary users:** Linux desktop and power users running multiple simultaneous internet connections (Ethernet, Wi-Fi, USB tethering, 4G LTE/5G modems) who want to aggregate bandwidth and survive link drops while downloading large BitTorrent swarms (such as Linux distribution ISOs).
- **Secondary users:** Prospective users evaluating, downloading, and cryptographically verifying JumpUp releases (`website/`), and developers/testers inspecting multi-WAN packet steering and verification evidence.

## Product Purpose

JumpUp is a Multi-WAN BitTorrent client that distributes outgoing peer connections across multiple physical and virtual network interfaces simultaneously from a single `libtorrent::session`, maximizing aggregate download throughput and failover resilience without requiring a VPN, tunnel, or VPS.

The project spans two web surfaces:
1. **Public Project & Download Website (`https://justpirate.github.io/Jumpup/` / `website/`):** Explains how JumpUp works, publishes the live `v1.0.0` Linux `x86_64` General Availability (GA) release (`https://github.com/JustPirate/Jumpup/releases/tag/v1.0.0`) alongside experimental Beta / Preview Windows and macOS downloads and client-side `SHA256SUMS` verification, and presents recorded verification evidence honestly.
2. **Embedded Local Web Dashboard (`src/ui/`):** Localhost SPA (`http://jumpup.localhost:8080` / `127.0.0.1:8080`) served by the unprivileged `jumpup` daemon over HTTP/REST and RFC 6455 WebSocket for controlling torrents, per-WAN interfaces, metered caps, and optional MPTCP settings.

## Positioning

Unlike standard BitTorrent clients (which bind to a single default route or cycle `outgoing_interfaces` in blind round-robin) and unlike tunnel-only bonding tools (which require a paid VPS, add encryption/MTU overhead, and break UDP/uTP):
- **Architecture A Direct Mode (Default):** Steers each outgoing peer socket directly through Linux kernel Policy-Based Routing (`SO_MARK` + `ip rule` tables `200+`) and `nftables` (`table inet jumpup_antileak`) with zero VPS, zero tunnel encapsulation, and full TCP + uTP support.
- **Optional Architecture B (MPTCP + VPS):** Augments Direct Mode with Linux `IPPROTO_MPTCP` subflow bonding through a user-configured VPS relay only when single-seeder swarms or strict CGNAT require single-stream aggregation.
- **Privilege Separation:** Runs `libtorrent`, `peer_sched`, `health_mon`, `bw_meter`, and the local Web UI completely unprivileged in `jumpup`, delegating `CAP_NET_ADMIN` / `GPL-2.0` `libnftables` operations strictly to `jumpup-nethelper` over `/run/jumpup/nethelper.sock` or Polkit (`pkexec`).

## Operating Context

- **Primary OS & Packaging (`v1.0.0` GA):** Linux `x86_64` (Arch Linux primary target; `jumpup-launch` opens the local Web UI in app-window mode). Published `v1.0.0` GitHub Release packages (`.pkg.tar.zst`, `.deb`, `.rpm`, `.AppImage`, and `.tar.xz`), source archive (`Jumpup-1.0.0-source.tar.gz`), and `SHA256SUMS` are live at `https://github.com/JustPirate/Jumpup/releases/tag/v1.0.0`.
- **Experimental Platform Builds (`v1.0.0` Beta / Preview):** Windows (`AMD64` `.exe`/`.zip` using Winsock2 `IP_UNICAST_IF` and WFP) and macOS (`arm64` `.dmg`/`.tar.gz` using `IP_BOUND_IF` and `pfctl`) remain designated **Beta / Preview** (`NOT TESTED` on native hardware; unsigned / ad-hoc signed).
- **AppImage & Portable Constraint:** User-space FUSE mounts (`/tmp/.mount_JumpUp*`) cannot grant `CAP_NET_ADMIN` or `pkexec` access; users run `install-helper.sh` once or start `jumpup-nethelper --socket` manually to avoid exit code `77` (`EX_NOPERM`).
- **Governance & Truthfulness Rules:** Every feature, benchmark, and platform claim across both web surfaces is bound by `RULES.md` and `docs/TEST_RESULTS.md`.

## Capabilities and Constraints

- **Core Engine (`src/`):** `net_discover` (`rtnetlink` / NetworkManager D-Bus), `health_mon` (port `443` probes; `UP_HEALTHY`, `WARMUP`, `DEGRADED`, `DOWN`, `DISABLED_BY_USER`), `bw_meter` (`/sys/class/net/*/statistics/` at 500 ms), `peer_sched` (2 s weighted scoring with `10s` `WARMUP` hysteresis), `piece_sched`, `recovery_mgr`, `verifier` (BEP 3 SHA-1 / BEP 52 SHA-256, 2-strike ban), `steer` (`libjumpup_steer.so` via `INSTALL_RPATH`), `route`, `nethelper`, `mptcp`, `stats`, `ui`, `config` (TOML), and `diag`.
- **Website (`website/`):** Self-contained static site (zero external CDN requests; self-hosted assets and fonts) with interactive routing schematic, Linux launch/privilege customizer, Web Crypto client-side `SHA256SUMS` verifier, `peer_sched` weight explorer, filterable evidence ledger, troubleshooting wizard, docs search, and `Ctrl+K` command palette.
- **Privacy / Exposure Honesty:** Direct multi-WAN mode exposes each active WAN's public IP address to BitTorrent peers and trackers (JumpUp makes no anonymity claims).
- **Unfinished / Scoped Items:** Remote MPTCP VPS (`E8`), wired Ethernet baseline (`E2`, `E3` Ethernet, `E4` official ISO completion), failover/metered/TCP-uTP/multi-torrent formal runs (`E5+E6`, `Metered`, `E7`, `E9`), dedicated `wwan0` cellular modem hardware, `>= 4h` soak (`E10`), standalone `systemd-networkd` (outside `NetworkManager+systemd-networkd` coexistence), `mptcpd`, CI-only `.deb`/`.rpm`/`.AppImage` binary generation, and live Windows/macOS execution remain explicitly `NOT TESTED`.

## Brand Commitments

- **Name:** JumpUp
- **Official Brand Assets:**
  - `docs/assets/jumpup-logo.png` (dark-surface full logo)
  - `docs/assets/jumpup-logo-transparent.png` (light/transparent full logo)
  - `website/assets/jumpup-mark.svg` and `website/assets/jumpup-logo*.png`
- **Licensing:** `GPL-2.0-only` with OpenSSL Linking Exception for non-`libnftables` targets (`LICENSE`, `docs/DEPENDENCIES.md`).
- **Voice:** Direct, technically accurate systems engineering language—explaining exact kernel primitives (`SO_MARK`, `ip rule`, `nftables`, `rtnetlink`) and never using generic marketing superlatives.

## Evidence on Hand

- **Recorded CI & Isolated `netns` Gates (`docs/TEST_RESULTS.md`):**
  - CTest unit suites (`11/11` suites including `12/12` `jumpup_nethelper_tests` on kernel `7.3.9-arch1-1`), `4/4` isolated `netns` scripts, `tests/e2e/` (`164/164`), `tests/e2e_full/` (`198/198`), headless Brave SPA/WebSocket checks (`console_errors: 0`, `page_errors: 0`), `tests/website/verify_website.mjs`, live `NetworkManager+systemd-networkd` coexistence (`ju-sd0`), and real-world `E1` / `E1b` / `E3` (`debian-13.8.0-amd64-netinst.iso`).
- **Unverified Hardware & Cross-OS Runs (`NOT TESTED`):**
  - Formal official-ISO runs for `E2`, `E4` (beyond `2026-12-26` live 3-WAN consumer observation), `E5+E6`, `Metered`, `E7`, `E9`, dedicated `wwan0` cellular modem hardware, remote MPTCP VPS (`E8`), `>= 4h` `E10` soak, standalone `systemd-networkd`, `mptcpd`, and live Windows/macOS execution remain **`NOT TESTED`** until freshly measured per `RULES.md`.
- **Published Release Manifest:** `v1.0.0` is published as `Latest` at `https://github.com/JustPirate/Jumpup/releases/tag/v1.0.0` (with 9 verified binary package digests plus `Jumpup-1.0.0-source.tar.gz`, `LICENSE`, and `THIRD_PARTY_NOTICES.md` recorded in `v1.0.0/SHA256SUMS`), alongside the prior `v0.1.0` release.
- **Absences (Never Fabricate):** Do not invent throughput numbers, `E2`/`E4`/`E8` results, `>= 4h` `E10` soak results, native Windows/macOS test passes, or user testimonials.

## Product Principles

1. **Strict Evidence Integrity (`RULES.md`):** Never fabricate throughput metrics, mock benchmarks, or unverified test results; label every untested hardware/OS path `NOT TESTED`.
2. **Direct-First, Zero-Tunnel Default:** Keep Architecture A (`SO_MARK` + PBR + `nftables`) as the effortless default path and treat MPTCP + VPS as an explicit optional augmentation.
3. **Strict Privilege Separation:** Keep `jumpup` unprivileged and isolate `CAP_NET_ADMIN` / `libnftables` inside `jumpup-nethelper` with clean rule teardown on exit.
4. **Verification Beside Every Download:** Treat `SHA256SUMS` verification, exact artifact metadata, and platform caveats (FUSE/SmartScreen/Gatekeeper) as primary download controls.
5. **Self-Contained Reliability:** Both `website/` and the embedded `src/ui/` SPA must operate cleanly with zero third-party CDN dependencies.

## Accessibility & Inclusion

- Meet **WCAG 2.1 AA** contrast (`>= 4.5:1` for normal text, `>= 3:1` for large text) across both Dark and Light themes.
- Support full keyboard navigation (tablists, drawers, interactive schematic controls, command palette, `Escape` dismissal, visible `:focus-visible` rings) and honor `prefers-reduced-motion`.
