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
| **E1** | **Single Connection Baseline (Wi-Fi)** | Disable all WANs except Wi-Fi. Download official Arch/Ubuntu ISO torrent. | Completes with 100% hash verification; baseline avg/peak DL, UL, RTT, CPU, RAM recorded. | `NOT TESTED` (Daemon & netns E2E complete; physical hardware run pending) |
| **E2** | **Single Connection Baseline (Ethernet)** | Disable all WANs except Ethernet. Download the same torrent. | Completes with 100% hash verification; baseline metrics recorded. | `NOT TESTED` |
| **E3** | **Two-Interface Operation (Wi-Fi + Ethernet)** | Enable Wi-Fi and Ethernet together. Download the same torrent. | `rx_bytes` counters and `ss` confirm torrent payload traverses **both** interfaces simultaneously; aggregate throughput exceeds the slower single baseline and approaches or exceeds the faster baseline when swarm permits. | `NOT TESTED` |
| **E4** | **Three-Interface Operation (Wi-Fi + Ethernet + USB Tether)** | Enable Wi-Fi, Ethernet, and USB tethering (4G/5G) simultaneously. | All 3 interfaces carry verified torrent payload; per-interface utilization and aggregate throughput recorded. | `NOT TESTED` |
| **E5** | **Interface Failure (Mid-Download Disconnect)** | During an active multi-WAN download, physically unplug Ethernet or disable Wi-Fi. | `health_mon` detects failure; `recovery_mgr` aborts dead sockets and redistributes peers to remaining WANs; download completes without stalling or leaking to disabled NICs. Record recovery time (seconds). | `NOT TESTED` |
| **E6** | **Interface Recovery (Reconnect)** | Reconnect the interface disconnected in E5 during an ongoing download. | `net_discover` & `health_mon` detect recovery; interface enters `WARMUP` then `UP_HEALTHY`; scheduler assigns new peers to it. Record time to re-carry traffic. | `NOT TESTED` |
| **E7** | **TCP vs. uTP Comparison** | Run E3 in TCP-only mode, then uTP-only mode, on the same torrent/time window. | Compare avg/peak throughput, RTT inflation, packet loss, and scheduler behavior for TCP vs. uTP. | `NOT TESTED` |
| **E8** | **VPS Multipath Experiment (MPTCP)** | If Architecture C tunnel is enabled, route through MPTCP VPS across 2+ WANs. | Measure throughput, added RTT, packet loss, CPU usage on host & VPS, and compare against E3 direct peer-level distribution. | `NOT TESTED` (Requires VPS) |
| **E9** | **Multiple Simultaneous Torrents** | Download 3 official Linux ISO torrents concurrently across 2–3 WANs. | Scheduler distributes connections across torrents without starving any torrent or overloading slow WANs. | `NOT TESTED` |
| **E10** | **Long-Duration Stability** | Run sustained multi-WAN downloads/seeding for >= 4 hours. | Zero memory leaks (stable RSS), stable CPU, no stuck routing rules, no traffic leaks on disabled interfaces. | `NOT TESTED` |

---

## 4. Test Log Template

Every completed test must be logged in `docs/TEST_RESULTS.md` (to be created during Phase 5) using:
- Date & Time (ISO 8601)
- Hardware, Kernel, NetworkManager/`systemd-networkd` state
- Torrent Name & Verified Infohash / SHA-256
- Raw metric table (per-interface DL/UL, aggregate DL/UL, RTT, loss, CPU, RSS, completion time, verified bytes)
- `tcpdump` / `ss` leak-check output summary
- Honest notes on failures, anomalies, or `NOT TESTED` hardware gaps.
