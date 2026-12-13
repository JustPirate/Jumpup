# JumpUp Real-World Test Plan

**Project:** JumpUp — Multi-WAN BitTorrent Client  
**Target OS:** Arch Linux  
**Date:** 2026-11-28  

> **Testing Integrity Rule (from [RULES.md](file:///media/pirate/Shared/currently%20working/jumpup/RULES.md)):**  
> Do not use mock networking services, fake torrent peers, fabricated throughput figures, or speed-test results as proof of functionality. If physical hardware or connections needed for a test are unavailable, mark that experiment **`NOT TESTED`**.

---

## 1. Test Environment & Reproducible Datasets

### 1.1 Hardware & Network Interfaces (To Be Recorded Per Run)
Every test run must record:
- Host hardware, CPU, RAM, and Arch Linux kernel version (`uname -r`).
- Exact software versions (`libtorrent`, `iproute2`, `nftables`, `NetworkManager`/`systemd-networkd`).
- Interface inventory (device name, driver, ISP, advertised DL/UL, NAT/CGNAT status):
  - `wlan0`: Wi-Fi adapter
  - `enpXsY`: Wired Ethernet adapter
  - `usb0`: Smartphone USB tethering (4G/5G)
  - `wwan0`: Dedicated 4G/5G modem (if available)
  - Optional VPS: Provider, region, CPU/RAM, bandwidth limit, RTT from each WAN

### 1.2 Legal, Reproducible Test Torrents
Use official, publicly distributable Linux ISO torrents verified against upstream SHA-256 checksums:
1. **Arch Linux:** Official `.torrent` from https://archlinux.org/download/ (verify against `sha256sums.txt`).
2. **Debian:** Official DVD/netinst `.torrent` from https://www.debian.org/CD/torrent-cd/ (verify against `SHA256SUMS`).
3. **Ubuntu:** Official Desktop/Server `.torrent` from https://releases.ubuntu.com/ (verify against `SHA256SUMS`).
4. **Fedora:** Official Workstation `.torrent` from https://fedoraproject.org/ (verify against official `CHECKSUM`).

---

## 2. Measurement & Verification Tooling

For every experiment, record:
- **Per-Interface & Aggregate Throughput:** Sampled from `/sys/class/net/<iface>/statistics/rx_bytes` and `tx_bytes` every 1 second (average and peak Mbps/MiB/s).
- **Socket & Routing Verification:** `ss -tinmp` and `ip rule show` confirming active peer sockets carry the expected `fwmark` / source IP and traverse multiple interfaces.
- **Leak Verification:** `tcpdump -ni <disabled_iface> -c 100` (must capture **0** JumpUp torrent/tracker/DHT/DNS packets on disabled interfaces).
- **Latency & Packet Loss:** `health_mon` bound probe logs (ms RTT, % loss).
- **Resource Usage:** `pidstat -p <pid> 1` (CPU % and RSS memory MiB).
- **Completion & Integrity:** Wall-clock completion time and total SHA-1/SHA-256 verified downloaded bytes.

---

## 3. Required Experiments

| ID | Experiment | Procedure | Acceptance Criteria | Current Status |
| :--- | :--- | :--- | :--- | :--- |
| **E1** | **Single Connection Baseline (Wi-Fi)** | Disable all WANs except Wi-Fi. Download official Arch/Ubuntu/Debian ISO torrent. | Completes with 100% hash verification; baseline avg/peak DL, UL, RTT, CPU, RAM recorded. | **PASS** (`E1_wifi` `37.394 Mbps` avg; plus **E1b / USB Tether Baseline** `E1_usb` `39.065 Mbps` avg recorded in `docs/TEST_RESULTS.md`) |
| **E2** | **Single Connection Baseline (Ethernet)** | Disable all WANs except Ethernet. Download the same torrent. | Completes with 100% hash verification; baseline metrics recorded. | **`NOT TESTED`** (`enp63s0` `NO-CARRIER`, no Ethernet cable attached) |
| **E3** | **Two-Interface Operation (Wi-Fi + Ethernet / USB Tether)** | Enable two WANs together. Download official ISO torrent(s). | `rx_bytes` counters and `ss` confirm torrent payload traverses **both** interfaces simultaneously; aggregate throughput exceeds the slower single baseline and approaches or exceeds the faster baseline when swarm permits. | **PARTIAL PASS** (`E3_wifi_usb` Wi-Fi `wlan0` + USB tether `enp0s20f0u2` **PASS** at **`56.498 Mbps`** agg avg / `90.712 Mbps` peak; Wi-Fi + Wired Ethernet `enp63s0` **`NOT TESTED`**) |
| **E4** | **Three-Interface Operation (Wi-Fi + Ethernet + USB Tether)** | Enable Wi-Fi, Ethernet, and USB tethering (4G/5G) simultaneously. | All 3 interfaces carry verified torrent payload; per-interface utilization and aggregate throughput recorded. | **`NOT TESTED`** (`enp63s0` `NO-CARRIER`, `wwan0` absent) |
| **E5** | **Interface Failure (Mid-Download Disconnect)** | During an active multi-WAN download, physically unplug Ethernet or disconnect Wi-Fi. | `health_mon` detects failure; `recovery_mgr` aborts dead sockets and redistributes peers to remaining WANs; download completes without stalling or leaking to disabled NICs. Record recovery time (seconds). | **PASS** (`E5_E6_failover_recovery` on `wlan0` + `enp0s20f0u2`: `wlan0` disconnect detected `DOWN` in `1.22s`, `enp0s20f0u2` kept downloading without stall; Ethernet `enp63s0` disconnect **`NOT TESTED`**) |
| **E6** | **Interface Recovery (Reconnect)** | Reconnect the interface disconnected in E5 during an ongoing download. | `net_discover` & `health_mon` detect recovery; interface enters `WARMUP` then `UP_HEALTHY`; scheduler assigns new peers to it. Record time to re-carry traffic. | **PASS** (`E5_E6_failover_recovery`: `wlan0` reconnect entered `WARMUP` & resumed traffic in `+5.42s`, completed 100% SHA-256 verified at `69.429 Mbps` agg avg) |
| **E7** | **TCP vs. uTP Comparison** | Run 2-WAN download in TCP-only mode, then uTP-only mode, on the same torrent/time window. | Compare avg/peak throughput, RTT inflation, packet loss, and scheduler behavior for TCP vs. uTP. | **PASS** (`E7_tcp_only` `54.980 Mbps` agg avg / `125.13s` vs. `E7_utp_only` `30.703 Mbps` agg avg / `250.43s` over `wlan0` + `enp0s20f0u2`) |
| **E8** | **VPS Multipath Experiment (MPTCP)** | If Architecture C tunnel is enabled, route through MPTCP VPS across 2+ WANs. | Measure throughput, added RTT, packet loss, CPU usage on host & VPS, and compare against E3 direct peer-level distribution. | **`NOT TESTED`** (No remote MPTCP VPS; kept as optional advanced feature) |
| **E9** | **Multiple Simultaneous Torrents** | Download 3 official Linux ISO torrents concurrently across 2–3 WANs. | Scheduler distributes connections across torrents without starving any torrent or overloading slow WANs. | **PASS** (`E9_multi_torrent`: 3 concurrent ISOs completed 100% SHA-256 verified in `179.21s` at `140.825 Mbps` agg avg / `220.990 Mbps` peak over `wlan0` + `enp0s20f0u2`) |
| **E10** | **Long-Duration Stability** | Run sustained multi-WAN downloads/seeding for >= 4 hours. | Zero memory leaks (stable RSS), stable CPU, no stuck routing rules, no traffic leaks on disabled interfaces. | **PARTIAL / `NOT TESTED`** (`E10_short_soak` `300.46s` ~5-min live dual-WAN soak **PASS** with stable RSS `26.80 -> 30.20 MiB` & clean teardown; full `>= 4 hours` active E10 remains **`NOT TESTED`**) |

*(Note: Live Metered Cap Enforcement `Metered_cap_usb` (`50 MB` cap on `enp0s20f0u2`) was also executed and **PASSED** — see `docs/TEST_RESULTS.md` §4 for all raw metrics, leak captures, bugfixes discovered during live testing, and the Tomorrow Hardware Checklist for `enp63s0` Ethernet & `>= 4h` soak.)*

---

## 4. Test Log Template

Every completed test must be logged in `docs/TEST_RESULTS.md` (recorded during Phase 5) using:
- Date & Time (ISO 8601)
- Hardware, Kernel, NetworkManager/`systemd-networkd` state
- Torrent Name & Verified Infohash / SHA-256
- Raw metric table (per-interface DL/UL, aggregate DL/UL, RTT, loss, CPU, RSS, completion time, verified bytes)
- `tcpdump` / `ss` leak-check output summary
- Honest notes on failures, anomalies, or `NOT TESTED` hardware gaps.

---

## 5. Windows & macOS Consumer Verification (`NOT TESTED` on Linux Host)

> **Truthfulness Notice (`RULES.md` §1.1, §3.10, §3.13):** All Windows and macOS native builds, installer packages, desktop GUI interactions, and live multi-WAN socket/firewall tests below are **`NOT TESTED`** on the Arch Linux development host and must only be marked `PASS` after real execution on native Windows 10/11 or macOS hardware (recording OS version, interface names/GUIDs, torrent infohash, and socket/counter evidence).

### 5.1 Windows 10/11 Verification Kit (`tests/windows/verify_windows.ps1`)
- **Guide:** `tests/windows/README.md`
- **Command (Developer PowerShell for VS 2022):**
  ```powershell
  powershell -ExecutionPolicy Bypass -File tests\windows\verify_windows.ps1
  ```
- **Checks & Optional Flags:**
  - Toolchain (`cmake`, `ninja`, `cl.exe`, `vcpkg` / `VCPKG_ROOT`, optional `makensis`), `windows-msvc-engine` build + `ctest`, CPack `ZIP;NSIS` + DLL bundling (`torrent-rasterbar.dll`, `jumpup.exe`, `jumpup-launch.exe`), live daemon + Web UI smoke (`Host: jumpup.localhost:<port>`, `/api/v1/fs/browse?path=__drives__`, `/api/v1/interfaces` `{GUID}` `native_id`s, `native_picker_available`, `local.token` auth & shutdown).
  - `-RunElevatedChecks` (Administrator PowerShell): verifies `WinAntiLeakController` dynamic WFP filters (`netsh wfp show filters`) and `WinRouteController` cleanup on exit.
  - `-RunMultiWanLive -DownloadTorrentPath <iso.torrent>`: verifies `IP_UNICAST_IF` `{GUID}` multi-WAN socket distribution via `Get-NetTCPConnection` and `Get-NetAdapterStatistics` across 2+ active WAN adapters.
- **Current Status:** **`NOT TESTED`** (pending execution on native Windows 10/11 hardware).

### 5.2 macOS Verification Kit (`tests/macos/verify_macos.sh`)
- **Guide:** `tests/macos/README.md`
- **Command (macOS Terminal):**
  ```bash
  bash tests/macos/verify_macos.sh
  ```
- **Checks & Optional Flags:**
  - Xcode CLT + Homebrew formulas (`libtorrent-rasterbar`, `boost`, `openssl@3`, `tomlplusplus`, `googletest`), `macos-clang-engine` build + `ctest`, `JumpUp.app` + CPack `DragNDrop;TGZ` (`otool -L` non-system `.dylib` rewrite check, `codesign --verify --deep --strict`, `.dmg` mount check), live daemon + Web UI smoke (`Host: jumpup.localhost:<port>`, `/api/v1/interfaces`, `/api/v1/fs/browse`).
  - `--run-picker` (GUI Aqua session): exercises `POST /api/v1/fs/pick-dir` (`osascript` folder dialog).
  - `--run-elevated`: exercises `sudo` + `--pf-uid $(id -u)` `pfctl -a com.apple/jumpup_antileak -sr` (`from <wan_ip>`, `user <uid>`) and flush-on-exit cleanup.
  - `--run-multiwan --torrent <iso.torrent>`: verifies `en*` `IP_BOUND_IF` socket distribution (`lsof -nP -i4TCP`) and `netstat -ibn` byte deltas across 2+ active `en*` interfaces. *(Note: `libtorrent` 2.1.3 macOS dual-stack IPv6 limitation means IPv6-only macOS WANs fall back to normalized global IPv6 literals rather than `IP_BOUND_IF`.)*
- **Current Status:** **`NOT TESTED`** (pending execution on native macOS hardware).
