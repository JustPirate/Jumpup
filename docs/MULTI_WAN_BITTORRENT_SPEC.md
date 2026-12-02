# JumpUp: Multi-WAN BitTorrent Client Specification

**Project Name:** JumpUp  
**Target Platform:** Arch Linux (`x86_64`, Linux kernel 6.x / 7.x)  
**Status:** Architecture & Design Specification (Pre-Implementation)  
**Date:** 2026-11-28  

---

## 1. Objectives and Scope

JumpUp is a dedicated BitTorrent client engineered for Arch Linux to maximize aggregate torrent download throughput and resilience across multiple simultaneous internet connections:
- Ethernet (wired NICs, USB-to-Ethernet adapters)
- Wi-Fi (integrated or USB adapters)
- USB tethering (Android/iOS RNDIS/NCM/CDC Ethernet)
- 4G LTE and 5G NR cellular modems (`wwan0` / ModemManager / QMI / MBIM)

### Core Functional Objectives
1. Automatically discover physical and virtual network interfaces via Linux `rtnetlink`.
2. Continuously verify actual internet reachability per interface (beyond link-up state).
3. Measure per-interface throughput, RTT latency, jitter, packet loss, and stability.
4. Dynamically distribute outgoing BitTorrent peer connections across healthy interfaces.
5. Support optional multipath transport (MPTCP via VPS) where single-stream bonding is beneficial.
6. Aggregate usable bandwidth across active WAN links whenever swarm and link conditions permit.
7. Automatically drain and redistribute connections when an interface degrades or disconnects.
8. Smoothly re-admit interfaces when connectivity recovers.
9. Prevent unintended traffic leaks (data, DNS, DHT, trackers) through disabled, metered, or unapproved interfaces.
10. Display real, kernel-measured per-interface and aggregate statistics.

> **Engineering Principle:** Aggregate throughput depends on swarm peer count, peer upload capacity, ISP routing, NAT/CGNAT, and link stability. JumpUp never promises that combined throughput equals the arithmetic sum of advertised ISP speeds; all performance claims must be empirically verified per [REAL_WORLD_TEST_PLAN.md](file:///media/pirate/Shared/currently%20working/jumpup/docs/REAL_WORLD_TEST_PLAN.md).

---

## 2. Networking Architecture Evaluation

### 2.1 Candidate Architectures

#### Architecture A: Peer-Level Multi-WAN Distribution
Independent BitTorrent peer connections are bound to different WAN interfaces using Linux Policy-Based Routing (PBR: `ip rule`, per-interface routing tables, `SO_MARK` / `SO_BINDTODEVICE`).
- **Mechanism:** Peer 1 connects via `enp3s0` (Ethernet), Peer 2 via `wlan0` (Wi-Fi), Peer 3 via `usb0` (USB tether), Peer 4 via `wwan0` (5G). Each peer downloads different 16 KiB blocks / pieces concurrently.
- **Strengths:** Zero VPS requirement, zero tunnel encryption/MTU overhead, native support for both TCP and uTP, lowest latency and CPU usage.
- **Weaknesses:** Cannot aggregate multiple WANs into a *single* peer connection (e.g., a swarm with only 1 fast seeder is capped by the fastest single WAN); remote peers see multiple public WAN IPs.

#### Architecture B: True Multipath Bonding (MPTCP + VPS Tunnel)
All traffic is encapsulated across multiple WANs using Linux MPTCP (`IPPROTO_MPTCP`) subflows terminating at a user-controlled remote VPS proxy (e.g., Shadowsocks-rust / XRay / Glorytun), which forwards traffic to BitTorrent peers.
- **Mechanism:** A single logical stream is split into MPTCP subflows across `enp3s0`, `wlan0`, and `usb0`, reassembled at the VPS, and sent out from a single public VPS IP.
- **Strengths:** Aggregates bandwidth even for a single peer connection; presents a single stable public IP; bypasses ISP CGNAT for incoming connections (if VPS forwards ports).
- **Weaknesses:** Requires a paid VPS with high bandwidth quota; adds propagation latency, packet-reordering jitter (bounded by slowest link), MTU/MSS overhead, and encryption CPU load; **uTP/UDP cannot use MPTCP natively** and must be tunneled over UDP proxies or bypassed. Ordinary BitTorrent peers do not support MPTCP directly, so without a VPS, MPTCP falls back to single-path TCP.

#### Architecture C: Hybrid Networking (Selected)
Combines **Architecture A (Peer-Level Multi-WAN Distribution)** as the primary, zero-VPS data plane with **Architecture B (Optional MPTCP VPS Tunnel)** as an on-demand augmentation path.
- **Default Mode:** Peer connections are dynamically scheduled directly across healthy WAN interfaces via Linux PBR + `SO_MARK`/`SO_BINDTODEVICE`.
- **Optional Tunnel Mode:** When a user configures an MPTCP-capable VPS (e.g., for single-seed swarms, strict CGNAT environments, or IP privacy), JumpUp routes selected TCP/torrent traffic through the local MPTCP tunnel interface (`tun-mptcp`), while keeping direct multi-WAN scheduling available for high-swarm-count public Linux torrents.

### 2.2 Architecture Comparison Matrix

| Dimension | Arch A: Peer-Level Distribution | Arch B: True Multipath Bonding (MPTCP+VPS) | Arch C: Hybrid (Selected) |
| :--- | :--- | :--- | :--- |
| **Achievable Throughput** | High on multi-peer swarms; capped at 1 WAN for 1-peer swarms | High even on 1-peer swarms; capped by VPS bandwidth & reordering overhead | Best of both: direct wire-speed on normal swarms + VPS bonding for 1-peer swarms |
| **Complexity** | Medium (Linux PBR, `rtnetlink`, socket steering) | High (kernel MPTCP, path manager, VPS proxy, MTU clamping) | High overall, but modular (Arch A works standalone without Arch B) |
| **Reliability** | High; single WAN failure only drops peers on that WAN | Medium; VPS is a single point of failure | High; falls back to Arch A if VPS is unreachable |
| **Memory Consumption** | Low (single `libtorrent` session + per-WAN stats) | Medium (reordering buffers + proxy buffers) | Low in default mode; Medium when tunnel active |
| **CPU Usage** | Very Low (no extra encryption/encapsulation) | High (proxy encryption + MPTCP packet reordering) | Very Low by default; High only when tunnel active |
| **Latency** | Native ISP RTT per interface | Native RTT + VPS detour + slowest-path reordering delay | Native ISP RTT by default |
| **VPS Requirements** | None | Required (high bandwidth, low latency, root access) | Optional |
| **OS Requirements** | Linux PBR (`iproute2`, `nftables`) | Linux 5.6+ MPTCP + `mptcpd` + remote Linux VPS | Arch Linux (PBR + optional MPTCP) |
| **TCP & uTP Support** | Full TCP; uTP requires per-WAN UDP socket binding | TCP native via MPTCP; uTP/UDP bottlenecked or bypassed | Full TCP & uTP on direct WANs; TCP-focused on MPTCP tunnel |

### 2.3 Justification for Architecture C
Most real-world BitTorrent swarms (especially Linux distributions) have dozens to hundreds of peers. In these swarms, Architecture A achieves near-optimal multi-WAN utilization without paying for a VPS, without adding VPS latency, without encryption CPU overhead, and without breaking uTP/LEDBAT. Adding an optional MPTCP VPS module (Architecture C) covers the rare edge cases (single-seeder swarms or CGNAT port-forwarding) without penalizing the default case.

---

## 3. Modular Application Architecture

### 3.1 Core Modules (14 Components)

1. **Torrent Engine (`engine`):** Wraps `libtorrent` (rasterbar) in a single `lt::session` (preserving unified piece picker, disk cache, and memory efficiency), augmented with a custom socket-steering hook / `SO_MARK` assignment layer so individual outgoing connections can be bound to scheduler-selected WAN interfaces rather than `libtorrent`'s built-in naive round-robin. *(See Section 8 for Phase 1 verification of the hook mechanism.)*
2. **Network Interface Discovery (`net_discover`):** Subscribes to Linux `NETLINK_ROUTE` (`rtnetlink`) events and queries NetworkManager / `systemd-networkd` over D-Bus to detect interface additions, removals, IPv4/IPv6 address changes, link carrier state, and interface type (Ethernet, Wi-Fi, USB tether, WWAN).
3. **Interface Health Monitor (`health_mon`):** Periodically probes each active interface using bound sockets (`SO_BINDTODEVICE` / `SO_MARK`) against reliable targets (DNS/HTTP/ICMP probes) to measure reachability, RTT, jitter, and packet loss, maintaining a state machine (`UP_HEALTHY`, `DEGRADED`, `DOWN`, `DISABLED_BY_USER`).
4. **Bandwidth Measurement Engine (`bw_meter`):** Reads actual kernel byte/packet counters from `/sys/class/net/<iface>/statistics/{rx,tx}_bytes` (or `rtnetlink` `IFLA_STATS64`) at fixed intervals (e.g., 500 ms) and tracks per-interface active torrent throughput vs. background OS traffic to estimate available capacity without injecting synthetic speed-test traffic.
5. **Multi-WAN Routing Manager (`route_mgr`):** Programs per-interface routing tables (`200+`), `ip rule` `fwmark` / `from` rules, `rp_filter=2` (loose), and `nftables` anti-leak rules (blocking marked/JumpUp traffic on disabled or non-selected interfaces).
6. **Peer Connection Scheduler (`peer_sched`):** Computes dynamic interface weights and assigns each new outgoing peer connection to the optimal WAN interface (algorithm in Section 4).
7. **Multipath Networking Module (`mptcp_mod`):** Optional module that manages `IPPROTO_MPTCP` endpoints (`ip mptcp endpoint`), `mptcpd` / kernel path manager, and an optional encrypted tunnel to a user-configured VPS.
8. **Torrent Piece Scheduler (`piece_sched`):** Interfaces with `libtorrent`'s piece picker (rarest-first, random-first, endgame mode) and tracks per-interface block completion latency so slow/stalled interfaces do not hold up endgame blocks.
9. **Connection Recovery Manager (`recovery_mgr`):** Listens to `health_mon` state transitions; on `DOWN`, immediately closes/aborts sockets bound to the failed interface and triggers fast peer re-announce/reconnection on healthy interfaces; on `UP_HEALTHY`, gradually ramps up weight for the recovered interface.
10. **Download Verification Engine (`verifier`):** Enforces BEP 3 SHA-1 (and BEP 52 SHA-256 for v2 torrents) piece hash verification via `libtorrent` alerts (`piece_finished_alert`, `hash_failed_alert`), quarantining peers that send corrupt blocks.
11. **Statistics & Monitoring (`stats`):** Aggregates real-time per-interface rx/tx rates, torrent progress, peer counts, RTT/loss, and historical time-series into a local IPC/API stream.
12. **User Interface (`ui`):** Local Web UI / TUI dashboard (Section 6) consuming `stats` and issuing control commands (enable/disable interface, set metered limits, toggle MPTCP tunnel).
13. **Configuration Management (`config`):** Manages `/etc/jumpup/config.toml` or `~/.config/jumpup/config.toml` (interface policies, metered flags, cost weights, port ranges, optional VPS credentials).
14. **Logging & Diagnostic System (`diag`):** Structured logging (`journald` / rotating files) with packet-mark audit trails, `ss` / `ip rule` snapshot dumps, and `libtorrent` alert logs.

### 3.2 System Architecture Diagram

```mermaid
flowchart TB
    UI["User Interface (Web / TUI)"] <-->|IPC / WebSocket| STATS["Statistics & Monitoring"]
    UI -->|Enable/Disable/Policy| CFG["Configuration Management"]
    CFG --> PEER_SCHED["Peer Connection Scheduler"]
    CFG --> ROUTE_MGR["Multi-WAN Routing Manager"]
    CFG --> MPTCP["Multipath Module (Optional VPS)"]

    NET_DISC["Interface Discovery (rtnetlink / D-Bus)"] --> HEALTH["Interface Health Monitor"]
    NET_DISC --> ROUTE_MGR
    HEALTH -->|"UP / DEGRADED / DOWN"| RECOVERY["Connection Recovery Manager"]
    HEALTH --> PEER_SCHED
    BW["Bandwidth Engine (/sys/class/net)"] --> PEER_SCHED
    BW --> STATS

    PEER_SCHED -->|"Selected WAN Mark/Dev"| ENGINE["Torrent Engine (libtorrent + Socket Hook)"]
    RECOVERY -->|"Abort / Reconnect Peers"| ENGINE
    ROUTE_MGR -->|"ip rule / nftables"| KERNEL["Linux Kernel Network Stack"]
    MPTCP -->|"IPPROTO_MPTCP / Tunnel"| KERNEL
    ENGINE <-->|"SO_MARK / SO_BINDTODEVICE"| KERNEL
    ENGINE --> PIECE["Piece Scheduler"]
    ENGINE --> VERIFY["Download Verification Engine"]
    ENGINE --> STATS
    DIAG["Logging & Diagnostics"] --- ENGINE
    DIAG --- ROUTE_MGR
    DIAG --- HEALTH
```

### 3.3 Torrent Download Data Flow

```mermaid
sequenceDiagram
    participant User
    participant Engine as Torrent Engine
    participant Sched as Peer Scheduler
    participant Route as Routing Manager (PBR/nftables)
    participant Kernel as Linux Kernel (eth0 / wlan0 / usb0)
    participant Peers as Remote BitTorrent Peers

    User->>Engine: Add .torrent / magnet
    Engine->>Sched: Request WAN for Tracker/DHT
    Sched-->>Engine: Assign healthy non-metered WAN (e.g. enp3s0)
    Engine->>Kernel: Connect with SO_MARK=200
    Kernel->>Route: Lookup fwmark 200 -> table 200 (enp3s0)
    Route->>Peers: Tracker Announce / Peer List
    Peers-->>Engine: Return Peer IPs

    loop For each outgoing peer connection
        Engine->>Sched: Select WAN for Peer_i
        Sched-->>Engine: Return WAN_k (highest score)
        Engine->>Kernel: socket() + setsockopt(SO_MARK=k) + connect(Peer_i)
        Kernel->>Peers: TCP/uTP Handshake via WAN_k
        Peers-->>Engine: Piece blocks (16 KiB)
        Engine->>Engine: Verify SHA-1/SHA-256 piece hash
    end
```

---

## 4. Intelligent Bandwidth-Aware Peer Scheduler

Simple round-robin scheduling fails on heterogeneous WANs (e.g., sending 50% of peers to a congested 10 Mbps 4G link and 50% to a 300 Mbps Ethernet link). JumpUp uses a **Dynamic Score-Based Weighted Scheduler with Hysteresis**.

### 4.1 Inputs per Interface $i$
- $B_{\text{avail}, i}$: Estimated available download capacity (EWMA of observed peak/goodput minus current non-torrent background traffic).
- $U_{\text{avail}, i}$: Available upload capacity (to avoid ACK starvation on asymmetric links).
- $L_i$: Smoothed RTT latency (ms) from `health_mon`.
- $P_i$: Packet loss rate ($0.0$ to $1.0$).
- $S_i$: Stability score ($0.0$ to $1.0$, penalized by recent flaps/timeouts).
- $C_i$: User-configured cost/metered penalty ($\ge 1.0$; e.g., `1.0` for unlimited Ethernet/Wi-Fi, `3.0` for metered 5G).
- $N_i$: Current active peer connections bound to interface $i$.

### 4.2 Anti-Oscillation & Congestion Safeguards
1. **No Mid-Connection Route Switching:** Once a TCP/uTP peer socket is bound to WAN $i$, it stays on WAN $i$ until it closes or WAN $i$ fails (`DOWN`). Switching an active TCP socket's source IP breaks the connection.
2. **Hysteresis & Cooldowns:** Interface scores are updated every 2 seconds using EWMA ($\alpha = 0.3$). An interface transitioning from `DOWN` to `UP_HEALTHY` enters a 10-second `WARMUP` state with capped $N_i$ to prevent connection storms.
3. **Per-Interface Connection Cap:** Each interface has $N_{\max, i}$ proportional to its capacity and stability, preventing a slow link from being flooded with hundreds of competing TCP handshakes.
4. **Zero-Bandwidth-Waste Probing:** `bw_meter` uses passive kernel interface counters (`/sys/class/net`) and active peer goodput—never continuous synthetic speed tests.

### 4.3 Scheduling Pseudocode

```python
def score_interface(iface, now):
    if iface.state not in ("UP_HEALTHY", "WARMUP") or iface.user_disabled:
        return 0.0
    if iface.metered_cap_reached:
        return 0.0
    if iface.active_peers >= iface.max_peers:
        return 0.0

    # Effective capacity penalized by packet loss and latency
    loss_factor = max(0.05, 1.0 - 5.0 * iface.ewma_loss)
    latency_factor = 1.0 / (1.0 + (iface.ewma_rtt_ms / 100.0))
    
    # Penalize interfaces nearing upload saturation (prevents TCP ACK starvation)
    ul_headroom = max(0.1, 1.0 - iface.ul_utilization)

    # Diminishing returns as active_peers grows on this interface
    concurrency_penalty = 1.0 / (1.0 + (iface.active_peers / max(1, iface.target_peers)))

    raw_score = (
        iface.ewma_dl_capacity_mbps
        * loss_factor
        * latency_factor
        * iface.stability_score
        * ul_headroom
        * concurrency_penalty
    ) / iface.cost_weight

    if iface.state == "WARMUP":
        raw_score *= 0.25

    return raw_score

def select_interface_for_new_peer(interfaces, now):
    scores = [(iface, score_interface(iface, now)) for iface in interfaces]
    eligible = [(i, s) for i, s in scores if s > 0.0]
    if not eligible:
        return None  # Defer connection; do not leak to default route

    # Weighted probabilistic selection proportional to score
    total = sum(s for _, s in eligible)
    pick = uniform(0.0, total)
    cumulative = 0.0
    for iface, s in eligible:
        cumulative += s
        if pick <= cumulative:
            return iface
    return eligible[-1][0]
```

### 4.4 Algorithm Limitations
- **Cold-Start Uncertainty:** Before peers transfer data on a newly discovered interface, $B_{\text{avail}, i}$ is unknown; JumpUp must seed an initial conservative default (e.g., 10 Mbps) and let observed peer goodput calibrate it.
- **Swarm Bottlenecks:** If the swarm itself is slow, `ewma_dl_capacity_mbps` reflects swarm speed rather than ISP line speed.
- **Short-Lived Connections:** Rapidly failing peers can skew $N_i$ momentarily; `N_i` must track *established* vs *connecting* sockets separately.

---

## 5. Security, Privacy, and Leak Prevention

1. **Anti-Leak Firewall (`nftables`):** JumpUp runs under a dedicated system user/group (e.g., `jumpup`) or marks all sockets with `SO_MARK` in a reserved range (`0x1000` + interface index). An `nftables` `output` hook drops any packet from JumpUp that:
   - Lacks a valid active JumpUp `fwmark`, OR
   - Attempts to egress an interface that is `DISABLED_BY_USER`, `DOWN`, or over its metered cap.
2. **DNS Leak Prevention:** Tracker hostnames are resolved using interface-scoped DNS (or `systemd-resolved` per-link DNS / DoH bound to the selected WAN `fwmark`), never falling back to a disabled or unapproved interface.
3. **Public IP & Peer Exposure:** Using multiple WANs directly exposes each active WAN's public IP to peers and trackers. JumpUp **does not** claim anonymity; users requiring a single masked IP must enable the optional encrypted VPS tunnel (Architecture C) or run over a VPN interface.
4. **NAT, CGNAT, and Port Forwarding:**
   - Wired/Wi-Fi routers: Optional UPnP / NAT-PMP / PCP port mapping per interface.
   - 4G/5G CGNAT: Incoming connections are typically blocked; JumpUp marks those interfaces `OUTBOUND_ONLY` so trackers are not spammed with unreachable listen ports.
5. **Untrusted Peer Data:** All incoming peer wire messages are parsed in memory-safe bounds-checked buffers (`libtorrent`), and every piece is verified against its cryptographic SHA-1/SHA-256 hash before being marked complete or seeded.

---

## 6. User Interface Proposal

JumpUp will expose a lightweight local Web Dashboard (and optional TUI) with real-time updates:
- **Global Bar:** Aggregate download speed, aggregate upload speed, active torrents, active peers, total verified bytes.
- **Interface Cards (per discovered NIC: e.g., `enp3s0`, `wlan0`, `usb0`, `wwan0`):**
  - Enable / Disable toggle (immediately triggers `nftables` block + graceful peer drain).
  - Health badge (`HEALTHY`, `DEGRADED`, `DOWN`, `WARMUP`, `DISABLED`).
  - Real kernel rx/tx throughput (from `/sys/class/net`), RTT (ms), packet loss (%), utilization bar, active peer count, and metered data counter.
- **Torrent List:** Progress bar, verified size, ETA, per-torrent speed, and breakdown of peers per WAN interface.
- **Alerts & Diagnostics Panel:** Real-time notifications for interface disconnects, recoveries, hash failures, and leak-prevention blocks.

---

## 7. Implementation Roadmap

- **Phase 0: Environment & Tooling Setup** — Set up Arch Linux build toolchain (C++20 / Rust + `libtorrent` rasterbar, `iproute2`, `nftables`, `rtnetlink` bindings) and automated CI unit tests.
- **Phase 1: Linux PBR & Socket-Steering Prototype** — Implement `route_mgr` (`ip rule`, custom tables, `nftables` anti-leak) and verify whether `libtorrent` can perform dynamic per-peer `SO_MARK` / `SO_BINDTODEVICE` steering cleanly via a socket hook or lightweight engine wrapper.
- **Phase 2: Discovery, Health Monitor & Bandwidth Engine** — Implement `net_discover` (`rtnetlink`), `health_mon` (bound RTT/loss probes), and `bw_meter` (`/sys/class/net` counters).
- **Phase 3: Dynamic Peer Scheduler, Failover & UI** — Implement `peer_sched`, `recovery_mgr`, and the Web/TUI dashboard.
- **Phase 4: Optional MPTCP VPS Module** — Implement `mptcp_mod` (`IPPROTO_MPTCP` + optional VPS tunnel integration) for single-seeder/CGNAT edge cases.
- **Phase 5: Real-World Benchmarking & Hardening** — Execute all 10 experiments in [REAL_WORLD_TEST_PLAN.md](file:///media/pirate/Shared/currently%20working/jumpup/docs/REAL_WORLD_TEST_PLAN.md) on physical hardware.

---

## 8. Unverified Technical Assumptions

1. **`libtorrent` Per-Peer Socket Hook:** Verified against installed `libtorrent` 2.1.3 headers (`/usr/include/libtorrent/**`) that no public `set_socket_callback`, `SO_MARK`, or `IPPROTO_MPTCP` API exists without forking `libtorrent`, and `utp_stream::set_option` (`/usr/include/libtorrent/aux_/utp_stream.hpp:194,198`) is an empty inline no-op; Phase 1 uses an `LD_PRELOAD` `connect()`/`bind()`/`setsockopt()` shim (`libjumpup_steer.so`) and per-WAN `listen_interfaces` UDP binding (see `docs/PHASE1_FINDINGS.md`).
2. **uTP Per-WAN Multiplexing:** `libtorrent` binds uTP to `listen_interfaces` UDP sockets; steering *outgoing* uTP peers dynamically across multiple WANs may require binding one UDP socket per WAN interface and routing peers through the matching socket. *Must be verified in Phase 1.*
3. **Kernel `rp_filter=2` + `SO_MARK` Interaction:** Must be verified on Arch Linux kernel 7.2.x with both `NetworkManager` and `systemd-networkd` active configurations.
4. **Carrier-Grade NAT & Cellular Handover Behavior:** Actual reconnection times and LEDBAT/uTP throughput collapse on local 4G/5G hardware have not yet been measured.

---

## 9. `jumpup_engine` Architecture Decisions (M3.2)

1. **Single `lt::session` + Engine-Owned `lt::io_context`:** `TorrentEngine` (`include/jumpup/engine/engine.hpp`, `src/engine/engine.cpp`) hosts one `lt::session` bound to an owned `lt::io_context` (`io_thread_`) and a dedicated `pump_loop()` alert/endgame/telemetry thread. Shutdown strictly follows `libtorrent`'s documented teardown sequence (`work_guard_.reset()` → `lt::session_proxy proxy = ses_->abort()` → `ses_.reset()` → `io_thread_.join()` → destroy `proxy` → `io_ctx_.reset()`).
2. **`JumpUpSessionPlugin` / `JumpUpTorrentPlugin` / `JumpUpPeerPlugin` (`src/engine/session_plugin.cpp`):** Registered via `ses_->add_extension(...)` on a session built from `lt::session_params` (preserving `ut_metadata`, `ut_pex`, and `smart_ban`). Provides:
   - Per-WAN selective peer disconnects (`disconnect_peers_on_wan()`) dispatched onto `*io_ctx_`, matching both local socket IP and connecting remote endpoints mapped to the failed WAN so healthy WANs remain untouched.
   - Per-connection monotonic `BwMeter` delta flushing (`tick()`, `on_connected()`, `on_disconnect()`, and periodic `stats_poll_interval` flushes).
   - `PeerScheduler` `Connecting -> Established -> Closed` lifecycle tracking (claiming Linux `SteerPolicyBridge` `sockfd_key` entries or allocating synthetic IDs).
   - `LtVerifierPeerPlugin` forwarding for BEP 3 / BEP 52 piece-failure strike attribution.
3. **`DelegatingQuarantineEnforcer`:** Implements `verifier::IQuarantineEnforcer` and delegates thread-safely to `LtQuarantineEnforcer` while `TorrentEngine` is running (and unbinds to `nullptr` on `stop()`), allowing `Verifier` to be constructed before `TorrentEngine::start()` while immediately updating `lt::ip_filter` and disconnecting quarantined peer IPs across all torrents.
4. **Colocated Tracker/DHT vs. Peer Disambiguation (`TrackerEndpointSet`):** `TrackerEndpointSet` tracks `(ip, port)` endpoints extracted from `atp.trackers`, `th.trackers()`, `atp.dht_nodes` (including unbracketed IPv6 literals normalized via `lt::make_address`), and `cfg.general.dht_bootstrap_nodes`, resolving hostnames via `boost::asio::ip::tcp::resolver` outside `torrent_op_mutex_`. `TorrentEngine::make_steer_resolver()` routes matching tracker/DHT `HookKind::Connect` calls through `PeerScheduler::select_interface_for_tracker_or_dht()` (preferring stable non-metered WANs without consuming peer connection slots), while peer connections on the same remote IP fall through to normal weighted peer scheduling.
5. **Linux vs. Windows/macOS Outgoing Interface Steering Invariant:**
   - **Linux (`steer_bridge != nullptr`):** `compute_network_policy()` sets `outgoing_interfaces = ""` so `libtorrent` does not apply coarse round-robin `SO_BINDTODEVICE`/`bind()` conflicts ahead of `SteerPolicyBridge` (`LD_PRELOAD` `SO_MARK` + source IP bind).
   - **Windows/macOS (and Linux when `steer_bridge == nullptr`):** `outgoing_interfaces` is populated as a score-weighted CSV list of active WAN endpoints formatted via PAL `ISocketBinder`.
6. **GPL-2.0 (`libnftables`) Isolation (`RULES.md` §2.7):** `jumpup_engine` links only `jumpup_platform_core`, non-GPL M2/M3.1 core targets, `LibtorrentRasterbar::torrent-rasterbar`, and (on Linux) `jumpup_steer_core`. `IRouteController*` and `IAntiLeakController*` are injected at runtime with zero `libnftables`/`libnftnl` symbols or linkage in `jumpup_engine`.
7. **Verified `libtorrent` 2.1.3 `outbound_only` Limitation (`T2-F12-05`, `RULES.md` §1.5 & §4.14):**
   - When mixed incoming and `outbound_only` WANs are active, `jumpup_engine` omits `outbound_only` WANs from `listen_interfaces` (preferring non-metered incoming WANs, then metered incoming WANs).
   - When **all** active WANs have `outbound_only = true`, `jumpup_engine` disables `enable_incoming_tcp` and `enable_incoming_utp` and binds `<active_wan_ip>:0` (empirically verified to reject incoming BEP 3 peer handshakes immediately and suppress the configured `listen_port`).
   - However, empirical probes and disassembly of installed `libtorrent-rasterbar` 2.1.3 (`session_impl::queue_tracker_request` / `http_tracker_connection::start`) confirm that `libtorrent` 2.1.3 uses the OS ephemeral port (or clamps `0` to `1` when incoming is disabled/unbound) in HTTP tracker `&port=` announces and **cannot** emit `&port=0` via `settings_pack` alone.
8. **Concurrency & Lifecycle Guarantees:** `sync_wan_network_policy()` is serialized under `sync_mutex_` (`api_mutex_ -> sync_mutex_ -> policy_mutex_`); torrent lifecycle and pause state transitions (`add_torrent_bytes()`, `add_magnet()`, `pause_torrent()`, `resume_torrent()`, `remove_torrent()`, `set_all_wans_down_pause()`) are serialized under `torrent_op_mutex_` (`api_mutex_ -> torrent_op_mutex_ -> torrents_mutex_`); `pending_steered_connects_` is bounded at `8192` entries; `pump_loop()` gates `PieceScheduler` alerts on `has_torrent(tid)`; and `stop()` clears `tracker_endpoints_` and resets `all_wans_down_paused_` to `false`.
