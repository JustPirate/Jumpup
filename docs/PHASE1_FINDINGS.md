# JumpUp Phase 1 Findings: `libtorrent` Steering, Linux PBR, and Anti-Leak Verification

**Date:** 2026-11-29  
**Host Kernel:** `7.2.11-arch1-1` (`Arch Linux x86_64`)  
**Status:** Phase 1 Verified in Unit Tests & Isolated Linux Network Namespaces (`unshare -Urn`); Physical Multi-WAN & Cellular Hardware **`NOT TESTED`**

> **Verification Scope & Evidence Integrity (`RULES.md` §1 & §3.10):**  
> All code, header, and sysctl observations below were directly inspected on this host on 2026-11-29. All active routing, socket-marking, and firewall enforcement checks were executed inside **isolated Linux network namespaces (`unshare -Urn` + `veth` pairs)** rather than across physical multi-ISP links. Physical hardware baselines, unavailable interfaces (`enp63s0`, `wwan0`, `usb0`), inactive host services (`systemd-networkd`), and real-world experiments `E1`–`E10` remain explicitly **`NOT TESTED`**.

---

## 1. Environment & Dependency Versions

Verified directly via `uname -r`, `pkg-config --modversion`, `ip -V`, `nft -v`, `systemctl`, and `/sys/class/net/`:

| Component | Observed Value / State | Verification Source |
|---|---|---|
| Kernel | `7.2.11-arch1-1` | `uname -r` |
| `libtorrent-rasterbar` | `2.1.3` (`LIBTORRENT_VERSION "2.1.3.0"`, `LIBTORRENT_REVISION "93946d603"`) | `pkg-config --modversion libtorrent-rasterbar`, `/usr/include/libtorrent/version.hpp:17-39` |
| `libmnl` | `1.0.5` | `pkg-config --modversion libmnl` |
| `libnftables` | `1.1.7` (`nftables v1.1.7 (Commodore Bullmoose #8)`) | `pkg-config --modversion libnftables`, `nft -v` |
| `iproute2` | `iproute2-7.3.0` (`libbpf 1.8.0`) | `ip -V` |
| `gtest` | `1.18.0` | `pkg-config --modversion gtest` |
| Host `rp_filter` sysctls | `net.ipv4.conf.all.rp_filter = 0`, `net.ipv4.conf.default.rp_filter = 2` | `sysctl net.ipv4.conf.all.rp_filter net.ipv4.conf.default.rp_filter` |
| `NetworkManager` | `active` (`enabled`) | `systemctl is-active NetworkManager`, `systemctl is-enabled NetworkManager` |
| `systemd-networkd` | `inactive` (`disabled`) — live host behavior **`NOT TESTED`** | `systemctl is-active systemd-networkd`, `systemctl is-enabled systemd-networkd` |
| Host NICs (`/sys/class/net/`) | `wlan0` (`operstate=up`), `enp63s0` (`operstate=down`, no carrier), `lo` (`unknown`); `wwan0` absent, `usb0` absent | `ls -la /sys/class/net/`, `/sys/class/net/*/operstate` |

---

## 2. Spec Section 8.1 — `libtorrent` 2.1.3 TCP Steering & Header Audit

### 2.1 Installed Header Findings (`/usr/include/libtorrent/`)

1. **No Native `SO_MARK`, Socket Hook, or MPTCP API:**  
   Searching all installed headers under `/usr/include/libtorrent/` (`grep -rnE "set_socket_callback|SO_MARK|IPPROTO_MPTCP" /usr/include/libtorrent/`) returned **0 matches** (exit code `1`). `libtorrent` `2.1.3` (`2.1.3.0`, revision `93946d603`) does not expose a per-peer socket callback or `SO_MARK` setting without patching/forking `libtorrent`.
2. **Round-Robin `outgoing_interfaces` Limitation:**  
   In `/usr/include/libtorrent/settings_pack.hpp:244-273` and `/usr/include/libtorrent/aux_/session_impl.hpp:1054,1087-1088` (`mutable std::uint8_t m_interface_index = 0; // round-robin index into m_outgoing_interfaces`), `outgoing_interfaces` selects local interfaces/IPs in a strict round-robin sequence at socket creation time. It cannot perform dynamic per-peer bandwidth/latency/loss weighting. Furthermore, specifying `outgoing_interfaces` causes `libtorrent` to reject incoming connections or packets on local interfaces not in that list with `peer_blocked_alert` (`invalid_local_interface`, `settings_pack.hpp:265-268`).
3. **`SO_BINDTODEVICE` Behavior:**  
   `/usr/include/libtorrent/aux_/bind_to_device.hpp:40-63` defines `TORRENT_HAS_BINDTODEVICE 1` and `aux::bind_device()` calling `setsockopt(SOL_SOCKET, SO_BINDTODEVICE, ...)`. When `outgoing_interfaces` is set to an interface name, `libtorrent` pre-binds outgoing TCP sockets with `SO_BINDTODEVICE`.

### 2.2 Phase 1 `LD_PRELOAD` Steering Shim (`libjumpup_steer.so`) & `jumpup_steer_probe`

- **Mechanism (`src/steer/shim.cpp`, `src/steer/policy.cpp`):**  
  `libjumpup_steer.so` resolves `connect`, `bind`, and `setsockopt` via `dlsym(RTLD_NEXT, ...)` (`pthread_once`) guarded by a reentrancy counter (`thread_local int g_hook_depth` via `HookDepthGuard`).
- **Policy Precedence & Env Configuration:**  
  Configured via `JUMPUP_STEER_POLICY` (`<target>=<mark>:<iface>;...`), `JUMPUP_STEER_MODE` (`mark` | `bind` | `both`, default `both`), `JUMPUP_STEER_DISABLE`, `JUMPUP_ALLOW_UNPRIV_FALLBACK` (default `false`), and `JUMPUP_STEER_LOG`. Rule specificity ranks `ExactIpPort > ExactIpAnyPort > CidrPort > CidrAnyPort > Wildcard` (`SteerPolicy::match()`).
- **Conflict Detection (`SO_BINDTODEVICE`):**  
  In `connect()`, `libjumpup_steer.so` queries `getsockopt(sockfd, SOL_SOCKET, SO_BINDTODEVICE, ...)`. If the socket is already bound to an interface different from the policy target (for example, `libtorrent` `outgoing_interfaces` conflicting with `JUMPUP_STEER_POLICY`), the shim rejects `connect()` with `-1` and `errno = EINVAL` rather than allowing an unintended device bind.
- **Symbol Visibility Isolation (`cmake/steer.cmake:43-44`, `mk/steer.mk:43-55`):**  
  Compiled with `-fvisibility=hidden` and linked with `-Wl,--exclude-libs,ALL`; `nm -D --defined-only libjumpup_steer.so` confirms only `bind`, `connect`, and `setsockopt` are exported as global text symbols (`T`).
- **Diagnostic Probe (`jumpup_steer_probe`):**  
  Supports `tcp-client`, `utp-client`, `seeder`, `leecher`, and `tracker-dht` modes. Running `jumpup_steer_probe --mode tcp-client --target 127.0.0.1:1 --timeout-sec 1 --json` reports `"libtorrent_version":"2.1.3.0"`, `"utp_stream_set_option_noop":true`, and `"udp_bind_steering":"listen_interfaces + bind(SO_MARK/SO_BINDTODEVICE)"`.

---

## 3. Spec Section 8.2 — uTP Per-WAN Multiplexing & `listen_interfaces`

1. **`utp_stream::set_option` Is an Empty No-Op:**  
   Inspection of `/usr/include/libtorrent/aux_/utp_stream.hpp:192-198` confirms both overloads of `utp_stream::set_option` are empty inline stubs:
   ```cpp
   template <class SettableSocketOption>
   void set_option(SettableSocketOption const&) {}

   template <class SettableSocketOption>
   void set_option(SettableSocketOption const&, error_code&) { }
   ```
   Individual uTP streams cannot set `SO_MARK` or `SO_BINDTODEVICE` via `set_option`.
2. **Shared UDP Sockets via `listen_interfaces`:**  
   `/usr/include/libtorrent/settings_pack.hpp:275-343, 1518-1519` and `/usr/include/libtorrent/aux_/utp_socket_manager.hpp` confirm that `listen_interfaces` opens the shared UDP sockets used for incoming uTP/TCP **and** outgoing uTP, UDP tracker, and DHT traffic (`"uTP peers share a single UDP socket buffer for each of the listen_interfaces, along with DHT and UDP tracker traffic"`).
3. **Phase 1 Steering Strategy:**  
   Outgoing uTP steering uses explicit per-WAN `listen_interfaces` endpoints (e.g., `10.201.0.2:6881,10.202.0.2:6882`) intercepted at `bind()` by `libjumpup_steer.so` (`HookKind::Bind` applies `SO_MARK`/`SO_BINDTODEVICE` on explicit `IP:port` matches and on unspecified `0.0.0.0:port`/`[::]:port` binds when `port != 0`, while bypassing `0.0.0.0:0`/`[::]:0` pre-connect binds and loopback).

---

## 4. Spec Section 8.3 — Kernel `rp_filter=2`, `SO_MARK`, PBR, `nftables`, and Network Managers

### 4.1 Kernel `rp_filter` `max(all, iface)` Behavior

On Linux, effective reverse-path filtering on an interface is `max(net.ipv4.conf.all.rp_filter, net.ipv4.conf.<iface>.rp_filter)`.
- If `net.ipv4.conf.all.rp_filter = 1` (strict), it overrides per-interface `rp_filter = 2` (loose), which can drop valid asymmetric multi-WAN packets routed through custom PBR tables.
- `RouteManager::up()` (`src/route/route_manager.cpp:241-261`) reads `net.ipv4.conf.all.rp_filter`, emits a conflict warning (`rp_filter_conflict: true` in `status --json`) when `all.rp_filter == 1`, and sets `net.ipv4.conf.<iface>.rp_filter = 2`.
- Verified in isolated `unshare -Urn`: with `all.rp_filter=1`, `jumpup_route_cli up` and `status --json` report `all_rp_filter: 1`, `rp_filter_conflict: true`, and the `max(all, iface)` warning; with `all.rp_filter=0`, `wan0` and `wan1` are raised to `rp_filter=2` and marked `ping -m`, TCP, and UDP traffic succeed across asymmetric `veth` paths.

### 4.2 Policy-Based Routing & `nftables` Anti-Leak (`RouteManager`)

Verified in `include/jumpup/common/types.hpp`, `src/route/netlink_codec.cpp`, `src/route/route_manager.cpp`, and `src/route/nftables_builder.cpp`, and exercised in `tests/integration/test_route_mgr_netns.sh`:

- **Deterministic Identifiers:** `fwmark = 0x1000 + ifindex` (`kMarkBase = 0x1000u`), default routing table `1000 + ifindex` (`kRouteTableBase = 1000u`), Netlink ownership tag `protocol 208` (`kJumpUpRouteProto = 208u`), `fwmark` rule priority `[10000, 14999]`, source-IP `from` rule priority `[15000, 32765]` (all strictly `< 32766` `main` table).
- **32-bit Table IDs (`> 255`):** `build_route_msg()` sets `rtm_table = RT_TABLE_UNSPEC` and writes 32-bit `RTA_TABLE` (`FRA_TABLE` in `build_rule_msg()`), verified in `unshare -Urn` with both default `1000 + ifindex` and explicit `--table 70000` without 8-bit truncation.
- **`table inet jumpup_antileak`:** Installed via `libnftables` (`GPL-2.0-only`, isolated inside `jumpup_route` / `jumpup_route_cli` per `RULES.md` §2.7). Uses an `output` filter hook with `set allowed_marks { type mark . ifname }`, explicit `oifname "<denied>" counter drop`, `meta mark . meta oifname @allowed_marks counter accept`, rogue JumpUp-range mark drop (`0x1000..0xffff`), and optional `--strict-unmarked` UID/global drop.
- **Coexistence & Idempotent Teardown:** Verified in `unshare -Urn` that `jumpup_route_cli teardown --json` (run twice) removes `table inet jumpup_antileak` and all `protocol 208` routes/rules while preserving pre-existing `table 100` static rules (priority `12000`) and unrelated `nftables` `table inet user_fw`, with zero leakage to the host namespace.

### 4.3 NetworkManager vs. `systemd-networkd`

- **Host Observation:** `NetworkManager` is `active` (`enabled`); `systemd-networkd` is `inactive` (`disabled`).
- **Status:** Because `systemd-networkd` is inactive on this host, live host interaction with `systemd-networkd` is **`NOT TESTED`**. All active multi-WAN routing and anti-leak verification in Phase 1 was performed in isolated `unshare -Urn` namespaces managed directly via Netlink (`jumpup_route_cli`) and `iproute2`.

---

## 5. Spec Section 8.4 — CGNAT, Cellular Handover, and Unavailable Interfaces (`NOT TESTED`)

Per `RULES.md` §1 and §3.13, the following remain **`NOT TESTED`** due to unavailable physical hardware and links:

- **Spec Section 8.4 (CGNAT & Cellular Handover):** **`NOT TESTED`** — `/sys/class/net/wwan0` is absent on this host; no physical 4G LTE or 5G NR cellular modem or SIM connection is present to measure handover reconnection times or LEDBAT/uTP radio-jitter behavior.
- **Wired Ethernet (`enp63s0`) & USB Tethering (`usb0`):** **`NOT TESTED`** — `enp63s0` has `operstate=down` (`<NO-CARRIER>`), and `usb0` is absent from `/sys/class/net/`.
- **Real-World Experiments (`docs/REAL_WORLD_TEST_PLAN.md` `E1`–`E10`, including MPTCP VPS `E8`):** **`NOT TESTED`** in Phase 1; isolated `unshare -Urn` + `veth` integration tests verify kernel PBR, socket steering, and firewall mechanics only and are **not** substitutes for physical multi-ISP throughput benchmarks.

---

## 6. Reproducible Non-Hardware Verification Commands & Observed Results

All commands below were executed on 2026-11-29 from `/media/pirate/Shared/currently working/jumpup` (using scratch build directories cleaned up after verification):

1. **Makefile Default Target & Unit Tests (`58/58` passed):**
   ```bash
   make BUILD_DIR=<tmp_make>
   make BUILD_DIR=<tmp_make> test
   ```
   Observed: bare `make BUILD_DIR=<tmp_make>` builds `libjumpup_common.a`, `libjumpup_route_core.a`, `libjumpup_route.a`, `libjumpup_steer_core.a`, `libjumpup_steer_probe_common.a`, `jumpup_route_cli`, `libjumpup_steer.so`, `jumpup_steer_probe`, and `tests/unit/jumpup_unit_tests` with 0 warnings; `make ... test` passes `[  PASSED  ] 58 tests.` across 22 test suites.

2. **CMake + Ninja Build & CTest (`58/58` passed):**
   ```bash
   cmake -S . -B <tmp_cmake> -G Ninja
   cmake --build <tmp_cmake>
   ctest --test-dir <tmp_cmake> --output-on-failure
   ```
   Observed: 28/28 targets compiled with 0 warnings (`JUMPUP_HAS_ENGINE=ON`); `1/1 Test #1: jumpup_unit_tests ... Passed`.

3. **Isolated `netns` Integration Test (`tests/integration/test_route_mgr_netns.sh`):**
   ```bash
   JUMPUP_BUILD_DIR=<tmp_cmake> bash tests/integration/test_route_mgr_netns.sh
   bash tests/integration/test_route_mgr_netns.sh
   ```
   Observed: Both invocations passed all 5 steps (`rp_filter=1` conflict warning + `rp_filter=2`, dual-stack `wan0` + `--table 70000` `wan1`, `sync-antileak --strict-unmarked`, real TCP/UDP/ICMP `ping -m` routing + `EPERM`/`nft` drop enforcement on mismatched/rogue/denied/unmarked packets, `disable --iface wan0`, idempotent `teardown` preserving pre-existing `table 100` & `table inet user_fw`, and byte-for-byte host namespace invariance).

4. **Standalone `unshare -Urn` Diagnostic Primitives:**
   ```bash
   unshare -Urn bash -c 'ip -N -j rule show && nft -j list ruleset && ss -atunemp'
   ```
   Observed: Exited `0` unprivileged, returning JSON rules (`priority 0/32766/32767`), `nftables` `1.1.7` JSON ruleset, and `ss` socket inspection output.
