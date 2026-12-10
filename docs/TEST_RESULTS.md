# JumpUp Test & Verification Results

**Project:** JumpUp — Multi-WAN BitTorrent Client  
**Last Updated:** 2026-12-11  
**Target OS:** Arch Linux (`x86_64`, Kernel `7.3.6-arch1-1` observed on `2026-12-04` and `2026-12-10/11`; initial baseline `7.2.11-arch1-1` on `2026-11-30`) — **v1.0 consumer release scoped as Linux-only** (existing Windows/macOS PAL code in `src/platform/{windows,macos}/` remains untouched)  
**Current Gate Status:** **Phases 0–4, Section 8 Modular Web UI, Categories 2–4 Consumer Hardening, & Partial Live Multi-WAN Hardware Validation VERIFIED** (`ctest` `7/7` / `224` GTest cases across GCC/Clang/ASan+UBSan on `2026-12-04`, `11/11` CTest suites + browser SPA + `test_nethelper_netns.sh` for Categories 2–4, `tests/integration/` `3/3`, `tests/e2e/` `164/164`, `tests/e2e_full/` `198/198` + `5/5` self-tests; **Step 3 live physical Wi-Fi + USB Tether validation `2026-12-10/11` PASSED for `E1_wifi`, `E1_usb`, `E3_wifi_usb`, `E5_E6_failover_recovery`, `Metered_cap_usb`, `E7_tcp_only`/`E7_utp_only`, `E9_multi_torrent`, & `E10_short_soak` ~5 min**); Wired Ethernet (`E2`, `E3` Ethernet+Wi-Fi, `E4` 3-WAN), `E8` (remote MPTCP VPS), full `>= 4 hours` `E10`, `systemd-networkd`, `mptcpd`, and live Windows/macOS builds & runtime remain **`NOT TESTED`**.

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
- **Isolated `netns` Privilege Separation (`JUMPUP_BUILD_DIR=... bash tests/integration/test_nethelper_netns.sh`):** **PASSED** (verified 6-symbol `libjumpup_steer.so` hygiene, `NEEDED libjumpup_steer.so` + `RUNPATH` on `jumpup`, unprivileged `uid=65534` `CapEff=0000000000000000` `jumpup` without `LD_PRELOAD` connecting to `CAP_NET_ADMIN` `jumpup-nethelper`, programming `proto 208` `ip rule`s + `nftables` `table inet jumpup_antileak` with `wan2` drop, `wan0`/`wan1` `UP_HEALTHY`, live unprivileged `SteerMode::Bind` packet flow across **TCP peer**, **uTP peer**, **HTTP tracker**, **UDP tracker**, and **DHT** with SHA-256 verification and `wan2` `tx_packets_delta == 0`, automatic teardown on `SIGTERM`, immediate pipe-clean exit under `| cat`, and host namespace invariance).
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
  - `build/tests/unit/jumpup_daemon_tests` & `build/jumpup`: `libnftables.so.1`, `libtomlplusplus.so.3`, `libmnl.so.0`, `libtorrent-rasterbar.so.2.1`, `libssl.so.4`, `libcrypto.so.4`.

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

Live physical hardware tests were executed on `2026-12-10T19:01:28Z`–`2026-12-10T19:32:08Z` (`2026-12-11` local IST) using `jumpup` + `jumpup-nethelper` on Arch Linux kernel `7.3.6-arch1-1` (`NetworkManager` active) with two active physical WANs: Wi-Fi `wlan0` (`mt7921e`, `192.168.1.6/24`) and smartphone USB tether `enp0s20f0u2` (`rndis_host`, `10.172.20.252/24` + IPv6 `2409:40f3:2:4a9b:3206:87fe:61e8:7f1c/64`). Session artifacts are recorded in `/tmp/jumpup-step3-session/` (`all_results_summary.json`, `run_*/result.json`, `run_*/daemon.stdout.log`, `*_snap.txt`, `*_post.txt`, `*_leak.txt`, `nethelper.log`).

### 4.1 Summary Matrix (`E1`–`E10` + Live USB & Metered Runs)

| ID | Experiment | Status | Key Measured Result / Hardware Gap |
|---|---|---|---|
| **E1** | **Single Connection Baseline (Wi-Fi — `E1_wifi`)** | **PASS** | `debian-13.8.0-amd64-netinst.iso`: `wlan0` avg **`37.394 Mbps`** (peak `44.535 Mbps`, `809.60 MiB` RX), `182.14s`, `0` hash fails; `0` JumpUp packets on disabled `enp0s20f0u2` |
| **E1b** | **Single Connection Baseline (USB Tether — `E1_usb`)** | **PASS** | `debian-13.8.0-amd64-netinst.iso`: `enp0s20f0u2` avg **`39.065 Mbps`** (peak `73.822 Mbps`, `810.39 MiB` RX), `170.75s`, `0` hash fails; `0` JumpUp packets on disabled `wlan0` |
| **E2** | **Single Connection Baseline (Ethernet)** | **`NOT TESTED`** | `enp63s0` (`r8169`) `NO-CARRIER` (`carrier=0`, no Ethernet cable attached) |
| **E3** | **Two-Interface Operation (Wi-Fi + USB Tether — `E3_wifi_usb`)** | **PARTIAL PASS** | `wlan0` (`34.349 Mbps`, `842.42 MiB`) + `enp0s20f0u2` (`22.149 Mbps`, `543.73 MiB`) = **`56.498 Mbps`** agg avg (`90.712 Mbps` peak), `205.85s`, `0` hash fails; **E3 with Wired Ethernet (`wlan0 + enp63s0`) remains `NOT TESTED`** |
| **E4** | **Three-Interface Operation (Wi-Fi + Ethernet + USB Tether)** | **`NOT TESTED`** | Requires active `enp63s0` (`NO-CARRIER`); `wwan0` absent |
| **E5 + E6** | **Failover & Recovery (`E5_E6_failover_recovery`)** | **PASS** | `wlan0` disconnected at `t=12.11s` -> `health_mon` `DOWN` in **`1.22s`** (`t=13.33s`), USB continued without stall; `wlan0` reconnected at `t=30.62s` -> `WARMUP` & traffic resumed at `t=36.04s` (**`+5.42s`**), completed 100% verified in `165.06s` at **`69.429 Mbps`** agg avg (`110.128 Mbps` peak) |
| **Metered** | **Metered Cap Enforcement (`Metered_cap_usb`)** | **PASS** | `enp0s20f0u2` `metered_cap_mb=50`: `metered_cap_reached` at `t=20.39s` (`55.25 MB` counted), USB sockets aborted, `peer_wan_counts` on `enp0s20f0u2` stayed `0` (`t=21..198.9s`), `wlan0` finished in `198.90s` (`39.544 Mbps` agg avg) |
| **E7** | **TCP vs. uTP Comparison (`E7_tcp_only` vs `E7_utp_only`)** | **PASS** | On `debian-13.8.0-amd64-netinst.iso` (`wlan0` + `enp0s20f0u2`): TCP-only **`54.980 Mbps`** agg avg (`125.13s`, peak `63.634 Mbps`) vs. uTP-only **`30.703 Mbps`** agg avg (`250.43s`, peak `84.806 Mbps`) |
| **E8** | **VPS Multipath Experiment (MPTCP)** | **`NOT TESTED`** | No remote MPTCP VPS configured (`/etc/jumpup` & `~/.config/jumpup` absent); kept as optional advanced feature |
| **E9** | **Multiple Simultaneous Torrents (`E9_multi_torrent`)** | **PASS** | 3 concurrent ISOs completed 100% verified in `179.21s` at **`140.825 Mbps`** agg avg (**`220.990 Mbps`** peak; `wlan0` `37.316 Mbps` + `enp0s20f0u2` `103.509 Mbps`; `66` `wlan0` + `67` `enp0s20f0u2` sockets) |
| **E10** | **Long-Duration Stability (`E10_short_soak` vs `>= 4 hours`)** | **PARTIAL / `NOT TESTED`** | `300.46s` (~5 min) live dual-WAN seeding soak **PASS** (RSS stable `26.80 -> 30.20 MiB`, clean teardown); **full `>= 4 hours` active E10 remains `NOT TESTED`** |

### 4.2 Verified Official ISO Datasets & Checksums

- **Checksum manifests:** `/home/pirate/Downloads/JumpUp-Test-ISOs/archlinux-sha256sums.txt` and `/home/pirate/Downloads/JumpUp-Test-ISOs/debian-SHA256SUMS`.
- **Kept verified ISO paths on host:**
  - `/home/pirate/Downloads/JumpUp-Test-ISOs/verified/archlinux-2026.12.01-x86_64.iso` (`1,333,084,160` bytes, infohash `183b68f910ff6d73eaac7e06d65042324b09c413`, SHA-256 `f8afaefe7db7f33017f6b510526f565867b4482977c68e8b2d3b6471f274f468`)
  - `/home/pirate/Downloads/JumpUp-Test-ISOs/verified/debian-13.8.0-amd64-netinst.iso` (`794,820,608` bytes, infohash `e75a1a6b922815d64cfa9b8904208d3a85143495`, SHA-256 `3770c7a54890f7574a68a8b402e553806a81d6bccfb379554caad3a9a857931e`)
- **Additional E9 verified ISO (verified inside `run_E9_multi_torrent/dl/`):**
  - `debian-mac-13.8.0-amd64-netinst.iso` (`796,917,760` bytes, infohash `e65adb81c4598503c45376251b1d935757c3b21a`, SHA-256 `b573e209d707a82c19124a16832dd839d478160ce5fdfe0ca0fe1986ea154c03`)

---

### 4.3 Detailed Recorded Experiment Logs

#### Experiment E1: Single Connection Baseline (Wi-Fi — `E1_wifi`) — PASS
- **Date & Time (ISO 8601):** `2026-12-10T19:01:28Z` – `2026-12-10T19:04:34Z`
- **Hardware, Kernel, & Service State:** Acer `Sportage_RTH`, i5-13420H, 15 GiB RAM, Kernel `7.3.6-arch1-1`, `NetworkManager` active, `jumpup` + `jumpup-nethelper` (`polkit 128-1`, `libtorrent-rasterbar 1:2.1.3-1`, `nftables 1:1.1.7-3`, `iproute2 7.3.0-1`, `tcpdump 4.99.7-2`). Active WAN: `wlan0` (`mt7921e`, `192.168.1.6/24`). Disabled WAN: `enp0s20f0u2` (`DISABLED_BY_USER`).
- **Torrent Name & Verified Infohash / SHA-256:** `debian-13.8.0-amd64-netinst.iso` (infohash `e75a1a6b922815d64cfa9b8904208d3a85143495`, `794,820,608` bytes, SHA-256 `3770c7a54890f7574a68a8b402e553806a81d6bccfb379554caad3a9a857931e`, saved at `/home/pirate/Downloads/JumpUp-Test-ISOs/verified/debian-13.8.0-amd64-netinst.iso`).
- **Raw Metric Table:**
  - `wlan0`: avg DL **`37.394 Mbps`**, peak DL **`44.535 Mbps`**, avg UL `0.682 Mbps`, `809.60 MiB` RX / `14.79 MiB` TX.
  - `enp0s20f0u2` (`DISABLED_BY_USER`): `torrent_rx_bytes = 0`, `torrent_tx_bytes = 0`; total OS interface counters `27.09 MiB` RX / `2.12 MiB` TX (`1.226 Mbps` avg / `62.020 Mbps` peak background OS traffic).
  - `health_mon`: `wlan0` RTT `25.2–907.9 ms` (avg `386.0 ms`), `0.0%` loss.
  - CPU & RSS (`/proc` sampling): avg CPU `11.37%` (peak `17.86%`), RSS `26.12 -> 53.84 MiB` (avg `50.91`, peak `53.84 MiB`).
  - Completion & Integrity: `182.14s`, `794,820,608 / 794,820,608` bytes verified, `0` hash fails.
- **`tcpdump` / `ss` Leak-Check Summary:** `E1_wifi_snap.txt` confirms `ip rule` table `1003` (`fwmark 0x1003` / `192.168.1.6`), `nftables jumpup_antileak` dropping JumpUp-marked traffic on `enp0s20f0u2`, and **`0` JumpUp sockets** on `enp0s20f0u2`. `tcpdump -ni enp0s20f0u2 -c 100` (`E1_wifi_leak.txt`) captured `100` host/OS IPv6 port-443 background packets (`27.09 MiB` OS traffic on `enp0s20f0u2`) and **`0` JumpUp BitTorrent packets**. Post-run `E1_wifi_post.txt` confirmed clean `proto 208` and `jumpup_antileak` teardown.
- **Honest Notes:** `enp0s20f0u2` carried non-JumpUp OS IPv6 port-443 traffic (`27.09 MiB`) from existing user applications while `jumpup` stayed strictly confined to `wlan0`; this also reflects the `c3dee09` antileak scoping fix allowing host OS traffic to continue normally on disabled interfaces.

#### Experiment E1b: Single Connection Baseline (USB Tether — `E1_usb`) — PASS
- **Date & Time (ISO 8601):** `2026-12-10T19:04:35Z` – `2026-12-10T19:07:32Z`
- **Hardware, Kernel, & Service State:** Same host & kernel (`7.3.6-arch1-1`, `NetworkManager` active). Active WAN: `enp0s20f0u2` (`rndis_host`, `10.172.20.252/24` + IPv6 `2409:40f3:2:4a9b:3206:87fe:61e8:7f1c/64`). Disabled WAN: `wlan0` (`DISABLED_BY_USER`).
- **Torrent Name & Verified Infohash / SHA-256:** `debian-13.8.0-amd64-netinst.iso` (`794,820,608` bytes, SHA-256 `3770c7a54890f7574a68a8b402e553806a81d6bccfb379554caad3a9a857931e`).
- **Raw Metric Table:**
  - `enp0s20f0u2`: avg DL **`39.065 Mbps`**, peak DL **`73.822 Mbps`**, avg UL `1.366 Mbps`, `810.39 MiB` RX / `28.31 MiB` TX.
  - `wlan0` (`DISABLED_BY_USER`): `torrent_rx_bytes = 0`, `0.00 MiB` RX / `0.01 MiB` TX (`0.000 Mbps` avg DL).
  - `health_mon`: `enp0s20f0u2` RTT `34.8–1146.5 ms` (avg `496.8 ms`), `0.0%` loss.
  - CPU & RSS: avg CPU `16.04%` (peak `30.77%`), RSS `26.77 -> 47.43 MiB` (avg `45.74`, peak `48.30 MiB`).
  - Completion & Integrity: `170.75s`, `794,820,608 / 794,820,608` bytes verified, `0` hash fails.
- **`tcpdump` / `ss` Leak-Check Summary:** `E1_usb_snap.txt` showed `49` JumpUp sockets on `enp0s20f0u2` and **`0` JumpUp sockets** on `wlan0`. `tcpdump -ni wlan0` (`E1_usb_leak.txt`) captured only `5` LAN broadcast/IGMP/ARP packets (`0` JumpUp packets). Post-run `E1_usb_post.txt` confirmed clean teardown.

#### Experiment E3: Two-Interface Operation (Wi-Fi + USB Tether — `E3_wifi_usb`) — PARTIAL PASS (Wired Ethernet E3 `NOT TESTED`)
- **Date & Time (ISO 8601):** `2026-12-10T19:07:33Z` – `2026-12-10T19:11:04Z`
- **Hardware, Kernel, & Service State:** Same host & kernel (`7.3.6-arch1-1`, `NetworkManager` active). Active WANs: `wlan0` (`192.168.1.6/24`) + `enp0s20f0u2` (`10.172.20.252/24` + IPv6).
- **Torrents & Verified Infohash / SHA-256:**
  - `archlinux-2026.12.01-x86_64.iso` (`1,333,084,160` bytes, SHA-256 `f8afaefe7db7f33017f6b510526f565867b4482977c68e8b2d3b6471f274f468`)
  - `debian-13.8.0-amd64-netinst.iso` (`794,820,608` bytes, SHA-256 `3770c7a54890f7574a68a8b402e553806a81d6bccfb379554caad3a9a857931e`)
- **Raw Metric Table:**
  - `wlan0`: avg DL **`34.349 Mbps`**, peak DL `44.168 Mbps`, avg UL `0.783 Mbps`, `842.42 MiB` RX / `19.21 MiB` TX.
  - `enp0s20f0u2`: avg DL **`22.149 Mbps`**, peak DL `56.160 Mbps`, avg UL `1.084 Mbps`, `543.73 MiB` RX / `26.61 MiB` TX.
  - Aggregate DL / UL: avg DL **`56.498 Mbps`**, peak DL **`90.712 Mbps`** (exceeds both single-WAN baselines `37.394 Mbps` and `39.065 Mbps`).
  - `health_mon`: `wlan0` RTT `25.1–779.4 ms` (avg `254.1 ms`, `0.0%` loss); `enp0s20f0u2` RTT `44.8–816.1 ms` (avg `242.0 ms`, `0.0%` loss).
  - CPU & RSS: avg CPU `21.35%` (peak `33.68%`), RSS `27.05 -> 58.09 MiB` (avg `53.82`, peak `58.09 MiB`).
  - Completion & Integrity: `205.85s`, both ISOs 100% SHA-256 verified, `0` hash fails.
- **`tcpdump` / `ss` Leak-Check Summary:** `E3_wifi_usb_snap.txt` verified `ip rule` tables `1003` & `1839` (`proto 208`), `nftables jumpup_antileak` `allowed_marks = { 0x00001003 . "wlan0", 0x00001347 . "enp0s20f0u2" }`, and active JumpUp sockets across **both** interfaces (`39` `wlan0` + `11` `enp0s20f0u2` sockets in snapshot). `E3_wifi_usb_post.txt` verified zero leftover `proto 208` rules and removal of `table inet jumpup_antileak`.
- **Honest Notes:** `E3` was validated over Wi-Fi + USB Tether (`wlan0` + `enp0s20f0u2`); `E3` with Wired Ethernet (`wlan0` + `enp63s0`) remains **`NOT TESTED`** (`enp63s0` `NO-CARRIER`).

#### Experiments E5 + E6: Interface Failure & Recovery (`E5_E6_failover_recovery`) — PASS
- **Date & Time (ISO 8601):** `2026-12-10T19:11:07Z` – `2026-12-10T19:13:56Z`
- **Hardware, Kernel, & Service State:** Same host & kernel (`7.3.6-arch1-1`, `NetworkManager` active). Active WANs: `wlan0` + `enp0s20f0u2`.
- **Torrent Name & Verified Infohash / SHA-256:** `archlinux-2026.12.01-x86_64.iso` (`1,333,084,160` bytes, SHA-256 `f8afaefe7db7f33017f6b510526f565867b4482977c68e8b2d3b6471f274f468`).
- **Event Timeline (`daemon.stdout.log` & `result.json`):**
  - `t=12.11s`: `wlan0` disconnected (`nmcli device disconnect wlan0`).
  - `t=13.33s` (**`+1.22s`**): `health_mon` marked `wlan0` `DOWN` (`link_unavailable`); `recovery_mgr` (`wan_failover`) immediately aborted `wlan0` sockets while `enp0s20f0u2` continued downloading uninterrupted (`50` peers at `t=13.33s`, `22.24–54.47 Mbps`, zero stall).
  - `t=30.62s`: `wlan0` reconnected via `NetworkManager`.
  - `t=36.04s` (**`+5.42s`** from reconnect): `health_mon` & `recovery_mgr` transitioned `wlan0` to `WARMUP` and resumed traffic (`0.334 Mbps` at `t=36.04s`, `5.01 Mbps` at `t=37.04s`, `24.53 Mbps` at `t=38.05s`, `38.12 Mbps` at `t=39.06s`), then `UP_HEALTHY`.
- **Raw Metric Table:**
  - `wlan0`: avg DL `31.824 Mbps` (peak `44.281 Mbps`), avg UL `0.653 Mbps`, `619.52 MiB` RX / `12.71 MiB` TX.
  - `enp0s20f0u2`: avg DL `37.604 Mbps` (peak `69.222 Mbps`), avg UL `1.791 Mbps`, `740.25 MiB` RX / `35.28 MiB` TX.
  - Aggregate DL: avg **`69.429 Mbps`**, peak **`110.128 Mbps`**.
  - `health_mon`: `wlan0` RTT `36.0–580.0 ms` (avg `152.3 ms`, `0.0%` loss); `enp0s20f0u2` RTT `46.5–399.6 ms` (avg `175.2 ms`, `0.0%` loss).
  - CPU & RSS: avg CPU `22.83%` (peak `32.79%`), RSS `26.29 -> 50.31 MiB` (avg `47.03`, peak `50.31 MiB`).
  - Completion & Integrity: `165.06s`, 100% SHA-256 verified, `0` hash fails; clean post-run teardown (`E5_E6_failover_recovery_post.txt`).
- **Honest Notes:** Tested mid-download disconnect/reconnect on `wlan0` while `enp0s20f0u2` stayed up; physical Ethernet (`enp63s0`) cable unplug/replug remains **`NOT TESTED`**.

#### Additional Live Validation: Metered Cap Enforcement (`Metered_cap_usb`) — PASS
- **Date & Time (ISO 8601):** `2026-12-10T19:13:57Z` – `2026-12-10T19:17:20Z`
- **Configuration:** `wlan0` unmetered + `enp0s20f0u2` configured `metered=true, metered_cap_mb=50` (`52,428,800` bytes).
- **Torrent Name & Verified Infohash / SHA-256:** `debian-13.8.0-amd64-netinst.iso` (`794,820,608` bytes, SHA-256 `3770c7a54890f7574a68a8b402e553806a81d6bccfb379554caad3a9a857931e`).
- **Raw Metric Table & Cap Enforcement Timeline:**
  - `t=20.39s`: `bw_meter` emitted `metered_cap_reached` (`55,247,604` bytes = `55.25 MB` counted); `recovery_mgr` (`metered_cap_failover`) aborted active `enp0s20f0u2` sockets (`t=19:14:20.629Z`).
  - `t=21.00s..198.90s` (`177` samples): `peer_wan_counts["enp0s20f0u2"]` remained **`0`** for the entire remainder of the run while `wlan0` completed the download.
  - `wlan0`: avg DL `36.569 Mbps` (peak `44.458 Mbps`), avg UL `1.132 Mbps`, `866.37 MiB` RX / `26.81 MiB` TX.
  - `enp0s20f0u2`: avg DL `2.975 Mbps` (peak `52.940 Mbps`), avg UL `0.279 Mbps`, `70.70 MiB` RX / `6.62 MiB` TX.
  - Aggregate DL: avg `39.544 Mbps`, peak `80.788 Mbps`; CPU avg `13.73%` (peak `26.77%`), RSS `26.27 -> 48.28 MiB` (avg `46.16`, peak `48.28`).
  - Completion & Integrity: `198.90s`, 100% SHA-256 verified, `0` hash fails; clean post-run teardown (`Metered_cap_usb_post.txt`).
- **Honest Notes:** `enp0s20f0u2` interface `rx_bytes` showed `70.7 MiB` total (`81,266,396` `metered_bytes_used` at end of run) due to non-JumpUp background/in-flight traffic, while JumpUp assigned `0` peers to `enp0s20f0u2` immediately after the cap triggered at `t=20.39s`.

#### Experiment E7: TCP vs. uTP Comparison (`E7_tcp_only` vs. `E7_utp_only`) — PASS
- **Date & Time (ISO 8601):** `E7_tcp_only`: `2026-12-10T19:17:21Z`–`19:19:30Z`; `E7_utp_only`: `2026-12-10T19:19:31Z`–`19:23:52Z`.
- **Torrent & Interfaces:** `debian-13.8.0-amd64-netinst.iso` (`794,820,608` bytes, SHA-256 `3770c7a54890f7574a68a8b402e553806a81d6bccfb379554caad3a9a857931e`) over `wlan0` + `enp0s20f0u2`.
- **Comparison Table:**

| Mode | Completion | Agg Avg DL | Agg Peak DL | `wlan0` Avg / Peak (RX) | `enp0s20f0u2` Avg / Peak (RX) | `health_mon` Avg RTT (`wlan0` / `usb`) | CPU Avg / Peak | RSS End / Peak | Hash Fails |
|---|---|---|---|---|---|---|---|---|---|
| **TCP-only (`E7_tcp_only`)** | **`125.13s`** | **`54.980 Mbps`** | `63.634 Mbps` | `38.165` / `44.382 Mbps` (`569.28 MiB`) | `16.815` / `22.248 Mbps` (`250.79 MiB`) | `389.1 ms` / `695.4 ms` (`0.0%` loss) | `17.22%` / `24.85%` | `47.35` / `48.43 MiB` | `0` |
| **uTP-only (`E7_utp_only`)** | **`250.43s`** | **`30.703 Mbps`** | **`84.806 Mbps`** | `8.623` / `26.943 Mbps` (`257.47 MiB`) | `22.080` / `81.205 Mbps` (`659.12 MiB`) | `42.6 ms` / `136.3 ms` (`0.0%` loss) | `21.02%` / `38.59%` | `63.15` / `63.15 MiB` | `0` |

- **Honest Notes:** uTP (`LEDBAT`) yielded noticeably lower `health_mon` probe RTT (`42.6 ms` / `136.3 ms` vs. `389.1 ms` / `695.4 ms` under TCP congestion) and reached a higher brief peak (`84.806 Mbps` on USB), while TCP-only completed ~2x faster (`125.13s` vs. `250.43s`) on this swarm/Wi-Fi link because uTP backed off aggressively on `wlan0` (`8.623 Mbps` avg). Both runs had clean post-run teardown (`E7_*_post.txt`).

#### Experiment E9: Multiple Simultaneous Torrents (`E9_multi_torrent`) — PASS
- **Date & Time (ISO 8601):** `2026-12-10T19:23:53Z` – `2026-12-10T19:27:01Z`
- **Active WANs:** `wlan0` + `enp0s20f0u2`.
- **Torrents (3 Concurrent Official ISOs, all 100% SHA-256 verified):**
  1. `archlinux-2026.12.01-x86_64.iso` (`1,333,084,160` bytes, SHA-256 `f8afaefe7db7f33017f6b510526f565867b4482977c68e8b2d3b6471f274f468`)
  2. `debian-13.8.0-amd64-netinst.iso` (`794,820,608` bytes, SHA-256 `3770c7a54890f7574a68a8b402e553806a81d6bccfb379554caad3a9a857931e`)
  3. `debian-mac-13.8.0-amd64-netinst.iso` (`796,917,760` bytes, SHA-256 `b573e209d707a82c19124a16832dd839d478160ce5fdfe0ca0fe1986ea154c03`)
- **Raw Metric Table:**
  - `wlan0`: avg DL **`37.316 Mbps`**, peak DL `45.173 Mbps`, avg UL `0.830 Mbps`, `797.09 MiB` RX / `17.73 MiB` TX.
  - `enp0s20f0u2`: avg DL **`103.509 Mbps`**, peak DL `178.707 Mbps`, avg UL `4.024 Mbps`, `2210.14 MiB` RX / `85.94 MiB` TX.
  - Aggregate DL: avg **`140.825 Mbps`**, peak **`220.990 Mbps`**.
  - `health_mon`: `wlan0` RTT `26.6–645.5 ms` (avg `268.2 ms`, `0.0%` loss); `enp0s20f0u2` RTT `41.0–966.2 ms` (avg `514.6 ms`, max loss `51.0%` during peak saturation).
  - CPU & RSS: avg CPU `41.90%` (peak `58.51%`), RSS `30.63 -> 99.10 MiB` (avg `84.13`, peak `103.73 MiB`).
  - Completion & Integrity: `179.21s`, all 3 ISOs 100% SHA-256 verified, `0` hash fails.
- **`tcpdump` / `ss` Summary:** `E9_multi_torrent_snap.txt` captured **`66` `wlan0`** + **`67` `enp0s20f0u2`** JumpUp sockets active concurrently under `ip rule` tables `1003`/`1839` and `nftables jumpup_antileak`. Clean post-run teardown (`E9_multi_torrent_post.txt`).

#### Experiment E10: Short Live Dual-WAN Soak (`E10_short_soak`) — PARTIAL PASS (Full `>= 4h` E10 `NOT TESTED`)
- **Date & Time (ISO 8601):** `2026-12-10T19:27:04Z` – `2026-12-10T19:32:08Z` (`300.46s` / ~5 minutes)
- **Workload:** Sustained dual-WAN seeding soak on the 2 kept verified ISOs (`archlinux-2026.12.01-x86_64.iso` and `debian-13.8.0-amd64-netinst.iso`) under `/home/pirate/Downloads/JumpUp-Test-ISOs/verified/` (`completed_at_sec = 2.07s` local file hash recheck, then continuous multi-WAN seeding across `wlan0` and `enp0s20f0u2`).
- **Raw Metric Table:**
  - RSS Memory: `start 26.80 MiB -> end 30.20 MiB` (avg `30.07 MiB`, peak `30.20 MiB` — stable, zero growth leak).
  - CPU: avg `4.13%` (initial local file verification peak `136.97%`).
  - Traffic & Peers: `wlan0` `1.12 MiB` RX / `2.20 MiB` TX (`0.031 Mbps` avg DL / `0.062 Mbps` avg UL); `enp0s20f0u2` `31.63 MiB` RX / `4.43 MiB` TX (`0.883 Mbps` avg DL / `0.124 Mbps` avg UL); `E10_short_soak_snap.txt` verified `53` `wlan0` + `52` `enp0s20f0u2` JumpUp sockets; final seeding peers `archlinux`: `10` USB / `3` Wi-Fi, `debian`: `14` USB / `4` Wi-Fi; `0` hash fails.
  - `health_mon`: `wlan0` RTT `25.0–39.6 ms` (avg `29.4 ms`, `0.0%` loss); `enp0s20f0u2` RTT `31.8–71.9 ms` (avg `42.4 ms`, `0.0%` loss).
  - Post-Run Teardown (`E10_short_soak_post.txt`): zero `proto 208` `ip rule`s, `table inet jumpup_antileak` cleanly removed.
- **Honest Notes:** This `300.46s` (~5 min) run verified stability during sustained dual-WAN operation, but **full `>= 4 hours` active E10 remains `NOT TESTED`**.

---

### 4.4 Tomorrow Hardware Checklist (Remaining `NOT TESTED` Real-World Runs)

- [ ] **Connect Wired Ethernet cable to `enp63s0` (`r8169`)** and verify `carrier=1` + DHCP lease:
  - [ ] Run **`E2`** (Wired Ethernet single-WAN baseline on `enp63s0`) + `tcpdump` leak check on `wlan0`/`enp0s20f0u2`.
  - [ ] Run **`E3` (Ethernet + Wi-Fi)** (`enp63s0` + `wlan0`) to complete the canonical wired+wireless E3 pair.
  - [ ] Run **`E4`** (3-WAN simultaneous: `enp63s0` + `wlan0` + `enp0s20f0u2` USB tether).
- [ ] **Optional `>= 4 hours` `E10` soak:** Run sustained multi-WAN download/seeding for `>= 4 hours` and record RSS, CPU, socket state, and clean teardown.
- [ ] **Optional `E8` (Remote MPTCP VPS):** If a remote MPTCP-capable Linux VPS is provisioned, run `E8` and compare against direct `E3`.

---

## 5. Explicit `NOT TESTED` & Environment Limitations Register

| Capability / Target | Status | Reason / Constraint |
|---|---|---|
| Physical Ethernet (`enp63s0`, `r8169`) — `E2`, `E3` (Ethernet), `E4` | **`NOT TESTED`** | `operstate=down`, `carrier=0` (`<NO-CARRIER>`), no Ethernet cable connected |
| Cellular Modem (`wwan0`) & CGNAT Handover | **`NOT TESTED`** | `/sys/class/net/wwan0` absent; no internal/USB cellular modem hardware attached (smartphone USB tether `enp0s20f0u2` tested instead) |
| Remote MPTCP VPS Tunnel (`E8`) | **`NOT TESTED`** | No VPS host/credentials configured (`/etc/jumpup`, `~/.config/jumpup` absent; no proxy/VPS env vars); kept as optional advanced feature |
| Full `>= 4 hours` Stability Soak (`E10`) | **`NOT TESTED`** | `300.46s` (~5 min) live soak passed (`E10_short_soak`); full `>= 4 hours` active run pending |
| Live `systemd-networkd` Host Behavior | **`NOT TESTED`** | `systemd-networkd` is `inactive` (`disabled`); host uses `NetworkManager` (`active`, `enabled`) |
| `mptcpd` Userspace Path Manager | **`NOT TESTED`** | `mptcpd` is `inactive` (`not-found`); kernel `path_manager=kernel` active |
| Optional Measurement Tools (`pidstat`, `tshark`, `iperf3`) | **`NOT FOUND`** | Not installed on host (CPU/RSS measured directly via `/proc/<pid>/stat` and `/proc/<pid>/status`) |
| Windows & macOS Compilation / Runtime | **`NOT TESTED`** | `x86_64-w64-mingw32-g++`, `i686-w64-mingw32-g++`, `osxcross-clang`, `o64-clang++` not installed; `clang-cl` lacks Windows SDK/MSVC sysroot; no Windows/macOS runners on host. **v1.0 consumer release is explicitly scoped as Linux-only** (existing `src/platform/{windows,macos}/` PAL code remains untouched). |
