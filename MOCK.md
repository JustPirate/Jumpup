# Mock & Simulated Code Inventory (Removal Priority)

This file lists all mock, fake, stub, synthetic, and simulated data/code found via recursive search across the JumpUp codebase (excluding `build/`, `.git/`, and `third_party/`), ordered by **priority for removal or replacement**.

> **Policy (`RULES.md` §1.3–1.4):** Never use mocked, simulated, or synthetic peers/networks as proof of real-world multi-WAN BitTorrent functionality. Isolated unit tests may use mocks for component logic, while production binaries and integration/performance benchmarks must use real interfaces and real BitTorrent swarms.

---

## Priority 1 — REMOVED (Simulated UI & Preview Plumbing)

These items were created for **M3.3** to allow standalone UI preview/testing before the M3.4 `jumpup` daemon existed. Following M3.4 `jumpup` daemon integration and M8 Web UI completion, **all Priority 1 mock/preview items have been REMOVED** from the codebase:

1. **`src/tools/jumpup_ui_preview.cpp` & `jumpup_ui_preview` target in `cmake/ui.cmake` — REMOVED**
   - **Status:** **REMOVED.** `src/tools/jumpup_ui_preview.cpp` has been deleted from the repository, and the `jumpup_ui_preview` executable target and its simulated multi-WAN/torrent adapters (`PreviewWanFixture`, `PreviewDiscoverAdapter`, `PreviewHealthAdapter`, `PreviewBwAdapter`, `PreviewTorrentEngineSim`, `run_preview_mode()`, `--preview`) have been removed from `cmake/ui.cmake`.
   - **Replacement:** Production `jumpup` daemon (`src/app/main.cpp`) serves the Web UI (`jumpup_ui`) directly against live `TorrentEngine`, `NetDiscovery`, `HealthMonitor`, `BwMeter`, and `StatsAggregator` instances.

2. **`preview_mode` flag & banner plumbing across `stats` and `ui` — REMOVED**
   - **Status:** **REMOVED.** All `preview_mode` fields, JSON/WebSocket properties, HTML/CSS/JS preview banners (`#preview-banner`, `UI PREVIEW MODE`, `SIMULATED` pill), and plumbing have been removed from:
     - `include/jumpup/ui/ui_server.hpp` & `src/ui/ui_server.cpp`
     - `include/jumpup/stats/json.hpp` & `src/stats/json.cpp`
     - `include/jumpup/stats/telemetry_stream.hpp` & `src/stats/telemetry_stream.cpp`
     - `src/ui/dashboard_assets.hpp`
     - `tests/unit/test_stats.cpp` & `tests/unit/test_ui.cpp` (unit tests now assert that `"preview_mode"` is absent from `/api/v1/status`, WebSocket snapshots, and served HTML).

---

## Priority 2 — Probe Tool Synthetic Helper (Keep Isolated from Production Daemon)

3. **`src/tools/jumpup_steer_probe_engine.cpp`**
   - **Symbols / lines:** `make_synthetic_torrent()` (`L277`, called at `L512`, `L777`).
   - **What it is:** Generates an in-memory synthetic torrent for socket-steering probe diagnostics (`jumpup_steer_probe_engine`).
   - **Action:** Do **not** import or reuse this in the `jumpup` daemon or real-world benchmarks (`RULES.md §1.3`). Keep strictly scoped to the diagnostic probe tool or remove if superseded by real `.torrent` fixtures.

---

## Priority 3 — Headless E2E DOM Mock Harness (Optional Replacement)

4. **`tests/e2e_full/lib/spa_e2e_check.mjs`**
   - **Symbols / lines:** `MockEvent` (`L115`), `MockClassList` (`L135`), `MockNode` (`L172`), `MockText` (`L244`), `MockDocumentFragment` (`L260`), `MockElement` (`L274`), `MockDocument` (`L698`).
   - **What it is:** Lightweight Node.js DOM mock used to execute and verify `src/ui/dashboard_assets.hpp` inline JS against a live `UiServer` without requiring Chromium/Playwright.
   - **Action:** Replace with a real headless browser (e.g., Playwright/Chromium) if full browser rendering/CSS E2E is added; otherwise keep for lightweight CI.

---

## Priority 4 — Unit Test Mocks, Fakes & Stubs (Test-Only, Allowed by `RULES.md §1.4`)

These are isolated in `tests/unit/` and are **not** linked into production libraries or binaries. Remove/replace only if converting specific unit tests to full integration tests:

| File | Mock / Fake / Stub Classes |
|---|---|
| `tests/unit/test_bw_meter.cpp` | `FakeBwCounters` (`L21`) |
| `tests/unit/test_diag.cpp` | `MemorySink` (`L45`), `MockCommandRunner` (`L61`), `FakeRouteController` (`L86`), `FakeAntiLeakController` (`L105`) |
| `tests/unit/test_engine.cpp` | `FakeNetDiscoveryProxy` (`L270`), `FakeProbeTransport` (`L296`), `FakeBwCounters` (`L332`), `MockRouteController` (`L363`), `MockAntiLeakController` (`L423`) |
| `tests/unit/test_health_mon.cpp` | `FakeProbeTransport` (`L41`) |
| `tests/unit/test_net_discover.cpp` | `FakeNetDiscovery` (`L49`), `FakeCommandRunner` (`L99`) |
| `tests/unit/test_platform.cpp` | `FakePalNetlinkClient` (`L665`), `FakePalNftablesClient` (`L725`), `FakePalSysctlClient` (`L743`) |
| `tests/unit/test_recovery_mgr.cpp` | `MockEngineControl` (`L21`), `WiredFakePlatformDiscovery` (`L317`), `WiredFakeProbeTransport` (`L339`), `NoopCmdRunner` (`L355`) |
| `tests/unit/test_route.cpp` | `FakeNetlinkClient` (`L381`), `FakeNftablesClient` (`L464`), `FakeSysctlClient` (`L491`) |
| `tests/unit/test_stats.cpp` | `FakeNetDiscovery` (`L81`), `FakeProbeTransport` (`L112`), `FakeBwCounters` (`L144`), `FakeEngineControl` (`L175`), `FakeEngineStatsProvider` (`L184`), `FakeMptcpProvider` (`L223`), `MockCommandRunner` (`L240`), `FakeRouteController` (`L257`), `FakeAntiLeakController` (`L282`), `StubHealthMonitor` (`L839`), `StubBwMeter` (`L880`) |
| `tests/unit/test_ui.cpp` | `FakeNetDiscovery` (`L503`), `StubHealthMonitor` (`L525`), `StubBwMeter` (`L566`), `FakeEngineStatsProvider` (`L604`), `FakeTorrentControl` (`L631`), `FakeRouteController` (`L719`), `FakeAntiLeakController` (`L737`), `MockCommandRunner` (`L758`) |
| `tests/unit/test_verifier.cpp` | `MockQuarantineEnforcer` (`L13`) |

---

## Non-Mock / False-Positive Matches (Do NOT Remove)

- `src/net_discover/net_discover.cpp:711` (`"perm-hw-addr-fake"`): Real NetworkManager state-file key name.
- `src/platform/common/types.cpp:70, 80` (`"dummy"`): Linux kernel `dummy` virtual NIC driver/name filter.
- `src/engine/session_plugin.hpp:129, 148` & `src/engine/session_plugin.cpp:74-118, 236-238` (`allocate_synthetic_conn_id`): Real internal fallback connection-ID counter when a peer socket's native OS handle is not yet available (e.g., uTP).
