<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/assets/jumpup-logo.png" />
  <img src="docs/assets/jumpup-logo-transparent.png" alt="JumpUp" width="260" />
</picture>

# JumpUp

### Aggregate bandwidth across every internet connection you have.

**A Multi-WAN BitTorrent client for Linux and Windows that distributes peer connections across Ethernet, Wi-Fi, USB tethering, and 4G/5G — simultaneously.**

*Author & Maintainer: **Vijaygovind Biju** ([@vijaygovindBiju](https://github.com/vijaygovindBiju) / [@JustPirate](https://github.com/JustPirate))*

[![Download v1.0.0](https://img.shields.io/badge/Download-v1.0.0-0b8a58)](https://justpirate.github.io/Jumpup/#download)
[![CI](https://github.com/JustPirate/Jumpup/actions/workflows/ci.yml/badge.svg)](https://github.com/JustPirate/Jumpup/actions/workflows/ci.yml)
![C++20](https://img.shields.io/badge/C%2B%2B-20-blue?logo=cplusplus&logoColor=white)
![Platform: Linux](https://img.shields.io/badge/Linux-Arch_%7C_Debian_%7C_Fedora-1793D1?logo=linux&logoColor=white)
![Platform: Windows](https://img.shields.io/badge/Windows-AMD64_Tested-0078D6?logo=windows&logoColor=white)
[![License: GPL-2.0](https://img.shields.io/badge/License-GPL--2.0-green)](LICENSE)

---

**[Website](https://justpirate.github.io/Jumpup/)** · **[Demo](#-demo)** · **[Results](#-benchmark-results)** · **[Quick Start](#-quick-start)** · **[Challenges](#-challenges-and-what-i-learned)** · **[Architecture](#-architecture)** · **[Documentation](#-documentation)**

</div>

---

## 🎯 The Problem & Solution

You have multiple internet connections — Ethernet, Wi-Fi, a phone tethered over USB, maybe a 4G modem — but your BitTorrent client only uses one at a time. The rest sit idle.

JumpUp binds each outgoing BitTorrent peer connection to a different network interface using Linux kernel primitives (`SO_MARK` + Policy-Based Routing). No VPN. No tunnel. No VPS.

```
    Peer A ──── enp3s0 (Ethernet)   ────┐
    Peer B ──── wlan0  (Wi-Fi)      ────┤
    Peer C ──── usb0   (USB Tether) ────┼──▶  JumpUp  ──▶  Your File
    Peer D ──── wwan0  (4G / 5G)    ────┤      ▲       (Multi-WAN Aggregation)
    Peer E ──── enp3s0 (Ethernet)   ────┘
```

---

## 🎬 Demo

<p align="center">
  <img src="docs/assets/jumpup-demo.gif" alt="JumpUp 23-second product tour showing multi-WAN throughput, per-WAN peer pinning, and Web UI controls" width="100%" />
</p>

<details>
<summary><b>🖼️ Web UI Screenshots (Desktop &amp; Mobile)</b></summary>
<br />
<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="website/assets/media/ui-dashboard-dark-desktop.png" />
    <img src="website/assets/media/ui-dashboard-light-desktop.png" alt="JumpUp embedded local Web UI desktop dashboard showing multi-WAN throughput, interface status, and torrent queue" width="100%" />
  </picture>
</p>
<table>
<tr>
<td width="50%" align="center">
  <img src="website/assets/media/ui-inspector-peers-dark.png" alt="JumpUp Torrent Inspector Peers tab showing per-WAN TCP and uTP socket pinning" width="100%" />
  <br />
  <sub><b>Torrent Inspector — Peers</b> · Per-WAN TCP/uTP socket pinning</sub>
</td>
<td width="50%" align="center">
  <img src="website/assets/media/ui-wan-drawer-dark.png" alt="JumpUp Connections and Metered WAN policy drawer" width="100%" />
  <br />
  <sub><b>Connections &amp; Metered WAN Drawer</b> · Data caps, weights &amp; peer limits</sub>
</td>
</tr>
</table>
<sub>UI screenshots are captures from <code>jumpup_ui_browser_harness</code> showing the <code>src/ui/</code> layout; real-hardware benchmarks are in <a href="docs/TEST_RESULTS.md">docs/TEST_RESULTS.md</a>.</sub>
</details>

---

## 📊 Benchmark Results

Controlled real-hardware runs on Arch Linux (`7.3.9-arch1-1`, `2026-12-25`) downloading `debian-13.8.0-amd64-netinst.iso` (`794.8 MB`, SHA-256 verified):

| Configuration | Duration | Avg Throughput | Peak Throughput | Notes |
|:---|---:|---:|---:|:---|
| **Wi-Fi alone** (`wlan0`, E1) | **206.27 s** | 37.85 Mbps | 44.50 Mbps | 0 peers on USB tether |
| **USB tether alone** (`enp0s20f0u2`, E1b) | **201.64 s** | 40.53 Mbps | 56.71 Mbps | 0 peers on Wi-Fi |
| **Wi-Fi + USB tether** (`wlan0` + `enp0s20f0u2`, E3) | **183.23 s** | **42.48 Mbps** | **59.44 Mbps** | **~9.1% faster** than best single link (`52` JumpUp sockets, SHA-256 matched) |

> Controlled `E1`/`E1b`/`E3` benchmarks above are scoped to Arch Linux; both Linux and Windows builds have been tested (without unverified Windows benchmark metrics). Full methodology, resource usage, and remaining `NOT TESTED` experiments (including the macOS Beta preview build) are documented in [docs/TEST_RESULTS.md](docs/TEST_RESULTS.md).

---

## ✨ Key Features

- 🔍 **Auto Interface Discovery** — Monitors `rtnetlink` for hotplug events (USB tether, Wi-Fi, Ethernet).
- 🏥 **Health Monitoring & Failover** — Probes RTT, jitter, and loss; drains `DOWN` links and ramps `WARMUP` links smoothly.
- 📊 **Kernel Bandwidth Metering** — Reads `/sys/class/net/*/statistics/` at 500 ms intervals.
- 🔀 **Weighted Peer Scheduling** — Assigns each new peer socket to the optimal WAN based on capacity, health, and load.
- 🛡️ **Anti-Leak Firewall** — `nftables` rules block JumpUp traffic on disabled or unapproved interfaces.
- 🧩 **Privilege Separation** — `jumpup` runs unprivileged; `jumpup-nethelper` handles `ip rule` / `nftables` over a `SO_PEERCRED`-verified UNIX socket (with Polkit fallback).

---

## 🚀 Quick Start

> **Download & Interactive Setup:** Visit the **[JumpUp Website](https://justpirate.github.io/Jumpup/#download)** for interactive OS downloads (Linux `x86_64`, Windows `AMD64`, and macOS `arm64` Beta preview), a client-side **SHA-256 checksum verifier**, and an interactive **Linux Launch & Privilege Customizer**, or follow the package manager / source instructions below.

### Option A: Linux Package Managers (Arch, Debian/Ubuntu, Fedora)

- **Arch Linux** (add once to `/etc/pacman.conf`, then install):
  ```ini
  [jumpup]
  SigLevel = Optional TrustAll
  Server = https://raw.githubusercontent.com/JustPirate/Jumpup/repo/arch/$arch
  ```
  ```bash
  sudo pacman -Sy jumpup
  ```
- **Debian / Ubuntu** (add repo once, then install):
  ```bash
  echo "deb [trusted=yes] https://raw.githubusercontent.com/JustPirate/Jumpup/repo/apt ./" | sudo tee /etc/apt/sources.list.d/jumpup.list
  sudo apt update && sudo apt install jumpup
  ```
- **Fedora** (add repo once, then install):
  ```bash
  sudo tee /etc/yum.repos.d/jumpup.repo <<'EOF'
  [jumpup]
  name=JumpUp
  baseurl=https://raw.githubusercontent.com/JustPirate/Jumpup/repo/rpm/$basearch
  enabled=1
  gpgcheck=0
  EOF
  sudo dnf install jumpup
  ```

### Option B: Windows (`AMD64` Tested Installer, Portable, or Scoop)

- **Install via [Scoop](https://github.com/JustPirate/scoop-bucket):**
  ```powershell
  scoop bucket add jumpup https://github.com/JustPirate/scoop-bucket
  scoop install jumpup
  ```
- **Or download `.exe` / `.zip` directly:**
  1. Download **`jumpup-1.0.0-windows-AMD64.exe`** (NSIS installer) or **`jumpup-1.0.0-windows-AMD64.zip`** (portable archive with `install-portable.ps1`) from the **[JumpUp Website](https://justpirate.github.io/Jumpup/#download)** or **[GitHub Releases](https://github.com/JustPirate/Jumpup/releases/tag/v1.0.0)**.
  2. *(Optional)* Verify the download in your browser using the **[SHA-256 Checksum Verifier](https://justpirate.github.io/Jumpup/#sha256-verifier)** (`SHA256SUMS` is included in the release).
  3. Run the `.exe` installer (or extract the `.zip` and start `jumpup-launch.exe`). Because Windows binaries are currently unsigned, click **More info → Run anyway** if Windows SmartScreen prompts on first launch. The local Web UI opens at **`http://jumpup.localhost:8080`** with a system tray icon (`Open JumpUp`, `Pause All`/`Resume All`, `Quit`). *(Run elevated as Administrator when enabling optional Windows Filtering Platform anti-leak or route updates.)*

### Option C: Build from Source (Arch Linux)

#### 1. Install Dependencies

```bash
sudo pacman -Syu --noconfirm --needed \
  git base-devel cmake ninja pkgconf gcc \
  boost boost-libs libtorrent-rasterbar tomlplusplus \
  iproute2 nftables libmnl libnftnl libnetfilter_conntrack libnl \
  openssl zlib polkit xdg-utils curl
```

### 2. Build & Install

```bash
cmake -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX=/usr \
  -DJUMPUP_ENABLE_ENGINE=ON \
  -DJUMPUP_BUILD_TESTS=OFF

cmake --build build
sudo cmake --install build
```

### 3. Enable Helper & Launch

- **Source builds (`main` / `v1.0.1+`):** Access to `/run/jumpup/nethelper.sock` is restricted to the `jumpup` system group (`SocketGroup=jumpup`, `SocketMode=0660`, verified via `SO_PEERCRED`):
  ```bash
  sudo systemd-sysusers
  sudo usermod -aG jumpup "$USER"
  newgrp jumpup

  sudo systemctl enable --now jumpup-nethelper.socket
  jumpup-launch
  ```
- **Prebuilt `v1.0.0` packages (`Option A`):** Run `jumpup-launch` directly (prompts via Polkit `pkexec`) or enable socket activation without the `jumpup` group setup:
  ```bash
  sudo systemctl enable --now jumpup-nethelper.socket
  jumpup-launch
  ```

Open **`http://jumpup.localhost:8080`** (or `http://127.0.0.1:8080`) if it does not open automatically. Prebuilt Linux (`.pkg.tar.zst`, `.deb`, `.rpm`, tarball, AppImage), Windows (`.exe`, `.zip`), and macOS (`.dmg`, `.tar.gz`) artifacts are on the **[JumpUp Website](https://justpirate.github.io/Jumpup/#download)** and [GitHub Releases](https://github.com/JustPirate/Jumpup/releases) — both Linux and Windows are tested; macOS remains a Beta / `NOT TESTED` preview build. See [docs/PACKAGING.md](docs/PACKAGING.md) and [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) for developer builds, tests, and config paths.

---

## 🧱 Challenges and What I Learned

1. **Anti-leak `nftables` dropping unrelated OS traffic** (`c3dee09`)
   - *Problem:* During live dual-WAN testing, disabling an interface in JumpUp caused `nftables` `jumpup_antileak` to drop normal OS traffic on that interface when `strict_unmarked` was off.
   - *Fix & Lesson:* Scoped denied-interface drops to JumpUp's `SO_MARK` range (`0x1000..0xffff`), isolating torrent traffic without breaking host connectivity.
2. **Link-local virtual interfaces (`veth*`/`br-*`) treated as active WANs** (`c3dee09`)
   - *Problem:* Docker bridges and `fe80::`-only links were picked up by discovery and counted as usable interfaces.
   - *Fix & Lesson:* Added `is_usable_wan_ipv4` / `is_usable_wan_ipv6` / `has_usable_wan_address` filtering across `platform`, `net_discover`, `health_mon`, and `engine` so only routable WANs enter scheduling.
3. **`systemd-networkd` v262 `IFNAME=` omission & unmounted `save_dir` persistence**
   - *Problem:* Live testing on `systemd` 262 revealed `/run/systemd/netif/links/<ifindex>` omits `IFNAME=`, leaving `managed_by_networkd` false; separately, booting before an external drive mounted caused `restore_persisted_torrents()` to drop saved torrents.
   - *Fix & Lesson:* Updated `NetDiscover` to parse `ADMIN_STATE`/`OPER_STATE` with `networkctl` namespace isolation, and added `save_path_missing` pausing + automatic recovery in `TorrentEngine::pump_loop()`.

---

## 🏗 Architecture

```mermaid
flowchart TB
    ND["🔍 net_discover<br/><small>rtnetlink / D-Bus</small>"] --> HM["🏥 health_mon"]
    ND --> RM["🛡️ route_mgr<br/><small>ip rule / nftables</small>"]
    HM --> PS["🔀 peer_sched"]
    BW["📊 bw_meter"] --> PS
    PS --> TE["⚙️ libtorrent<br/><small>SO_MARK socket hook</small>"]
    RM -->|"PBR tables"| K["🐧 Linux Kernel"]
    TE -->|"SO_MARK / SO_BINDTODEVICE"| K
    K --> E["enp3s0"] & W["wlan0"] & U["usb0"] & M["wwan0"]
```

---

## 📖 Documentation

| Document | Description |
|:---------|:------------|
| 🛠️ [Developer & Module Guide](docs/DEVELOPMENT.md) | 18-module map, privilege separation, build variants, and test suites |
| 📐 [Architecture Specification](docs/MULTI_WAN_BITTORRENT_SPEC.md) | Full technical design — modules, data flow, scheduling algorithms |
| 📤 [Packaging & Release Guide](docs/PACKAGING.md) | Arch/Debian/Fedora packages, portable tarball & AppImage setup |
| ✅ [Test Results](docs/TEST_RESULTS.md) | Recorded unit, `netns` E2E, and hardware benchmark outcomes |
| 🐛 [Bug Audit Report](docs/BUG_REPORT.md) | 50-bug recursive audit (`BUG-01`–`BUG-50`) and post-fix verification |
| 📏 [Project Rules](RULES.md) | Engineering integrity rules (no fabricated results or unverified claims) |

---

## 🤝 Contributing & 📄 License

Contributions are welcome — please read [`RULES.md`](RULES.md) and [`docs/DEVELOPMENT.md`](docs/DEVELOPMENT.md) before opening a PR.

Licensed under **GNU GPL v2.0 (`GPL-2.0-only`)** with an **OpenSSL Linking Exception** for non-`libnftables` targets — see [LICENSE](LICENSE), [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md), and [docs/DEPENDENCIES.md](docs/DEPENDENCIES.md#5-license-vetting-notes-rulesmd-27).

<div align="center">

**Linux & Windows** · **Powered by libtorrent** · **No VPS required**

</div>
