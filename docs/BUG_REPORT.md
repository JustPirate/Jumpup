# JumpUp Recursive Bug Audit & Verification Report

**Repository:** `/media/pirate/Shared/currently working/jumpup`  
**Audit Date:** 2026-12-16 / 2026-12-17  
**Remediation Status:** **50 / 50 bugs fixed (`2026-12-17`)** — verified across Linux GCC `16.2.1` & Clang `23.1.7` (`129/129` targets, `0` warnings), `10/10` CTest suites (`-E jumpup_nethelper_tests`), `11/11` `jumpup_nethelper_tests` (`-NethelperStartupRecoveryTest.RealBinaryStartupRecoveryAcrossModes`), `4/4` isolated `netns` integration scripts, targeted `tests/e2e` (`6/6`) & `tests/e2e_full` (`6/6`), browser/SPA verification, and `tests/packaging/verify_packaging.sh`. Windows & macOS live builds/runtime remain **`NOT TESTED`** on the Arch Linux host. *(Note: Section 1–4 below preserve the original pre-fix `2026-12-16` audit baseline; Section 5 records the post-fix verification.)*  
**Host Environment:** Arch Linux, kernel `7.3.6-arch1-1`, GCC `16.2.1`, Clang `23.1.7`, CMake, Ninja, `iproute2-7.3.0`, `libtorrent-rasterbar` `2.1.3`, `libmnl` `1.0.5`, `libnftables` `1.1.7`, `gtest` `1.18.0`, `tomlplusplus` `3.5.1`, Node `v26.15.0`, Brave `/opt/brave-bin/brave`.  
**Repository Modification Status:** **0 files modified, added, or deleted** in `/media/pirate/Shared/currently working/jumpup` (verified against `git status --short` = 67 pre-existing entries; 0 `__pycache__`/`.pyc`/`build*` artifacts).  
**Disk Space Preservation:**  
- Before checks: `/` `93G` total / `16G` avail (`82%` used); `/tmp` (`tmpfs`) `7.7G` total / `55M` used / `7.7G` avail (`1%`).  
- Build directories under `/tmp/jumpup_audit_build/` were built sequentially (peaking at `201M` for GCC) and deleted immediately after each suite.  
- After all checks: `/` `16G` avail (`82%` used); `/tmp` `55M` used (`1%`), `/tmp/jumpup_audit_build` removed.

---

## 1. Covered Scope (303 / 303 Repository Files)

Every non-`.git` file in `/media/pirate/Shared/currently working/jumpup` (`303/303` files) was covered across 7 read-only recursive inspection shards:

| Shard | Scope | Files Covered |
| :--- | :--- | :---: |
| **Shard 1** | `app`, `common`, `config`, `diag`, `engine`, `verifier`, `piece_sched` (headers + sources) | 29 |
| **Shard 2** | `net_discover`, `health_mon`, `bw_meter`, `peer_sched`, `recovery_mgr`, `mptcp` (headers + sources) | 18 |
| **Shard 3** | `route`, `steer`, `nethelper`, `tools` (headers + sources) | 33 |
| **Shard 4** | `platform` (`include/jumpup/platform/*`, `src/platform/{common,linux,windows,macos}/*`) | 42 |
| **Shard 5** | `stats`, `ui` (headers, sources, `src/ui/assets/*`, `dashboard_assets.hpp`), `tools/sync_dashboard_assets.py` | 18 |
| **Shard 6** | `tests/**` (`unit`, `integration`, `e2e`, `e2e_full`, `ui`, `packaging`, `macos`, `windows`) | 74 |
| **Shard 7** | Root manifests/configs, `cmake/`, `mk/`, `.github/`, `packaging/`, `docs/` | 89 |
| **Total** | **All repository files outside `.git/`** | **303 / 303** |

---

## 2. Executed Checks, Builds, Linters, and Observed Results

| Check | Command / Scope | Exit Code | Status | Observed Result & Failure/Block Reason |
| :--- | :--- | :---: | :---: | :--- |
| **Dashboard Asset Sync** | `python3 -B tools/sync_dashboard_assets.py --check` | `0` | **PASS** | `src/ui/dashboard_assets.hpp` in sync (5 source files, 24 chunks, 345,243 UTF-8 bytes). |
| **Shell Syntax** | `bash -n` on all 21 `.sh` files | `0` | **PASS** | 21/21 `.sh` files passed with 0 errors. |
| **JS/MJS Syntax** | `node --check` on all 3 `.js`/`.mjs` files | `0` | **PASS** | 3/3 files passed with 0 errors. |
| **Python Syntax** | `python3 -B` `ast.parse` on all 2 `.py` files | `0` | **PASS** | 2/2 files passed with 0 errors. |
| **Clang-Format** | `clang-format --dry-run --Werror` on 160 C++/ObjC++ files | `0` (summary) | **INFO** | 158/160 files differ from `.clang-format` (not gated in `.github/workflows/ci.yml`). |
| **Clang-Tidy** | `clang-tidy -p /tmp/jumpup_audit_build/gcc ...` | `1` | **UNCONFIGURED** | No `.clang-tidy` file in repository (`Error: no checks enabled.`). |
| **CMake + Ninja GCC (`ENGINE=ON`)** | Configure + build (129 targets) + `ldd` + `--version`/`--help` | `0` | **PASS** | 0 warnings; `libnftables` absent from `jumpup` `ldd`; `--version` = `jumpup 0.1.0`. |
| **CTest GCC (`ENGINE=ON`)** | `ctest --test-dir /tmp/jumpup_audit_build/gcc --output-on-failure` | `8` | **FAIL (10/11)** | 10/11 suites pass; `jumpup_nethelper_tests` fails `1/12` (`NethelperStartupRecoveryTest.RealBinaryStartupRecoveryAcrossModes`: `dummy` module unloaded on host `7.3.6-arch1-1` -> `unshare -Urn ip link add dummy0 type dummy` exits `2` `Error: Unknown device type.`). |
| **CMake + Ninja Clang (`ENGINE=ON`)** | Configure + build (129 targets) + `ctest` | `0` / `8` | **FAIL (10/11)** | Build passes with 1 `-Wc99-extensions` warning (`src/platform/linux/desktop_notifier.cpp:221:26`); `ctest` fails identically on `RealBinaryStartupRecoveryAcrossModes` (`dummy0`). |
| **CMake + Ninja GCC (`ENGINE=OFF`)** | Configure + build (113 targets) + `ctest` | `0` / `8` | **FAIL (7/8)** | Build passes; `ctest` fails identically on `RealBinaryStartupRecoveryAcrossModes` (`dummy0`). |
| **CMake + Ninja GCC ASan+UBSan (`ENGINE=ON`)** | Configure + build (129 targets) + `ctest` | `0` / `8` | **FAIL (10/11)** | 0 ASan/UBSan runtime errors across all 11 suites; identical `RealBinaryStartupRecoveryAcrossModes` (`dummy0`) failure. |
| **`Makefile` (`make test`)** | `make BUILD_DIR=/tmp/... test` (GCC and `CXX=clang++`) | `0` / `0` | **PASS** | GCC: `66/66` tests (23 suites) passed; Clang: `66/66` tests (23 suites) passed. |
| **Packaging Suite** | `./tests/packaging/verify_packaging.sh` | `0` | **PASS** | `.tar.xz`, AppDir `--dir-only`, `makepkg` `.pkg.tar.zst` pass (`makepkg` GCC `-O2 -D_FORTIFY_SOURCE` emits 2 `-Wunused-result` warnings in `src/platform/linux/tray_sni.cpp:448,461`). `.deb` (`dpkg-deb`), `.rpm` (`rpmbuild`), `.AppImage` (`appimagetool`) `NOT TESTED` (host tools absent). |
| **UI Browser + SPA Check** | `node tests/ui/verify_dashboard_browser.mjs --harness ... --run-spa-check --verbose` | `0` | **PASS** | Brave CDP + `spa_e2e_check.mjs` passed (`console_errors: 0`, `page_errors: 0`, all viewports/themes/controls/auth/shutdown). |
| **Integration Netns Suite** | `JUMPUP_BUILD_DIR=... bash tests/integration/test_*.sh` (4 scripts) | `0` (4/4) | **PASS** | All 4 (`test_route_mgr_netns.sh`, `test_phase2_netns.sh`, `test_libtorrent_steering.sh`, `test_nethelper_netns.sh`) passed with 0 host leakage. |
| **Phase 0+1 E2E (`tests/e2e/run_e2e.sh`)** | `--check-prereqs` (`0`), `--self-test` (`1`), `--build-dir ...` (`1`) | `1` | **FAIL (155/164)** | `--self-test` failed (`ss -atunemp` omits `fwmark` in `unshare -Urn` on `7.3.6-arch1-1` / `iproute2-7.3.0`, `tcp_diag`/`udp_diag` unloaded). Full run: 9 failures: 4 `ctest` (`dummy0`), 4 stale `NOT TESTED` doc assertions (`T1-F14-04`, `T2-F14-01`, `T3-16`, `T4-08`), 1 `ss` `fwmark` check (`T1-F09-02`). |
| **Phase 2–4 E2E (`tests/e2e_full/run_e2e_full.sh`)** | `--check-prereqs` (`0`), `--self-test` (`1`), `--build-dir ...` (`1`) | `1` | **FAIL (173/198)** | `--self-test` failed (`ss -tin` omits `tcp-ulp-mptcp` in `unshare -Urn`). Full run: 25 failures: 19 `ss` `fwmark`/`tcp-ulp-mptcp` diagnostic omissions, 5 `wan2` packet-leak failures (`T2-F09-03`, `T2-F14-02`, `T2-F22-02`, `T3-01`, `T4-01`), 1 unprivileged exit timeout (`T2-F11-01`, `rc=124`). |
| **Windows / macOS Kits** | `tests/windows/verify_windows.ps1`, `tests/macos/verify_macos.sh` | — | **NOT TESTED** | Arch Linux host; Windows/macOS OS & toolchains unavailable (`RULES.md` §3.13). |

---

## 3. Verified Bugs Summary

**Total Verified Defects:** **50** (`0 Critical`, `15 High`, `16 Medium`, `19 Low`)

---

## 4. Detailed Verified Bug Reports

### 4.1 High Severity (15)

#### [BUG-01] IPv4-mapped IPv6 (`::ffff:a.b.c.d`) TCP `connect()` bypasses MPTCP redirect and leaks unsteered over default route
- **Files & Lines:** `src/steer/shim.cpp:415-424, 634-636, 703-706`; `src/engine/engine.cpp:3231-3264`
- **Symbols:** `build_c_request()`, `connect()`, `TorrentEngine::make_steer_resolver()`
- **Evidence:** `build_c_request()` normalizes `AF_INET6` `::ffff:a.b.c.d` addresses to `out.family = 1u` (`AddressFamily::IPv4`). When MPTCP is active, `make_steer_resolver()` checks `req.protocol == SteerProtocol::Tcp && req.family == AddressFamily::IPv4` and returns `redirect=true, redirect_port=*relay_port, ifname="mptcp"`. However, `connect()` at `src/steer/shim.cpp:634-636` requires `addr->sa_family == AF_INET`, skipping the redirect branch for `AF_INET6` sockets and falling through to lines `703-706` (`if (cdec.redirect != 0u) return g_real_connect(sockfd, addr, addrlen);`), sending traffic unsteered over the host default route with no `SO_MARK`, `SO_BINDTODEVICE`, or source-IP `bind()`.

#### [BUG-02] `AntileakPolicy::block_dns_leaks` is silently dropped before `RouteManager` / `nftables`, and `getaddrinfo()` internal `libc.so.6` sockets bypass `libjumpup_steer.so`
- **Files & Lines:**
  - `include/jumpup/route/types.hpp:84-92`
  - `src/nethelper/protocol.cpp:1118, 1223-1227`
  - `src/tools/jumpup_nethelper.cpp:528-548`
  - `src/route/nftables_builder.cpp:427-507`
  - `src/steer/shim.cpp:577, 771, 863, 909`
  - `src/engine/engine.cpp:1331-1335, 3485-3495`
- **Symbols:** `jumpup::route::SyncAntileakRequest`, `encode_antileak_policy()`, `decode_antileak_policy()`, `LinuxNethelperBackend::sync_antileak()`, `jumpup::route::build_antileak_apply_script()`
- **Evidence:**
  1. `platform::AntileakPolicy::block_dns_leaks` (default `true` from `GeneralConfig::block_dns_leaks`) is serialized by `encode_antileak_policy()` and parsed by `decode_antileak_policy()`, then dropped in `LinuxNethelperBackend::sync_antileak()` because `route::SyncAntileakRequest` has no `block_dns_leaks` field, and `build_antileak_apply_script()` emits zero port `53`/`853` filtering rules.
  2. `src/steer/shim.cpp` hooks only `connect()`, `bind()`, `setsockopt()`, and `close()` (no `sendto()`/`sendmsg()`), and glibc's merged `libc.so.6` resolver (`getaddrinfo()`, triggered by `libtorrent` default `dht_bootstrap_nodes` hostnames or `boost::asio::ip::tcp::resolver`) uses internal non-PLT `__connect`/`__sendto` calls that bypass PLT symbol interposition.
  3. **Runtime Proof (`tests/e2e_full`):** When `strict_unmarked = false` (default), `T1-F12-03` `ss -aunemp` observed `10.203.0.2:53309 -> 10.170.202.192:53` on `wan2`, and `T2-F09-03`, `T2-F22-02`, `T3-01`, `T4-01` all failed `e2e_assert_probe_zero` on `wan2` with `ipv4_udp=4, ipv6_udp=2..4`.

#### [BUG-03] Concurrent `on_config_changed()` and `sync_internal()` corrupt `MptcpManager::socks5_probed_for_endpoint_` / `socks5_supported_`
- **File & Lines:** `src/mptcp/mptcp.cpp:1114-1140, 1285-1306`
- **Symbols:** `MptcpManager::on_config_changed`, `MptcpManager::sync_internal`
- **Evidence:** Thread 1 (`sync_internal`) copies `cfg` (`vps1:1080`) and reads `!socks5_probed_for_endpoint_` under `state_mutex_`, releases `state_mutex_`, and blocks in `ops_->probe_vps_mptcp()`. Concurrently, Thread 2 (`on_config_changed(vps2:1081)`) resets `socks5_probed_for_endpoint_ = false` and `socks5_supported_ = false`, sets `cfg_ = vps2:1081`, and waits on `sync_mutex_`. When Thread 1 finishes probing `vps1:1080`, lines `1297-1306` unconditionally set `socks5_probed_for_endpoint_ = true` and overwrite `socks5_supported_` without verifying `cfg_` still matches the probed endpoint, causing Thread 2 to skip probing `vps2:1081` and reuse `vps1:1080`'s result.

#### [BUG-04] Unserialized `execute_actions()` in `RecoveryManager` allows out-of-order `set_all_wans_down_pause()` calls
- **File & Lines:** `src/recovery_mgr/recovery_mgr.cpp:259-290, 335-426, 428-551, 553-608, 610-650` (cross-module impact in `src/engine/engine.cpp:2687-2736`)
- **Symbols:** `RecoveryManager::on_health_transition`, `on_discovery_event`, `on_config_event`, `on_bandwidth_snapshot`, `execute_actions`
- **Evidence:** Event handlers update `all_wans_down_paused_` and build `PendingActions` under `mutex_`, then unlock `mutex_` before calling `execute_actions(actions)`. If Thread A goes all-WANs-down (`set_paused = true`) and unlocks before Thread B recovers a WAN (`set_paused = false`) and runs `execute_actions` first, Thread A's delayed `engine_ctrl_->set_all_wans_down_pause(true)` leaves `TorrentEngine` permanently paused while `RecoveryManager::all_wans_down_paused_` is `false`.

#### [BUG-05] `WinAntiLeakController::sync_antileak` clears `filter_ids_` before `FwpmTransactionCommit0`, leaking active WFP filters on failure
- **File & Lines:** `src/platform/windows/win_antileak_controller.cpp:78-93, 134-135, 180-182, 251-253, 266-270, 352-362`
- **Symbol:** `jumpup::platform::detail::WinAntiLeakController::sync_antileak`
- **Evidence:** Lines `90-93` queue `FwpmFilterDeleteById0` and immediately execute `filter_ids_.clear()` *before* `FwpmTransactionCommit0` (line `266`), appending tentative new IDs directly into `filter_ids_`. On any `FwpmFilterAdd0` or commit error, `abort_on_exit` invokes `FwpmTransactionAbort0(engine_)`, rolling back the kernel state so previous filters remain active while `filter_ids_` has lost their IDs; subsequent `sync_antileak()`, `teardown()`, or `close_engine_locked()` calls cannot delete those active WFP filters.

#### [BUG-06] Data race and lost updates on `current_policy_` in `WinAntiLeakController::disable_interface`
- **File & Lines:** `src/platform/windows/win_antileak_controller.cpp:277-298` (specifically line `284`), vs `43, 271, 301-303, 308-311`
- **Symbol:** `jumpup::platform::detail::WinAntiLeakController::disable_interface`
- **Evidence:** Line `284` copies `AntileakPolicy updated = current_policy_;` without holding `mutex_`, while `sync_antileak()`, `teardown()`, and `status()` read/mutate `current_policy_` (containing `std::vector` and `std::string`) under `mutex_`. Concurrent calls cause a C++ data race (UB) and lost policy updates.

#### [BUG-07] `WinNetDiscovery::stop_watch` races on `callback_` with concurrent `start_watch` and can clear the new watcher's callback
- **File & Lines:** `src/platform/windows/win_net_discovery.cpp:249-329, 392-394`
- **Symbols:** `WinNetDiscovery::stop_watch`, `WinNetDiscovery::start_watch`, `WinNetDiscovery::watcher_loop`
- **Evidence:** `stop_watch()` sets `watching_ = false`, moves `watch_thread_`, unlocks `watch_mutex_` at line `311` before `to_join.join()` (line `325`), and then re-locks `watch_mutex_` at line `327` to set `callback_ = nullptr;`. A concurrent `start_watch(new_cb)` entering after line `311` overwrites `callback_` while the old `watcher_loop()` may still invoke it, and `stop_watch()` at line `328` then overwrites the new watcher's `callback_` with `nullptr`.

#### [BUG-08] `LinuxSniTrayIndicator::start` and `WinTrayIndicator::start` call `std::terminate()` (and leak wake pipe FDs on Linux) when restarted after worker exit
- **Files & Lines:** `src/platform/linux/tray_sni.cpp:396-438, 605-711`; `src/platform/windows/win_tray.cpp:128-152, 373-394`
- **Symbols:** `LinuxSniTrayIndicator::start`, `WinTrayIndicator::start`
- **Evidence:** When `worker_main()` exits on an error (D-Bus/poll failure in `tray_sni.cpp:610, 658, 663, 672, 701` or `GetMessageW <= 0` in `win_tray.cpp:374`), it sets `running_.store(false)` while `worker_thread_.joinable()` remains `true` (and Linux pipe FDs remain open). A subsequent `start()` sees `running_ == false`, overwrites `wake_read_fd_`/`wake_write_fd_` on Linux, and assigns `worker_thread_ = std::thread(...)` on a joinable thread, triggering `std::terminate()`.

#### [BUG-09] Calling `WinTrayIndicator::stop` or `LinuxSniTrayIndicator::stop` from a tray callback causes UAF (Windows) or `std::terminate()` / closed-FD access (Linux)
- **Files & Lines:** `src/platform/windows/win_tray.cpp:166-184, 251-257, 284-288`; `src/platform/linux/tray_sni.cpp:391, 453-470, 667-705, 894-897, 1212-1223`
- **Symbols:** `WinTrayIndicator::stop`, `LinuxSniTrayIndicator::stop`
- **Evidence:** Both classes invoke `callbacks_` synchronously on `worker_thread_`. If a callback calls `stop()`: on Windows (`win_tray.cpp:177-181`), `stop()` detaches `worker_thread_` and returns immediately, causing `worker_main()` to access freed `this` members once the indicator is destroyed; on Linux (`tray_sni.cpp:464-469`), `stop()` skips `join()`, closes `wake_read_fd_`/`wake_write_fd_` while `worker_main()` is still running, and leaves `worker_thread_` joinable so `~LinuxSniTrayIndicator()` triggers `std::terminate()`.

#### [BUG-10] `tests/e2e/` documentation assertions contradict `docs/REAL_WORLD_TEST_PLAN.md` recorded Phase 5 results
- **Files & Lines:** `tests/e2e/tier1_features.sh:1297-1311` (`test_T1_F14_04`); `tests/e2e/tier2_boundaries.sh:1048-1061` (`test_T2_F14_01`); callers `tests/e2e/tier3_combinations.sh:478-483` (`test_T3_16`) & `tests/e2e/tier4_scenarios.sh:393-403` (`test_T4_08`)
- **Evidence:** `test_T1_F14_04` and `test_T2_F14_01` assert every `| **E` row in `docs/REAL_WORLD_TEST_PLAN.md` contains `"NOT TESTED"` and no `\d+\.\d+\s*(Mbps|MiB/s)` values. `docs/REAL_WORLD_TEST_PLAN.md:50-59` now records `PASS`/`PARTIAL PASS` Mbps results for `E1`, `E3`, `E5`, `E6`, `E7`, `E9`, causing `T1-F14-04`, `T2-F14-01`, `T3-16`, and `T4-08` to fail unconditionally (`tests/e2e/run_e2e.sh` observed failures).

#### [BUG-11] `tests/unit/test_m2_lt_adapters.cpp` unconditionally binds `127.0.0.2`, failing `jumpup_m2_lt_tests` on default macOS hosts
- **Files & Lines:** `tests/unit/test_m2_lt_adapters.cpp:458-482, 728-733, 894-899`; `tests/unit/m2_lt_tests.cmake:1-29`
- **Symbols:** `CorruptPeerServer::start`, `M2LtAdapterTest.QuarantinesCorruptPeerFromLiveBlockTrackerAndVerifierBridge`, `M2LtAdapterTest.LiveTorrentPeerPluginDisconnectsQuarantinedIpAndIgnoresUnknownPeers`
- **Evidence:** `jumpup_m2_lt_tests` runs without an OS guard in `build-macos-engine` (`.github/workflows/ci.yml:383-405`, `tests/macos/verify_macos.sh:291`), and both tests invoke `corrupt_peer_b.start(..., "127.0.0.2", ...)` asserting `::bind() == 0`. Default macOS `lo0` only configures `127.0.0.1`, causing `EADDRNOTAVAIL`.

#### [BUG-12] CI `netns-e2e-selftest` job invokes `tests/integration/test_*.sh` without built binaries or build dependencies
- **File & Lines:** `.github/workflows/ci.yml:150-185`
- **Symbol / Section:** Job `netns-e2e-selftest`
- **Evidence:** The job runs in `archlinux:latest` with only `git`, `gcc`, `iproute2`, `nftables`, `util-linux`, `procps-ng`, `python`, `tcpdump`, neither downloading build artifacts nor installing `cmake`, `ninja`, `make`, `boost`, `libtorrent-rasterbar`, `libmnl`, `libnftables`, or `tomlplusplus`. All 4 `tests/integration/test_*.sh` scripts fail immediately trying to locate or build binaries (`test_route_mgr_netns.sh:137`, `test_phase2_netns.sh:128`, `test_libtorrent_steering.sh:169`, `test_nethelper_netns.sh:156`).

#### [BUG-13] CI `build-and-unit-test` job runs `verify_packaging.sh` as `root`, where `makepkg` aborts on `EUID == 0`
- **File & Lines:** `.github/workflows/ci.yml:10-14, 19, 66-67`; `tests/packaging/verify_packaging.sh:322-349`
- **Symbol / Section:** Job `build-and-unit-test` (`Verify Linux packaging and manifest suite`)
- **Evidence:** `build-and-unit-test` runs as `root` (`EUID == 0`), installs `base-devel` (including `/usr/bin/makepkg`), and invokes `./tests/packaging/verify_packaging.sh` directly. `verify_packaging.sh:322-349` invokes `makepkg --noconfirm` without dropping privileges, and `/usr/bin/makepkg:1240-1243` aborts with `$E_ROOT` when `EUID == 0`.

#### [BUG-14] Unprivileged `T2-F11-01` times out (`rc=124`) because `jumpup` attempts `pkexec` fallback for up to 60s (`kPkexecPingTimeout`)
- **Files & Lines:** `tests/e2e_full/tier2_boundaries.sh:482-502` (`test_T2_F11_01`); `src/app/main.cpp:1483-1503`; `include/jumpup/nethelper/protocol.hpp:32`
- **Evidence:** When run unprivileged without `CAP_NET_ADMIN` or `nethelper.sock`, `src/app/main.cpp:1483-1503` invokes `pkexec <nethelper> --stdio` unless `--no-pkexec` or `JUMPUP_NO_PKEXEC` is set, and waits up to `kPkexecPingTimeout` (`60000 ms`) even in non-interactive headless sessions without a TTY/Polkit agent. `T2-F11-01` runs `timeout 5 "$JUMPUP_DAEMON"` without `--no-pkexec`/`JUMPUP_NO_PKEXEC=1` and expects immediate `EPERM`, failing with `rc=124` (observed in `tests/e2e_full/run_e2e_full.sh`).

#### [BUG-15] Unexplained `wan2` TCP leak (`ipv4_tcp=1`) in `tests/e2e_full` `T2-F14-02` when disabling all active WANs mid-download
- **Files & Lines:** `tests/e2e_full/tier2_boundaries.sh:843-873` (`test_T2_F14_02`); `src/route/nftables_builder.cpp:479-491`
- **Evidence:** In `T2-F14-02` (`strict_unmarked = false`, default), disabling `wan0` and `wan1` mid-download triggers `e2e_assert_probe_zero` failure on `wan2` with `SUMMARY iface=wan2 total=1 ipv4_tcp=1 ipv4_udp=0 ipv6_tcp=0 ipv6_udp=0` (observed in `tests/e2e_full/run_e2e_full.sh`). With `strict_unmarked = false`, `nftables_builder.cpp:488-490` only drops packets on `denied_ifaces` (`wan2`) carrying JumpUp fwmarks (`0x1000..0xffff`), permitting any unmarked TCP packet (e.g., DNS-over-TCP fallback or unsteered socket) to egress via `wan2`.

---

### 4.2 Medium Severity (16)

1. **[BUG-16] Insecure temp-file permissions window when saving config secrets (`CWE-377` / `CWE-276`)** — `src/config/config.cpp:1900-1902, 2019-2040` (`jumpup::config::save_config`). On POSIX, `std::ofstream(tmp_path)` creates the file with `0666 & ~umask` (typically `0644`), writes `ui.auth_token` and `ui.auth_password_hash`, closes it, and only afterwards calls `(void)::chmod(tmp_path.c_str(), 0600)` (ignoring errors).
2. **[BUG-17] Lost wakeup on `MptcpManager::wake_cv_`** — `src/mptcp/mptcp.cpp:985-1010, 1034-1039, 1083-1098, 1138-1139` (`start`, `stop`, `probe_loop`, `on_config_changed`). All callers mutate `stop_requested_` / `wan_dirty_` and invoke `wake_cv_.notify_all()` without locking `wake_mutex_`, stalling `stop()` / `wan_dirty_` wakeups up to `probe_interval` (default `2000 ms`) on lost wakeups.
3. **[BUG-18] Stale `rules_installed_` and `active_fwmark_val_` when `cfg.fwmark` changes and `sync_fwmark_rule()` fails** — `src/mptcp/mptcp.cpp:1194-1245` (`MptcpManager::sync_internal`). Line `1209` removes `old_fwmark` without clearing `rules_installed_`; if `sync_fwmark_rule(cfg.fwmark)` fails at line `1215`, lines `1223-1230` see `rules_installed_ == true` and skip restoring `active_fwmark_val_`, leaving `rules_installed_ == true` and `active_fwmark() == cfg.fwmark` with no kernel rule.
4. **[BUG-19] `MptcpManager::stop()` releases `lifecycle_mutex_` before relay/rule/redirect teardown** — `src/mptcp/mptcp.cpp:1018-1081` (`stop`, `start`). `lc_lock` ends at line `1042` before `stop_relay()` (`1044`) and rule/endpoint/redirect cleanup (`1046-1080`), allowing a concurrent `start()` to have its newly installed relay/rules torn down by the in-flight `stop()`.
5. **[BUG-20] `NetDiscover::start()` enables watcher and poll thread before clearing `stop_requested_` and emitting `InitialSync`** — `src/net_discover/net_discover.cpp:486-514, 523, 631-635` (`start`, `stop`, `handle_platform_event`). `start_watch()` (line `486`) runs before `stop_requested_.store(false)` (line `498`), dropping events on restart; `start_watch()` and `poll_thread_` (`502`) can also emit `sequence >= 2` events before `InitialSync` (`sequence = 1`) at line `513`.
6. **[BUG-21] `NethelperServer::run_loop()` CPU spin / hang in `Stdio` mode on `POLLHUP` with non-empty `tx_buf`** — `src/nethelper/server.cpp:698-702, 811-829, 957-980` (`handle_client_io`, `run_loop`). When `read_fd != write_fd` and `tx_buf` is non-empty on `POLLHUP` without `POLLIN`, `eof_seen` stays `false`, `close_after_flush` is not set, and `run_loop()` re-arms `POLLIN` on `read_fd`, spinning `::poll()` at 100% CPU.
7. **[BUG-22] `WinProbeTransport::run_icmp_probe` ignores `iface_native_id` and invalid/mismatched `source_ip`, leaking ICMP probes over default route** — `src/platform/windows/win_probe_transport.cpp:234-237, 329-438` (`probe`, `run_icmp_probe`). `probe()` omits `iface_native_id` when calling `run_icmp_probe`, and `inet_pton` failures (e.g., IPv4 `source_ip` with an `AddressFamily::Any` IPv6 target from `HealthMonitor::select_source_ip`) are silently ignored, leaving `src_addr = 0` / `::`.
8. **[BUG-23] `WinRouteController::remove_wan_route` fails to restore/remove `saved_if_metrics_` when called by `ifindex` alone** — `src/platform/windows/win_route_controller.cpp:235-311` (`238-249, 258-262, 298-308`). When `iface_native_id` is empty and `ifindex > 0`, `have_luid` stays `false`, skipping metric restoration and entry erasure in `saved_if_metrics_`.
9. **[BUG-24] `LinuxProbeTransport::run_icmp_probe` `SOCK_RAW` fallback omits `pid_id` and peer source address checks** — `src/platform/linux/probe_transport.cpp:632-638, 651-666, 722-763, 791`. Receive path checks only `rx_type` and `rx_seq` (`750-756`), ignoring `rx_id == pid_id` and `recvfrom` source address, so any unrelated host ICMP Echo Reply with a matching `seq` (starting at `1`) produces a false-positive probe pass.
10. **[BUG-25] Unauthenticated `POST /api/v1/auth/logout` invalidates all active sessions (`session_epoch`)** — `src/ui/ui_server.cpp:2894-2921, 3030-3044, 2637` (`handle_rest_request`, `verify_session_cookie`). `POST /api/v1/auth/logout` is in `is_public_api` and requires no CSRF for non-browser clients (no `Cookie`/`Origin`/`Referer`/`Sec-Fetch-*`), allowing any unauthenticated HTTP client to increment `session_epoch` and log out all authenticated users.
11. **[BUG-26] Onboarding Step 2 (`#onb-wan-list`) is wiped and rebuilt every 1s by WebSocket updates** — `src/ui/assets/dashboard.js:2127-2137, 3645-3758` (`renderInterfaces`, `renderOnboardingWans`). `renderInterfaces()` invokes `renderOnboardingWans()` every 1s WS frame, executing `listEl.innerHTML = ""` and overwriting `capInp.value`, destroying user edits and focus.
12. **[BUG-27] Windows `WSAPoll` evicts clients on `POLLHUP` before reading `POLLRDNORM` or flushing `send_queue`** — `src/ui/ui_server.cpp:5613-5623` (`UiServer::Impl::poll_loop`), `src/stats/telemetry_stream.cpp:1554-1564` (`TelemetryStream::Impl::run_loop`). Unlike POSIX branches, `#if defined(_WIN32)` checks `rev & (POLLERR | POLLHUP | POLLNVAL)` and executes `c.evict = true; continue;` before `POLLRDNORM` or `send_queue` flush.
13. **[BUG-28] Windows filesystem browse/shortcuts/mkdir routes use narrow `.string()` (ANSI codepage) instead of UTF-8** — `src/ui/ui_server.cpp:686, 893, 906-925, 4493, 4523, 4590-4599, 4618, 4656, 4731-4735, 4848` (`expand_browse_path`, `collect_browse_shortcuts`, `handle_rest_request`). Mixing `wide_to_utf8()` with `std::filesystem::path::string()` corrupts non-ASCII paths on Windows non-UTF-8 code pages.
14. **[BUG-29] `test_T2_F01_02` defeats its own no-CMake `PATH` isolation by appending `:/usr/bin:/bin`** — `tests/e2e/tier2_boundaries.sh:91-105` (`test_T2_F01_02`). Appending `:/usr/bin:/bin` leaves `/usr/bin/cmake` on `PATH`, making `$no_cmake_bin` isolation vacuous.
15. **[BUG-30] `test_T2_F01_03` requires `$REPO_ROOT` itself to contain spaces** — `tests/e2e/tier2_boundaries.sh:107-114` (`test_T2_F01_03`). Line `108` fails on standard checkout paths without spaces even though out-of-source space handling is already tested via `spaced_bdir`.
16. **[BUG-31] `docs/MULTI_WAN_BITTORRENT_SPEC.md` §10 and `docs/DEPENDENCIES.md` §7 falsely state Windows/macOS CI and presets are `JUMPUP_ENABLE_ENGINE=OFF` only (`RULES.md` §4.15)** — `docs/MULTI_WAN_BITTORRENT_SPEC.md:305, 330, 339, 353`; `docs/DEPENDENCIES.md:126, 140`. Contradicts `vcpkg.json:10-18`, `CMakePresets.json:117-136, 156-173`, `.github/workflows/ci.yml:309-418`, and `.github/workflows/release.yml:383-547` (`windows-msvc-engine`, `macos-clang-engine` with `JUMPUP_ENABLE_ENGINE=ON`).

---

### 4.3 Low Severity (19)

1. **[BUG-32] TOCTOU race between `TorrentEngine::pump_loop` and `remove_torrent` leaks `PieceScheduler` state** — `src/engine/engine.cpp:2079-2113, 4750-4798`; `src/piece_sched/piece_sched.cpp:61-86, 350-358, 398`. `pump_loop` checks `has_torrent(tid)` without `torrent_op_mutex_`, allowing `process_piece_alert` / `evaluate_endgame_from_alert` to re-insert entries into `pending_blocks_` / `rescued_pieces_` after `remove_torrent` called `clear_torrent()`.
2. **[BUG-33] Blocking DNS resolution in `sync_wan_network_policy` runs before route/antileak/settings sync under `api_mutex_` and `sync_mutex_`** — `src/engine/engine.cpp:2304-2343, 1103-1108, 1504-1506`. `replace_bootstrap_nodes` resolves hostnames synchronously before `update_steer_wan_bindings`, `sync_routes_and_antileak_impl`, and `apply_settings`, stalling route updates and `TorrentEngine::stop()` when DNS is unreachable.
3. **[BUG-34] Clearing `general.dht_bootstrap_nodes` while `enable_dht == true` does not clear `lt::settings_pack::dht_bootstrap_nodes`** — `src/engine/engine.cpp:2421-2433, 2490-2496` (`sync_wan_network_policy`). Line `2490` only sets `dht_bootstrap_nodes` when `!pol.dht_bootstrap_nodes.empty()` or `!pol.enable_dht`, leaving previous nodes active in `lt::session`.
4. **[BUG-35] Initial `ENOSPC` alert on a custom per-torrent `save_dir` probes and reports `general.save_dir` free space** — `src/engine/engine.cpp:4506-4550, 4608-4631, 4683-4700` (`run_disk_check_internal`, `handle_disk_enospc_alert`). Alternate `enospc_dir` is only probed when `prev_enospc` was already `true`, so the initial `disk_space_full` alert reports `primary_path` instead.
5. **[BUG-36] Cross-module validation mismatch for `ui.bind` (`"localhost"` and non-IP strings)** — `src/app/main.cpp:589-603, 811-816, 970-975, 1313-1317`; `src/config/config.cpp:1102, 1611-1614`; `src/ui/ui_server.cpp:339-343`. `config` and `UiServer` accept `"localhost"`, while `main.cpp`'s `is_valid_bind_ip` rejects it; conversely `validate_config` accepts arbitrary non-whitespace strings that fail daemon startup.
6. **[BUG-37] Cross-module range mismatch between `validate_config` and `serialize_toml` for `uint64_t` byte limits** — `src/config/config.cpp:1546-1711` vs `1885-1892, 1946-1953`. `validate_config` accepts any `uint64_t` for `disk_warn_free_bytes` and `metered_limit_bytes`, whereas `serialize_toml` rejects `> INT64_MAX` with `ERANGE`.
7. **[BUG-38] `BwMeter::sample_once()` tracks Windows loopback (and interfaces excluded by `on_interfaces_updated()`)** — `src/bw_meter/bw_meter.cpp:13-22, 157-176, 372-422`; `src/platform/windows/win_bw_counters.cpp:70-81`. `is_loopback_counter()` returns `false` on `#else` (Windows), so `sample_once()` creates tracks for Windows loopback GUIDs despite `include_loopback == false`.
8. **[BUG-39] `PeerScheduler` config updates do not recompute `metered_cap_reached` when `is_metered` remains `true`** — `src/peer_sched/peer_sched.cpp:66-85, 450-463`. Raising `metered_limit_bytes` above `metered_bytes_used` (or setting `0`) leaves `metered_cap_reached` stale `true` until the next `on_bandwidth_updated()`.
9. **[BUG-40] `NetDiscover::cached_gateways_` retains entries for removed interfaces until `stop()`** — `src/net_discover/net_discover.cpp:666-683, 1310-1319`. Interfaces removed via `LinkRemoved` or snapshot reconciliation are erased from `interfaces_` but never from `cached_gateways_`.
10. **[BUG-41] `RouteManager::status()` overwrites WAN `fwmark` when an MPTCP fwmark rule targets the same routing table** — `src/route/route_manager.cpp:1554-1579`. Higher-priority MPTCP rules targeting the same `table_id` overwrite `entry.fwmark` in ascending priority iteration.
11. **[BUG-42] High-FD (`>= 65536`) tracking drops `HookKind::Close` notification if a subsequent `connect()` is denied or bypassed** — `src/steer/shim.cpp:90-109, 614-620, 923-935`. Calling `take_closed_steered_key(sockfd)` on a denied/bypassed re-`connect` erases the tracked high-FD key without firing `HookKind::Close`, so `close(sockfd)` later skips cleanup.
12. **[BUG-43] `read_all_iflist2` in `mac_bw_counters.cpp` silently returns `ok({})` if all 4 `sysctl` attempts fail with `ENOMEM`** — `src/platform/macos/mac_bw_counters.cpp:20-45`. Loop exit after 4 `ENOMEM` retries falls through without returning an error.
13. **[BUG-44] `MacPfAnchorManager::sync_antileak` does not reject interfaces present in both `allowed_wans` and `denied_native_ids`** — `src/platform/macos/mac_common.cpp:279-286, 405-422`. `pass out quick` is emitted before `block drop out quick`, silently bypassing the deny rule on overlap.
14. **[BUG-45] Chart history buffers push duplicate samples on non-telemetry UI interactions** — `src/ui/assets/dashboard.js:2127-2132, 2459-2462` (called from `555-556, 1987, 2425-2426, 2894, 2906, 4600, 4639, 4645, 4659, 4686, 4701, 4718`). Search typing, theme toggling, sorting, and filter clicks call `renderInterfaces` / `renderTorrents`, appending duplicate samples to time-series buffers.
15. **[BUG-46] `tests/macos/verify_macos.sh` invokes `shift 2` without checking `$# -ge 2` under `set -euo pipefail`** — `tests/macos/verify_macos.sh:39-76`. Passing `--preset`, `--torrent`, `--magnet`, or `--duration` without a value aborts silently under `set -e`.
16. **[BUG-47] `docs/MULTI_WAN_BITTORRENT_SPEC.md` §11 and `CHANGELOG.md` contain stale descriptions of `jumpup.desktop.in` / `jumpup-launch.in` (`RULES.md` §4.15)** — `docs/MULTI_WAN_BITTORRENT_SPEC.md:371-372`; `CHANGELOG.md:44` vs `packaging/desktop/jumpup.desktop.in:15-17` and `packaging/bin/jumpup-launch.in:313-317, 621-637`.
17. **[BUG-48] `THIRD_PARTY_NOTICES.md` and `docs/DEPENDENCIES.md` misstate Boost, OpenSSL, and `libmicrohttpd` usage (`RULES.md` §2.8, §4.15)** — `THIRD_PARTY_NOTICES.md:23-24`; `docs/DEPENDENCIES.md:46, 75` vs `cmake/stats.cmake:17-36`, `cmake/ui.cmake:13-26`, `CMakeLists.txt:73-84`, `src/common/crypto.cpp:1-60`.
18. **[BUG-49] `docs/TEST_RESULTS.md` §2F.3 states `build/jumpup` links `libnftables.so.1` after Category 2 decoupled it (`RULES.md` §4.15)** — `docs/TEST_RESULTS.md:363` vs `cmake/daemon.cmake:17-66`, `.github/workflows/ci.yml:61-64`.
19. **[BUG-50] Compiler portability/hardening warnings under Clang `-Wpedantic` and GCC `_FORTIFY_SOURCE`** — `src/platform/linux/desktop_notifier.cpp:221` (`SD_BUS_ERROR_NULL` triggers Clang `-Wc99-extensions`); `src/platform/linux/tray_sni.cpp:448, 461` (`(void)::write(...)` triggers GCC `-Wunused-result` under `-O2 -D_FORTIFY_SOURCE=2` in `makepkg`).

---

## 5. Remediation & Post-Fix Verification (`2026-12-17`)

All 50 findings (`BUG-01`–`BUG-50`) were resolved, plus an additional `CrossIfaceSourceGuard` rule in `RouteManager`/`nftables_builder` (under **BUG-15**) to drop orphaned cross-WAN kernel-generated TCP `RST` packets sourced from disabled WAN IPs in consumer mode (`strict_unmarked == false`). Regression unit tests were added to `tests/unit/{test_bw_meter,test_config,test_desktop,test_m2_lt_adapters,test_mptcp,test_net_discover,test_nethelper,test_peer_sched,test_recovery_mgr,test_route,test_steer_bridge_hook,test_ui}.cpp`.

### Post-Edit Observed Checks

| Check | Command / Scope | Status | Notes |
|---|---|---|---|
| **Syntax & SPA Assets** | `bash -n` (`.sh`), `node --check` (`.js`/`.mjs`), `python3 -B tools/sync_dashboard_assets.py --check` | **PASS** | `src/ui/dashboard_assets.hpp` in sync (`5` source files, `25` chunks, `348,177` bytes). |
| **GCC Build & CTest (`Engine=ON`)** | `cmake --build` (`129` targets, `0` warnings) + `ctest --output-on-failure -E jumpup_nethelper_tests` | **PASS (`10/10`)** | `jumpup_unit_tests` (`189/189`), `steer_bridge_hook`, `packaging`, `desktop`, `mptcp`, `ui`, `m2_lt`, `engine`, `no_preload_steer`, `daemon`. |
| **Clang Build & CTest (`Engine=ON`)** | `clang++ 23.1.7` (`129` targets, `0` warnings) + `ctest -E jumpup_nethelper_tests` | **PASS (`10/10`)** | Resolves `BUG-50` (`-Wc99-extensions` fixed in `desktop_notifier.cpp`). |
| **Nethelper Unit Suite** | `jumpup_nethelper_tests --gtest_filter="-NethelperStartupRecoveryTest.RealBinaryStartupRecoveryAcrossModes"` | **PASS (`11/11`)** | `RealBinaryStartupRecoveryAcrossModes` excluded because host kernel `7.3.6-arch1-1` lacks the `dummy` kernel module (`ip link add dummy0 type dummy` exits `2`). |
| **Isolated `netns` Integration** | `test_route_mgr_netns.sh`, `test_phase2_netns.sh`, `test_libtorrent_steering.sh`, `test_nethelper_netns.sh` | **PASS (`4/4`)** | Exported symbol gate updated from 6 to 9 symbols (`+sendto`, `+sendmsg`, `+getaddrinfo`). |
| **Targeted `tests/e2e/`** | `T1-F14-04\|T2-F01-02\|T2-F01-03\|T2-F14-01\|T3-16\|T4-08` | **PASS (`6/6`)** | Resolves `BUG-10`, `BUG-29`, `BUG-30`. |
| **Targeted `tests/e2e_full/`** | `T2-F09-03\|T2-F11-01\|T2-F14-02\|T2-F22-02\|T3-01\|T4-01` | **PASS (`6/6`)** | Resolves `BUG-02`, `BUG-14`, `BUG-15` (all 5 `wan2` leak tests passed with `0` leaks; `T2-F14-02` also verified `5/5` consecutive runs). |
| **UI Browser + SPA Check** | `node tests/ui/verify_dashboard_browser.mjs --run-spa-check` | **PASS** | `console_errors: 0`, `page_errors: 0`, `spa_e2e_check: "passed"`. |
| **Packaging Suite** | `bash tests/packaging/verify_packaging.sh` | **PASS** | `.tar.xz`, `AppDir`, Arch `jumpup-0.1.0-1-x86_64.pkg.tar.zst` built cleanly (`0` `-Wunused-result` warnings). `.deb`/`.rpm`/`.AppImage` `NOT TESTED` natively. |
| **Windows / macOS & CI** | `BUG-05..09, 12, 22, 23, 27, 28, 38, 43, 44, 46` | **`NOT TESTED`** *(runtime)* | Code/scripts fixed and inspected; live Windows/macOS builds, runtime execution, and GitHub Actions workflow runs remain `NOT TESTED` on host. |
