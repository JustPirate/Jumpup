# M3.2 (`jumpup_engine`) Pre-Implementation Exploration Report

**Date:** 2026-12-02  
**Baseline Commit:** `3c60493` (`origin/main`)  
**Status:** Exploration complete — paused before M3.2 code edits pending user review  
**Sources:** Read-only codebase, `libtorrent-rasterbar` 2.1.3 header/binary, and `tests/e2e_full/` contract investigations (`teamwork_explorer_m32_5` & `teamwork_explorer_m32_6`)

---

## Executive Summary

Before writing any code for Milestone **M3.2 (`jumpup_engine`)**, two parallel read-only investigations audited:
1. All existing M1/M2/M3.1 C++ interfaces (`config`, `diag`, `platform`, `net_discover`, `health_mon`, `bw_meter`, `steer`, `peer_sched`, `piece_sched`, `recovery_mgr`, `verifier`, `stats`) and CMake build/test isolation rules.
2. Installed `libtorrent-rasterbar` **2.1.3** headers (`/usr/include/libtorrent/**`), binary behavior (`/usr/lib/libtorrent-rasterbar.so.2.1` + `python3-libtorrent` 2.1.3.0 probes), and the `tests/e2e_full/` functional/boundary/scenario test contracts (`F12`, `F13`, `F14`, `F15`, `F19`, `F20`, `F21`, `T4-*`).

All required C++ contracts and `libtorrent` 2.1.3 headers are verified and ready for M3.2 implementation, **with five critical architectural constraints and one hard `libtorrent` 2.1.3 limitation (`T2-F12-05`)** identified below.

---

## 1. Critical Findings

### 1.1 GPL-2.0 (`libnftables`) Linkage Isolation (`RULES.md` §2.7)
- `platform::IRouteController` and `platform::IAntiLeakController` (`include/jumpup/platform/interfaces.hpp:53-84`) live in `jumpup_platform_core`, which has **zero `libnftables` linkage** (`cmake/platform.cmake:38`).
- `SteerPolicyBridge` (`include/jumpup/steer/steer_policy_bridge.hpp`) lives in `jumpup_steer_core` (`cmake/steer.cmake:1-22`), also with **zero `libnftables` linkage**.
- **Impact on M3.2:** `cmake/engine.cmake` (gated under `if(JUMPUP_HAS_ENGINE)`) will link `jumpup_engine` only against `jumpup_platform_core`, M2/M3.1 core targets (`jumpup_common`, `jumpup_config`, `jumpup_diag`, `jumpup_net_discover`, `jumpup_health_mon`, `jumpup_bw_meter`, `jumpup_peer_sched`, `jumpup_piece_sched_lt`, `jumpup_recovery_mgr`, `jumpup_verifier_lt`, `jumpup_stats`), `LibtorrentRasterbar::torrent-rasterbar`, and (on Linux) `jumpup_steer_core`.
- `jumpup_engine` and `jumpup_engine_tests` remain **100% free of `libnftables` (`GPL-2.0-only`)**, `jumpup_route`, and `jumpup_platform_linux_fw`, while still executing full `EngineControl::sync_wan_network_policy()` when abstract PAL controllers are injected at runtime (by the M3.4 daemon).

### 1.2 Thread-Safe Immediate Per-WAN Failover & Quarantine Disconnects (`T1-F14-02`, `T1-F15-03`, `T4-02`)
- **Problem:**
  1. `lt::torrent_handle` only exposes `clear_peers()` (`torrent_handle.hpp:1322-1325`), which disconnects **all** peers across **all** WANs—destroying healthy `wan1` transfers when `wan0` goes `DOWN` (`T4-02`, `T3-10`).
  2. `alert_manager::m_mutex` (`std::recursive_mutex`, `aux_/alert_manager.hpp:111-114`) is held during `on_alert()` and `m_notify()`, forbidding `peer_connection_handle::disconnect()` from inside alert callbacks.
  3. `T1-F14-02` (`tests/e2e_full/tier1_features.sh:1388-1396`) and `T4-02` (`tests/e2e_full/tier4_scenarios.sh:182-184`) immediately run `ss -tnemp` after an interface disable/down event and assert **zero** peer sockets remain on that WAN's `fwmark`.
  4. `aux::peer_connection::local_endpoint()` (`aux_/peer_connection.hpp:463`) returns `m_local`, which may still be unspecified (`0.0.0.0` / `::`) while `pc.is_connecting()` is true.
  5. `LtQuarantineEnforcer` (`include/jumpup/verifier/verifier_lt.hpp:27-49`) updates `lt::ip_filter` and invokes a user-supplied `DisconnectPeerFn`. Without `engine` wiring `DisconnectPeerFn`, an already-connected corrupt peer (or a sibling connection on a second torrent in `T2-F15-04`) is not immediately closed (`T1-F15-03` at `tier1_features.sh:1545-1549`).
- **Solution:**
  - `TorrentEngine` constructs `lt::session(std::move(params), *io_ctx_)` on an engine-owned `lt::io_context` (`io_thread_`), following `session.hpp:140-154` teardown order (`work_guard_.reset()` → `lt::session_proxy proxy = ses_->abort()` → `ses_.reset()` → `io_thread_.join()` → destroy `proxy` → `io_ctx_.reset()`).
  - `TorrentEngine` registers `JumpUpSessionPlugin` via `ses_->add_extension(...)` (on a session constructed with `lt::session_params(sp)` so libtorrent's default `ut_metadata`, `ut_pex`, and `smart_ban` plugins remain intact for magnet resolution).
  - `disconnect_peers_on_wan(ifname, local_ips)` posts a task onto `*io_ctx_` (waiting up to a short bounded timeout, e.g., `250 ms`) to iterate live `JumpUpPeerPlugin` `peer_connection_handle`s on libtorrent's network thread—matching **both** `pc.local_endpoint().address()` in `local_ips` **and** `is_connecting()` remote endpoints mapped to `ifname` via `PeerScheduler` / `SteerPolicyBridge`—and calls `pc.disconnect(...)` immediately.
  - `LtQuarantineEnforcer`'s `DisconnectPeerFn` likewise posts onto `*io_ctx_` to disconnect all matching `pc.remote().address()` connections across every torrent.

### 1.3 Non-Metered Tracker & DHT Routing (`T1-F12-07`, `T4-03`)
- **Verified `libtorrent` 2.1.3 behavior:**
  - Empirical `python3-libtorrent` 2.1.3.0 probes (with `listen_interfaces = '127.0.0.1:17881,127.0.0.2:17882'`) confirmed `libtorrent` sends **both** UDP tracker announces and DHT queries out of **every** socket listed in `listen_interfaces` (`announce_entry.hpp:119`, `settings_pack.hpp:275-315`).
  - `src/steer/shim.cpp` hooks `connect()` and `bind()`, **not** `sendto()`.
  - `PeerScheduler::make_steer_resolver()` (`src/peer_sched/peer_sched.cpp:883-902`) currently constructs `PeerTarget{req.addr_str, req.port, fam, false}`, hardcoding `is_tracker_or_dht = false` for all `HookKind::Connect` calls and recording them in `conns_`.
  - Meanwhile, `T1-F12-07` (`tests/e2e_full/tier1_features.sh:905-991`) and `T4-03` (`tests/e2e_full/tier4_scenarios.sh:220-239`) colocate the HTTP tracker (`198.51.100.10:19030`), UDP tracker (`198.51.100.10:19031`), DHT node (`198.51.100.10:19068`), and peer seeder (`198.51.100.10:19050`) on the **exact same remote IP**, and assert zero tracker/DHT packets on metered `wan1`.
- **Solution (two-part):**
  1. **`build_listen_interfaces()`:** Omit `is_metered` WANs from `listen_interfaces` whenever at least one active, non-`outbound_only`, non-metered WAN exists (falling back to metered non-`outbound_only` WANs only if no non-metered WAN is active). Keep all active WAN IPs in `outgoing_interfaces` so `libtorrent` does not reject steered outgoing peer sockets with `peer_blocked_alert` (`invalid_local_interface`).
  2. **`TrackerEndpointSet` keyed by `(ip, port)`:** Populate `(ip, port)` pairs from `atp.trackers`, `handle.trackers()`, `cfg.general.dht_bootstrap_nodes`, and `atp.dht_nodes` (resolving hostnames via `getaddrinfo` outside the hook critical path). Wrap `PeerScheduler::make_steer_resolver()` in `TorrentEngine::make_steer_resolver()` so matching `(req.addr_str, req.port)` `HookKind::Connect` calls route via `PeerScheduler::select_interface_for_tracker_or_dht(fam)` instead of peer-weighted scheduling, while peer connections to `:19050` on the same IP fall through to normal `PeerScheduler` selection.

### 1.4 Hard `libtorrent` 2.1.3 Constraint on `outbound_only` `port=0` (`T2-F12-05`)
- **E2E Contract (`tests/e2e_full/tier2_boundaries.sh:609-636`):** Configures `[interfaces.wan0] enabled = true, outbound_only = true`, `[interfaces.wan1] enabled = false`, adds a torrent with HTTP tracker `http://198.51.100.10:19030/announce`, and asserts:
  - `tier2_boundaries.sh:632`: `assert len(client_entries) >= 1`
  - `tier2_boundaries.sh:633`: `assert all(int(e["port"]) == 0 for e in client_entries)`
- **Empirical Probes (`python3-libtorrent` 2.1.3.0):**
  - `listen_interfaces = ""`: `is_listening() == False`, **0** tracker announces sent (`settings_pack.hpp:309-314`: networking disabled completely).
  - `listen_interfaces = "127.0.0.1:16882"` + `enable_incoming_tcp = False` + `enable_incoming_utp = False` + `anonymous_mode = True`: tracker received `port=16882`.
  - `listen_interfaces = "127.0.0.1:0"` + `enable_incoming_tcp = False` + `enable_incoming_utp = False`: OS picked ephemeral port `43251`, tracker received `port=43251`.
  - `announce_port = 0`: falls back to listening port (`settings_pack.hpp:2163-2175`).
- **Disassembly Evidence (`/usr/lib/libtorrent-rasterbar.so.2.1`):**
  - `http_tracker_connection::start` (`0x23651e..0x23659a`) formats `tracker_request::listen_port` directly into `&peer_id=%s&port=%d...` (`0x704a48`).
  - `session_impl::queue_tracker_request` (`0x32a930..0x32ab20`):
    - Checks `settings.get_int(announce_port)` (`0x32a9c9`). If non-zero, uses it.
    - Otherwise looks up `listen_socket_t` (`0x32aa90..0x32ab20`): if null or `(flags & accept_incoming) == 0` (`0x32aaf0` / `0x32aac9`), executes **`mov $0x1,%eax`** (`listen_port = 1`).
    - Otherwise reads external/local port (`0x32aaf9..0x32ab11`), and if zero (`0x32ab15: test %ax,%ax`), executes **`mov $0x1,%edx; cmove %edx,%eax`** (`if (port == 0) port = 1;`).
- **Design Decision & Flagged Constraint:**
  - When mixed WANs exist (some `outbound_only = true`, some `false`), `engine` cleanly omits `outbound_only` WANs from `listen_interfaces`.
  - When **all** active WANs are `outbound_only = true`, `engine` sets `enable_incoming_tcp = false`, `enable_incoming_utp = false`, and `listen_interfaces = "<active_wan_ip>:0"` (so incoming peer connections are rejected and the configured `listen_port` `6881` is not advertised).
  - Per `RULES.md` §1.5 / Rule 5, `jumpup_engine` cannot satisfy `port=0` through `libtorrent` 2.1.3 `settings_pack` alone; `T2-F12-05`'s `int(e["port"]) == 0` assertion must either be revisited as a `libtorrent` 2.1.3 limitation or handled explicitly at the E2E/proxy layer later.

### 1.5 Per-WAN Byte Accounting, Pause/Resume Flags, Canonical IDs, & Diagnostics
- **Byte Accounting (`BwMeter`):** `bw_meter::IBwMeter::record_torrent_bytes(ifname, rx_delta, tx_delta)` (`src/bw_meter/bw_meter.cpp:335-359`) takes **incremental byte deltas**, not cumulative totals. Polling `get_peer_info()` every 500 ms would lose bytes from short-lived peers. Therefore `JumpUpPeerPlugin` maintains `last_rx_`/`last_tx_` per connection and flushes deltas in `tick()`, on periodic 500 ms `stats_poll_interval` posts, and in `on_disconnect()`.
- **Pause/Resume (`auto_managed`):** `libtorrent`'s `default_flags` include `auto_managed | paused` (`torrent_flags.hpp:309-312`), which causes libtorrent to auto-resume paused torrents. `TorrentEngine` clears `lt::torrent_flags::auto_managed` on add, `pause_torrent()`, `resume_torrent()`, and `set_all_wans_down_pause()`, and separates `user_paused` from `all_wans_down_paused_` so WAN recovery never resumes user-paused torrents (`T2-F19-05`, `T2-F21-04`).
- **Canonical Torrent IDs & `verified_bytes`:** Unify IDs on `verifier::info_hash_hex(h.info_hashes())` (`src/verifier/verifier_lt.cpp:26-34`, preferring 64-char v2 hex for v2/hybrid torrents, else 40-char v1 hex) across `Verifier`, `PieceScheduler`, `TorrentRecord`, and `TorrentTelemetrySnapshot::id`.
- **`active_peer_sockets()` (`T1-F20-02`):** Populate `diag::SocketDiagEntry` (`proto`, `state` `ESTAB`/`SYN-SENT`, `local_addr`, `remote_addr`, `fwmark`) from `get_peer_info()` + `wan_to_fwmark_` so `/api/v1/diagnostics` reports live peer sockets.
- **Wiring `LtQuarantineEnforcer` to `Verifier`:** `Verifier` (`include/jumpup/verifier/verifier.hpp:79-82`) accepts `IQuarantineEnforcer*` in its constructor only. If `Verifier` is constructed before `TorrentEngine`, the daemon/test can pass a delegating `IQuarantineEnforcer` wrapper bound to `TorrentEngine` on `start()` (or add an optional setter cleanly without breaking M2 tests).

---

## 2. Planned M3.2 File Changes

### New Files
| File | Purpose |
| :--- | :--- |
| `include/jumpup/engine/engine.hpp` | `TorrentEngine` (implementing `recovery_mgr::EngineControl` + `stats::IEngineStatsProvider`), `EngineDependencies`, `EngineOptions`, `TorrentAddResult` |
| `src/engine/session_plugin.hpp` | Internal declarations for `JumpUpSessionPlugin`, `JumpUpTorrentPlugin`, `JumpUpPeerPlugin` |
| `src/engine/session_plugin.cpp` | Per-torrent/per-peer plugin lifecycle, `BwMeter` delta flushing, `LtVerifierPeerPlugin` forwarding, and `io_context` peer disconnect registry |
| `src/engine/engine.cpp` | `TorrentEngine` implementation (`lt::session` + owned `io_context`, `add_torrent_base64`, `add_magnet`, pause/resume/remove, `build_listen_interfaces`, `TrackerEndpointSet`, `make_steer_resolver`, `EngineControl`, `IEngineStatsProvider`, `pump_loop`) |
| `cmake/engine.cmake` | Gated by `if(JUMPUP_HAS_ENGINE)`; defines `jumpup_engine` static library with zero `libnftables` linkage |
| `tests/unit/engine_tests.cmake` | Gated by `if(JUMPUP_HAS_ENGINE AND TARGET jumpup_engine)`; defines `jumpup_engine_tests` |
| `tests/unit/test_engine.cpp` | Real loopback `lt::session` unit/integration suite (`LifecycleStartStopIsIdempotentAndReportsVersion`, `AddTorrentBase64DownloadsAndVerifiesRealPayload`, `AddMagnetUriFetchesMetadataAndDownloads`, `PauseResumeRemoveAndErrorCases`, `QuarantineEnforcerDisconnectsAndBlocksCorruptPeer`, `RecoveryManagerEngineControlIntegration`, `TrackerAndDhtClassificationPrefersNonMeteredWan`, `StatsAggregatorEndToEndSnapshot`) |

### Modified Files
| File | Change |
| :--- | :--- |
| `CMakeLists.txt` | Include `cmake/engine.cmake` after `cmake/stats.cmake` |
| `tests/unit/CMakeLists.txt` | Include `engine_tests.cmake` after `m2_lt_tests.cmake` |

---

## 3. Planned Verification Checks (Post-Implementation)

1. **Dual Build Matrix:**
   - `JUMPUP_ENABLE_ENGINE=ON`, `JUMPUP_BUILD_TESTS=ON` (`jumpup_unit_tests`, `jumpup_m2_lt_tests`, `jumpup_engine_tests` via `ctest`).
   - `JUMPUP_ENABLE_ENGINE=OFF`, `JUMPUP_BUILD_TESTS=ON` (`jumpup_unit_tests` passes with `jumpup_engine` cleanly omitted).
2. **GPL (`libnftables`) Isolation Audit:**
   - `nm -u <build>/libjumpup_engine.a | grep -E 'nft_ctx_|nft_run_cmd'` → 0 matches.
   - `ldd <build>/tests/unit/jumpup_engine_tests | grep -i nftables` → 0 matches.
3. **Behavioral Verification:**
   - Real loopback `lt::session` payload download, BEP 3/52 hash verification, magnet metadata resolution (`ut_metadata`), corrupt peer quarantine & immediate disconnect, `RecoveryManager` `DOWN`→pause→`UP_HEALTHY`→reannounce lifecycle, `BwMeter` byte delta accounting, `(ip, port)` tracker/DHT vs. peer classification, and `StatsAggregator` telemetry snapshots.
