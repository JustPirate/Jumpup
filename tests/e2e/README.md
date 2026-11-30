# JumpUp Phase 0 & Phase 1 Opaque-Box E2E Test Suite

This directory contains the independent, requirement-driven, opaque-box End-to-End (E2E) test suite for **JumpUp** (Phase 0 & Phase 1).

> **Evidence Integrity Notice (`RULES.md` §1.3–1.4, §3.10, §3.13):**
> - All network tests inside this suite execute in **isolated Linux network namespaces** (`unshare -Urn` + child `unshare -n` gateway namespace) with virtual `veth` WAN pairs (`wan0`, `wan1`, `wan2`). They verify Linux policy-based routing, `nftables` anti-leak rules, and `libtorrent` socket steering mechanics, and are **explicitly labeled as isolated Linux network namespace integration/E2E tests** — never misrepresented as physical ISP hardware benchmarks.
> - Physical hardware / CGNAT / cellular handover / VPS experiments (`enp63s0`, `wwan0`, live host `systemd-networkd`, `E1–E10`) remain **`NOT TESTED`** until physical hardware runs occur.

---

## Directory Layout

```text
tests/e2e/
├── README.md                    # Usage, prerequisites, CLI contracts, exit codes, RULES.md notes
├── run_e2e.sh                   # Main E2E CLI runner (executable)
├── lib/
│   └── netns_e2e.sh             # Target discovery, prereq checks, unshare -Urn + child unshare -n 3-WAN helpers
├── tools/
│   └── e2e_af_packet_probe.cpp  # Standalone C++20 AF_PACKET raw-socket packet counter (zero Boost)
├── tier1_features.sh            # Tier 1: 70 isolated feature tests (T1-F01-01 .. T1-F14-05)
├── tier2_boundaries.sh          # Tier 2: 70 boundary & corner-case tests (T2-F01-01 .. T2-F14-05)
├── tier3_combinations.sh        # Tier 3: 16 pairwise cross-feature tests (T3-01 .. T3-16)
└── tier4_scenarios.sh           # Tier 4: 8 real-world netns & integrity scenarios (T4-01 .. T4-08)
```

Total test cases: **164** (`70` Tier 1 + `70` Tier 2 + `16` Tier 3 + `8` Tier 4).

---

## Usage

Run from the repository root:

```bash
# List all 164 test cases across Tiers 1-4
./tests/e2e/run_e2e.sh --list

# Check harness-only prerequisites (for --self-test)
./tests/e2e/run_e2e.sh --check-prereqs --self-test

# Check full Phase 0+1 prerequisites and JumpUp targets
./tests/e2e/run_e2e.sh --check-prereqs [--build-dir <dir>]

# Verify the unshare -Urn + child unshare -n harness and e2e_af_packet_probe
# (does not require JumpUp binaries; includes positive capture + negative leak test)
./tests/e2e/run_e2e.sh --self-test --verbose

# Execute full E2E suite or individual tiers (requires built JumpUp targets)
./tests/e2e/run_e2e.sh --tier all [--build-dir <dir>] [--verbose] [--keep-tmp]
./tests/e2e/run_e2e.sh --tier 1
./tests/e2e/run_e2e.sh --tier 2 --filter 'T2-F04-.*'
```

### Strict Exit Codes

| Code | Meaning |
|---|---|
| `0` | All executed tests / checks passed |
| `1` | One or more test assertions failed |
| `2` | Invalid CLI arguments / usage error |
| `3` | Missing required JumpUp target(s) (`jumpup_route_cli`, `jumpup_steer_probe`, `libjumpup_steer.so`) — **never** silent pass |
| `4` | Missing system or build prerequisite(s) |

---

## Prerequisites

### Harness Runtime Prerequisites (`--self-test`)
- `g++` (C++20 support, compiles `tools/e2e_af_packet_probe.cpp` into per-run `$E2E_TMP` with `-std=c++20 -O2 -Wall -Wextra -Werror`, zero Boost dependency)
- `util-linux` (`unshare`, `nsenter` with unprivileged `unshare -Urn` enabled)
- `iproute2` (`ip`, `ss` with `-atunemp` `fwmark` output and `-N -j` JSON output)
- `nftables` (`nft` with `-j` JSON output)
- `procps-ng` (`sysctl`)
- `python3` (JSON/doc audits and isolated peer/tracker endpoints)

### Packet Capture (`tcpdump` vs `e2e_af_packet_probe`)
- `tests/e2e/tools/e2e_af_packet_probe.cpp` provides unprivileged `AF_PACKET` (`SOCK_RAW`, `ETH_P_ALL`, `PACKET_OUTGOING`) IPv4/IPv6 TCP/UDP packet counting inside `unshare -Urn` and outputs:
  `SUMMARY iface=<name> total=<n> ipv4_tcp=<n> ipv4_udp=<n> ipv6_tcp=<n> ipv6_udp=<n>`
- If `tcpdump` is absent on the host, `--check-prereqs` reports `MISSING (using e2e_af_packet_probe fallback)` instead of failing the self-test harness.

### Full Phase 0 & Phase 1 Build / Target Prerequisites
- Build toolchain: `cmake`, `ninja` (or `make`), `boost` headers, `libtorrent-rasterbar` (`2.1.2`), `libmnl`, `libnftables`, `gtest`
- Compiled JumpUp targets (auto-discovered in `build*`, `out/build`, `bin`, `lib`, `PATH`, or via `--build-dir` / `JUMPUP_BUILD_DIR` / `JUMPUP_ROUTE_CLI` / `JUMPUP_STEER_PROBE` / `JUMPUP_STEER_SHIM`):
  1. `jumpup_route_cli`
  2. `jumpup_steer_probe`
  3. `libjumpup_steer.so`

---

## Opaque-Box Contracts

This suite has zero compile-time coupling to internal JumpUp C++ headers or private symbols:

1. **`jumpup_route_cli`**:
   - `up --iface <name> --cidr <ip/prefix> [--gateway <ip>] [--ipv6-cidr <ip6/prefix>] [--ipv6-gateway <ip6>] [--table <id>] [--mark <hex|dec>] [--priority <n>] [--uid <uid>] [--json]`
   - `disable --iface <name> [--json]`
   - `sync-antileak [--uid <uid>] [--allow <ifaces>] [--deny <ifaces>] [--strict-unmarked] [--json]`
   - `teardown [--json]`
   - `status [--json]`
2. **`libjumpup_steer.so`** (`LD_PRELOAD`):
   - `JUMPUP_STEER_POLICY`, `JUMPUP_STEER_MODE` (`mark`, `bind`, `both`), `JUMPUP_ALLOW_UNPRIV_FALLBACK`, `JUMPUP_STEER_LOG`, `JUMPUP_STEER_DISABLE`
3. **`jumpup_steer_probe`**:
   - `--mode <tcp-client|utp-client|seeder|leecher|tracker-dht>` with `--target`, `--listen`, `--torrent`, `--out-torrent`, `--save-dir`, `--payload-size`, `--enable-tcp`, `--enable-utp`, `--enable-dht`, `--tracker-url`, `--outgoing-interfaces`, `--timeout-sec`, `--json`

---

## Dual-Namespace 3-WAN Topology & Kernel Notes

Inside `unshare -Urn`:
- `ip netns add` fails without `/run/netns`, so `lib/netns_e2e.sh` spawns a child `unshare -n sleep` gateway namespace (`GW_PID`), moves `gw0`/`gw1`/`gw2` peers via `ip link set ... netns "$GW_PID"`, and administers them via `nsenter -n -t "$GW_PID"` (without `-U`).
- Client WANs: `wan0` (`10.201.0.2/24`, `fd00:201::2/64`), `wan1` (`10.202.0.2/24`, `fd00:202::2/64`), `wan2` (`10.203.0.2/24`, `fd00:203::2/64`, disallowed/disabled WAN).
- Remote peer endpoints live on `GW_PID` `lo` (`198.51.100.10/32`, `198.51.100.11/32`, `fd00:9999::10/128`, `fd00:9999::11/128`) by default, avoiding Linux `table 255` (`local`) short-circuiting.
- Optional 3rd peer namespace (`E2E_PEER_PID`, initialized via `e2e_setup_peer_ns` or `e2e_setup_3wan_peer_topology` and invoked via `e2e_peer_exec`): moves `198.51.100.10/24`, `198.51.100.11/24`, `fd00:9999::10/64`, and `fd00:9999::11/64` onto `peer0` behind `GW_PID` (`gw_core` `198.51.100.1/24`, `fd00:9999::1/64`). `libtorrent` seeders and trackers run inside `E2E_PEER_PID` so `libtorrent`'s `SO_BINDTODEVICE("peer0")` accepts forwarded multi-WAN packets arriving through `gw0`/`gw1` -> `gw_core` -> `peer0`.
- Under `rp_filter=2`, incoming replies carry `mark=0`, so both `fwmark` and `from <wan_ip>/32` `ip rule`s are verified when no `main` default route exists.
- Inside `unshare -Urn`, processes map to UID `0`, so peer/seeder daemons run in `GW_PID` or `E2E_PEER_PID` to stay isolated from JumpUp `nftables` `meta skuid` rules.
