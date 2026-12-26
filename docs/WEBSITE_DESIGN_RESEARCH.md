# Comparative Design Research: Open-Source, Networking & Desktop Utility Websites

**Date:** 2026-12-17  
**Target Project:** JumpUp — Multi-WAN BitTorrent Client (`JustPirate/Jumpup`)  
**Research Scope:** Online comparative analysis of comparable open-source, networking, and desktop utility project websites (`search_web` + live page structure checks) to inform JumpUp's single-page project and download website (`website/`).

> **Research Integrity Notice (`RULES.md` §1):** All empirical JumpUp performance figures referenced in this document come directly from recorded measurements in [`docs/TEST_RESULTS.md`](TEST_RESULTS.md). Unexecuted hardware and OS targets (`E2` wired Ethernet, `E3` Ethernet+Wi-Fi, `E4` 3-WAN, `E8` remote MPTCP VPS, `>= 4h` `E10` soak, `systemd-networkd`, `mptcpd`, and live native Windows/macOS execution) remain explicitly marked **`NOT TESTED`**.

---

## 1. Analyzed Comparable Websites

### 1.1 WireGuard (`https://www.wireguard.com/`)
- **Page Structure & Narrative Flow:** Single-page technical reference flow moving directly from concise identity ("fast, modern, secure VPN tunnel") to **Conceptual Overview** (`Simple Network Interface`, `Cryptokey Routing`, `Built-in Roaming`, `Ready for Containers`), **Installation**, **Quick Start**, **Source Code**, and **License**.
- **Visual Hierarchy & Hero Framing:** No bloat, no marketing carousel, no fake testimonials. Leads with a crisp geometric emblem and immediate explanation of the underlying kernel primitive rather than generic adjectives.
- **Download UX:** Separates OS-native package manager commands (`apt`, `dnf`, `pacman`) from cross-platform GUI wrappers and source tarballs; keeps copyable terminal snippets front and center.
- **Trust & Technical Clarity:** Earns trust through architectural honesty—explaining *how* Cryptokey Routing maps public keys to allowed IPs and kernel interfaces, rather than claiming vague "military-grade" benefits.
- **Takeaways Applied to JumpUp:** Explain `SO_MARK` + Policy-Based Routing + `nftables` anti-leak clearly in plain engineering language and include an authentic visual data-flow diagram showing peers traversing multiple physical interfaces (`enp3s0`, `wlan0`, `usb0`, `wwan0`) through the Linux kernel.

### 1.2 Mullvad VPN (`https://mullvad.net/en/download/vpn/linux`)
- **Page Structure & Narrative Flow:** Utilitarian, transparency-first structure (`Download`, OS switcher, `Installing using repository` vs. `Manually installing the package file`, verification instructions).
- **Visual Hierarchy & Hero Framing:** High-contrast dark/warm-ink surface discipline where typography and scannable package rows take priority over decorative SaaS illustrations.
- **Download UX:**
  - Explicit OS segmentation with direct distro package guidance (`.deb`, `.rpm`, repository instructions).
  - Treats **cryptographic verification (`SHA256SUMS` / signatures)** as a first-class download control right beside the binary links, never hidden in a footnote.
- **Trust & Technical Clarity:** Radical honesty about limitations, privilege boundaries, and what the software does *and does not* protect against (e.g., JumpUp explicitly states multi-WAN direct mode exposes each active WAN's public IP unless paired with the optional VPS/VPN path).
- **Takeaways Applied to JumpUp:** Put `SHA256SUMS` verification (with copyable `sha256sum -c` command and per-asset hashes/sizes) directly inside the Download Matrix, and state privilege separation (`jumpup` unprivileged + `jumpup-nethelper` via Polkit/`systemd` socket) and IP exposure limits plainly.

### 1.3 LocalSend (`https://localsend.org/` & `https://localsend.org/download`)
- **Page Structure & Narrative Flow:** Focused utility flow: clear value proposition ("Share files without the cloud. Fast, private, offline."), concise **How It Works** sequence (`Install & Open` -> `Select Files` -> `Tap to Send`), feature highlights, and structured **Downloads** selector.
- **Visual Hierarchy & Hero Framing:** Clean focal headline + unmistakable primary download CTA above the fold, avoiding enterprise pricing tables or multi-column SaaS noise.
- **Download UX:**
  - Auto-detects or foregrounds the user's platform while offering effortless one-click switching across **Windows**, **macOS**, **Linux** (`AppImage`, `DEB`, package options), and source.
  - Links cleanly to GitHub Releases without sign-up gates or dark patterns.
- **Trust & Technical Clarity:** Communicates "no cloud, no account, local-first" immediately—a key psychological cue for desktop network utilities.
- **Takeaways Applied to JumpUp:** Foreground "No VPS required. No tunnel required. Direct Linux kernel multi-WAN" right in the opening thesis, auto-highlight the visitor's OS tab in the download section (defaulting to Linux `x86_64` when unknown or on Linux), and give one-click access to the exact `v0.1.0` GitHub Release assets.

### 1.4 Syncthing (`https://syncthing.net/`)
- **Page Structure & Narrative Flow:** Developer- and power-user-focused flow giving equal stature to **Download** and **Documentation** in the hero, followed by architectural trust principles (decentralized, open protocol, local Web UI) and release channels.
- **Visual Hierarchy & Hero Framing:** Direct, unvarnished technical statement of what problem it replaces and how nodes communicate peer-to-peer.
- **Download UX:** Separates core/official builds from platform nuances and links directly to GitHub Releases and package managers (`apt`, `pacman`, `brew`).
- **Trust & Technical Clarity:** Explains its local web dashboard model (`127.0.0.1` local UI) and transparent security model without pretending to be a hosted SaaS.
- **Takeaways Applied to JumpUp:** Pair the primary **Download v0.1.0** CTA in the hero with a secondary **Architecture & Docs** action, and explicitly distinguish **v1.0 GA (`Linux x86_64`)** from **Beta / Preview (`Windows AMD64`, `macOS arm64` — `NOT TESTED` on native hardware)**.

### 1.5 qBittorrent (`https://www.qbittorrent.org/download`) & Transmission (`https://transmissionbt.com/`)
- **Page Structure & Narrative Flow:** Classic BitTorrent utility pattern: immediate "what it is" (free, open-source, zero ads/toolbars/telemetry), OS-segmented downloads, checksum/PGP verification, and platform-specific caveats.
- **Visual Hierarchy & Hero Framing:** Transmission pairs a crisp product statement with OS-specific clarity; qBittorrent separates Windows, macOS, and Linux distribution formats (`.AppImage`, distro packages, source tarballs) into unambiguous rows with SHA-256 / signature verification notes.
- **Download UX:** Explicit architecture tags (`x86_64` / `AMD64` / `arm64`), file formats, and direct links alongside source code archives and license info.
- **Trust & Technical Clarity:** Zero bloatware/adware promise and clear GPL licensing.
- **Takeaways Applied to JumpUp:** Display exact architecture & format tags (`x86_64 .pkg.tar.zst`, `amd64 .deb`, `fc45.x86_64 .rpm`, `x86_64 .AppImage`, `linux-x86_64 .tar.xz`, `windows-AMD64 .exe/.zip`, `macos-arm64 .dmg/.tar.gz`), exact byte sizes from GitHub Releases `v0.1.0`, and `GPL-2.0-only` + OpenSSL Linking Exception transparency.

### 1.6 Tailscale (`https://tailscale.com/download`) & Caddy (`https://caddyserver.com/download`)
- **Page Structure & Narrative Flow:** Clean segmented OS/package selector for power users and sysadmins (`macOS`, `Windows`, `Linux` distros) with copy-to-clipboard command blocks.
- **Visual Hierarchy & Hero Framing:** Tailscale's download hub uses segmented controls + crisp monospace command wells; Caddy groups platform selectors cleanly without requiring page reloads.
- **Download UX:**
  - Segmented OS tabs (`Linux`, `Windows`, `macOS`, `Source & Verify`) with distro sub-pills (`Arch`, `Debian/Ubuntu`, `Fedora`, `AppImage`, `Portable`) reduce cognitive load compared to dumping 15 raw links in a single flat list.
  - Copyable terminal commands with instant `"Copied"` feedback.
- **Trust & Technical Clarity:** Clear indication of service setup (`systemctl enable --now ...`) and architecture targets.
- **Takeaways Applied to JumpUp:** Use an interactive two-level selector in the Download section: OS tabs (`Linux`, `Windows (Beta)`, `macOS (Beta)`, `Source & Verify`) plus Linux format sub-tabs (`Arch Linux`, `Debian / Ubuntu`, `Fedora`, `AppImage`, `Portable .tar.xz`) with copyable install, helper-enable, and `sha256sum` verification commands.

### 1.7 RustDesk (`https://rustdesk.com/`)
- **Page Structure & Narrative Flow:** Combines clear open-source positioning, GitHub Releases download hub, self-hosted optional server explanation, and explicit user-safety/trust callouts.
- **Visual Hierarchy & Hero Framing:** High-contrast hero with unmistakable GitHub source link, platform support clarity, and clear separation between default direct usage and optional self-hosted infrastructure.
- **Takeaways Applied to JumpUp:** Clearly separate JumpUp's **Default Direct Mode (Architecture A — zero VPS, zero tunnel)** from **Optional MPTCP + VPS Mode (Architecture B — for single-seeder swarms or CGNAT)**, matching `docs/MULTI_WAN_BITTORRENT_SPEC.md` Architecture C.

---

## 2. Cross-Site Synthesis: Concrete Rules for JumpUp's Website

| Dimension | Industry Best Practice Observed | Application to JumpUp (`website/`) |
|---|---|---|
| **Opening & First Viewport** | Lead with the exact mechanism + working download action in the first viewport (LocalSend, WireGuard, Transmission). | Hero states the concrete problem/mechanism ("Aggregate Ethernet, Wi-Fi, USB tethering, and 4G/5G across BitTorrent peers — no VPS required") alongside an authentic live-topology/route-flow schematic and immediate OS-aware **Download v0.1.0** + **Verify & Docs** actions. |
| **Download Ergonomics** | Segmented OS/distro selector + copyable CLI commands + direct release links (Tailscale, Caddy, Mullvad). | Interactive OS tabs (`Linux` GA, `Windows` Beta, `macOS` Beta, `Source & Verify`) and Linux distro/package sub-tabs (`Arch`, `Debian/Ubuntu`, `Fedora`, `AppImage`, `Portable`) with exact `v0.1.0` filenames, sizes, GitHub download URLs, and copyable install/`sha256sum` commands. |
| **Verification & Honesty** | Inline `SHA256SUMS` and honest platform/security boundaries (Mullvad, qBittorrent, WireGuard). | Per-asset SHA-256 hashes from `v0.1.0/SHA256SUMS`, copyable verification command, explicit **Beta / Preview (`NOT TESTED` on native hardware, unsigned / ad-hoc signed)** warnings on Windows & macOS, and explicit AppImage/Portable FUSE + `install-helper.sh` instructions. |
| **Technical Credibility** | Plain-language architecture flow + privilege model (WireGuard, Syncthing, RustDesk). | Visual Architecture C flow (`net_discover` / `health_mon` / `bw_meter` -> `peer_sched` -> `libtorrent` + `libjumpup_steer.so` `SO_MARK` -> `jumpup-nethelper` `ip rule` / `nftables` -> physical WANs) and clear explanation of unprivileged `jumpup` vs `CAP_NET_ADMIN` `jumpup-nethelper`. |
| **Empirical Integrity** | Never inflate claims; cite exact reproducible measurements and honest gaps (`RULES.md`). | Present only recorded CI/`netns` gates and fresh hardware captures from `docs/TEST_RESULTS.md`; mark unmeasured hardware and OS paths explicitly `NOT TESTED` (`E1`–`E10` pending fresh capture, `wwan0`, `E8`, 4h `E10`, Windows/macOS live runs). |
