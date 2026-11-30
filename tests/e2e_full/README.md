# JumpUp Phase 2–4 Opaque-Box Linux Netns E2E Suite

This directory contains the opaque-box, requirement-driven Phase 2–4, Cross-Platform PAL/CI, and Web Dashboard End-to-End (E2E) test suite for **JumpUp** (Features `F08`–`F23` covering `PROJECT.md` `#2`–`#18`: `net_discover`, `health_mon`, `bw_meter`, 6-interface Cross-Platform PAL + `.github/workflows/ci.yml` + `R4` docs, `engine`, `peer_sched`, `recovery_mgr`, `verifier`, `ui` REST/WS/SPA, `mptcp_mod`, `config`, `piece_sched`, `diag`, `stats`, `SteerPolicyBridge`, and `jumpup` CLI).

> **Evidence Integrity & Netns vs. Real-World Boundary (`RULES.md` §1.3–1.4, §3.10, §3.13):**
> - All network tests here execute inside **isolated unprivileged Linux network namespaces** (`unshare -Urmn` with `mount -t sysfs sysfs /sys` client + child `unshare -n` gateway `E2E_GW_PID` + peer host `E2E_FULL_PEER_PID`) over virtual `veth` pairs (`wan0`, `wan1`, `wan2`, dynamic `wan3`). They validate kernel PBR (`protocol 208`), `nftables` anti-leak (`inet jumpup_antileak`), `rtnetlink`, `/sys/class/net`, `libtorrent`, Web UI REST/WS/SPA, `SteerPolicyBridge`, and `IPPROTO_MPTCP` mechanics.
> - They are **NOT** physical ISP hardware benchmarks. Physical hardware, CGNAT, cellular handover, and remote VPS experiments (`E1`–`E10` in `docs/REAL_WORLD_TEST_PLAN.md`) and non-Linux OS runtimes (Windows/macOS) remain explicitly **`NOT TESTED`** until verified on real hardware/OS targets.

---

## Directory Layout

```text
tests/e2e_full/
├── README.md                 # Documentation, CLI usage, topology, contracts, fallback matrix
├── run_e2e_full.sh           # Main executable CLI runner (198 cases, exit codes 0/1/2/3/4)
├── lib/
│   ├── netns_e2e_full.sh     # Sources ../../e2e/lib/netns_e2e.sh; 3-ns topology, AF_UNIX short-path,
│   │                         # dynamic ports, canonical TOML writer, SPA check, shaping/API/MPTCP helpers
│   ├── gw_services.py        # Self-contained Python 3 (stdlib + libtorrent) gateway services,
│   │                         # BEP 5 DHT responder, SOCKS5-over-IPPROTO_MPTCP + raw relay, corrupt peer, WS client
│   └── spa_e2e_check.mjs     # Pure Node.js (v26+ stdlib) headless Web Dashboard SPA JS/DOM/WS/control verifier
├── tier1_features.sh         # Tier 1: 84 isolated feature cases (T1-F08-01 .. T1-F23-05, >= 5 per feature)
├── tier2_boundaries.sh       # Tier 2: 80 boundary & error-path cases (T2-F08-01 .. T2-F23-05, 5 per feature)
├── tier3_combinations.sh     # Tier 3: 24 pairwise cross-module combinations (T3-01 .. T3-24)
└── tier4_scenarios.sh        # Tier 4: 10 realistic netns & compliance scenarios (T4-01 .. T4-10)
```

Total test cases: **198** (`84` Tier 1 + `80` Tier 2 + `24` Tier 3 + `10` Tier 4) across 16 feature buckets (`F08`–`F23`).

### Feature Bucket Map

| Bucket | Module / Requirement | Tier 1 | Tier 2 |
|---|---|---:|---:|
| `F08` | `net_discover` (discovery, hotplug, `type`/`mac_addr`/`gateway_v4`, IPv4/IPv6 changes) | 5 | 5 |
| `F09` | `health_mon` (bound HTTP/TCP/UDP probes, EWMA RTT/loss, flap hysteresis, state machine) | 5 | 5 |
| `F10` | `bw_meter` (passive sysfs counters, goodput vs OS curl traffic, `metered`/`metered_cap_mb`) | 5 | 5 |
| `F11` | `platform` + CI + `R4` (6 PAL interfaces `INetDiscovery`/`IProbeTransport`/`IBwCounters`/`IRouteController`/`IAntiLeakController`/`ISocketBinder`, `src/platform/{common,linux,windows,macos}`, `ci.yml`, `CMakePresets.json`, `ui`/`config` portability, `NOT TESTED` docs) | 6 | 5 |
| `F12` | `engine` (single `lt::session`, fwmark/uTP sockets, non-metered tracker/DHT routing, magnet URI, TCP vs uTP) | 7 | 5 |
| `F13` | `peer_sched` (2s EWMA weighted multi-WAN, `WARMUP` 0.25x, `DEGRADED`, `max_peers`, `cost_weight`, `None` deferral) | 5 | 5 |
| `F14` | `recovery_mgr` (immediate socket abort, tracker re-announce, non-stalling failover, `WARMUP` ramp) | 5 | 5 |
| `F15` | `verifier` (BEP 3 SHA-1, BEP 52 SHA-256/hybrid, corrupt peer `ip_filter`/`peer_ban` quarantine, `verified_bytes`) | 5 | 5 |
| `F16` | `ui` (embedded SPA `GET /` + `spa_e2e_check.mjs`, REST `/api/v1/*`, WS `/api/v1/ws` 1s push, HTTP 400/404/405) | 5 | 5 |
| `F17` | `mptcp_mod` (`IPPROTO_MPTCP`, priority 20000 `0x2000` rule, `ip mptcp endpoint`, dual-subflow `ss -tin`/`nstat`, SOCKS5-over-MPTCP + raw relay, Arch A fallback) | 6 | 5 |
| `F18` | `config` (TOML `[general]`, `[ui]`, `[health]`, `[scheduler]`, `[interfaces.<name>]` incl. `target_peers`/`fwmark`/`table_id`/`metered`/`metered_cap_mb`, invalid/missing TOML) | 5 | 5 |
| `F19` | `piece_sched` (per-WAN block latency, endgame slow-WAN avoidance/`set_piece_deadline`, piece reassignment) | 5 | 5 |
| `F20` | `diag` (PBR/nft/socket snapshots, rotating file `log_dir` sink, `log_level` filtering, bounded alert ring buffer) | 5 | 5 |
| `F21` | `stats` (global `dl_rate`/`ul_rate`/`active_torrents`/`active_peers`/`verified_bytes`, `peers_by_wan`, REST↔WS parity) | 5 | 5 |
| `F22` | `steer` (`SteerPolicyBridge` in-process dynamic multi-WAN steering without `LD_PRELOAD` env, IPv4/IPv6, runtime disable) | 5 | 5 |
| `F23` | `jumpup` CLI (`--help`, `--version`, `--ui-bind`, `--ui-port`, `SIGINT` graceful teardown, `$XDG_CONFIG_HOME` default config) | 5 | 5 |

---

## CLI Usage

Run from the repository root:

```bash
# List all 198 test cases
./tests/e2e_full/run_e2e_full.sh --list

# Check harness-only prerequisites (zero JumpUp binaries needed)
./tests/e2e_full/run_e2e_full.sh --check-prereqs --self-test

# Check full Phase 2-4 prerequisites & JumpUp targets
./tests/e2e_full/run_e2e_full.sh --check-prereqs [--build-dir <dir>]

# Run 5-part Phase 2-4 infrastructure self-test (no JumpUp binaries needed)
./tests/e2e_full/run_e2e_full.sh --self-test --verbose

# Execute full suite or individual tiers (requires built JumpUp binaries)
./tests/e2e_full/run_e2e_full.sh --tier all [--build-dir <dir>] [--verbose] [--keep-tmp]
./tests/e2e_full/run_e2e_full.sh --tier 1
./tests/e2e_full/run_e2e_full.sh --tier 4 --filter 'T4-0[1-4]'
```

### Strict Exit Codes

| Code | Meaning |
|---|---|
| `0` | All executed tests / checks passed |
| `1` | One or more test assertions failed |
| `2` | Invalid CLI arguments / mutually exclusive flags |
| `3` | Missing required JumpUp target(s) (`jumpup`, `jumpup_route_cli`, `jumpup_steer_probe`, `libjumpup_steer.so`) — **never** silent pass |
| `4` | Missing system or build prerequisite(s) |

---

## Prerequisites & Harness Isolation

- **Harness tools (`--self-test`)**: `g++`, `unshare`, `nsenter`, `ip`, `ss`, `nft`, `sysctl`, `tc`, `nstat`, `python3`, `curl`, `jq`, `python3-libtorrent`, `python3-requests`, `python3-yaml`.
- **Build & upstream libraries (`--check-prereqs`)**: `cmake`, `ninja` (or `make`), Boost headers (`Beast` + `JSON`), `libtorrent-rasterbar`, `libmnl`, `libnftables`, `gtest`, `tomlplusplus`.
- **Optional tools**: `tcpdump` (falls back to `tests/e2e/tools/e2e_af_packet_probe.cpp`), `node` (`v26+` stdlib powers `spa_e2e_check.mjs` headless SPA DOM/WS/control verification; skips cleanly with notice if `node` is absent unless `--require-node` is passed).
- **Phase 2–4 JumpUp targets**: `jumpup`, `jumpup_route_cli`, `jumpup_steer_probe`, `libjumpup_steer.so`.
- **Per-test workdir & `AF_UNIX` safety**: `run_e2e_full.sh` exports `E2E_CURRENT_TEST_ID` with `set -euo pipefail` preserved inside each test subshell. `_t{1..4}_boot_env` isolates state into `$E2E_TMP/${E2E_CURRENT_TEST_ID}` and resolves `gw_ctrl.sock` via `e2e_full_ctrl_sock_path` (`< 104` bytes, plus `/proc/self/fd/<dir_fd>/<basename>` bind/connect inside `gw_services.py`). Host-namespace tests allocate ephemeral ports via `e2e_full_pick_unused_port`.

---

## Canonical Interface Contracts

- **TOML configuration (`e2e_full_write_config`)**: Emits `PROJECT.md` canonical keys (`[general]` `save_dir`, `log_level`, `enable_tcp`, `enable_utp`; `[ui]` `bind`, `port`; `[health]`; `[scheduler]`; `[interfaces.<name>]` `enabled`, `metered`, `cost_weight`, `max_peers`, `target_peers`, `metered_cap_mb`, `outbound_only`, `fwmark`, `table_id`; `[mptcp]` `enabled`, `vps_host`, `vps_port`, `path_manager`).
- **MPTCP relay (`gw_services.py`)**: `--mptcp-relay <listen=upstream>` auto-detects RFC 1928 SOCKS5 (`0x05`) vs raw TCP (`!= 0x05`) on `IPPROTO_MPTCP` sockets; `--mptcp-socks5 <listen>` enforces pure SOCKS5-over-`IPPROTO_MPTCP`; `ctl get_stats` exposes `mptcp_relay_stats` (`connections`, `socks5_connections`, `raw_connections`, `bytes_up`, `bytes_down`).
- **Headless SPA verification (`spa_e2e_check.mjs`)**: Fetches `GET /` and local CSS/JS assets, compiles JS via `node:vm`, executes scripts against a DOM shim + live `fetch` and `WebSocket` (`/api/v1/ws`), verifies R3 dashboard elements, and exercises live interface/torrent DOM controls (`--test-controls`).

---

## Runtime Qdisc & MPTCP Probe / Fallback Matrix

`e2e_full_check_prereqs` and `e2e_full_probe_caps_in_ns` probe kernel capabilities inside unprivileged `unshare -Urn` at runtime:

| Feature | Primary Kernel Mechanism | Automatic Fallback (When Unloaded) |
|---|---|---|
| Bandwidth shaping | `tc qdisc replace ... root tbf` (`sch_tbf`) | `tc qdisc replace ... root fq maxrate` (`sch_fq`) + `gw_services.py` `upload_rate_limit` |
| RTT / jitter / drop | `tc qdisc replace ... root netem` (`sch_netem`) | `gw_services.py` Unix control socket (`set_impairment` per client WAN IP / port) |
| Link blackout | `ip link set dev <iface> down` / `nft` drop | Always available in `unshare -Urn` |
| MPTCP subflows | `IPPROTO_MPTCP` (`262`) + `ss -tin` (`tcp-ulp-mptcp`) + `nstat -az MPTcp*` | Avoids `ss -Min` (empty when `CONFIG_INET_MPTCP_DIAG=m` is unloaded) |
| IP change | `ip addr del <old_cidr> && ip addr add <new_cidr>` | Avoids `ip addr replace` (which leaves old primary IP attached) |
