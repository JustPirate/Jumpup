# JumpUp Test & Verification Results

**Project:** JumpUp — Multi-WAN BitTorrent Client  
**Last Updated:** 2026-11-30T12:26:00Z  
**Target OS:** Arch Linux (`x86_64`, Kernel `7.2.11-arch1-1`)  
**Current Gate Status:** **Phase 2 Verification Gate PASSED** (Unit tests `99/99` across `49` suites + isolated Linux `netns` integration suites); Phase 3–4 Daemon (`M2`–`M4`) & Real-World Hardware Experiments (`E1`–`E10`) **`NOT TESTED`**

> **Verification Scope & Evidence Integrity (`RULES.md` §1 & §3.10):**  
> All host hardware, package, service, and network interface records below were directly measured on this host on `2026-11-30`. All Phase 0–2 networking, routing, socket-steering, firewall anti-leak, discovery, health-monitoring, and bandwidth-metering integration tests were executed inside **isolated Linux network namespaces (`unshare -Urn` + `veth` pairs)**, which verify kernel PBR, `nftables`, `rtnetlink`, and `bw_meter` logic in CI but **are not substitutes for physical multi-ISP hardware benchmarks**. Physical multi-WAN interfaces (`enp63s0`, `wwan0`, `usb0`), remote VPS/MPTCP infrastructure, inactive host services (`systemd-networkd`, `mptcpd`), and real-world experiments `E1`–`E10` remain explicitly **`NOT TESTED`**.

---

## 1. Host Hardware, Kernel, Software, & Network Capability Baseline

Observed directly on `2026-11-30T12:24:18Z` (`date -u +"%Y-%m-%dT%H:%M:%SZ"`).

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

## 3. Phase 3–4 Daemon & E2E Verification Log (Reserved)

- **Status:** **`NOT TESTED`** — Pending completion of Milestones M2–M6 (`SteerPolicyBridge`, `peer_sched`, `piece_sched`, `recovery_mgr`, `verifier`, `engine`, `stats`, `ui`, `mptcp_mod`, `jumpup` daemon, and full `tests/e2e/` + `tests/e2e_full/` verification).

---

## 4. Real-World Hardware Experiments (`docs/REAL_WORLD_TEST_PLAN.md` E1–E10)

All canonical real-world experiments from `docs/REAL_WORLD_TEST_PLAN.md` §3 currently stand at **`NOT TESTED`**:

| ID | Experiment | Current Status | Exact Reason / Hardware Readiness |
|---|---|---|---|
| **E1** | **Single Connection Baseline (Wi-Fi)** | **`NOT TESTED`** | Host has active `wlan0` (`mt7921e`, IPv4+IPv6), but Phase 3 `jumpup` daemon (`M2`–`M3`) is not yet implemented; scheduled for Phase 5 (`M6`). |
| **E2** | **Single Connection Baseline (Ethernet)** | **`NOT TESTED`** | `enp63s0` (`r8169`) has `operstate=down` (`<NO-CARRIER>`, `carrier=0`, no Ethernet link attached) + `jumpup` daemon pending. |
| **E3** | **Two-Interface Operation (Wi-Fi + Ethernet)** | **`NOT TESTED`** | Requires active `enp63s0` Ethernet link alongside `wlan0` (`enp63s0` currently `NO-CARRIER`). |
| **E4** | **Three-Interface Operation (Wi-Fi + Ethernet + USB Tether)** | **`NOT TESTED`** | Requires active `enp63s0` (`NO-CARRIER`) and `usb0` (`usb0` absent from `/sys/class/net/`). |
| **E5** | **Interface Failure (Mid-Download Disconnect)** | **`NOT TESTED`** | Requires >= 2 active physical WAN links (`enp63s0` `NO-CARRIER`, `usb0`/`wwan0` absent). |
| **E6** | **Interface Recovery (Reconnect)** | **`NOT TESTED`** | Requires >= 2 active physical WAN links (`enp63s0` `NO-CARRIER`, `usb0`/`wwan0` absent). |
| **E7** | **TCP vs. uTP Comparison** | **`NOT TESTED`** | Depends on E3 (two active physical WAN links: `enp63s0` `NO-CARRIER`). |
| **E8** | **VPS Multipath Experiment (MPTCP)** | **`NOT TESTED`** | No remote MPTCP VPS configured or reachable (`/etc/jumpup` & `~/.config/jumpup` absent; no VPS/proxy env vars) and single active WAN (`wlan0` only). |
| **E9** | **Multiple Simultaneous Torrents** | **`NOT TESTED`** | Requires 2–3 active physical WAN links (`enp63s0` `NO-CARRIER`, `usb0`/`wwan0` absent) + `jumpup` daemon. |
| **E10** | **Long-Duration Stability (>= 4 hours)** | **`NOT TESTED`** | Requires sustained multi-WAN physical links + `jumpup` daemon completion. |

### 4.1 Real-World Test Log Template (`docs/REAL_WORLD_TEST_PLAN.md` §4)

Every completed real-world experiment in Phase 5 will be appended below using this mandatory template:

```markdown
### Experiment E<N>: <Title> — <PASS | FAIL | NOT TESTED>
- **Date & Time (ISO 8601):** YYYY-MM-DDTHH:MM:SSZ
- **Hardware, Kernel, & Service State:** Host, CPU, RAM, `uname -r`, `libtorrent-rasterbar` / `iproute2` / `nftables` versions, `NetworkManager` / `systemd-networkd` state
- **Torrent Name & Verified Infohash / SHA-256:** Official distro ISO `.torrent`, infohash, upstream checksum file & verification command
- **Raw Metric Table:**
  - Per-interface `rx_bytes` / `tx_bytes` avg & peak (Mbps / MiB/s)
  - Aggregate DL / UL (Mbps / MiB/s)
  - `health_mon` RTT (ms) & packet loss (%)
  - CPU (%) & RSS (MiB) — note: `pidstat` is currently absent; use `/proc/<pid>/stat` + `/proc/<pid>/status` (`VmRSS`) or `ps` if `sysstat` is not installed
  - Wall-clock completion time & verified downloaded bytes
- **`tcpdump` / `ss` Leak-Check Summary:** `ss -tinmp`, `ip rule show`, `tcpdump -ni <disabled_iface> -c 100`
- **Honest Notes:** Failures, anomalies, swarm/ISP limits, or `NOT TESTED` hardware gaps
```

---

## 5. Explicit `NOT TESTED` & Environment Limitations Register

| Capability / Target | Status | Reason / Constraint |
|---|---|---|
| Physical Ethernet (`enp63s0`, `r8169`) | **`NOT TESTED`** | `operstate=down`, `carrier=0` (`<NO-CARRIER>`), no IP addresses |
| Cellular Modem (`wwan0`) & CGNAT Handover | **`NOT TESTED`** | `/sys/class/net/wwan0` absent; no 4G/5G modem or SIM attached |
| Smartphone USB Tethering (`usb0`) | **`NOT TESTED`** | `/sys/class/net/usb0` absent; no tethered device attached |
| Remote MPTCP VPS Tunnel (`E8`) | **`NOT TESTED`** | No VPS host/credentials configured (`/etc/jumpup`, `~/.config/jumpup` absent; no proxy/VPS env vars) |
| Live `systemd-networkd` Host Behavior | **`NOT TESTED`** | `systemd-networkd` is `inactive` (`disabled`); host uses `NetworkManager` (`active`, `enabled`) |
| `mptcpd` Userspace Path Manager | **`NOT TESTED`** | `mptcpd` is `inactive` (`not-found`); kernel `path_manager=kernel` active |
| Optional Measurement Tools (`pidstat`, `tshark`, `iperf3`) | **`NOT FOUND`** | Not installed on host (`pidstat` absence affects §2 resource profiling unless `/proc` or `ps` is used or `sysstat` is installed) |
| Windows & macOS Compilation / Runtime | **`NOT TESTED`** | `x86_64-w64-mingw32-g++`, `i686-w64-mingw32-g++`, `osxcross-clang`, `o64-clang++` not installed; `clang-cl` lacks Windows SDK/MSVC sysroot; no Windows/macOS runners on host |
