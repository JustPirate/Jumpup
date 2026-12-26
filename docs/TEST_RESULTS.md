# JumpUp Test & Verification Results

**Project:** JumpUp — Multi-WAN BitTorrent Client  
**Last Updated:** 2026-12-26  
**Target OS:** Arch Linux (`x86_64`, Kernel `7.3.9-arch1-1` observed on `2026-12-25/26`; `7.3.6-arch1-1` on `2026-12-04`–`17`; initial baseline `7.2.11-arch1-1` on `2026-11-30`) — **v1.0.0 GA scoped to Linux (`x86_64`)**; Windows and macOS remain in **Beta / Preview** (`NOT TESTED` natively)  
**Current Gate Status:** **Phases 0–4, Section 8 Modular Web UI, Categories 2–4 Consumer Hardening, Real-World `E1` / `E1b` / `E3` (`debian-13.8.0-amd64-netinst.iso`), `jumpup_nethelper_tests` (`12/12` on `7.3.9-arch1-1`), `verify_website.mjs`, & `NetworkManager+systemd-networkd` Host Coexistence VERIFIED**; **`E2`, `E4` (official ISO completion; live 3-WAN consumer session observed in progress `2026-12-26`), `E5+E6`, `Metered_cap_usb`, `E7`, `E8` (remote MPTCP VPS), `E9`, `E10`, `wwan0`, standalone `systemd-networkd`, `mptcpd`, non-Arch distro packages, and live Windows/macOS builds & runtime remain `NOT TESTED`**.

> **Verification Scope & Evidence Integrity (`RULES.md` §1 & §3.10):**  
> All host hardware, package, service, and network interface records below were directly measured on this host (`2026-11-30` baseline, re-verified `2026-12-04`, and updated `2026-12-10/11` under kernel `7.3.6-arch1-1`). Phase 0–4 unit, adapter, daemon (`jumpup`), `jumpup-nethelper`, `mptcp_mod`, `ui`/`stats`, routing, socket-steering, anti-leak firewall, discovery, health-monitoring, and bandwidth-metering CI/regression gates—including `tests/integration/`, `tests/e2e/` (`164/164`), and `tests/e2e_full/` (`198/198`)—were executed in **isolated Linux network namespaces (`unshare -Urn` + `veth`/`dummy` pairs)** or loopback/unit harnesses. On `2026-12-10/11` (Step 3), physical dual-WAN hardware experiments were executed on live `wlan0` (`mt7921e`) + smartphone USB tether `enp0s20f0u2` (`rndis_host`) against real Linux distribution BitTorrent swarms with SHA-256 checksum verification, `ss -tinmp`, `ip rule`, `nftables`, and `tcpdump` leak captures. Because `enp63s0` has `NO-CARRIER` (no Ethernet cable attached), `wwan0` is absent, and no remote MPTCP VPS is configured, `E2`, `E3` with Wired Ethernet (`wlan0 + enp63s0`), `E4`, `E8`, full `>= 4 hours` `E10`, inactive host services (`systemd-networkd`, `mptcpd`), and live Windows/macOS compilation & runtime remain explicitly **`NOT TESTED`**.

---

## 1. Host Hardware, Kernel, Software, & Network Capability Baseline

Observed initially on `2026-11-30T12:24:18Z` (`date -u +"%Y-%m-%dT%H:%M:%SZ"`), and re-verified on `2026-12-04T11:28:30Z` (`uname -r` -> `7.3.6-arch1-1`; `NetworkManager` `active`, `systemd-networkd` `inactive`, `mptcpd` `inactive`; `enp63s0` `DOWN` `NO-CARRIER`, `wlan0` `UP`, `wwan0`/`usb0` absent; `pidstat`/`tshark`/`iperf3`/`x86_64-w64-mingw32-g++` absent).

### 1.1 Hardware, Kernel, OS, & Storage

| Item | Directly Observed Value | Source Command |
|---|---|---|
| Host DMI | Vendor `Acer`, Board `Sportage_RTH` | `/sys/class/dmi/id/{sys_vendor,product_name,board_name}` |
| Kernel / Arch | `Linux Pirate 7.2.11-arch1-1 #1 SMP PREEMPT_DYNAMIC Fri, 16 Oct 2026 00:28:58 +0000 x86_64 GNU/Linux` (`7.2.11-arch1-1`) | `uname -a`, `uname -r` |
| OS Release | `Arch Linux` (`ID=arch`, `BUILD_ID=rolling`) | `/etc/os-release` |
| CPU | `13th Gen Intel(R) Core(TM) i5-13420H` (`GenuineIntel`, `x86_64`), `1` socket, `8` cores per socket, `12` logical CPUs (`0-11`, `Thread(s) per core: 2`), `400.0000–4600.0000 MHz` | `lscpu` |
| RAM & Swap | `15Gi` total (`MemTotal: 16064536 kB`, `MemAvailable: 8318040 kB` at check time); Swap `7.7Gi` (`SwapTotal: 8033276 kB`, `SwapFree: 7148208 kB`) | `free -h`, `/proc/meminfo` |
| Workspace Filesystem | `/dev/nvme0n1p6`, `65G` size, `40G` used, `26G` avail (`62%`) mounted on `/media/pirate/Shared` | `df -h .` |

### 1.2 Installed Software, Library, & Toolchain Versions

| Package / Tool | `pacman -Q` Version | Runtime / `pkg-config` Observed Output |
|---|---|---|
| `gcc` (`g++`) | `16.2.1+r23+gd564253eb6c8-1` | `g++ (GCC) 16.2.1 20260810` |
| `clang` (`clang++`) | `23.1.5-1` | `clang version 23.1.5` (`/usr/bin/clang-cl` present, no Windows SDK/MSVC sysroot) |
| `cmake` | `4.5.1-1` | `cmake version 4.5.1` |
| `ninja` | `1.13.2-3` | `1.13.2` |
| `libtorrent-rasterbar` | `1:2.1.3-1` | `pkg-config`: `2.1.3`; Python `libtorrent.__version__`: `2.1.3.0` (`/usr/lib/python3.14/site-packages/libtorrent.cpython-314-x86_64-linux-gnu.so`) |
| `boost` / `boost-libs` | `1.92.0-2` / `1.92.0-2` | CMake `find_package(Boost)` succeeds |
| `tomlplusplus` | `3.5.1-1` | `pkg-config`: `3.5.1` |
| `libmicrohttpd` | `1.0.11-1` | `pkg-config`: `1.0.11` |
| `libmnl` | `1.0.5-2` | `pkg-config`: `1.0.5` |
| `nftables` (`nft` / `libnftables`) | `1:1.1.7-3` | `nftables v1.1.7 (Commodore Bullmoose #8)`, `pkg-config libnftables`: `1.1.7`, `pkg-config libnftnl`: `1.3.2` |
| `iproute2` (`ip` / `ss`) | `7.3.0-1` | `ip utility, iproute2-7.3.0, libbpf 1.8.0`, `ss utility, iproute2-7.3.0` |
| `tcpdump` | `4.99.7-2` | `tcpdump version 4.99.7` (`libpcap version 1.11.0 (64-bit time_t, with TPACKET_V3)`) |
| `gtest` | `1.18.0-1` | `pkg-config`: `1.18.0` |
| `systemd-libs` | `262.2-1` | `pkg-config libsystemd`: `262` |
| `nodejs` (`node`) | `26.13.1-2` | `v26.13.1` |
| `python` (`python3`) | `3.14.10-1` | `Python 3.14.10` (`python-requests 2.34.2-1`) |

### 1.3 Network Services, Sysctls, NIC Inventory, VPS Status, & Missing Tools

- **Network Services (`systemctl is-active` / `is-enabled`):**
  - `NetworkManager`: `active` / `enabled`
  - `systemd-networkd`: `inactive` / `disabled` (live host behavior **`NOT TESTED`**)
  - `mptcpd`: `inactive` / `not-found` (`kernel` path manager active instead)
- **Kernel Sysctls & Policy Routing (`sysctl`, `ip mptcp`, `ip rule show`):**
  - `net.mptcp.enabled = 1`, `net.mptcp.path_manager = kernel`
  - `ip mptcp endpoint show`: `10.107.131.41 id 34 subflow laminar dev wlan0`, `2409:40f3:19:40c5:e95d:a830:1f90:e118 id 35 subflow laminar dev wlan0`; `ip mptcp limits show`: `add_addr_accepted 0 subflows 2`
  - `net.ipv4.conf.all.rp_filter = 0`, `net.ipv4.conf.default.rp_filter = 2`, `net.ipv4.conf.wlan0.rp_filter = 2`, `net.ipv4.conf.enp63s0.rp_filter = 2`
  - `ip rule show`: `0: from all lookup local`, `32766: from all lookup main`, `32767: from all lookup default`
- **Network Interfaces (`ip -br link show`, `ip -br addr show`, `ip route show`, `/sys/class/net/*`):**

| Interface | Type / Role | State (`operstate` / `carrier`) | Driver | Addresses / Notes |
|---|---|---|---|---|
| `wlan0` | Physical Wi-Fi | `UP` (`operstate=up`, `carrier=1`) | `mt7921e` | MAC `14:b5:cd:eb:fb:ad`; IPv4 `10.107.131.41/24` (default `via 10.107.131.100 dev wlan0 proto dhcp src 10.107.131.41 metric 600`); IPv6 `2409:40f3:19:40c5:e95d:a830:1f90:e118/64` + `fe80::7d57:7035:3369:5771/64` (default `via fe80::20aa:88ff:feb3:560e dev wlan0 proto ra metric 600 pref high`) |
| `enp63s0` | Physical Ethernet | `DOWN` (`<NO-CARRIER,BROADCAST,MULTICAST,UP>`, `operstate=down`, `carrier=0`) | `r8169` | MAC `74:d4:dd:d3:44:9e`; no IP addresses (cable disconnected) |
| `wwan0` | Cellular 4G/5G Modem | **Absent** from `/sys/class/net/` | — | No cellular hardware attached |
| `usb0` | USB Tethering | **Absent** from `/sys/class/net/` | — | No USB tethered device attached |
| `lo` | Loopback | `UNKNOWN` (`carrier=1`) | — | `127.0.0.1/8`, `::1/128` |
| `docker0` | Docker bridge (virtual) | `DOWN` (`carrier=0`) | — | `172.17.0.1/16` |
| `br-0fe737d7d7f0`, `vetha2ecfe7@if2`, `vethf07183b@if2` | Docker virtual bridge & veths | `UP` (`carrier=1`) | — | `br-0fe737d7d7f0`: `172.18.0.1/16`; veths link-local only |

- **VPS / Proxy Configuration:**
  - `/home/pirate/.config/jumpup` and `/etc/jumpup`: `No such file or directory`.
  - `JUMPUP*`, `VPS*`, `PROXY*`, `SOCKS*`, `http_proxy`, `https_proxy`, `all_proxy` environment variables: `NONE`.
- **Missing Optional Diagnostic & Cross-Compilation Tools (`command -v`):**
  - `pidstat` (`sysstat`): `NOT FOUND`
  - `tshark` (`wireshark-cli`): `NOT FOUND`
  - `iperf3`: `NOT FOUND`
  - `x86_64-w64-mingw32-g++`, `i686-w64-mingw32-g++`: `NOT FOUND`
  - `osxcross-clang`, `o64-clang++`: `NOT FOUND`

### 1.4 Updated Host Baseline & Step 3 Bugfixes (`2026-12-10/11`)

Observed during the Step 3 live hardware validation session (`2026-12-10T19:01:28Z`–`2026-12-10T19:32:08Z`, `2026-12-11` local IST):

- **Kernel & Services:** Kernel `7.3.6-arch1-1`, `NetworkManager` `active`, `systemd-networkd` `inactive`, `mptcpd` `inactive`.
- **Active Physical & Virtual Interfaces:**
  - `wlan0` (`mt7921e`): `UP`, IPv4 `192.168.1.6/24` (gateway `192.168.1.1`), IPv6 link-local `fe80::422:e510:9b68:6ac1/64` only.
  - `enp0s20f0u2` (`rndis_host`, smartphone USB tether): `UP` (`LOWER_UP`), IPv4 `10.172.20.252/24` during test session (gateway `10.172.20.33`; subsequent DHCP lease `10.172.20.83/24`), global IPv6 `2409:40f3:2:4a9b:3206:87fe:61e8:7f1c/64` (gateway `fe80::d003:37ff:fe4a:f57a`).
  - `enp63s0` (`r8169`): `DOWN` (`<NO-CARRIER>` — no Ethernet cable connected).
  - `wwan0`: absent from `/sys/class/net/`.
  - Remote MPTCP VPS: none configured.
- **Runtime Stack & Packages:** `jumpup` + `jumpup-nethelper`, `polkit 128-1`, `libtorrent-rasterbar 1:2.1.3-1`, `nftables 1:1.1.7-3`, `iproute2 7.3.0-1`, `tcpdump 4.99.7-2`.
- **Consumer Bugs Discovered & Fixed During Step 3 (`git` commits on `main`):**
  - `c3dee09` (`fix(net): scope consumer antileak drops and ignore unusable link-local WANs`) & `091bf16` (`test(net): add regression tests for consumer antileak scoping and unusable WAN addresses`):
    1. Scoped `nftables` `jumpup_antileak` denied-interface drops in consumer non-`strict_unmarked` mode (`strict_unmarked = false`) to `meta mark & 0xffff0000 == 0x0 meta mark >= 0x1000 meta mark <= 0xffff` (and optional `meta skuid` scoping in `strict_unmarked` mode), preventing JumpUp's antileak rule on disabled interfaces from dropping unrelated host/OS traffic.
    2. Added `is_usable_wan_ipv4` / `is_usable_wan_ipv6` / `has_usable_wan_address` across `platform`, `net_discover`, `health_mon`, and `engine` so link-local-only interfaces (such as Docker `veth*`/`br-*` or `fe80::` without a routable WAN IP) are ignored rather than treated as active WANs.
  - `8577243` (`fix(config): default health probe_targets to port 443 endpoints`) & `87ce2e4` (`test(config): verify default health probe_targets use port 443`):
    - Updated default `HealthConfig::probe_targets` from `:80` to `{"1.1.1.1:443", "8.8.8.8:443", "9.9.9.9:443"}` to avoid ISP/captive port-80 interference on real-world cellular/consumer links.

---

## 2. Phase 0–2 Build, Unit Test, & Isolated `netns` Verification Matrix

All checks below were executed on `2026-11-30` from `/media/pirate/Shared/currently working/jumpup`.

> **Build System Note (`CMake` vs `Makefile`):**  
> `CMakeLists.txt` (with Ninja) is the complete Phase 2+ build system (`62/62` targets with `JUMPUP_ENABLE_ENGINE=ON`, `59/59` with `JUMPUP_ENABLE_ENGINE=OFF`, `99` unit tests). The root `Makefile` (`BUILD_DIR ?= build`) includes only `mk/route.mk` and `mk/steer.mk` (Phase 0+1 fallback: `58` tests across `22` suites, omitting `platform`, `config`, `diag`, `net_discover`, `health_mon`, `bw_meter`, and `jumpup_phase2_probe`). Root `build/` is ignored via `.gitignore:2` (`/build/`, confirmed via `git check-ignore -v build/`).

### 2.1 Multi-Toolchain & Sanitizer Build / Unit-Test Matrix

| Configuration | Exact Commands | Targets / Warnings | Wall Time | Result |
|---|---|---|---|---|
| **GCC 16.2.1 Engine-ON (`build/`)** | `rm -rf build && cmake -S . -B build -G Ninja -DJUMPUP_ENABLE_ENGINE=ON -DJUMPUP_BUILD_TESTS=ON && cmake --build build`<br>`ctest --test-dir build --output-on-failure`<br>`./build/tests/unit/jumpup_unit_tests --gtest_brief=1` | `62/62` targets, **0 warnings** | Config `0.536s`<br>Build `13.798s`<br>CTest `0.603s`<br>GTest `0.596s` | **PASSED** (`1/1 Test #1: jumpup_unit_tests ... Passed 0.58 sec`; `99 tests from 49 test suites ran. (590 ms total)`, `[  PASSED  ] 99 tests.`) |
| **Clang 23.1.5 Engine-ON (scratch, cleaned)** | `cmake -S . -B <scratch>/clang -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DJUMPUP_ENABLE_ENGINE=ON -DJUMPUP_BUILD_TESTS=ON && cmake --build <scratch>/clang`<br>`ctest --test-dir <scratch>/clang --output-on-failure`<br>`<scratch>/clang/tests/unit/jumpup_unit_tests --gtest_brief=1` | `62/62` targets, **0 warnings** | Config `0.464s`<br>Build `17.255s`<br>CTest `0.682s` | **PASSED** (`1/1 Test #1: jumpup_unit_tests ... Passed 0.67 sec`; `99 tests from 49 test suites ran. (585 ms total)`, `[  PASSED  ] 99 tests.`) |
| **GCC 16.2.1 Engine-OFF (scratch, cleaned)** | `cmake -S . -B <scratch>/noeng -G Ninja -DJUMPUP_ENABLE_ENGINE=OFF -DJUMPUP_BUILD_TESTS=ON && cmake --build <scratch>/noeng`<br>`ctest --test-dir <scratch>/noeng --output-on-failure`<br>`<scratch>/noeng/tests/unit/jumpup_unit_tests --gtest_brief=1` | `59/59` targets, **0 warnings** | Config `0.462s`<br>Build `11.001s`<br>CTest `0.571s` | **PASSED** (`1/1 Test #1: jumpup_unit_tests ... Passed 0.56 sec`; `99 tests from 49 test suites ran. (558 ms total)`, `[  PASSED  ] 99 tests.`) |
| **GCC 16.2.1 ASan+UBSan Engine-ON (scratch, cleaned)** | `cmake -S . -B <scratch>/asan -G Ninja -DJUMPUP_ENABLE_SANITIZERS=ON -DJUMPUP_ENABLE_ENGINE=ON -DJUMPUP_BUILD_TESTS=ON && cmake --build <scratch>/asan`<br>`ctest --test-dir <scratch>/asan --output-on-failure`<br>`<scratch>/asan/tests/unit/jumpup_unit_tests --gtest_brief=1` | `62/62` targets, **0 warnings** | Config `0.356s`<br>Build `18.543s`<br>CTest `0.725s` | **PASSED** (`1/1 Test #1: jumpup_unit_tests ... Passed 0.71 sec`; `99 tests from 49 test suites ran. (688 ms total)`, `[  PASSED  ] 99 tests.`) |

### 2.2 License & Dependency Boundary Verification (`RULES.md` §2.7)

Executed on root `build/` (GCC Engine-ON):

- `ldd ./build/jumpup_phase2_probe`: Links only `libtomlplusplus.so.3`, `libmnl.so.0`, `libsystemd.so.0`, `libstdc++.so.6`, `libm.so.6`, `libgcc_s.so.1`, `libc.so.6`, `linux-vdso.so.1`, `/lib64/ld-linux-x86-64.so.2`. **Zero** `libnftables`, `libtorrent`, or `libboost`.
- `ldd ./build/tests/unit/jumpup_unit_tests`: Links only `libgtest_main.so.1.18.0`, `libgtest.so.1.18.0`, `libtomlplusplus.so.3`, `libmnl.so.0`, `libsystemd.so.0`, `libstdc++.so.6`, `libm.so.6`, `libgcc_s.so.1`, `libc.so.6`, `linux-vdso.so.1`, `/lib64/ld-linux-x86-64.so.2`. **Zero** `libnftables`, `libtorrent`, or `libboost`.
- `nm -u ./build/jumpup_phase2_probe | grep -E 'nft_ctx_|nft_run_' || true`: **0 matches**.
- `nm -u ./build/tests/unit/jumpup_unit_tests | grep -E 'nft_ctx_|nft_run_' || true`: **0 matches**.

### 2.3 Isolated Linux Network Namespace (`netns`) Integration Gates

| Suite | Exact Command | Wall Time | Exit Code | Observed Result |
|---|---|---|---|---|
| **RouteManager `netns` Gate (GCC)** | `bash tests/integration/test_route_mgr_netns.sh` | `4.833s` | `0` | Uses `/media/pirate/Shared/currently working/jumpup/build/jumpup_route_cli`; Steps 1–5 PASSED (`rp_filter=1` conflict warning, `sync-antileak` & `nftables` `jumpup_antileak`, real packet routing & drops, `disable --iface wan0`, idempotent teardown & pre-existing rule/nft coexistence); `Host namespace invariance verified (zero state leakage)` |
| **Phase 2 `netns` Gate (GCC)** | `bash tests/integration/test_phase2_netns.sh` | `9.437s` | `0` | Uses `/media/pirate/Shared/currently working/jumpup/build/jumpup_phase2_probe`; Steps 1–6 PASSED (`net_discover` enumeration & invalid D-Bus fallback, gateway HTTP probe & bulk servers, `UP_HEALTHY` & `DISABLED_BY_USER`, dynamic hotplug/IP change/carrier transitions, `DEGRADED` & `DOWN -> WARMUP -> UP_HEALTHY`, `bw_meter` kernel byte counters & `ip link del/add` counter reset); `Host namespace invariance verified (zero state leakage)` |
| **Phase 2 `netns` Gate (ASan+UBSan)** | `JUMPUP_BUILD_DIR=<scratch>/asan bash tests/integration/test_phase2_netns.sh` | `9.475s` | `0` | Uses `<scratch>/asan/jumpup_phase2_probe`; Steps 1–6 PASSED with zero ASan/UBSan findings; `Host namespace invariance verified (zero state leakage)` |

*(All temporary scratch build directories under `teamwork_tmp` were removed after verification.)*

---

## 2B. Milestone M2 Verification Gate (`SteerPolicyBridge`, `peer_sched`, `piece_sched`, `recovery_mgr`, `verifier`)

All Milestone M2 checks below were executed on `2026-12-01` from `/media/pirate/Shared/currently working/jumpup` across independent verification roles (Reviewer `teamwork_reviewer_m2r4_1`, Worker `teamwork_worker_m2r4_2`, Challenger `teamwork_challenger_m2r4_1`, and Forensic Auditor `teamwork_auditor_m2r4_1`). All temporary scratch build and probe directories were removed after verification.

### 2B.1 Build, Unit, Adapter, Hook, & `netns` Gate Matrix

| Check / Suite | Exact Command | Scope / Observed Output | Result |
|---|---|---|---|
| **Clean `Engine=ON` Build (`build/`)** | `cmake -S . -B build -G Ninja -DJUMPUP_ENABLE_ENGINE=ON -DJUMPUP_BUILD_TESTS=ON && cmake --build build --clean-first -j` | `[84/84]` targets built cleanly; **`0` compiler warnings** (Reviewer) | **PASSED** |
| **Full `ctest` (`build/`)** | `ctest --test-dir build --output-on-failure` | `3/3` (`100% tests passed out of 3`, `3.94 sec` total: `jumpup_unit_tests` `0.70 sec`, `jumpup_steer_bridge_hook_tests` `0.02 sec`, `jumpup_m2_lt_tests` `3.21 sec`, Reviewer) | **PASSED** |
| **Full Unit Suite (`jumpup_unit_tests`)** | `./build/tests/unit/jumpup_unit_tests --gtest_brief=1` | **`130/130`** tests passed across `54` suites (`732 ms total`, Reviewer) | **PASSED** |
| **In-Process Hook Suite (`unshare -Urn`)** | `unshare -Urn bash -c 'ip link set lo up && ./build/tests/unit/jumpup_steer_bridge_hook_tests --gtest_brief=1'` | **`4/4`** tests passed (`9 ms total`, Reviewer; `10 ms`, Worker 2; `4/4`, Auditor) | **PASSED** |
| **M2 `libtorrent` Adapter & Plugin Suite** | `./build/tests/unit/jumpup_m2_lt_tests --gtest_brief=1` | **`6/6`** tests passed (`3235 ms total` Reviewer; `3309 ms` Worker 2), including `LtVerifierPeerPluginQuarantinesOnTwoStrikesWithoutPeerBanAlert` and `LtVerifierPeerPluginDisconnectsWithTooManyCorruptPieces` | **PASSED** |
| **Clean `Engine=OFF` Build & `ctest` (scratch)** | `cmake -S . -B <scratch>/off -G Ninja -DJUMPUP_ENABLE_ENGINE=OFF -DJUMPUP_BUILD_TESTS=ON && cmake --build <scratch>/off -j`<br>`ctest --test-dir <scratch>/off --output-on-failure` | **`75/75`** targets, **`0` warnings**; `ctest` **`2/2`** (`jumpup_unit_tests` `0.73 sec` Reviewer / `0.72 sec` Worker 2, `jumpup_steer_bridge_hook_tests` `0.01 sec`) | **PASSED** |
| **`mk/steer.mk` Build & Test (scratch)** | `make BUILD_DIR=<scratch>/mk test -j` | **`0` warnings**; **`63/63`** tests passed across `23` suites (`1 ms`, Reviewer & Worker 2) | **PASSED** |
| **RouteManager `netns` Gate** | `JUMPUP_BUILD_DIR=build bash tests/integration/test_route_mgr_netns.sh` | Exit `0`; `[test_route_mgr_netns] All isolated netns RouteManager assertions PASSED`; `Host namespace invariance verified (zero state leakage)` (Reviewer & Worker 2) | **PASSED** |
| **Phase 2 `netns` Gate** | `JUMPUP_BUILD_DIR=build bash tests/integration/test_phase2_netns.sh` | Exit `0`; `[test_phase2_netns] All isolated netns Phase 2 assertions PASSED`; `Host namespace invariance verified (zero state leakage)` (Reviewer & Worker 2) | **PASSED** |

### 2B.2 Repeat Stress Runs

| Target | Repeat Count & Command | Observed Result | Verifier |
|---|---|---|---|
| **`RecoveryMgrTest` (`HealthMonitor` race fix)** | `./build/tests/unit/jumpup_unit_tests --gtest_filter=RecoveryMgrTest.WiredConfigNetDiscoverHealthMonDisableReenableAndWarmup --gtest_repeat=200 --gtest_break_on_failure --gtest_brief=1` | **`200/200`** passed (`50/50` Reviewer; `20/20` Auditor in clean `$TMP_AUDIT/build`) | Worker 2 / Reviewer / Auditor |
| **`HealthMonTest.*`** | `./build/tests/unit/jumpup_unit_tests --gtest_filter=HealthMonTest.* --gtest_repeat=20 --gtest_break_on_failure --gtest_brief=1` | **`20/20`** (`6` tests x20) | Worker 2 |
| **Full `jumpup_unit_tests`** | `./build/tests/unit/jumpup_unit_tests --gtest_brief=1 --gtest_repeat=10 --gtest_break_on_failure` | **`10/10`** x `130` tests across `54` suites (`5/5` x `130` Auditor) | Worker 2 / Auditor |
| **`jumpup_m2_lt_tests`** | `./build/tests/unit/jumpup_m2_lt_tests --gtest_repeat=5 --gtest_break_on_failure --gtest_brief=1` | **`5/5`** x `6` tests (`3249 ms`–`3308 ms` each; `3/3` x `6` Auditor) | Reviewer / Auditor |
| **`jumpup_steer_bridge_hook_tests` (`unshare -Urn`)** | `unshare -Urn bash -c 'ip link set lo up && ./build/tests/unit/jumpup_steer_bridge_hook_tests --gtest_repeat=10 --gtest_break_on_failure --gtest_brief=1'` | **`10/10`** x `4` tests (`7–18 ms` each) | Reviewer |

### 2B.3 `RULES.md` §2.7 Symbol / License Isolation & Forensic Audit (`CLEAN`)

- **Forensic Auditor Verdict (`teamwork_auditor_m2r4_1`):** **`CLEAN`** — zero pre-populated artifacts, zero warning suppressions (`-Wno-*` / `diagnostic ignored`), zero `GTEST_SKIP`/placeholder stubs, and independent clean target-scoped `$TMP_AUDIT/build` (`0` warnings, `ctest` `3/3`, `20/20` `RecoveryMgrTest` repeat, `2/2` `*LtVerifierPeerPlugin*` over loopback TCP `127.0.0.1`/`127.0.0.2`, `4/4` `unshare -Urn` hook tests).
- **Dynamic Linkage & Undefined Symbols (`ldd` & `nm -u`, Reviewer & Auditor):**
  - Inspected `build/libjumpup_steer.so`, `build/tests/unit/jumpup_unit_tests`, `build/tests/unit/jumpup_steer_bridge_hook_tests`, `build/tests/unit/jumpup_m2_lt_tests`, `build/jumpup_phase2_probe`, `build/jumpup_steer_probe`, and all `15` non-route/non-fw static archives (`common`, `config`, `diag`, `net_discover`, `health_mon`, `bw_meter`, `steer_core`, `peer_sched`, `piece_sched`, `piece_sched_lt`, `recovery_mgr`, `verifier`, `verifier_lt`, `route_core`, `platform_core`): **`CLEAN_NO_NFT_SYMBOLS`** (zero `libnftables`, `libnftnl`, `nft_ctx*`, `nft_run*`, or `libboost`; `libtorrent-rasterbar.so.2.1` linked only in `jumpup_m2_lt_tests` and `jumpup_steer_probe`).
- **`libjumpup_steer.so` Exported `T` Symbols (`nm -D --defined-only build/libjumpup_steer.so | grep ' T '`):**
  - Exactly `6` symbols: `bind`, `close`, `connect`, `jumpup_steer_bridge_clear_callback`, `jumpup_steer_bridge_set_callback`, `setsockopt`.
  - *(Non-blocking Reviewer note: unmodified E2E-track script `tests/integration/test_libtorrent_steering.sh:320`, outside M2 scope, still asserts the pre-bridge 3-symbol set `{"bind", "connect", "setsockopt"}` and remains to be updated with the M3/E2E track.)*

### 2B.4 Adversarial Challenger Probes (`teamwork_challenger_m2r4_1`, Verdict: `CONFIRMED`)

- **Probe 1 (`probe1_steer` & `probe1_ldpreload` in `unshare -Urn` with `dummy0`/`dummy1`):**
  - 50-round × 16-thread barrier-synchronized `max_peers=2` TOCTOU test: **`over_admit_runs=0/50`**, **`mismatch_runs=0/50`**, `bad_attrs=0`, `leak_after_close=0`, exact `SO_MARK=0x1002`, `SO_BINDTODEVICE="dummy0"`, source bind IP `10.201.0.2`.
  - FD-reuse + `DISABLED_BY_USER` concurrency (16 threads × 200 cycles = 3,200 `socket()`/`connect()`/`close()` cycles): `steered=3200`, `denied=0`, `bad=0`, `dummy0_conn=0`, `dummy1_conn=0`.
  - 0-WAN denial (`ENETUNREACH` & `EACCES`), loopback bypass (`127.0.0.1`), v4-mapped IPv6 (`::ffff:198.51.100.40`), high-FD (`65540`), `bind()` denial (`EACCES`), and `LD_PRELOAD` + `JUMPUP_STEER_POLICY` (20 sockets + loopback bypass) all `PASSED`.
- **Probe 2 (`probe2_peer_sched`):**
  - `sockfd_key=555` in both `Connecting` and `Established` states re-pinned from `DEGRADED` `eth0` to `wwan0` (`eth0_conn=0`, `eth0_est=0`, `wwan0_conn=1`); `metered_cap_reached`, `DISABLED_BY_USER`, and 0-WAN eviction `PASSED`.
  - Spec §4.3 20k-sample weighted distribution (`eth0=19975`, `wwan0=25`; bg-saturated `eth0=18741`, `wwan0=1259`), non-metered tracker/DHT preference, `WARMUP 0.25x` (`healthy=100.00`, `warmup=25.00`), and 0-WAN `nullopt` `PASSED`.
- **Probe 3 (`probe3_recovery_health`):**
  - `HealthMonitor` / `RecoveryManager` startup race stress (`100/100` iterations alternating start order with `probe_interval_ms=1`, `run_initial_probe_on_start=true`, concurrent `probe_once()`): `0` missed transitions `PASSED`.
  - Concurrent `probe_loop()` + 4 external `probe_once()` threads (150 calls each) + `ConfigManager`/`NetDiscover` churn: `transitions=49`, `out_of_order=0`, `deadlocks=0`, plus `WARMUP` / `all_wans_down_paused` `PASSED`.
- **Probe 4 (`probe4_piece_verifier`):**
  - `PieceScheduler::evaluate_endgame` 2,000-round random flips (8 pieces × 6 blocks × 4 WANs): **`total_pending_blocks=0`** (`0` leaked blocks).
  - Concurrent `Verifier` + `LtQuarantineEnforcer` + `lt::session`: `monotonic_violations=0`, `verified_bytes=8183393/8183393`, **`quarantined=250/250`**, `disconnects=250`.
  - Live `LtVerifierPeerPlugin` 2-strike disconnect (`lt::errors::too_many_corrupt_pieces`, zero `peer_ban_alert`) + stale alert `handle.is_valid()` safety in `LtVerifierAlertBridge::process_alert` (`stale_alerts=19`, `invalid_handles=19`, `removed=1`) `PASSED`.

---

## 2C. Milestone M3.1 Verification Gate (`stats` Aggregator & `config.dht_bootstrap_nodes`)

All Milestone M3.1 Iteration 2 checks below were verified on `2026-12-02` from `/media/pirate/Shared/currently working/jumpup` across independent verification roles (Worker `teamwork_worker_m31_2`, Reviewer `teamwork_reviewer_m31_2` `APPROVE`, Challenger `teamwork_challenger_m31_2` `CONFIRMED`, and Forensic Auditor `teamwork_auditor_m31_2` `CLEAN`). All temporary out-of-tree probe/build directories were removed after verification.

### 2C.1 Build, Unit, & Sanitizer Verification Matrix

| Check / Suite | Exact Command | Scope / Observed Output | Result |
|---|---|---|---|
| **`Engine=ON` Build & Full `ctest` (`build/`)** | `cmake -S . -B build -G Ninja -DJUMPUP_ENABLE_ENGINE=ON -DJUMPUP_BUILD_TESTS=ON && cmake --build build -j"$(nproc)" && ctest --test-dir build --output-on-failure && ./build/tests/unit/jumpup_unit_tests --gtest_filter='Config*:Stats*' && ./build/tests/unit/jumpup_unit_tests --gtest_brief=1` | Exit `0`, **`0` warnings**; `ctest` **`3/3`** (`jumpup_unit_tests` `0.77s`–`0.95s`, `jumpup_steer_bridge_hook_tests` `0.01s`–`0.03s`, `jumpup_m2_lt_tests` `3.22s`–`3.45s`); `Config*:Stats*` **`19/19`** (`19 tests from 8 test suites`); full `jumpup_unit_tests` **`142/142`** (`142 tests from 56 test suites`, `870 ms` Reviewer) | **PASSED** |
| **Clean Out-of-Tree `Engine=OFF` Build & `ctest` (scratch)** | `cmake -S <repo> -B <scratch>/off -G Ninja -DJUMPUP_ENABLE_ENGINE=OFF -DJUMPUP_BUILD_TESTS=ON && cmake --build <scratch>/off -j"$(nproc)" && ctest --test-dir <scratch>/off --output-on-failure && <scratch>/off/tests/unit/jumpup_unit_tests --gtest_brief=1` | Exit `0`, `78/78` build steps, **`0` warnings** (`building non-engine targets without Boost`); `ctest` **`2/2`** (`jumpup_unit_tests` `0.78s`–`0.83s`, `jumpup_steer_bridge_hook_tests` `0.01s`); full `jumpup_unit_tests` **`142/142`** (`751 ms` Reviewer) | **PASSED** |
| **Clean Out-of-Tree ASan+UBSan (`Engine=OFF`, scratch)** | `cmake -S <repo> -B <scratch>/san -G Ninja -DJUMPUP_ENABLE_ENGINE=OFF -DJUMPUP_BUILD_TESTS=ON -DJUMPUP_ENABLE_SANITIZERS=ON && cmake --build <scratch>/san --target jumpup_unit_tests -j"$(nproc)" && <scratch>/san/tests/unit/jumpup_unit_tests --gtest_filter='Config*:Stats*'` | Exit `0`, `63/63` build steps, **`0` warnings**; `Config*:Stats*` **`19/19`** (`0` ASan/UBSan findings, Worker 2) | **PASSED** |
| **Auditor Target-Scoped Clean Builds (`Engine=OFF` & `ON`, scratch)** | `cmake -S . -B "$PROBE_DIR/{off,on}" -G Ninja -DJUMPUP_ENABLE_ENGINE={OFF,ON} -DJUMPUP_BUILD_TESTS=ON && cmake --build "$PROBE_DIR/{off,on}" --target jumpup_config jumpup_stats jumpup_unit_tests -j"$(nproc)"` | `63/63` steps each, **`0` warnings**; `Config*:Stats*` **`19/19`** (`61 ms` OFF, `52 ms` ON); `jumpup_unit_tests --gtest_brief=1` **`142/142`** (`788 ms` OFF, `774 ms` ON) | **PASSED** |
| **Reviewer ASan+UBSan Edge Probe (`Engine=OFF`, scratch)** | Target-scoped `jumpup_config` + `jumpup_stats` (`45/45` steps, `0` warnings) + standalone `-fsanitize=address,undefined` C++20 edge probe | `EDGE_PROBE_OK`, **`0` ASan/UBSan errors** across RFC 4291 IPv6/IPv4-embedded, IPv4, RFC 1123/3696 hostname length (`253` vs `254`, `64`-char label), and port boundaries | **PASSED** |

### 2C.2 `RULES.md` §2.7 Isolation (`ldd`, `nm -u`, Include Scan) & Forensic Audit (`CLEAN`)

- **Forensic Auditor Verdict (`teamwork_auditor_m31_2`):** **`CLEAN`** — zero hardcoded outputs, zero facade/stub production markers (`CLEAN_PROD_MARKERS`), zero pre-populated result artifacts (`find -H` empty), and all M3.1 changes scoped cleanly to `config`, `stats`, and build/test manifests.
- **Dynamic Linkage (`ldd`):** Inspected `jumpup_unit_tests` (both `Engine=ON` and `OFF`) and Challenger `probe_harness` — linked only `libgtest_main.so.1.18.0`, `libgtest.so.1.18.0`, `libtomlplusplus.so.3`, `libmnl.so.0`, `libsystemd.so.0`, `libstdc++.so.6`, `libm.so.6`, `libgcc_s.so.1`, `libc.so.6` (`CLEAN_LDD_ISOLATION` / `CLEAN_LDD`: **zero** `libnftables`, `Boost`, or `libtorrent`).
- **Undefined Symbols (`nm -u`):** Inspected `libjumpup_stats.a`, `libjumpup_config.a`, and `jumpup_unit_tests` (both `Engine=ON` and `OFF`) filtered for `nft_ctx_|nft_run_|libtorrent|5boost|N5boost` — **0 matches** (`CLEAN_NM_ON`, `CLEAN_NM_OFF`, `CLEAN_NM_UNIT_TESTS`).
- **Header Include-Guard Scan (`grep`):** Scanned `include/jumpup/config`, `src/config`, `include/jumpup/stats`, `src/stats` for `sys/|unistd\.h|linux/|arpa/|netinet/|netdb\.h|ifaddrs\.h|netlink/|boost/|libtorrent/|nftables/` — **0 matches** (`CLEAN_INCLUDES`).

### 2C.3 Adversarial Challenger Probes (`teamwork_challenger_m31_2`, ASan+UBSan, Verdict: `CONFIRMED`)

- **Target-Scoped Challenger Builds:** Both `JUMPUP_ENABLE_ENGINE=OFF -DJUMPUP_BUILD_TESTS=OFF -DJUMPUP_ENABLE_SANITIZERS=ON` (`45/45` steps, `0` warnings) and `JUMPUP_ENABLE_ENGINE=ON -DJUMPUP_BUILD_TESTS=OFF` (`45/45` steps, `0` warnings) passed `nm -u` and `ldd` isolation checks.
- **Split `native_id`/`ifname` Coalescing (`net_discover == nullptr`, `src/stats/stats.cpp:333-435`):** Forward, reverse, and 3-way transitive merges across `HealthMonitor`, `BwMeter`, and `PeerScheduler` coalesced into a single `InterfaceTelemetrySnapshot` with exact `total_rx_bytes` (`9000000`), while preserving distinct `native_id == ""` NICs (`eth0`+`wlan0` -> `2` interfaces, `total_rx_bytes == 3000`) and distinct `native_id` NICs (`PASSED`).
- **Authoritative `ConfigManager` Metered Cap (`src/stats/stats.cpp:579-581`):** With `metered_bytes_used == 1048576` and stale `bw->metered_cap_reached == true`, raising the `ConfigManager` limit to `2097152` immediately cleared `metered_cap_reached == false` on `tick()`, lowering to `524288` set `true`, and setting `0` set `false` (`PASSED`).
- **Strict `dht_bootstrap_nodes` Validation (`src/config/config.cpp:54-291`):** **`66`** invalid inputs rejected (malformed bracketed IPv6, `%` zone IDs, leading-zero/out-of-range IPv4, malformed hostnames, non-ASCII/length overflows) and **`18`** valid IPv4/IPv6/hostname `:port` inputs accepted and round-tripped via `serialize_toml` -> `parse_toml` (`PASSED`).
- **Multi-Threaded `StatsAggregator` Stress (`1.5s` under ASan+UBSan: 8 readers + 4 `tick()` writers + 1 mutator):** Verbatim probe output: `reads=351125 ticks=476 final_seq=477 seq_inversions=0 invariant_errors=0` -> `[PASS] ALL ADVERSARIAL PROBES PASSED (0 failures)`.
- **M3.1 Scope Caveats:** `ThreadSanitizer` (`-fsanitize=thread`) was not run separately (concurrency verified under ASan+UBSan); `IEngineStatsProvider` (`M3.2` `engine`) and `IMptcpStatusProvider` (`M4` `mptcp_mod`) were exercised via stubs pending M3.2 and M4 implementation.

---

## 2D. Milestone M3.2 Verification Gate (`jumpup_engine`)

All Milestone M3.2 final-tree checks below were verified on `2026-12-02` (`2026-12-02T08:05:30Z`) from `/media/pirate/Shared/currently working/jumpup` across independent Gate 1 and Gate 2 verification roles (Gate 1 Tester `PASS`, Gate 2 Reviewer Round 2 `APPROVE`, Gate 2 Challenger Round 1 & Round 2 `CONFIRMED`). All temporary out-of-tree scratch build/probe directories were removed after verification.

### 2D.1 Multi-Toolchain, Sanitizer, & Regression Suite Matrix

| Check / Suite | Exact Command | Targets / Warnings | Observed Output | Result |
|---|---|---|---|---|
| **Clean GCC `Engine=ON` Build, `ctest`, & Suites (`build/`)** | `rm -rf build && cmake -S . -B build -G Ninja -DJUMPUP_ENABLE_ENGINE=ON -DJUMPUP_BUILD_TESTS=ON && cmake --build build -j4 && ctest --test-dir build --output-on-failure && ./build/tests/unit/jumpup_unit_tests --gtest_brief=1 && ./build/tests/unit/jumpup_m2_lt_tests --gtest_brief=1 && ./build/tests/unit/jumpup_engine_tests --gtest_brief=1 && ./build/tests/unit/jumpup_engine_tests --gtest_brief=1 --gtest_repeat=3` | `92/92` targets, **`0` warnings** | `ctest` **`4/4`** (`jumpup_unit_tests` `0.80s`, `jumpup_steer_bridge_hook_tests` `0.01s`, `jumpup_m2_lt_tests` `3.19s`, `jumpup_engine_tests` `7.42s`); `jumpup_unit_tests` **`142/142`** (`835 ms`); `jumpup_m2_lt_tests` **`6/6`** (`3307 ms`); `jumpup_engine_tests` **`14/14`** (`6786 ms`); `--gtest_repeat=3` **`3/3` x `14/14`** (`7300 ms`, `7374 ms`, `7348 ms`) | **PASSED** |
| **Clean Clang `Engine=ON` Scratch Build & `ctest`** | `cmake -S . -B <scratch>/clang -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DJUMPUP_ENABLE_ENGINE=ON -DJUMPUP_BUILD_TESTS=ON && cmake --build <scratch>/clang -j4 && ctest --test-dir <scratch>/clang --output-on-failure && <scratch>/clang/tests/unit/jumpup_engine_tests --gtest_brief=1` | `92/92` targets, **`0` warnings** | `ctest` **`4/4`** (`jumpup_unit_tests` `0.78s`, `jumpup_steer_bridge_hook_tests` `0.01s`, `jumpup_m2_lt_tests` `3.13s`, `jumpup_engine_tests` `7.30s`); `jumpup_engine_tests` **`14/14`** (`7008 ms`) | **PASSED** |
| **Clean GCC `Engine=OFF` Scratch Build, Target Omission, & `ctest`** | `cmake -S . -B <scratch>/noeng -G Ninja -DJUMPUP_ENABLE_ENGINE=OFF -DJUMPUP_BUILD_TESTS=ON && cmake --build <scratch>/noeng -j4 && ctest --test-dir <scratch>/noeng --output-on-failure && test ! -e <scratch>/noeng/libjumpup_engine.a && test ! -e <scratch>/noeng/tests/unit/jumpup_engine_tests` | `78/78` targets, **`0` warnings** | `ctest` **`2/2`** (`jumpup_unit_tests` `0.84s`, `jumpup_steer_bridge_hook_tests` `0.01s`); `OMITTED_CLEANLY` | **PASSED** |
| **Clean GCC ASan+UBSan `Engine=ON` Scratch Build & `jumpup_engine_tests`** | `cmake -S . -B <scratch>/asan -G Ninja -DJUMPUP_ENABLE_SANITIZERS=ON -DJUMPUP_ENABLE_ENGINE=ON -DJUMPUP_BUILD_TESTS=ON && cmake --build <scratch>/asan --target jumpup_engine_tests -j4 && ctest --test-dir <scratch>/asan -R jumpup_engine_tests --output-on-failure && <scratch>/asan/tests/unit/jumpup_engine_tests --gtest_brief=1` | `54/54` targets, **`0` warnings** | `ctest` **`1/1`** (`8.05s`); `jumpup_engine_tests` **`14/14`** (`7898 ms`, **`0` ASan/UBSan errors or leaks**) | **PASSED** |

### 2D.2 GPL-2.0 (`libnftables`) Isolation & Cross-Platform Header Hygiene

- **`nm -u` Symbol Check (`build/` & ASan scratch):** `nm -u build/libjumpup_engine.a | grep -E 'nft_ctx_|nft_run_cmd|libnftables|libnftnl'` and `nm -u build/tests/unit/jumpup_engine_tests | grep -E 'nft_ctx_|nft_run_cmd|libnftables|libnftnl'` → **`0` matches** (`ZERO_NFT_LIB`, `ZERO_NFT_TEST`).
- **`ldd` Dynamic Linkage Check:** `ldd build/tests/unit/jumpup_engine_tests` → **0** `libnftables` / `libnftnl` references (links only `libgtest_main`, `libtomlplusplus`, `libmnl`, `libsystemd`, `libtorrent-rasterbar`, `libssl`, `libcrypto`, `libgtest`, `libstdc++`, `libm`, `libgcc_s`, `libc`, `libz`, `libbrotli*`, `libzstd`).
- **Cross-Platform Header Hygiene Scan (`include/jumpup/engine/*`, `src/engine/*`, `tests/unit/test_engine.cpp`):** **`Header hygiene OK`** (`0` unguarded POSIX/Linux headers).

### 2D.3 Gate 2 Challenger Adversarial Results (`CONFIRMED`) & `libtorrent` 2.1.3 Empirical Findings

- **Concurrent Duplicate-Add & Pause/Sync Races (`R2-1`, `R2-2`, ASan+UBSan):**
  - `add_torrent_base64()` × 6 barrier-synchronized threads × 40 trials: `0` failures (`1` `already_existed == false`, `5` `already_existed == true` per trial, `torrent_count() == 1`).
  - `add_magnet()` × 6 barrier-synchronized threads × 40 trials: `0` failures (`1` `already_existed == false`, `5` `already_existed == true` per trial, `torrent_count() == 1`).
  - Mixed `add_torrent_base64()` + `add_magnet()` × 6 concurrent threads × 20 trials with `set_all_wans_down_pause()` & `pause_torrent()`: `0` failures, `user_paused` / `all_wans_down_paused` / `Verifier` pause state preserved accurately.
  - 4 hammer threads (`sync_wan_network_policy()`, `set_all_wans_down_pause()`, `pause_torrent()`/`resume_torrent()`, `torrents_snapshot()`/`active_peer_sockets()`) across 20 live loopback download + `remove_torrent(id, true)` cycles: `0` deadlocks, `0` ASan/UBSan errors, `0` `PieceScheduler` `pending_blocks` leaks, `0` `Verifier` zombie leaks.
- **Unbracketed IPv6 `atp.dht_nodes`, Bounded Queue, & Restart Hygiene (`R2-3`, ASan+UBSan):**
  - Both non-canonical (`2001:0DB8:0000:0000:0000:0000:0000:0042:6881`) and canonical (`2001:db8::99:6882`) unbracketed IPv6 `dht_nodes` normalized and tracked in `tracker_endpoints()` with `resolve_tracker_hostnames = false`.
  - `make_steer_resolver()` with `10,000` `HookKind::Connect` calls without `Close`: `pending_steered_connects_` bounded cleanly at `kMaxPendingSteeredConnects = 8192` with `0` OOM/ASan errors.
  - `stop()` cleared `tracker_endpoints()` (`size() == 0`), reset `all_wans_down_paused()` to `false`, reset `torrent_count()` to `0`, and allowed clean `start()` restart.
- **`outbound_only` `port=0` / Ephemeral Port & Inbound BEP 3 Rejection (`T2-F12-05`, Challenger R1 + `EngineTest.ListenInterfacesPolicyAndOutboundOnlyPortZero`):**
  - With `wan0` `outbound_only = true` (`config.general.listen_port = 16881`), `current_listen_interfaces() == "127.0.0.1:0"`, `enable_incoming_tcp = false`, `enable_incoming_utp = false`:
    - `is_listening() == true`, `listen_port() == 36705` (OS ephemeral port; `34829` in standalone `probe_extra`); `16881` is not bound or advertised.
    - Direct TCP `connect()` + 68-byte BEP 3 handshake to `127.0.0.1:<listen_port>` is closed immediately (`handshake_reply_bytes = 0`, `read_ec = 2 (End of file)`), confirming incoming peers are rejected.
    - Captured HTTP tracker announce from `libtorrent 2.1.3.0`: `GET /announce?...&port=36705&...` — confirming `libtorrent` 2.1.3 emits the OS ephemeral port rather than `&port=0` when `listen_interfaces = <ip>:0`.
- **M3.2 Explicit `NOT TESTED` Caveats:** Windows and macOS compilation/runtime (cross-compilers and host SDKs absent), `ui` (M3.3, subsequently verified in `§2E`), `jumpup` daemon (M3.4), `mptcp_mod` (M4), `tests/e2e/`, `tests/e2e_full/`, and physical multi-WAN hardware experiments `E1`–`E10`.

---

## 2E. Milestone M3.3 Verification Gate (Historical Audit: `jumpup_stats` WS/IPC + `jumpup_ui` Dashboard)

> **Supersession Note (Section 8 / M3.4):** The `jumpup_ui_preview` tool and `preview_mode` plumbing used to exercise the M3.3 dashboard prior to M3.4 were **subsequently removed** from the repository (`src/tools/jumpup_ui_preview.cpp` deleted; `preview_mode` stripped from `stats`, `ui`, and tests; see `MOCK.md` Priority 1 and `§2F` below). Section `2E` preserves the original `2026-12-02` M3.3 verification record.

All Milestone M3.3 checks below were verified on `2026-12-02` (`2026-12-02T17:56:49Z` – `2026-12-02T18:01:00Z`) from `/media/pirate/Shared/currently working/jumpup` across independent Gate 1 and Gate 2 verification roles (Gate 1 Tester `PASS`, Gate 2 Reviewer Shard 1 & Shard 2 `APPROVE`, Gate 2 Challenger `CONFIRMED`). All temporary `/tmp/jumpup-*` scratch build directories were removed after verification.

### 2E.1 Multi-Toolchain, Sanitizer, & Live SPA/WS Verification Matrix

| Check / Suite | Exact Command | Targets / Warnings | Observed Output | Result |
|---|---|---|---|---|
| **GCC `Engine=ON` Build, `ctest`, `Stats*`, & `jumpup_ui_tests` (`build/`)** | `cmake -S . -B build -G Ninja -DJUMPUP_ENABLE_ENGINE=ON -DJUMPUP_BUILD_TESTS=ON && cmake --build build --clean-first -j"$(nproc)" && ctest --test-dir build --output-on-failure && ./build/tests/unit/jumpup_unit_tests --gtest_filter='Stats*' && ./build/tests/unit/jumpup_ui_tests --gtest_brief=1` | `101/101` targets, **`0` warnings** | `ctest` **`5/5`** (`14.29s`: `jumpup_unit_tests` `1.04s`, `jumpup_steer_bridge_hook_tests` `0.01s`, `jumpup_ui_tests` `2.53s`, `jumpup_m2_lt_tests` `3.29s`, `jumpup_engine_tests` `7.41s`); `Stats*` **`21/21`** (`328 ms`); `jumpup_ui_tests` **`9/9`** (`2557 ms` brief / `2575 ms` full) | **PASSED** |
| **GCC `Engine=OFF` Scratch Build, `ctest`, & `ldd`** | `cmake -S . -B /tmp/jumpup-noeng-gate -G Ninja -DJUMPUP_ENABLE_ENGINE=OFF -DJUMPUP_BUILD_TESTS=ON && cmake --build /tmp/jumpup-noeng-gate -j"$(nproc)" && cmake --build /tmp/jumpup-noeng-gate --target jumpup_config jumpup_ui -j"$(nproc)" && ctest --test-dir /tmp/jumpup-noeng-gate --output-on-failure` | `87/87` build steps + `jumpup_config` + `jumpup_ui`, **`0` warnings** | `ctest` **`3/3`** (`3.65s`: `jumpup_unit_tests` `1.09s`, `jumpup_steer_bridge_hook_tests` `0.02s`, `jumpup_ui_tests` `2.54s`); `ldd` **`CLEAN_NOENG_LDD`** (zero Boost/`libtorrent`/`libnftables`/`libnftnl`) | **PASSED** |
| **Clang `Engine=ON` Scratch Build & `ctest`** | `cmake -S . -B /tmp/jumpup-clang-gate -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DJUMPUP_ENABLE_ENGINE=ON -DJUMPUP_BUILD_TESTS=ON && cmake --build /tmp/jumpup-clang-gate -j"$(nproc)" && ctest --test-dir /tmp/jumpup-clang-gate --output-on-failure` | `101/101` build steps (`Clang 23.1.5`), **`0` warnings** | `ctest` **`5/5`** (`13.52s`: `jumpup_unit_tests` `1.08s`, `jumpup_steer_bridge_hook_tests` `0.01s`, `jumpup_ui_tests` `2.49s`, `jumpup_m2_lt_tests` `3.10s`, `jumpup_engine_tests` `6.84s`) | **PASSED** |
| **GCC ASan+UBSan `Engine=ON` Scratch Build & `repeat=10`** | `cmake -S . -B /tmp/jumpup-asan-gate -G Ninja -DJUMPUP_ENABLE_SANITIZERS=ON -DJUMPUP_ENABLE_ENGINE=ON -DJUMPUP_BUILD_TESTS=ON && cmake --build /tmp/jumpup-asan-gate --target jumpup_unit_tests jumpup_ui_tests jumpup_ui_preview -j"$(nproc)" && ctest --test-dir /tmp/jumpup-asan-gate -R 'jumpup_unit_tests\|jumpup_ui_tests' --output-on-failure` | `72/72` targets | `ctest` **`2/2`** (`4.63s`: `jumpup_unit_tests` `1.67s`, `jumpup_ui_tests` `2.96s`); `--gtest_repeat=10`: `StatsTest.TelemetryStreamConcurrentNotifyNowDuringStartStopCycles` **`10/10`** (`93`–`107 ms`) & `UiTest.ConcurrentRestMutationsAndWsUpgradesDuringStopCycles` **`10/10`** (`386`–`419 ms`), **`0` leaks, `0` UB** | **PASSED** |
| **Live Headless SPA + RFC 6455 WS E2E (`jumpup_ui_preview --preview`, port `18089`)** | `./build/jumpup_ui_preview --preview --ui-bind 127.0.0.1 --ui-port 18089`; `node tests/e2e_full/lib/spa_e2e_check.mjs --url http://127.0.0.1:18089 --check-ws --test-controls --iface enp63s0 --torrent-magnet "magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567&dn=ui-preview" --ws-count 2 --verbose`; `python3 tests/e2e_full/lib/gw_services.py ws-client --url ws://127.0.0.1:18089/api/v1/ws --count 3 --timeout 6` | Preview banner verified; `SIGINT` exited `0` | `spa_e2e_check.mjs` exit `0` (`GET /` `61873 bytes`, 1 inline script `40849 bytes`, `{"ok":true,"scripts_compiled":1,"api_calls":8,"ws_opened":["ws://127.0.0.1:18089/api/v1/ws"],"ws_frames":4,"controls_tested":true}`); `gw_services.py ws-client` exit `0` (`3` JSON frames `sequence` 9, 11, 12, `preview_mode: true`, `4` simulated interfaces `enp63s0`/`wlan0`/`usb0`/`wwan0`, `2` simulated torrents in `2.467s`) | **PASSED** |
| **Windows & macOS Native Builds / Runtime** | — | — | Not executed on Arch Linux host (`RULES.md` §1) | **`NOT TESTED`** |

### 2E.2 GPL-2.0 (`libnftables`), `Boost`/`libtorrent` Isolation & Header Hygiene (`T1-F11-06`)

- **`nm -u` (`libnftables`/`libnftnl` & `Boost`/`libtorrent` check):** Inspected `build/libjumpup_stats.a`, `build/libjumpup_ui.a`, `build/tests/unit/jumpup_ui_tests`, and `build/jumpup_ui_preview` → **`CLEAN_NM`** (`0` `nft_ctx_|nft_run_cmd|libnftables|libnftnl`) and **`CLEAN_NM_ENGINE`** (`0` `libtorrent|boost`).
- **`ldd` Dynamic Linkage Check:** Inspected `build/tests/unit/jumpup_ui_tests` and `build/jumpup_ui_preview` → **`CLEAN_LDD`** (`0` `nftables|nftnl|torrent|boost`).
- **Header Hygiene Scan (`18` files across `include/jumpup/{stats,ui,config}/`, `src/{stats,ui,config}/`, `src/tools/jumpup_ui_preview.cpp`, `tests/unit/test_{stats,ui}.cpp`):** `0` OS/POSIX socket includes in public headers; all `34` platform includes in implementation/test files (`winsock2.h`, `ws2tcpip.h`, `windows.h`, `arpa/inet.h`, `fcntl.h`, `netinet/in.h`, `poll.h`, `sys/socket.h`, `sys/stat.h`, `sys/un.h`, `unistd.h`) strictly guarded under `#if defined(_WIN32)` / `#else` / `#if !defined(_WIN32)` (**`CLEAN_HEADERS`**).

### 2E.3 Gate 2 Challenger Adversarial Results (`CONFIRMED`) & Explicit Caveats

- **HTTP / JSON Boundary Fuzzing & Error Matrix:** Oversized payload `413` pre-allocation check, `405 Method Not Allowed` across `20` method/endpoint combinations, and malformed HTTP/JSON boundary fuzzing all `PASSED`.
- **WebSocket & `AF_UNIX` Stalled-Client Eviction:** RFC 6455 protocol violation (`1002`) and oversized frame (`1009`) closures, WebSocket stalled-client eviction (`26 ms`), and `AF_UNIX` IPC stalled-client eviction (`0 ms`) `PASSED`.
- **SPA Security & Concurrency Under ASan+UBSan:** XSS `textContent` DOM-injection probe `PASSED`; `10` rounds of concurrent REST/WS/IPC teardown stress under ASan+UBSan `PASSED` (`0` leaks, `0` UB); live `spa_e2e_check.mjs` + `gw_services.py ws-client` run confirmed **`dt = 2.827s`**.
- **M3.3 Historical Explicit `NOT TESTED` Caveats:** Windows and macOS native builds/runtime (cross-compilers and host SDKs absent; Winsock2/Named Pipe code paths unexecuted on Linux; **`NOT TESTED`**), `jumpup` daemon (M3.4, subsequently verified in `§2F` & `§3`), `mptcp_mod` (M4, subsequently verified in `§2F` & `§3`), full `tests/e2e/` & `tests/e2e_full/` suites (subsequently verified in `§3`), and physical multi-WAN hardware experiments `E1`–`E10` (**`NOT TESTED`**).

---

## 2F. Current Full-Tree Verification Gate (M3.4 `jumpup` Daemon, Phase 4 `mptcp_mod`, Section 8 Web UI & Mock Removal)

All checks below were executed on `2026-12-04` (`2026-12-04T11:28:30Z`, kernel `7.3.6-arch1-1`) on the complete tree including M3.4 (`src/app/main.cpp`), Phase 4 (`src/mptcp/mptcp.cpp`), and Section 8 qBittorrent-style Web UI & `jumpup_ui_preview` removal. All temporary scratch builds under `<appDataDir>/scratch/teamwork_tmp/` were removed after verification.

### 2F.1 Multi-Toolchain, Sanitizer, & `Makefile` Verification Matrix

| Build Configuration | Exact Command | Targets / Steps | Warnings | Test Suite Result | Wall Time |
|---|---|---|---|---|---|
| **GCC `Engine=ON` (Primary `build/`)** | `cmake -S . -B build -G Ninja -DJUMPUP_ENABLE_ENGINE=ON -DJUMPUP_BUILD_TESTS=ON && cmake --build build --clean-first -j"$(nproc)" && ctest --test-dir build --output-on-failure` | `107/107` | `0` | **7/7 CTest suites (224 GTest cases) PASSED** | cfg `0.13s`, build `30.31s`, ctest `24.22s`, total `54.65s` |
| **Clang `Engine=ON` (Scratch)** | `CXX=clang++ CC=clang cmake -S . -B <scratch>/clang_engine_on -G Ninja -DJUMPUP_ENABLE_ENGINE=ON -DJUMPUP_BUILD_TESTS=ON && cmake --build ... && ctest ...` | `107/107` | `0` | **7/7 CTest suites PASSED** | cfg `0.56s`, build `30.41s`, ctest `24.06s`, total `55.04s` |
| **GCC `Engine=OFF` (Scratch)** | `cmake -S . -B <scratch>/gcc_engine_off -G Ninja -DJUMPUP_ENABLE_ENGINE=OFF -DJUMPUP_BUILD_TESTS=ON && cmake --build ... && ctest ...` | `93/93` | `0` | **5/5 CTest suites PASSED** (`libjumpup_engine.a` & `jumpup_engine_tests` omitted; `jumpup --version` -> `jumpup 0.1.0`) | cfg `0.47s`, build `24.00s`, ctest `8.32s`, total `32.80s` |
| **GCC `ASan+UBSan Engine=ON` (Scratch)** | `cmake -S . -B <scratch>/gcc_asan_ubsan -G Ninja -DJUMPUP_ENABLE_ENGINE=ON -DJUMPUP_BUILD_TESTS=ON -DJUMPUP_ENABLE_SANITIZERS=ON && cmake --build ... && ctest ...` | `107/107` | `0` | **7/7 CTest suites PASSED** | cfg `0.50s`, build `56.86s`, ctest `26.79s`, total `84.15s` |
| **`Makefile` GCC (Phase 0+1, Scratch)** | `make BUILD_DIR="<scratch>/make_gcc" test` | Phase 0+1 targets | `0` | **65/65 tests (23 suites) PASSED** | `54.18s` |
| **`Makefile` Clang (Phase 0+1, Scratch)** | `CXX=clang++ make BUILD_DIR="<scratch>/make_clang" test` | Phase 0+1 targets | `0` | **65/65 tests (23 suites) PASSED** | `34.55s` |
| **Windows & macOS Native Builds / Runtime** | — | — | — | Cross-compilers (`x86_64-w64-mingw32-g++` absent) and target OS/SDKs unavailable on Arch Linux host | **`NOT TESTED`** |

### 2F.2 Primary `build/` Per-Suite CTest Breakdown & CLI Smoke

| CTest # | Executable | GTest Cases (`--gtest_list_tests`) | Elapsed | Result |
| :---: | :--- | :---: | :---: | :--- |
| 1 | `jumpup_unit_tests` | 164 | `1.07s` | **Passed** |
| 2 | `jumpup_steer_bridge_hook_tests` | 6 | `0.02s` | **Passed** |
| 3 | `jumpup_mptcp_tests` | 14 | `0.01s` | **Passed** |
| 4 | `jumpup_ui_tests` | 10 | `2.59s` | **Passed** |
| 5 | `jumpup_m2_lt_tests` | 6 | `3.29s` | **Passed** |
| 6 | `jumpup_engine_tests` | 16 | `12.52s` | **Passed** |
| 7 | `jumpup_daemon_tests` | 8 | `4.65s` | **Passed** |
| **Total** | **7 suites** | **224 cases** | **`24.20s` (CTest)** | **100% passed (7/7)** |

- **Daemon CLI Smoke (`build/jumpup`):**
  - `./build/jumpup --version` -> `jumpup 0.1.0` (exit `0`)
  - `./build/jumpup --help` -> prints `--config`, `--ui-bind`, `--ui-port`, `-v/--version`, `-h/--help` (exit `0`)

### 2F.4 Modular Dashboard Assets & Headless Browser Verification (`2026-12-08`)

Executed on `2026-12-08` after refactoring the embedded dashboard into `src/ui/assets/{index.html,dashboard.css,dashboard.js}` synced via `tools/sync_dashboard_assets.py` into `src/ui/dashboard_assets.hpp`, with `jumpup_ui_browser_harness` (`tests/ui/ui_browser_harness.cpp`) and headless Brave CDP + SPA checks (`tests/ui/verify_dashboard_browser.mjs`):

- **Asset Synchronization (`python3 tools/sync_dashboard_assets.py --check`):** `OK` (`16` chunks, `215223` total UTF-8 bytes, exit `0`).
- **Build & CTest (`cmake --build build && cmake --build build --target jumpup_ui_browser_harness && ctest --test-dir build --output-on-failure`):** `7/7` suites passed (`24.19s` CTest wall time: `jumpup_unit_tests` `1.12s`, `jumpup_steer_bridge_hook_tests` `0.02s`, `jumpup_mptcp_tests` `0.06s`, `jumpup_ui_tests` `2.56s` [`10/10` GTest cases in `2492 ms`], `jumpup_m2_lt_tests` `3.30s`, `jumpup_engine_tests` `12.44s`, `jumpup_daemon_tests` `4.66s`).
- **Headless Brave CDP & SPA E2E (`node tests/ui/verify_dashboard_browser.mjs --harness build/tests/unit/jumpup_ui_browser_harness --run-spa-check --verbose`):** `PASSED` (`ok: true`, `console_errors: 0`, `page_errors: 0`, `1440x900` & `1024x768` dark/light layout checks, daemon + simulated/demo modes, live WS telemetry, inspector tabs, WAN drawer, settings/MPTCP, logs, diagnostics; `spa_e2e_check`: `{"ok":true,"scripts_compiled":1,"api_calls":9,"ws_opened":["ws://127.0.0.1:44597/api/v1/ws"],"ws_frames":3,"controls_tested":true}`).

### 2F.5 Category 2 Packaging, Nethelper, & Privilege-Separation Verification (`2026-12-08`)

Executed in a clean temporary `Engine=ON` build (`build-m3`, removed after checks) for Milestone 3 (`packaging-desktop-systemd-docs`):

- **`jumpup_nethelper_tests` (`ctest -R jumpup_nethelper_tests`):** **`7/7` GTest cases PASSED** (`1.80s`).
- **`jumpup_packaging_tests` (`ctest -R jumpup_packaging_tests`):** **`4/4` GTest cases PASSED** (`0.11s`, covering generated packaging artifacts, `sh -n` + TOML `[ui]` URL normalization on `jumpup-launch`, `desktop-file-validate`, `xmllint --noout`, and `systemd-analyze verify --recursive-errors=no --root=...`).
- **Staged Install (`DESTDIR=... cmake --install ... --prefix /usr`):** Installed `jumpup`, `jumpup-launch`, `libjumpup_steer.so` (`INSTALL_RPATH` `$ORIGIN/../lib`), `jumpup-nethelper`, `jumpup-nethelper.{socket,service}`, `jumpup.service`, `org.jumpup.nethelper.policy`, `jumpup.desktop`, and `jumpup.svg`; `desktop-file-validate` and `xmllint --noout` exited `0`.
- **Isolated `netns` Privilege Separation (`JUMPUP_BUILD_DIR=... bash tests/integration/test_nethelper_netns.sh`):** **PASSED** (verified 6-symbol `libjumpup_steer.so` hygiene at M5 — later expanded to 9 symbols adding `sendto`/`sendmsg`/`getaddrinfo` for DNS-leak prevention, `NEEDED libjumpup_steer.so` + `RUNPATH` on `jumpup`, unprivileged `uid=65534` `CapEff=0000000000000000` `jumpup` without `LD_PRELOAD` connecting to `CAP_NET_ADMIN` `jumpup-nethelper`, programming `proto 208` `ip rule`s + `nftables` `table inet jumpup_antileak` with `wan2` drop, `wan0`/`wan1` `UP_HEALTHY`, live unprivileged `SteerMode::Bind` packet flow across **TCP peer**, **uTP peer**, **HTTP tracker**, **UDP tracker**, and **DHT** with SHA-256 verification and `wan2` `tx_packets_delta == 0`, automatic teardown on `SIGTERM`, immediate pipe-clean exit under `| cat`, and host namespace invariance).
- **Full Post-Integration `ctest` Matrix (`Engine=ON`, Clang, `Engine=OFF`, ASan+UBSan):** Pending final Gate 1 run across all integrated Category 2 milestones.

### 2F.3 `RULES.md` §2.7 Header Hygiene, `nm -u`, & `ldd` Isolation

- **Header Scan (`grep -rnE '#include\s*[<"](libtorrent|boost)/' include/jumpup src/`):**
  - Zero `<boost/...>` includes anywhere in `include/jumpup` or `src/`.
  - `<libtorrent/...>` includes appear strictly in engine/adapter/probe targets (`include/jumpup/engine/engine.hpp`, `src/engine/engine.cpp`, `src/engine/session_plugin.hpp`, `include/jumpup/piece_sched/piece_sched_lt.hpp`, `src/piece_sched/piece_sched_lt.cpp`, `include/jumpup/verifier/verifier_lt.hpp`, `src/verifier/verifier_lt.cpp`, `src/tools/jumpup_steer_probe.cpp`, `src/tools/jumpup_steer_probe_engine.cpp`).
  - Zero `<libtorrent/...>` or `<boost/...>` includes in `common`, `config`, `diag`, `platform`, `route`, `steer`, `net_discover`, `health_mon`, `bw_meter`, `peer_sched`, `recovery_mgr`, `mptcp`, `stats`, `ui`, or `src/app/`.
- **`nm -u` / `nm -uD` Symbol Check:**
  - `build/libjumpup_engine.a`: references `libtorrent::*` as expected.
  - `build/libjumpup_mptcp.a`, `build/libjumpup_stats.a`, `build/libjumpup_ui.a`, `build/libjumpup_platform_core.a`, `build/libjumpup_config.a`, `build/libjumpup_common.a`, `build/libjumpup_steer.so`: **0** `libtorrent`, **0** `boost`, **0** `nft_*` undefined symbols.
- **`ldd` Dynamic Library Audit:**
  - `build/libjumpup_steer.so`: standard `libc`/`libstdc++`/`libgcc_s`/`ld-linux` only (`0` third-party deps).
  - `build/tests/unit/jumpup_{unit,mptcp,ui,steer_bridge_hook}_tests`: `libtomlplusplus.so.3`, `libmnl.so.0` (`0` `libtorrent`, `0` `libnftables`, `0` `boost`).
  - `build/tests/unit/jumpup_{engine,m2_lt}_tests`: `libtomlplusplus.so.3`, `libmnl.so.0`, `libtorrent-rasterbar.so.2.1`, `libssl.so.4`, `libcrypto.so.4` (`0` `libnftables`, `0` `boost`).
  - `build/jumpup`: `libjumpup_steer.so`, `libtomlplusplus.so.3`, `libsystemd.so.0`, `libmnl.so.0`, `libtorrent-rasterbar.so.2.1`, `libssl.so.4`, `libcrypto.so.4` (**`0` `libnftables.so.1`** — `nftables` is strictly isolated in `build/jumpup-nethelper`).
  - `build/jumpup-nethelper`: `libmnl.so.0`, `libnftables.so.1` (`0` `libtorrent`, `0` `libssl`, `0` `boost`).
  - `build/tests/unit/jumpup_daemon_tests`: `libnftables.so.1`, `libjumpup_steer.so`, `libtomlplusplus.so.3`, `libsystemd.so.0`, `libmnl.so.0`, `libtorrent-rasterbar.so.2.1`, `libssl.so.4`, `libcrypto.so.4`.

---

## 3. Isolated `netns` Integration, `tests/e2e/`, & `tests/e2e_full/` Verification Log

Executed on `2026-12-04` (`kernel 7.3.6-arch1-1`) against `build/`. Host namespace invariance (`ip rule show` `0/32766/32767` and `ip -6 rule show` `0/32766`) was verified clean after runs with zero host leakage.

### 3.1 Integration Scripts (`tests/integration/`)

| Script | Exact Command | Result | Wall Time | Host Netns Leakage |
|---|---|---|---|---|
| `test_route_mgr_netns.sh` | `bash tests/integration/test_route_mgr_netns.sh` | **PASS** | `4.89s` | None (`ip rule` / `ip -6 rule` / interfaces unchanged) |
| `test_phase2_netns.sh` | `bash tests/integration/test_phase2_netns.sh` | **PASS** | `10.09s` | None |
| `test_libtorrent_steering.sh` | `bash tests/integration/test_libtorrent_steering.sh` | **PASS** | `5.22s` | None |
| **Total** | | **3/3 PASS** | **`20.19s`** | **Verified clean** |

### 3.2 Phase 0–1 E2E (`tests/e2e/`)

- **Command:** `bash tests/e2e/run_e2e.sh --tier all --build-dir build`
- **Outcome:** **`164 passed, 0 failed, 164 executed`** (exit `0`, wall time **`654.39s`**)
  - Tier 1 (Features): **`70/70` passed**
  - Tier 2 (Boundaries): **`70/70` passed**
  - Tier 3 (Combinations): **`16/16` passed**
  - Tier 4 (Scenarios): **`8/8` passed**

### 3.3 Phase 2–4 Full-Stack E2E (`tests/e2e_full/`)

- **Prerequisite & Infrastructure Self-Tests:**
  - `bash tests/e2e_full/run_e2e_full.sh --check-prereqs --build-dir build`: **exit `0`** (`sch_tbf`, `sch_netem`, `sch_fq`, `IPPROTO_MPTCP (262)`, all tools/Python modules/built targets OK).
  - `bash tests/e2e_full/run_e2e_full.sh --check-prereqs --self-test --build-dir build`: **exit `0`**.
  - `bash tests/e2e_full/run_e2e_full.sh --self-test --build-dir build`: **5/5 infrastructure self-tests PASSED** (exit `0`).
- **Full Suite:**
  - **Command:** `bash tests/e2e_full/run_e2e_full.sh --tier all --build-dir build`
  - **Outcome:** **`198 passed, 0 failed, 198 executed`** (exit `0`, wall time **`1034.53s`**)
    - Tier 1 (Features): **`84/84` passed, `0` failed**
    - Tier 2 (Boundaries): **`80/80` passed, `0` failed**
    - Tier 3 (Combinations): **`24/24` passed, `0` failed**
    - Tier 4 (Scenarios): **`10/10` passed, `0` failed**
- **Consecutive Repeatability Verification (`tests/e2e_full/tier1_features.sh` & `tier3_combinations.sh`):**
  - `T1-F13-02 | T1-F13-05`: **`5/5`** consecutive runs (`10/10` total executions) **PASSED**
  - `T3-08 | T3-17`: **`3/3`** consecutive runs (`6/6` total executions) **PASSED**
  - `T1-F14-02`: **`5/5`** consecutive runs (`5/5` total executions) **PASSED**
- **Host Namespace Check:** Post-run `ip rule show` (`local` 0, `main` 32766, `default` 32767) and `ip -6 rule show` (`local` 0, `main` 32766) unchanged — zero host state leakage.
- **Note on Cross-OS & Hardware Scope:** Within `tests/e2e_full/`, `T1-F11-05` explicitly verifies that Windows and macOS live builds/runtime remain **`NOT TESTED`** on this Arch Linux host, and `T4-08` verifies `NOT TESTED` accounting for physical hardware experiments `E1`–`E10`.

---

## 4. Real-World Hardware Experiments (`docs/REAL_WORLD_TEST_PLAN.md` E1–E10)

> **Evidence Integrity Notice (`RULES.md` §1 & §3.13):** Previous `2026-12-10/11` measurements were cleared on `2026-12-19`. On `2026-12-25`, fresh controlled experiments **`E1`**, **`E1b`**, and **`E3`** were executed on Arch Linux kernel `7.3.9-arch1-1` (`build/jumpup` + `build/jumpup-nethelper --socket /tmp/jumpup-nh.sock`) using `wlan0` (`mt7921e`, `192.168.1.5/24`) and smartphone USB tether `enp0s20f0u2` (`10.51.196.158/24`) downloading the official `debian-13.8.0-amd64-netinst.iso` (`794,820,608` bytes, infohash `e75a1a6b922815d64cfa9b8904208d3a85143495`, SHA-256 `3770c7a54890f7574a68a8b402e553806a81d6bccfb379554caad3a9a857931e`). On `2026-12-26`, simultaneous 3-WAN peer distribution across `enp63s0` (`r8169`) + `wlan0` + `enp0s20f0u2` (`18.5 MiB/s`, `27` established peers, `23.9 GiB / 112 GiB` verified) was also observed live on the installed `jumpup 0.1.0-1` + `jumpup-nethelper.service` stack, while formal completed official-ISO runs for **`E2`**, **`E4`**, **`E5+E6`**, **`Metered`**, **`E7`**, **`E8`**, **`E9`**, and **`E10`** remain **`NOT TESTED`**.

### 4.1 Summary Matrix (`E1`–`E10`)

| ID | Experiment | Status | Notes / Measured Summary |
|---|---|---|---|
| **E1** | **Single Connection Baseline (Wi-Fi)** | **`PASSED`** (`2026-12-25`) | `wlan0` only (`enp0s20f0u2` disabled in JumpUp); `206.27s`, `wlan0` avg `37.853 Mbps` / peak `44.496 Mbps`, `0` peers on USB tether, CPU `9.22%`, peak RSS `45.14 MiB`, SHA-256 matched (`794,820,608` B) |
| **E1b** | **Single Connection Baseline (USB Tether)** | **`PASSED`** (`2026-12-25`) | `enp0s20f0u2` only (`wlan0` disabled in JumpUp); `201.64s`, `enp0s20f0u2` avg `40.526 Mbps` / peak `56.705 Mbps`, `wlan0` `0.001 Mbps` (`0` peers), CPU `16.96%`, peak RSS `43.89 MiB`, SHA-256 matched |
| **E2** | **Single Connection Baseline (Ethernet)** | **`NOT TESTED`** | Dedicated official-ISO single-WAN run on `enp63s0` pending |
| **E3** | **Two-Interface Operation (Wi-Fi + USB Tether)** | **`PASSED`** (`2026-12-25`) | `wlan0` + `enp0s20f0u2` enabled; **`183.23s`** (faster than both `E1` and `E1b`), aggregate avg `42.483 Mbps` / peak `59.436 Mbps` (`wlan0` `12.404` avg / `28.863` peak + `enp0s20f0u2` `30.079` avg / `46.289` peak), `52` `ss -tinmp` JumpUp socket entries, CPU `13.13%`, peak RSS `47.35 MiB`, SHA-256 matched |
| **E4** | **Three-Interface Operation (Wi-Fi + Ethernet + USB Tether)** | **`NOT TESTED`** | Live 3-WAN consumer session observed in progress (`2026-12-26`: `enp63s0` + `wlan0` + `enp0s20f0u2`, `18.5 MiB/s`, `23.9 GiB` verified); formal completed official-ISO benchmark pending |
| **E5 + E6** | **Failover & Recovery** | **`NOT TESTED`** | Run on `archlinux-2026.12.01-x86_64.iso` passed soft-disable/re-enable transitions past `83.5%` on `2026-12-25` before user-requested stop; full completion & SHA-256 verification pending |
| **Metered** | **Metered Cap Enforcement** | **`NOT TESTED`** | Pending capture |
| **E7** | **TCP vs. uTP Comparison** | **`NOT TESTED`** | Pending capture |
| **E8** | **VPS Multipath Experiment (MPTCP)** | **`NOT TESTED`** | No remote MPTCP VPS configured |
| **E9** | **Multiple Simultaneous Torrents** | **`NOT TESTED`** | Pending capture |
| **E10** | **Long-Duration Stability (`>= 4 hours`)** | **`NOT TESTED`** | Pending sustained `>= 4 hours` run |

### 4.2 Recorded Controlled Benchmark Logs (`2026-12-25`)

- **Host & Environment:** Kernel `7.3.9-arch1-1`, `NetworkManager` active (`wlan0` `192.168.1.5/24`, `enp0s20f0u2` `10.51.196.158/24`, `enp63s0` `DOWN` during `E1`/`E1b`/`E3`), `jumpup-nethelper` (`root` via `pkexec`, `/tmp/jumpup-nh.sock`), unprivileged `build/jumpup`. CPU % and RSS sampled via `/proc/<pid>/stat` and `/proc/<pid>/status`; interface bytes sampled at `1s` from `/sys/class/net/<iface>/statistics/{rx,tx}_bytes`. *(Note: `tcpdump` packet capture was not executed during these runs; `ss -tinmp`, `ip rule show`, `/sys/class/net`, and `/api/v1/interfaces` `active_peers == 0` verified non-usage on disabled WANs.)*
- **Dataset (`E1`, `E1b`, `E3`):** `debian-13.8.0-amd64-netinst.iso` (`794,820,608` bytes, infohash `e75a1a6b922815d64cfa9b8904208d3a85143495`, expected SHA-256 `3770c7a54890f7574a68a8b402e553806a81d6bccfb379554caad3a9a857931e`).
- **`E1` (`2026-12-25T17:13:44Z` – `17:17:23Z`):** `duration=206.27s`, `wlan0` Rx `975,979,567 B` (`37.853 Mbps` avg, `44.496 Mbps` peak) / Tx `29,611,139 B`, `wlan0` avg RTT `178.27 ms`; `enp0s20f0u2` (`disabled` in JumpUp) had `0` peers (`1.122 Mbps` non-JumpUp OS default-route background Rx); CPU `9.22%`, peak RSS `45.14 MiB`; `ss` `51` JumpUp entries; SHA-256 `match=true`.
- **`E1b` (`2026-12-25T17:17:23Z` – `17:20:58Z`):** `duration=201.64s`, `enp0s20f0u2` Rx `1,021,477,200 B` (`40.526 Mbps` avg, `56.705 Mbps` peak) / Tx `42,364,211 B`, `enp0s20f0u2` avg RTT `469.29 ms`; `wlan0` (`disabled` in JumpUp) Rx `17,038 B` (`0.001 Mbps`, `0` peers); CPU `16.96%`, peak RSS `43.89 MiB`; `ss` `50` JumpUp entries; SHA-256 `match=true`.
- **`E3` (`2026-12-25T17:21:05Z` – `17:24:25Z`):** `duration=183.23s`, `wlan0` Rx `284,092,390 B` (`12.404 Mbps` avg, `28.863 Mbps` peak) / Tx `5,853,030 B` (avg RTT `468.97 ms`), `enp0s20f0u2` Rx `688,937,115 B` (`30.079 Mbps` avg, `46.289 Mbps` peak) / Tx `29,995,520 B` (avg RTT `484.87 ms`), aggregate **`42.483 Mbps` avg / `59.436 Mbps` peak**; CPU `13.13%`, peak RSS `47.35 MiB`; `ss` `52` JumpUp entries; SHA-256 `match=true`.
- **Live Consumer 3-WAN Session Observation (`2026-12-26T10:49+05:30`):** Installed `jumpup 0.1.0-1` + `jumpup-nethelper.service` observed downloading a `112 GiB` torrent across `enp63s0` (`1` peer), `wlan0` (`19` peers), and `enp0s20f0u2` (`6` peers) simultaneously at `18.5 MiB/s` (`23.9 GiB` integrity-verified, `0` hash failures). *(Logged as an empirical multi-WAN observation; formal `E4` requires a completed official Linux ISO run.)*

---

## 5. Explicit `NOT TESTED` & Environment Limitations Register

| Capability / Target | Status | Reason / Constraint |
|---|---|---|
| Physical Multi-WAN Hardware Experiments (`E2`, `E4`–`E7`, `E9`, `Metered`) | **`NOT TESTED`** | `E1`, `E1b`, and `E3` passed on `2026-12-25` (`wlan0` + `enp0s20f0u2`); formal official-ISO completions for `E2`, `E4` (beyond live `2026-12-26` 3-WAN observation), `E5+E6`, `Metered`, `E7`, and `E9` remain `NOT TESTED` |
| Cellular Modem (`wwan0`) & CGNAT Handover | **`NOT TESTED`** | `/sys/class/net/wwan0` absent; no internal/USB cellular modem hardware attached (smartphone USB tether `enp0s20f0u2` tested instead) |
| Remote MPTCP VPS Tunnel (`E8`) | **`NOT TESTED`** | No VPS host/credentials configured (`/etc/jumpup`, `~/.config/jumpup` absent; no proxy/VPS env vars); kept as optional advanced feature |
| Full `>= 4 hours` Stability Soak (`E10`) | **`NOT TESTED`** | Sustained multi-hour active run pending fresh capture |
| Standalone `systemd-networkd` Host Mode | **`NOT TESTED`** | `NetworkManager+systemd-networkd` coexistence (`ju-sd0` `veth`) verified live on `2026-12-25` (`managed_by_networkd: true`, `state_detail: routable`); standalone single-manager `systemd-networkd` (with `NetworkManager` disabled) remains `NOT TESTED` |
| `mptcpd` Userspace Path Manager | **`NOT TESTED`** | `mptcpd` is `inactive` (`not-found`); kernel `path_manager=kernel` active |
| Optional Measurement Tools (`pidstat`, `tshark`, `iperf3`) | **`NOT FOUND`** | Not installed on host (CPU/RSS measured directly via `/proc/<pid>/stat` and `/proc/<pid>/status`) |
| Windows & macOS Compilation / Runtime | **`NOT TESTED`** | `x86_64-w64-mingw32-g++`, `i686-w64-mingw32-g++`, `osxcross-clang`, `o64-clang++`, MSVC/`vcpkg`, and AppleClang/Homebrew are absent on the Arch Linux host. Windows/macOS PAL, launcher, and CPack packaging code was added under Section 15 and hardened during the `2026-12-17` bugfix pass, but native compilation and runtime execution remain **`NOT TESTED`** (v1.0 GA remains scoped to Linux). |

---

## 6. Post-Audit Bugfix & Regression Verification (`2026-12-17`)

Following the full recursive repository audit recorded in [docs/BUG_REPORT.md](BUG_REPORT.md), all `50` findings (`BUG-01`–`BUG-50`) plus cross-WAN kernel `RST` protection (`CrossIfaceSourceGuard`) were implemented and verified on the Arch Linux host (`kernel 7.3.6-arch1-1`, GCC `16.2.1`, Clang `23.1.7`):

- **Asset Sync & Static Syntax (`PASS`):** `bash -n` across all `.sh` files, `node --check` on `dashboard.js` / `verify_dashboard_browser.mjs` / `spa_e2e_check.mjs`, and `python3 -B tools/sync_dashboard_assets.py --check` (`5` source files; `25` chunks, `348,177` UTF-8 bytes) passed.
- **Compiler Matrix & CTest (`PASS` on 10/10 non-`dummy0` suites, both GCC & Clang):**
  - Both GCC `16.2.1` and Clang `23.1.7` compiled all `129/129` CMake targets (`JUMPUP_ENABLE_ENGINE=ON`) with `0` warnings.
  - `ctest --output-on-failure -E jumpup_nethelper_tests` passed **`10/10`** suites on both GCC and Clang (`jumpup_unit_tests` expanded to **`189/189`** tests with regression coverage across `config`, `bw_meter`, `peer_sched`, `route`, `net_discover`, `recovery_mgr`, `steer_bridge_hook`, `mptcp`, `desktop`, `ui`, and `m2_lt`).
  - `jumpup_nethelper_tests --gtest_filter="-NethelperStartupRecoveryTest.RealBinaryStartupRecoveryAcrossModes"` passed **`11/11`** (`RealBinaryStartupRecoveryAcrossModes` failed because the host kernel `7.3.6-arch1-1` lacks the `dummy` kernel module).
- **Isolated `netns` Integration (`4/4 PASS`):** `test_route_mgr_netns.sh`, `test_phase2_netns.sh`, `test_libtorrent_steering.sh`, and `test_nethelper_netns.sh` all passed with `libjumpup_steer.so` exporting the updated `9`-symbol surface (`bind`, `close`, `connect`, `getaddrinfo`, `jumpup_steer_bridge_clear_callback`, `jumpup_steer_bridge_set_callback`, `sendmsg`, `sendto`, `setsockopt`).
- **Targeted E2E & Browser Verification (`PASS`):**
  - `tests/e2e/run_e2e.sh` (`T1-F14-04|T2-F01-02|T2-F01-03|T2-F14-01|T3-16|T4-08`): **`6/6` passed** (Makefile `PATH` isolation, spaced build dir fallback, and doc compliance). *(Note: host `iproute2-7.3.0` `ss` still omits `fwmark:` and `tcp-ulp-mptcp` inside `unshare -Urn`.)*
  - `tests/e2e_full/run_e2e_full.sh` (`T2-F09-03|T2-F11-01|T2-F14-02|T2-F22-02|T3-01|T4-01`): **`6/6` passed** (headless `pkexec` guard, `block_dns_leaks` propagation, `sendto`/`sendmsg`/`getaddrinfo` steering hooks, and `CrossIfaceSourceGuard` cross-WAN `RST` drop).
  - `node tests/ui/verify_dashboard_browser.mjs --run-spa-check`: **PASSED** (`console_errors: 0`, `page_errors: 0`, `spa_e2e_check: "passed"`).
- **Packaging (`tests/packaging/verify_packaging.sh` — `PASS` on host Arch artifacts):** `.tar.xz`, `AppDir`, and `jumpup-0.1.0-1-x86_64.pkg.tar.zst` (`makepkg`) built cleanly with `0` warnings; native `.deb`, `.rpm`, SquashFS `.AppImage`, Windows, and macOS builds remain **`NOT TESTED`** on host.

---

## 7. Follow-Up Fixes & Verification (`2026-12-25` – `2026-12-26`, Kernel `7.3.9-arch1-1`)

1. **`jumpup_nethelper_tests` Full Pass on Kernel `7.3.9-arch1-1`:**
   - With `/usr/lib/modules/7.3.9-arch1-1/kernel/drivers/net/dummy.ko.zst` present, `NethelperStartupRecoveryTest.RealBinaryStartupRecoveryAcrossModes` passed (`1/1`, `154 ms`) and the full `jumpup_nethelper_tests` suite passed **`12/12`** (`2.71s`).
2. **Public Website Verification (`tests/website/verify_website.mjs`):**
   - Initial attempt failed with a Brave CDP startup timing race (`No CDP page target found`); second run **PASSED** (`ok: true`, `images_verified: 2`, `anchors_verified: 56`, `hashes_verified: 9`, `console_errors: 0`, `page_errors: 0`, `http_failures: 0`, `external_requests: 0`, desktop `1440x900` + mobile `390x844` layout, light-theme contrast, and interactive demos).
3. **`systemd-networkd` Interface Inspection Fix (`src/net_discover/net_discover.cpp`, `include/jumpup/net_discover/net_discover.hpp`):**
   - Live testing against `systemd-networkd` (`ju-sd0` `veth`) revealed that `systemd` 262 `/run/systemd/netif/links/<ifindex>` files omit `IFNAME=`, causing `managed_by_networkd` to stay `false`. Updated `NetDiscover` to parse `ADMIN_STATE`/`OPER_STATE` (validating `IFNAME` only if present) and check `networkctl status --no-pager` to block host `/run` leakage inside foreign network namespaces.
   - Verified via `NetDiscoverTest.SystemdNetworkdInspectsAdminAndOperStateWithoutIfnameAndRespectsNetns` (`1/1` PASS), full **`11/11` `ctest`** (`100.92s`), `bash tests/integration/test_phase2_netns.sh` (`PASS`), and live `NetworkManager+systemd-networkd` host verification on `ju-sd0` (`host_manager: "NetworkManager+systemd-networkd"`, `managed_by_networkd: true`, `state_detail: "routable"`).
4. **Web UI Rate-Unit, Color-Palette, Connection-Visibility, & `DEGRADED` Resume Fixes (`2026-12-26`):**
   - **`src/ui/assets/dashboard.js` & `src/ui/dashboard_assets.hpp`:** Converted `iface.rx_bps`/`tx_bps`/`torrent_*_bps`/`background_*_bps` from bits/sec to bytes/sec (`÷ 8`) before `fmtRate()`, expanded the WAN palette to 8 distinct colors prioritizing active/eligible WANs first, kept active & session-paused connections visible in both panels without waiting for a first peer, and surfaced hidden paused links in `#wans-summary`.
   - **`src/recovery_mgr/recovery_mgr.cpp` & `tests/unit/test_recovery_mgr.cpp`:** Cleared `all_wans_down_paused_` when a WAN enters `DEGRADED` so manual resume works immediately (`RecoveryMgrTest.IdempotentDisableAllWansDownPauseAndRecovery` expanded).
   - **Targeted Post-Edit Verification:** `python3 tools/sync_dashboard_assets.py --check` (`351,479` bytes), `ctest --test-dir build -R 'jumpup_unit_tests|jumpup_ui_tests'` (`2/2` PASS: `jumpup_unit_tests` `1.27s`, `jumpup_ui_tests` `2.84s`), and `node tests/ui/verify_dashboard_browser.mjs --harness build/tests/unit/jumpup_ui_browser_harness --run-spa-check` (`ok: true`, `console_errors: 0`, `page_errors: 0`, `spa_e2e_check: "passed"`).
5. **Startup Persistence Fix for Unmounted/Unavailable `save_dir` (`2026-12-26`, `include/jumpup/engine/engine.hpp`, `src/engine/engine.cpp`, `tests/unit/test_engine.cpp`):**
   - When `jumpup.service` starts before an external/removable drive finishes mounting at boot, `TorrentEngine::restore_persisted_torrents()` previously dropped any saved torrent whose `save_dir` failed `create_directories`, making downloads vanish until manual daemon restart.
   - Updated `TorrentEngine` (`TorrentRecord::save_path_missing`, `config::validate_download_dir_path(dir, true)`, `reconcile_missing_save_dirs()`) to keep affected torrents loaded in a paused waiting state (`paused: true`), preserve existing `.fastresume` files (skipping overwrite on shutdown, periodic save, `pause_torrent()`, and `save_resume_data_alert`), block `resume_torrent()` / `set_all_wans_down_pause(false)` while unmounted, and automatically clear errors and resume (`save_dir_recovered`) in `pump_loop()` as soon as the path becomes available again.
   - **Full Post-Edit CTest Verification:** `ctest --test-dir build --output-on-failure` passed **`11/11`** (`102.49s`, including `EnginePersistenceTest.RestoresPausedAndAutoResumesWhenMissingSaveDirBecomesAvailable` at `608 ms` and `jumpup_engine_tests` `15.89s`). *(Note: `tests/e2e*` re-run after these final edits remains pending; the system `/usr/bin/jumpup` package `0.1.0-1` has not yet been rebuilt/reinstalled from `build/jumpup`.)*

---

## 8. `v1.0.0` Release Readiness Verification (`2026-12-26`)

Following the `1.0.0` version baseline update (`CMakeLists.txt`, `vcpkg.json`, `src/app/main.cpp`, `src/tools/jumpup_nethelper.cpp`, packaging manifests, `.github/workflows/release.yml`, documentation, website, and test suites), all local Linux (`x86_64`) verification gates were executed on the Arch Linux host (`kernel 7.3.9-arch1-1`):

- **Version Binary Smoke (`PASS`):**
  - `./build/jumpup --version` -> `jumpup 1.0.0` (exit `0`)
  - `./build/jumpup-nethelper --version` -> `jumpup-nethelper 1.0.0` (exit `0`)
- **CTest Full Suite (`ctest --test-dir build --output-on-failure` — `11/11 PASS`, `100%`, `103.61s` total test time):**
  - `jumpup_unit_tests`: `PASS` (`1.29s`)
  - `jumpup_steer_bridge_hook_tests`: `PASS` (`1.01s`)
  - `jumpup_nethelper_tests`: `PASS` (`2.88s`, `12` tests including unconditional `jumpup-nethelper 1.0.0` version check)
  - `jumpup_packaging_tests`: `PASS` (`1.74s`)
  - `jumpup_desktop_tests`: `PASS` (`0.26s`)
  - `jumpup_mptcp_tests`: `PASS` (`0.04s`)
  - `jumpup_ui_tests`: `PASS` (`3.14s`)
  - `jumpup_m2_lt_tests`: `PASS` (`3.27s`)
  - `jumpup_engine_tests`: `PASS` (`17.01s`)
  - `jumpup_no_preload_steer_tests`: `PASS` (`0.24s`)
  - `jumpup_daemon_tests`: `PASS` (`72.69s`)
- **Packaging Verification (`bash tests/packaging/verify_packaging.sh` — `PASS`, exit `0`):**
  - Verified `1.0.0` manifest consistency across `packaging/arch/PKGBUILD`, `packaging/debian/changelog`, `packaging/rpm/jumpup.spec`, `packaging/windows/jumpup.manifest`, `packaging/portable/build_portable.sh`, and `packaging/appimage/build_appimage.sh`.
  - Built and verified `jumpup-1.0.0-linux-x86_64.tar.xz` (`$ORIGIN/../lib` `RUNPATH`, `jumpup 1.0.0`, `jumpup-nethelper 1.0.0`), `AppDir` (`--dir-only`), and `jumpup-1.0.0-1-x86_64.pkg.tar.zst` (`makepkg`).
- **Website Verification (`node tests/website/verify_website.mjs --verbose` — `PASS`, exit `0`):**
  - `images_verified: 9`, `anchors_verified: 61`, `hashes_verified: 9` (live `v0.1.0` `SHA256SUMS` digests retained until `v1.0.0` CI artifacts are published), `console_errors: 0`, `page_errors: 0`, `http_failures: 0`, `external_requests: 0`, zero `[Unreleased]` occurrences in `website/`, and `v1.0.0` Linux `x86_64` GA readiness confirmed.
- **Dashboard Browser + SPA Check (`node tests/ui/verify_dashboard_browser.mjs --harness build/tests/unit/jumpup_ui_browser_harness --run-spa-check --verbose` — `PASS`, exit `0`):**
  - `12` screenshots captured, `console_errors: 0`, `page_errors: 0`, `spa_e2e_check: "passed"`, `ws_frames: 3`, `controls_tested: true`.
- **Explicit `NOT TESTED` Scope Preservation (`RULES.md` §1 & §3.13):**
  - **`v1.0.0` GA Target:** **Linux (`x86_64`)** only; **Windows** and **macOS** remain designated **Beta / Preview** (unsigned / ad-hoc signed).
  - **Hardware, Stack, CI Packaging, & Cross-OS Items Remaining `NOT TESTED`:** `E2`, `E4` (beyond the `2026-12-26` live 3-WAN consumer observation), `E5+E6`, `Metered_cap_usb`, `E7`, `E8` (remote MPTCP VPS), `E9`, `E10` (`>= 4 hours` soak), `wwan0` (dedicated cellular modem), standalone `systemd-networkd` (with `NetworkManager` disabled), `mptcpd`, CI-only `.deb`/`.rpm`/SquashFS `.AppImage` builds, and native Windows/macOS compilation, installer packaging, and runtime execution.
