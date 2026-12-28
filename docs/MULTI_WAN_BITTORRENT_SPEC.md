# JumpUp: Multi-WAN BitTorrent Client Specification

**Project Name:** JumpUp  
**Target Platform:** Arch Linux (`x86_64`, Linux kernel 6.x / 7.x)  
**Status:** Architecture & Design Specification (Phases 0–4 Implemented; Hardware Benchmarks `E1`, `E1b`, `E3` `PASSED`, `E2`/`E4`–`E10` `NOT TESTED`)  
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

> **Engineering Principle:** Aggregate throughput depends on swarm peer count, peer upload capacity, ISP routing, NAT/CGNAT, and link stability. JumpUp never promises that combined throughput equals the arithmetic sum of advertised ISP speeds; all performance claims must be empirically verified per [REAL_WORLD_TEST_PLAN.md](REAL_WORLD_TEST_PLAN.md).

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

Simple round-robin scheduling fails on heterogeneous WANs (e.g., sending half of all peers to a congested cellular link and half to a fast wired Ethernet link). JumpUp uses a **Dynamic Score-Based Weighted Scheduler with Hysteresis**.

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
- **Cold-Start Uncertainty:** Before peers transfer data on a newly discovered interface, $B_{\text{avail}, i}$ is unknown; JumpUp seeds an initial configurable default (`SchedulerConfig::initial_capacity_mbps`) and lets observed peer goodput calibrate it.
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
- **Phase 5: Real-World Benchmarking & Hardening** — Execute all 10 experiments in [REAL_WORLD_TEST_PLAN.md](REAL_WORLD_TEST_PLAN.md) on physical hardware.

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

---

## 10. Cross-Platform Architecture & Portability (Linux, Windows, macOS)

JumpUp's primary production and benchmark target remains **Arch Linux**, while portable core modules (`common`, `config`, `diag`, `net_discover`, `health_mon`, `bw_meter`, `peer_sched`, `piece_sched`, `recovery_mgr`, `verifier`, `mptcp`, `stats`, `ui`) and the `jumpup` daemon isolate OS-specific networking behind the **Platform Abstraction Layer (PAL)** in `include/jumpup/platform/` and `src/platform/{common,linux,windows,macos}/`.

> **Verification & Honesty Notice (`RULES.md` §1.1, §1.6, §3.13):** Only the **Linux** backend and full engine integration have been compiled and executed at runtime on the Arch Linux build host (`tests/unit`, `tests/e2e`, `tests/e2e_full` in isolated network namespaces). **Windows** and **macOS** live runtime execution and kernel/firewall enforcement are **`NOT TESTED`** on the Arch Linux host; cross-platform support for Windows and macOS currently covers PAL implementation, CMake/preset configuration (`CMakePresets.json`), and `.github/workflows/ci.yml` / `.github/workflows/release.yml` CI compilation for both portable (`JUMPUP_ENABLE_ENGINE=OFF`) and engine (`JUMPUP_ENABLE_ENGINE=ON`, e.g., `windows-msvc-engine` and `macos-clang-engine`) configurations.

### 10.1 Platform Abstraction Layer (PAL) & Licensing Boundary
- **Six Core PAL Interfaces (`include/jumpup/platform/interfaces.hpp`):**
  1. `INetDiscovery` — interface enumeration and asynchronous hotplug/address/route event subscription.
  2. `IProbeTransport` — interface-bound TCP/HTTP/DNS/ICMP health probes.
  3. `IBwCounters` — passive per-interface byte/packet/error counters.
  4. `IRouteController` — OS-native per-WAN routing setup/teardown.
  5. `IAntiLeakController` — firewall anti-leak policy enforcement and interface disablement.
  6. `ISocketBinder` — socket-level interface binding, `libtorrent` device-ID formatting, and runtime `PlatformCapabilities` reporting.
- **GPL-2.0 Isolation (`cmake/platform.cmake`):** On Linux, `jumpup_platform_core` links only `libmnl` (`LGPL-2.1`) and `jumpup_route_core` with zero `libnftables` (`GPL-2.0-only`) linkage; `jumpup_platform_linux_fw` isolates the `jumpup_route` (`libnftables`) dependency. On Windows and macOS, `jumpup_platform_core` links only native OS SDK libraries/frameworks.
- **Cross-Platform Header Hygiene:** `include/jumpup/config`, `src/config`, `include/jumpup/ui`, and `src/ui` contain no unguarded Linux/POSIX-only includes (`<sys/*>`, `<linux/*>`, `<unistd.h>`, `<netlink/*>`), using `#ifdef _WIN32` / `#ifdef __APPLE__` / `#ifdef __linux__` guards where platform primitives differ.

### 10.2 Platform Implementations

#### Linux (`src/platform/linux/` — Primary Target, Verified on Arch Linux)
- **Discovery & Counters:** `rtnetlink` (`NETLINK_ROUTE` via `libmnl`) for link/address/route events and sysfs (`/sys/class/net/<iface>/statistics/*`) / `rtnetlink` stats for passive bandwidth counters.
- **Routing & Anti-Leak:** Policy-Based Routing via `ip rule` (`proto 208`) and per-interface routing tables `200+`, combined with `nftables` (`table inet jumpup_antileak`) egress anti-leak enforcement.
- **Socket Steering & Multipath:** Per-connection `SO_MARK` + `SO_BINDTODEVICE` via `LD_PRELOAD` / in-process `SteerPolicyBridge` (`libjumpup_steer.so`), plus optional kernel `IPPROTO_MPTCP` subflow endpoints (`mptcp_mod`).
- **IPC & Lifecycle:** `AF_UNIX` stream socket for telemetry IPC; POSIX signal handling (`SIGINT`/`SIGTERM`).

#### Windows (`src/platform/windows/` — Live Runtime `NOT TESTED` on Arch Linux Host)
- **Discovery & Counters:** Windows **IP Helper API** (`NotifyIpInterfaceChange` for asynchronous interface change notifications without calling `GetAdaptersAddresses` inside the callback, `GetAdaptersAddresses` for adapter/IP/gateway enumeration, and `GetIfEntry2` for link state and `InOctets`/`OutOctets` byte counters). Interfaces are identified by uppercase `{GUID}` `native_id` and `NET_LUID`.
- **Socket Steering:** **Winsock2** (`ws2_32`) `setsockopt` with `IP_UNICAST_IF` (network byte order via `htonl`) for IPv4, `IPV6_UNICAST_IF` (host byte order) for IPv6, and source IP `bind()`. Because Windows lacks Linux `SO_MARK` / `fwmark` PBR tables and `LD_PRELOAD` `SteerPolicyBridge` (`pbr_supported=false`, `fwmark_supported=false`, `per_connect_hook_supported=false`), `TorrentEngine` falls back to populating `libtorrent`'s score-weighted `outgoing_interfaces` list using uppercase `{GUID}` device IDs.
- **Routing & Anti-Leak:** `WinRouteController` manages per-interface default routes and metrics via `CreateIpForwardEntry2` / `SetIpInterfaceEntry` / `DeleteIpForwardEntry2`. `WinAntiLeakController` uses **WFP** (**Windows Filtering Platform**, `fwpuclnt`: `FwpmEngineOpen0`, `FwpmTransactionBegin0`, `FwpmFilterAdd0`) inside a `FWPM_SESSION_FLAG_DYNAMIC` session scoped by `FWPM_CONDITION_ALE_APP_ID` (`FwpmGetAppIdFromFileName0`) so JumpUp filters automatically clean up on process exit. Both route modification and WFP require elevated Administrator/UAC privileges (`EACCES` otherwise).
- **IPC, Lifecycle & Build Limits:** Telemetry IPC uses Windows **Named Pipes** (`CreateNamedPipeA` / `ConnectNamedPipe` at `\\.\pipe\...`); daemon shutdown uses `SetConsoleCtrlHandler`. Portable CI jobs (`build-windows-msvc` and `build-windows-mingw` in `.github/workflows/ci.yml` and `CMakePresets.json`) compile with `JUMPUP_ENABLE_ENGINE=OFF` (no `Boost` / `libtorrent-rasterbar`), while `build-windows-msvc-engine` / `windows-msvc-engine` compile full engine support (`JUMPUP_ENABLE_ENGINE=ON`, `vcpkg` `engine` feature). `MPTCP` (`IPPROTO_MPTCP`) is unsupported (`mptcp_supported=false`).

#### macOS (`src/platform/macos/` — Live Runtime `NOT TESTED` on Arch Linux Host)
- **Discovery & Counters:** **SystemConfiguration** (`SCDynamicStore` notifications) combined with `getifaddrs` for interface/address enumeration and routing sockets (`sysctl` `CTL_NET`, `PF_ROUTE`, `NET_RT_IFLIST2`) for passive `if_data64` interface byte/packet counters.
- **Socket Steering:** BSD socket interface binding via `setsockopt` `IP_BOUND_IF` (IPv4) / `IPV6_BOUND_IF` (IPv6) and source IP `bind()`. Because macOS lacks Linux `SO_MARK` / `fwmark` PBR tables and `LD_PRELOAD` `SteerPolicyBridge` (`pbr_supported=false`, `fwmark_supported=false`, `per_connect_hook_supported=false`), `TorrentEngine` falls back to populating `libtorrent`'s score-weighted `outgoing_interfaces` list with BSD interface names (e.g., `en0`).
- **Firewall & Routing Constraints (`pf` and `NetworkExtension` Concepts):**
  - `MacRouteController` and `MacAntiLeakController` share `MacPfAnchorManager`, which loads rules into `/sbin/pfctl` under anchor `com.apple/jumpup_antileak` using `pass out quick ... route-to (<iface> <gateway>)` and `block drop out quick ...` (`uid`-scoped when configured), requiring `root` privileges (`geteuid() == 0`, returning `EPERM` otherwise).
  - **Explicit `pf` Constraints:** Unlike Linux `ip rule` + `SO_MARK` PBR tables, macOS `pf` does not provide per-socket `fwmark` policy routing tables; `pf` `route-to` operates at packet-filter state creation time on anchored rules, relies on `pf` being enabled with a valid anchor token (`pfctl -E` / `-X`), and cannot transparently steer arbitrary unprivileged per-connect sockets without root or privilege separation.
  - **`NetworkExtension` Concept:** On sandboxed or non-root macOS distributions (e.g., signed App Store / system extension builds), Apple's `NetworkExtension` framework (`NEAppProxyProvider` / `NEFilterDataProvider` / `NWParameters.requiredInterface`) provides per-flow interface binding and content filtering without invoking `/sbin/pfctl`, but requires Apple Developer signing, provisioning entitlements, and a system extension bundle; JumpUp therefore uses `pf` (`pfctl` anchor) in its open-source C++ PAL rather than `NetworkExtension`.
- **IPC, Lifecycle & Build Limits:** Telemetry IPC uses `AF_UNIX` stream sockets (enforcing the BSD/macOS `< 104`-byte `sockaddr_un.sun_path` limit); lifecycle uses POSIX signal handling. Portable CI job `build-macos-clang` (AppleClang + Ninja) compiles with `JUMPUP_ENABLE_ENGINE=OFF` (no `Boost` / `libtorrent-rasterbar`), while `build-macos-engine` / `macos-clang-engine` compile full engine support (`JUMPUP_ENABLE_ENGINE=ON` via Homebrew `libtorrent-rasterbar` + `boost`). `MPTCP` (`IPPROTO_MPTCP`) is unsupported (`mptcp_supported=false`).

### 10.3 Cross-OS Capability & Mechanism Matrix

| Capability / Mechanism | Linux (Primary) | Windows (`NOT TESTED` live) | macOS (`NOT TESTED` live) |
| :--- | :--- | :--- | :--- |
| **Interface Discovery** | `rtnetlink` (`NETLINK_ROUTE` / `libmnl`) + D-Bus | IP Helper API (`NotifyIpInterfaceChange`, `GetAdaptersAddresses`) | `SystemConfiguration` + `getifaddrs` |
| **Passive Counters** | `/sys/class/net` / `rtnetlink` | `GetIfEntry2` (`InOctets` / `OutOctets`) | `PF_ROUTE` (`NET_RT_IFLIST2` via `sysctl`) |
| **Socket Binding** | `SO_MARK` + `SO_BINDTODEVICE` + `bind()` | Winsock2 `IP_UNICAST_IF` / `IPV6_UNICAST_IF` + `bind()` | `IP_BOUND_IF` / `IPV6_BOUND_IF` + `bind()` |
| **Per-Connect Engine Steering** | `LD_PRELOAD` / `SteerPolicyBridge` (`per_connect_hook_supported=true`) | `libtorrent` weighted `outgoing_interfaces` (`false`) | `libtorrent` weighted `outgoing_interfaces` (`false`) |
| **Policy Routing (`pbr_supported`)** | `ip rule` (`proto 208`) + tables `200+` (`true`) | `CreateIpForwardEntry2` / metric (`pbr_supported=false`) | `pf` `route-to` anchor (`pbr_supported=false`) |
| **Anti-Leak Firewall** | `nftables` (`inet jumpup_antileak`) | `WFP` (`FwpmEngineOpen0` / `FwpmFilterAdd0`) | `pf` (`com.apple/jumpup_antileak`); `NetworkExtension` conceptual only |
| **MPTCP (`IPPROTO_MPTCP`)** | Supported when kernel `net.mptcp.enabled=1` | Unsupported (`false`) | Unsupported (`false`) |
| **Telemetry IPC & Signals** | `AF_UNIX`, POSIX signals | Windows `Named Pipes` (`\\.\pipe\...`), `SetConsoleCtrlHandler` | `AF_UNIX` (`< 104` bytes), POSIX signals |
| **CI Engine Build Status** | `JUMPUP_ENABLE_ENGINE=ON` & `OFF` (GCC/Clang/ASan/netns) | `JUMPUP_ENABLE_ENGINE=OFF` (`windows-msvc`/`windows-mingw`) & `ON` (`windows-msvc-engine`) | `JUMPUP_ENABLE_ENGINE=OFF` (`macos-clang`) & `ON` (`macos-clang-engine`) |
| **Runtime Verification** | Unit + Netns E2E Verified (`tests/e2e_full`) | **`NOT TESTED`** on Arch Linux host | **`NOT TESTED`** on Arch Linux host |

---

## 11. Category 2: Privilege Separation & Zero-Friction Launch

To run consumer-ready on desktop Linux without running `libtorrent` or `UiServer` as `root` and without requiring manual `LD_PRELOAD` environment setup:

1. **Privileged Helper (`jumpup-nethelper`):**
   - `jumpup-nethelper` (`src/tools/jumpup_nethelper.cpp`) isolates all `CAP_NET_ADMIN` Linux networking operations (`RouteManager` netlink `ip rule` / `ip route`, `/proc/sys/net/ipv4/conf/*/rp_filter`, `libnftables` `table inet jumpup_antileak`, and `ip mptcp` endpoints/limits/fwmark rules) behind a single-active-writer NDJSON `AF_UNIX` / `--stdio` protocol (`jumpup_nethelper_proto`, `jumpup_nethelper_server`).
   - Unprivileged `jumpup` communicates via `NethelperClient` (`jumpup_nethelper_client`, zero `libnftables`/`Boost`/`libtorrent` linkage, preserving the GPL-2.0 boundary).
   - `jumpup-nethelper.socket` listens on `/run/jumpup/nethelper.sock` with `SocketUser=root`, `SocketGroup=jumpup`, and `SocketMode=0660` (paired with `/usr/lib/sysusers.d/jumpup.conf` provisioning the `jumpup` system group). Over `AF_UNIX`, `jumpup-nethelper` validates `SO_PEERCRED` (`uid`/`gid`) and authorizes only `root` (`uid == 0`), explicit `--allow-uid` entries, or members of the `jumpup` group (fail-closed `EPERM` for non-members or when the group is missing, and clamping unmanaged `--socket` mode to owner-only `0600` if `jumpup` cannot be assigned).
   - Startup connects to `/run/jumpup/nethelper.sock` (`systemd` socket activation via `jumpup-nethelper.socket`), or falls back to `pkexec <libexec>/jumpup/jumpup-nethelper --stdio` via `org.jumpup.nethelper.policy` (unless `--no-pkexec` / `JUMPUP_NO_PKEXEC` is set; `--stdio` preserves `UID >= 1000` authorization for interactive Polkit callers). If neither succeeds while unprivileged, `jumpup` exits cleanly with status `77` (`EX_NOPERM`, matched by `RestartPreventExitStatus=77` in `jumpup.service`). On helper EOF/disconnect, `jumpup-nethelper` automatically tears down active rules and `jumpup_antileak`.
   - When `jumpup` starts directly with `CAP_NET_ADMIN` / `root` (and without `--nethelper-sock` / `JUMPUP_NETHELPER_SOCK`), it retains direct in-process `RouteManager` + `LinuxMptcpNetlinkOps` execution for full compatibility with `unshare -Urmn` E2E test harnesses.
2. **Unprivileged Socket Steering (`SteerMode::Bind`) & No Manual `LD_PRELOAD`:**
   - `jumpup` links `jumpup_steer` (`libjumpup_steer.so`) via `-Wl,--no-as-needed` with both `BUILD_RPATH` and `INSTALL_RPATH` (`$ORIGIN/<rel_libdir>`), activating `SteerPolicyBridge` symbol interposition automatically for all peer, tracker, and DHT sockets without `LD_PRELOAD`.
   - When `SO_MARK` fails with `EPERM`/`EACCES` under unprivileged execution, `SteerPolicyBridge` operates in `SteerMode::Bind` (`allow_unpriv_fallback`), steering sockets via `SO_BINDTODEVICE` + source-IP `bind()` (rate-limiting fallback warnings to once per process unless `JUMPUP_STEER_LOG` is set). `LinuxProbeTransport` and `MptcpManager` similarly fall back to interface/source-IP binding on `SO_MARK` `EPERM`/`EACCES`, and `EngineOptions::allow_strict_unmarked` guards against unprivileged `strict_unmarked` drop-all clamps.
3. **Desktop Entry, Launcher, & `systemd` Packaging (`packaging/`, `cmake/packaging.cmake`):**
   - `packaging/desktop/jumpup.desktop.in`: application menu entry invoking `@CMAKE_INSTALL_FULL_BINDIR@/jumpup-launch %U` plus `OpenWebUI` desktop action invoking `@CMAKE_INSTALL_FULL_BINDIR@/jumpup-launch`.
   - `packaging/bin/jumpup-launch.in`: POSIX `sh` launcher resolving `[ui]` `bind`/`port` from XDG `config.toml` (normalizing `0.0.0.0` -> `127.0.0.1` and `::` -> `[::1]` for readiness polling, opening `http://jumpup.localhost:${UI_PORT}` for loopback/`::` binds or `http://${UI_HOST}:${UI_PORT}` otherwise), starting `jumpup.service` (or background `jumpup --non-interactive`) if the UI is not yet responding, polling readiness, and launching the browser via Chromium-family `--app=` mode when available in GUI sessions or `xdg-open` fallback.
   - `packaging/systemd/`: `jumpup.service.in` (`systemd --user`), `jumpup-nethelper.socket`, `jumpup-nethelper.service.in` (`CapabilityBoundingSet=CAP_NET_ADMIN`, `NoNewPrivileges=yes`, `--systemd`).
   - `packaging/polkit/org.jumpup.nethelper.policy.in` and `packaging/icons/jumpup.svg`.
