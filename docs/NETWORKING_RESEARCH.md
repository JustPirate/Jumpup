# JumpUp Networking & Protocol Research

**Project:** JumpUp — Multi-WAN BitTorrent Client (Arch Linux)  
**Date Accessed / Compiled:** 2026-11-28  
**Purpose:** Document verified protocol specifications, Linux kernel multi-WAN mechanisms, `libtorrent` capabilities and limitations, and published real-world network performance studies prior to implementation.

> **Research Integrity Notice:** All published measurements cited in this document are attributed to their original sources. No synthetic or local benchmark results are included here; JumpUp's own empirical measurements will be recorded separately during execution of [REAL_WORLD_TEST_PLAN.md](file:///media/pirate/Shared/currently%20working/jumpup/docs/REAL_WORLD_TEST_PLAN.md).

---

## 1. BitTorrent Protocol Research

### 1.1 BEP 3: The BitTorrent Protocol Specification
- **Source URL:** https://www.bittorrent.org/beps/bep_0003.html
- **Source Title:** BEP 3: The BitTorrent Protocol Specification
- **Relevant Sections:** Peer Wire Protocol, Piece Selection, Choking Algorithms, Trackers
- **Date Accessed:** 2026-11-28
- **Technical Conclusion:**
  - **Symmetric Peer Connections:** Each peer connection maintains two independent state flags per side: `choked` / `not choked` and `interested` / `not interested`. Data transfer occurs **only** when one side is `interested` and the other side is `not choking`.
  - **Piece Selection:**
    - *Random First Piece:* A new downloader with zero pieces requests a random piece first to quickly obtain tradable data for tit-for-tat reciprocity.
    - *Rarest First / Strict Subset Avoidance:* Clients prioritize rare pieces to keep piece distribution diverse and avoid matching a strict subset of another peer's bitfield.
    - *Endgame Mode:* When only a few sub-pieces (blocks) remain, the client broadcasts requests for all remaining blocks to all connected peers and sends `cancel` messages as soon as each block arrives.
  - **Choking / Unchoking:**
    - Standard clients unchoke the top **4** interested peers providing the best download rates (or upload rates when seeding), plus 1 *optimistic unchoke* to discover faster peers.
    - Choking state is re-evaluated once every **10 seconds** to prevent rapid oscillation (fibrillation).
  - **Multi-WAN Implication:** Because BitTorrent naturally splits a torrent into thousands of independent blocks fetched concurrently from many peers, **peer-level multi-WAN distribution** aligns directly with BEP 3 without altering the wire protocol. However, if a client opens connections from multiple public WAN IP addresses simultaneously, remote peers and trackers see distinct `(IP, port)` endpoints—which can affect tit-for-tat reciprocation if upload and download occur on different IPs, and can trigger per-IP connection limits or tracker rate limits.

### 1.2 BEP 29: uTorrent Transport Protocol (uTP)
- **Source URL:** https://www.bittorrent.org/beps/bep_0029.html
- **Source Title:** BEP 29: uTorrent transport protocol
- **Relevant Sections:** Overview, Congestion Control (LEDBAT), Packet Format
- **Date Accessed:** 2026-11-28
- **Technical Conclusion:**
  - **UDP-Based Transport:** uTP provides reliable, ordered, packet-based delivery at the application layer over **UDP datagrams**.
  - **LEDBAT Congestion Control:** Unlike loss-based TCP (e.g., CUBIC), uTP uses *Low Extra Delay Background Transport* (LEDBAT). It measures one-way queuing delay variations via packet timestamps and throttles its transmission rate proactively when queuing delay rises above a target threshold, yielding to interactive TCP traffic (scavenger priority).
  - **Multi-WAN Implication:**
    1. **Incompatible with MPTCP:** Because uTP runs over UDP, it **cannot** use Linux kernel MPTCP (which is strictly TCP).
    2. **Sensitive to Asymmetric/High-Jitter Links:** On 4G/5G links with variable base-station scheduling jitter (15–50+ ms), LEDBAT can misinterpret radio-layer jitter as bufferbloat queuing delay and prematurely throttle throughput compared to TCP.
    3. **Multiplexed UDP Socket:** In engines like `libtorrent`, uTP, DHT, and UDP tracker traffic typically share the same bound UDP listening sockets (`listen_interfaces`), making per-peer interface steering harder for uTP than for outbound TCP `connect()` sockets.

### 1.3 DHT, Trackers, and Peer Discovery
- **Source URLs:**
  - https://www.bittorrent.org/beps/bep_0003.html (HTTP Trackers)
  - https://www.bittorrent.org/beps/bep_0015.html (UDP Tracker Protocol)
  - https://www.bittorrent.org/beps/bep_0005.html (DHT Protocol)
- **Date Accessed:** 2026-11-28
- **Technical Conclusion:**
  - HTTP/HTTPS trackers use TCP; UDP trackers and Mainline DHT use UDP.
  - **Multi-WAN Leak & Consistency Risk:** If DHT or tracker announces traverse an unintended interface (e.g., a metered 5G link or a non-VPN interface), they leak the client's public IP or consume metered data. Furthermore, trackers record the source IP of the announce request (unless `&ip=` is explicitly accepted, which many public trackers ignore); announcing across multiple WAN IPs requires either per-interface announces or careful NAT/incoming-port awareness.

---

## 2. Linux Multi-WAN Networking Research

### 2.1 Policy-Based Routing (PBR), `fwmark`, and `SO_BINDTODEVICE`
- **Source URLs:**
  - https://man7.org/linux/man-pages/man8/ip-rule.8.html (`ip-rule(8)`)
  - https://man7.org/linux/man-pages/man7/socket.7.html (`socket(7)` — `SO_BINDTODEVICE`, `SO_MARK`)
  - https://wiki.archlinux.org/title/Systemd-networkd (ArchWiki: `systemd-networkd`)
  - https://wiki.archlinux.org/title/NetworkManager (ArchWiki: `NetworkManager`)
- **Date Accessed:** 2026-11-28
- **Technical Conclusion:**
  - **Multiple Routing Tables + `ip rule`:** Linux evaluates the Routing Policy Database (RPDB) via `ip rule` before selecting a route. Each WAN interface (e.g., `wlan0`, `enp3s0`, `usb0`, `wwan0`) can be assigned a dedicated routing table (e.g., tables `200`, `201`, `202`, `203`) containing its own local subnet route and default gateway.
  - **Source-Address Routing:** `ip rule add from <interface-ip>/32 table <id>` ensures packets with a specific source IP exit via the matching WAN gateway.
  - **`SO_BINDTODEVICE` vs. `SO_MARK`:**
    - `SO_BINDTODEVICE` (`setsockopt(SOL_SOCKET, SO_BINDTODEVICE, ...)`) locks a socket to a specific interface name. *Critical Pitfall:* On Linux, if the main routing table does not contain a valid route to the destination via that device, `SO_BINDTODEVICE` alone can fail with `ENETUNREACH` unless per-interface routing tables and `oif` / `fwmark` rules exist. Note also that prior to Linux 5.7, `SO_BINDTODEVICE` required `CAP_NET_RAW`; on modern Arch Linux kernels (5.7+, currently 7.2.x), unprivileged users can set `SO_BINDTODEVICE` on unbound sockets, though `SO_MARK` still requires `CAP_NET_ADMIN`.
    - `SO_MARK` + `ip rule add fwmark <mark> lookup <table>` integrates cleanly with `nftables` and `conntrack` without hardcoding device names into every route lookup, and enables clean firewall-level leak prevention (dropping marked or unmarked BitTorrent traffic on disallowed interfaces).
  - **Reverse Path Filtering (`rp_filter`):** In multi-homed Linux hosts, strict `net.ipv4.conf.*.rp_filter=1` can drop valid packets when asymmetric paths or PBR tables are active. Loose mode (`rp_filter=2`) is generally required when using multi-WAN policy routing, paired with explicit `nftables` egress/ingress filtering to prevent spoofing or leaks.
  - **Connection Tracking (`conntrack`):** `nf_conntrack` tracks 5-tuple state and can preserve firewall marks across connection lifetimes (`ct mark` in `nftables`), ensuring reply packets and ICMP errors map cleanly back to the originating WAN table.
  - **Network Namespaces (`ip netns`):** Provide complete network stack isolation (separate interfaces, routing tables, `/etc/resolv.conf`, and sockets), useful for strict per-WAN health probing or running isolated test harnesses, though moving physical NICs into namespaces disrupts desktop NetworkManager/`systemd-networkd` management.
  - **Arch Linux Integration:** `systemd-networkd` supports `[Route] Table=...` and `[RoutingPolicyRule]` declaratively; `NetworkManager` supports `ipv4.routes` with `table=` and `ipv4.routing-rules` via `nmcli`. JumpUp must detect which manager owns the host (via D-Bus / `systemctl is-active`) and monitor interface/address/route state directly via kernel `NETLINK_ROUTE` (`rtnetlink`) rather than assuming a single daemon.

### 2.2 Multipath TCP (MPTCP) in the Linux Kernel
- **Source URLs:**
  - https://www.kernel.org/doc/html/latest/networking/mptcp.html (Linux Kernel MPTCP Documentation)
  - https://www.mptcp.dev/ (Multipath TCP for Linux)
- **Relevant Sections:** MPTCP sysctls, Path Managers (`kernel` vs `userspace`), Netlink API (`mptcp_pm`)
- **Date Accessed:** 2026-11-28
- **Technical Conclusion:**
  - **Kernel Support:** Upstream Linux kernels (5.6+, and fully featured on Arch Linux's 7.2.x kernel) natively support `IPPROTO_MPTCP` sockets (`socket(AF_INET, SOCK_STREAM, IPPROTO_MPTCP)`).
  - **Path Managers:**
    - `net.mptcp.path_manager = kernel`: In-kernel path manager controlled via `ip mptcp endpoint` and `ip mptcp limits`. Automatically creates subflows across configured local endpoints.
    - `net.mptcp.path_manager = userspace`: Delegates subflow creation/teardown and `ADD_ADDR`/`REMOVE_ADDR` signaling to a userspace daemon (e.g., `mptcpd`) over Generic Netlink (`mptcp_pm`).
  - **Hard Protocol Constraints for BitTorrent:**
    1. **Remote Endpoint Requirement:** MPTCP **requires** the remote peer to also support MPTCP (negotiating `MP_CAPABLE` in the TCP SYN/SYN-ACK). Ordinary BitTorrent peers (running standard `libtorrent`, qBittorrent, Transmission, Deluge, etc. over `IPPROTO_TCP`) do **not** support MPTCP and will silently fall back to single-path ordinary TCP.
    2. **No UDP/uTP Support:** MPTCP operates exclusively on TCP streams; uTP, DHT, and UDP trackers cannot use MPTCP.
    3. **VPS Tunnel Requirement for True Single-Stream Bonding:** To bond multiple WANs for arbitrary BitTorrent peers via MPTCP, traffic must be terminated at an MPTCP-capable remote proxy/VPS (e.g., OpenMPTCProuter architecture using MPTCP + Shadowsocks/XRay/Glorytun).

---

## 3. Existing BitTorrent Engine Research: `libtorrent`

- **Source URLs:**
  - https://libtorrent.org/
  - https://www.libtorrent.org/manual-ref.html
  - https://github.com/arvidn/libtorrent
- **Relevant Sections:** `settings_pack::outgoing_interfaces`, `settings_pack::listen_interfaces`, Multi-homed Hosts, Rate Limiting & Congestion Control
- **Date Accessed:** 2026-11-28
- **Technical Conclusion:**
  - **`listen_interfaces`:** Comma-separated list of `IP:port` or `device:port` pairs (e.g., `eth0:6881,wlan0:6881`). Opens TCP listen sockets and UDP sockets (shared by incoming/outgoing uTP, DHT, and UDP trackers).
  - **`outgoing_interfaces`:** Comma-separated list of interface names or local IP addresses (e.g., `enp3s0,wlan0,usb0`). On Linux, `libtorrent` binds outgoing peer sockets using `SO_BINDTODEVICE` (when an interface name is given) or `bind()` (when an IP is given).
  - **Critical Multi-WAN Limitation of `libtorrent`:**
    1. **Round-Robin Only:** When multiple interfaces are listed in `outgoing_interfaces`, `libtorrent` cycles through them in **round-robin** order at socket creation time. It does **not** natively support dynamic, bandwidth-weighted, latency-aware, or packet-loss-aware per-peer interface selection within a single `lt::session`.
    2. **uTP Socket Binding:** Outgoing uTP connections share the UDP sockets created by `listen_interfaces`, meaning `outgoing_interfaces` does not independently steer uTP connections in the same way it steers outbound TCP `connect()` calls.
    3. **Tracker & DHT Routing:** Trackers and DHT can leak over the default route if `listen_interfaces` / `outgoing_interfaces` and OS policy routing are not paired with `nftables` leak-prevention rules.
    4. **Single Session vs. Multiple Sessions:** Running multiple `lt::session` instances duplicates disk caches, peer lists, and piece pickers (and prevents two sessions from cooperatively downloading the same torrent file without external piece-range partitioning). Therefore, a **single `lt::session`** is strongly preferred for memory and piece-picker efficiency, **provided** we solve dynamic per-peer interface assignment—either by:
       - Extending `libtorrent` (via a custom `socket_type` / `outgoing_interfaces` weighted hook) or
       - Using a custom Linux `SO_MARK`/Netlink/eBPF or `LD_PRELOAD` socket-steering shim, or
       - Updating `outgoing_interfaces` with a **weighted interface list** (e.g., repeating high-bandwidth interfaces proportionally—*note: coarse-grained and requires validation*)—or building a custom Rust/C++ peer-wire engine if `libtorrent` cannot be cleanly hooked.
       *(This trade-off is explicitly flagged as an unverified implementation detail to benchmark in Phase 1.)*

---

## 4. Multipath Tunneling & Real-World Network Performance Research

### 4.1 Multipath Tunnel Architectures (OpenMPTCProuter / VPS Bonding)
- **Source URLs:**
  - https://github.com/ysurac/openmptcprouter
  - https://www.openmptcprouter.com/
- **Date Accessed:** 2026-11-28
- **Technical Conclusion:**
  - **How It Works:** A local router/host splits traffic across multiple WANs using MPTCP subflows to a cloud VPS, which reassembles the stream and forwards it to the internet.
  - **Overhead & Bottlenecks:**
    - *Encapsulation & MTU:* Multipath + proxy/encryption headers (Shadowsocks-rust, XRay, Glorytun, or WireGuard) reduce effective MTU; improper MSS clamping causes fragmentation and severe UDP degradation.
    - *Latency & Reordering:* Aggregating heterogeneous links (e.g., 10 ms Fiber + 50 ms 4G) forces packet reordering at the VPS, raising effective latency toward the slowest active path and increasing jitter.
    - *CPU & VPS Cost:* Encryption and packet reordering consume significant single-core CPU on both the local host and VPS, and require a VPS with enough bandwidth/transfer quota to carry 100% of torrent traffic.
    - *UDP/uTP Penalty:* Standard MPTCP only bonds TCP; UDP (uTP/DHT) must be tunneled over UDP-capable proxies (e.g., Glorytun UDP) or bypassed to a single WAN, often suffering throughput bottlenecks if double-encapsulated.

### 4.2 Published Real-World Network Characteristics (Wi-Fi, Ethernet, 4G, 5G)
- **Source URLs:**
  - Opensignal — *Broadband Consistent Quality & Mobile Network Experience Frameworks (2024–2025)*: https://www.opensignal.com/
  - FCC — *Measuring Broadband America (MBA)*: https://www.fcc.gov/general/measuring-broadband-america
  - FOI / Academic 5G vs 4G Empirical Comparison (latency & packet loss under varying RSRP): https://www.foi.hr/ (referenced via IEEE/academic literature)
  - TCP BBR vs CUBIC on Cellular/LTE Field Studies (WPI / ACM): https://web.cs.wpi.edu/
- **Date Accessed:** 2026-11-28
- **Published Reference Benchmarks (Not JumpUp Measurements):**
  - **Ethernet:** Local LAN RTT `< 1–5 ms`; regional internet RTT `10–30 ms`; jitter `< 1 ms`; packet loss effectively `0%` under healthy hardware.
  - **Wi-Fi (5/6/7):** Router-to-client RTT `2–15 ms` (spikes under CSMA/CA contention/weak RSSI); jitter `2–10+ ms`; packet loss `0.1–2%` in clean RF, spiking to `5–20%+` in congested channels.
  - **5G (NR):** Commercial RTT `8–30 ms` (NSA closer to `20–40 ms` due to 4G core); jitter `5–20 ms`; packet loss `< 0.5–1%` in good signal (empirical studies show up to 75% packet-loss reduction vs. 4G LTE).
  - **4G (LTE/LTE-A):** RTT `30–80+ ms`; jitter `15–50+ ms`; packet loss `1–5%+` with spikes during cell handovers and fading.
  - **Opensignal Broadband Consistent Quality (BCQ) Thresholds:** Download `> 5 Mbps`, Upload `> 1.5 Mbps`, Latency `< 50 ms`, Jitter `< 12 ms`, Packet discard `< 1%`.
  - **TCP Congestion Control (CUBIC vs. BBR):**
    - *CUBIC* (loss-based) cuts `cwnd` by 30% on any packet loss, causing severe throughput collapse on lossy 4G/Wi-Fi links and bufferbloat on deep cellular buffers.
    - *BBR* (model-based, `BtlBw` + `RTprop`) ignores random non-congestion loss and prevents bufferbloat, maintaining higher throughput on cellular links—though it can crowd out CUBIC flows on shared bottlenecks.
  - **NAT, CGNAT, and Asymmetric Links:**
    - Cellular (4G/5G) ISPs almost universally deploy **Carrier-Grade NAT (CGNAT, RFC 6598)**, blocking unsolicited incoming peer connections (making the client "passive"/non-connectable on that WAN unless using a VPS tunnel or hole-punching).
    - Asymmetric upload/download (e.g., 100 Mbps down / 10 Mbps up) limits tit-for-tat upload reciprocation in BitTorrent swarms if upload saturation causes ACK starvation on TCP downloads.
