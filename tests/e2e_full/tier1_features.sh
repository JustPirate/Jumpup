#!/usr/bin/env bash
# Tier 1: Isolated Phase 2-4, Cross-Platform, & Web UI Feature Tests
# 84 cases across 16 features (F08 .. F23; >= 5 per feature)

TIER1_TESTS=(
    "T1-F08-01|F08|Initial multi-WAN discovery (wan0, wan1, wan2) matches kernel ifindex/IPs/type/MAC/gateway in /api/v1/interfaces"
    "T1-F08-02|F08|Dynamic ip link add veth_dyn0 hotplug detected and surfaced in /api/v1/interfaces"
    "T1-F08-03|F08|Dynamic ip link del veth_dyn0 removes interface cleanly without crash"
    "T1-F08-04|F08|IPv4/IPv6 AddressChanged (del+add) updates PBR from-rule and /api/v1/interfaces"
    "T1-F08-05|F08|ip link set wan0 down/up emits carrier state update without daemon crash"
    "T1-F09-01|F09|Healthy WANs reach UP_HEALTHY via bound probes with ewma_rtt_ms > 0"
    "T1-F09-02|F09|Bound health probes traverse only assigned WANs (0 frames on wan2)"
    "T1-F09-03|F09|Induced RTT/loss impairment transitions UP_HEALTHY -> DEGRADED"
    "T1-F09-04|F09|Blackholed probe target transitions DEGRADED -> DOWN"
    "T1-F09-05|F09|Restoring probe target transitions DOWN -> WARMUP -> UP_HEALTHY"
    "T1-F10-01|F10|Idle NIC reports ~0 rx_bps/tx_bps and zero synthetic speed-test traffic"
    "T1-F10-02|F10|Active torrent transfer updates rx_bps/tx_bps matching sysfs counters"
    "T1-F10-03|F10|Concurrent curl bulk download on wan0 separated from torrent_rx_bytes"
    "T1-F10-04|F10|ul_utilization and ewma_dl_capacity_mbps reflect shaped tc link rate"
    "T1-F10-05|F10|metered=true and metered_cap_mb accumulate metered_bytes_used across active transfer"
    "T1-F11-01|F11|/api/v1/status reports linux platform and native capabilities (pbr, antileak, mptcp)"
    "T1-F11-02|F11|Linux PAL drives real ip rule (proto 208) and nftables jumpup_antileak"
    "T1-F11-03|F11|PAL headers (6 interfaces), src/platform/{common,linux,windows,macos}, and ci.yml cover Linux/Win/macOS"
    "T1-F11-04|F11|docs/MULTI_WAN_BITTORRENT_SPEC.md and docs/DEPENDENCIES.md document cross-OS limits"
    "T1-F11-05|F11|Windows and macOS runtime execution explicitly marked NOT TESTED on Linux host"
    "T1-F11-06|F11|R4 cross-platform ui/config header & GPL isolation plus JUMPUP_ENABLE_ENGINE=OFF build"
    "T1-F12-01|F12|jumpup starts single lt::session and downloads .torrent matching SHA-256"
    "T1-F12-02|F12|Outgoing TCP peer sockets carry expected fwmark (0x1000+ifindex) in ss -atunemp"
    "T1-F12-03|F12|Per-WAN UDP listen_interfaces binds distinct marked uTP sockets for wan0 and wan1"
    "T1-F12-04|F12|Tracker and DHT traffic routes only via approved healthy WANs (0 on wan2)"
    "T1-F12-05|F12|Valid magnet URI add via POST /api/v1/torrents downloads and verifies SHA-256"
    "T1-F12-06|F12|TCP-only vs uTP-only transport configuration toggles enforce protocol isolation"
    "T1-F12-07|F12|Non-metered tracker and DHT routing prefers healthy non-metered wan0 over metered wan1"
    "T1-F13-01|F13|2s EWMA tick distributes peers across BOTH wan0 and wan1 with proportional asymmetric throughput"
    "T1-F13-02|F13|WARMUP WAN applies 0.25x score factor relative to UP_HEALTHY peer WAN"
    "T1-F13-03|F13|DEGRADED WAN receives 0 new peer assignments while preserving existing sockets"
    "T1-F13-04|F13|max_peers (N_max) caps concurrent peers on slow WAN"
    "T1-F13-05|F13|cost_weight penalty (5.0 vs 1.0) shifts peer selection toward lower-cost WAN"
    "T1-F14-01|F14|wan0 DOWN transition immediately aborts wan0-bound sockets in ss -atunemp"
    "T1-F14-02|F14|Disabling wan0 via API aborts wan0 sockets (0 in ss) and triggers tracker announce via wan1"
    "T1-F14-03|F14|Active download continues on wan1 and finishes with 100% SHA-256 after wan0 fails"
    "T1-F14-04|F14|Recovering wan0 enters 10s WARMUP (capped weight) before UP_HEALTHY"
    "T1-F14-05|F14|wan0 failure never falls back to unmarked main default route (wan2)"
    "T1-F15-01|F15|BEP 3 SHA-1 torrent verification passes sha256sum against seeder payload"
    "T1-F15-02|F15|BEP 52 SHA-256 v2/hybrid torrent verification passes cleanly"
    "T1-F15-03|F15|Corrupt peer quarantine (ip_filter/peer_ban) stops block requests to corrupt IP"
    "T1-F15-04|F15|Mixed honest+corrupt swarm recovers failed pieces from honest peer matching SHA-256"
    "T1-F15-05|F15|Verifier increments verified_bytes accurately in /api/v1/status and /api/v1/torrents"
    "T1-F16-01|F16|GET / serves SPA HTML/CSS/JS and headless Node spa_e2e_check verifies R3 DOM + API"
    "T1-F16-02|F16|GET /api/v1/status and GET /api/v1/interfaces match live kernel ip/sysfs state"
    "T1-F16-03|F16|POST /api/v1/torrents plus pause/resume/remove control torrent lifecycle"
    "T1-F16-04|F16|POST /api/v1/interfaces/{name}/{enable,disable,config} mutates live metered/weight policy"
    "T1-F16-05|F16|WS /api/v1/ws pushes ~1s JSON frames matching live stats and passes headless SPA WS check"
    "T1-F17-01|F17|supports_mptcp() / /api/v1/status accurately detects kernel net.mptcp.enabled"
    "T1-F17-02|F17|Unconfigured MPTCP uses Architecture A direct multi-WAN with tunnel_active=false"
    "T1-F17-03|F17|POST /api/v1/mptcp enables/disables MPTCP config dynamically"
    "T1-F17-04|F17|MPTCP GW relay & SOCKS5-over-IPPROTO_MPTCP establish wan0+wan1 subflows and stats"
    "T1-F17-05|F17|Unreachable VPS falls back cleanly to Architecture A without stalling transfer"
    "T1-F17-06|F17|mptcp_mod priority 20000 fwmark 0x2000 rule, ip mptcp endpoint, tunnel_active, and listen_interfaces"
    "T1-F18-01|F18|Canonical TOML [interfaces.<name>] (target_peers, fwmark, table_id, metered, metered_cap_mb) applied"
    "T1-F18-02|F18|TOML [health] section governs probe_interval_ms, degraded_rtt_ms, degraded_loss, down_failures"
    "T1-F18-03|F18|TOML [scheduler] section governs tick_interval_ms, warmup_duration_sec, ewma_alpha"
    "T1-F18-04|F18|TOML [general] section applies save_dir, log_level, log_dir, listen_port, enable_dht"
    "T1-F18-05|F18|Runtime interface policy updates via API reflect immediately in /api/v1/interfaces"
    "T1-F19-01|F19|Multi-piece rarest-first scheduling distributes pieces across wan0+wan1 cleanly"
    "T1-F19-02|F19|Slow wan1 does not stall endgame piece completion when fast wan0 finishes blocks"
    "T1-F19-03|F19|Per-WAN block completion latency asymmetry shifts requests away from high-RTT wan1"
    "T1-F19-04|F19|Pending blocks on failed wan0 are reassigned to wan1 without piece deadlock"
    "T1-F19-05|F19|192-piece heterogeneous torrent completes with zero stalled tail pieces"
    "T1-F20-01|F20|GET /api/v1/diagnostics reports PBR proto 208 rules/routes, nft antileak, and libtorrent info"
    "T1-F20-02|F20|GET /api/v1/diagnostics live socket entries reflect active marked peer sockets"
    "T1-F20-03|F20|Structured rotating file log sink writes and rotates files under configured log_dir"
    "T1-F20-04|F20|log_level filtering (debug vs error) controls structured log verbosity"
    "T1-F20-05|F20|GET /api/v1/alerts ring buffer preserves chronological/newest lifecycle alert ordering"
    "T1-F21-01|F21|GET /api/v1/status tracks active_torrents, active_peers, dl_rate, ul_rate, verified_bytes"
    "T1-F21-02|F21|GET /api/v1/torrents exposes accurate peers_by_wan map, dl_rate, ul_rate, and verified_bytes"
    "T1-F21-03|F21|Aggregate /api/v1/status totals reconcile consistently with /api/v1/interfaces & /torrents"
    "T1-F21-04|F21|WS /api/v1/ws telemetry frames numerically match REST /status and /interfaces snapshots"
    "T1-F21-05|F21|Removing all torrents resets active_torrents, active_peers, and dl_rate cleanly"
    "T1-F22-01|F22|Standalone jumpup (no LD_PRELOAD env) steers peer sockets via in-process SteerPolicyBridge"
    "T1-F22-02|F22|SteerPolicyBridge steers distinct peers simultaneously across wan0 and wan1 fwmarks"
    "T1-F22-03|F22|SteerPolicyBridge updates routing dynamically when wan0 is disabled at runtime"
    "T1-F22-04|F22|SteerPolicyBridge binds outbound peer sockets to matching WAN source IP + fwmark"
    "T1-F22-05|F22|SteerPolicyBridge steers IPv6 peer connections over fd00:201::2 / fd00:202::2"
    "T1-F23-01|F23|jumpup --help displays CLI options and exits 0 without touching kernel routes"
    "T1-F23-02|F23|jumpup --version displays version string and exits 0"
    "T1-F23-03|F23|jumpup CLI --ui-bind and --ui-port flags override [ui] values in config.toml"
    "T1-F23-04|F23|SIGINT triggers graceful daemon shutdown and clean PBR/nftables teardown (exit 0)"
    "T1-F23-05|F23|jumpup discovers default \$XDG_CONFIG_HOME/jumpup/config.toml when --config is omitted"
)

# Shared netns bootstrap helper for Tier 1 tests (per-test isolated workdir + short AF_UNIX path)
_t1_boot_env() {
    local ui_port="${1:-18100}"
    local extra_toml="${2:-}"
    e2e_full_setup_3wan_topology
    e2e_add_main_leak_default
    e2e_full_probe_caps_in_ns wan0
    sysctl -qw net.ipv4.conf.all.rp_filter=0

    T1_WORK="$E2E_TMP/${E2E_CURRENT_TEST_ID:-t1_work}"
    mkdir -p "$T1_WORK/dl" "$T1_WORK/seed1" "$T1_WORK/seed2"
    T1_CTRL_SOCK="$(e2e_full_ctrl_sock_path "$T1_WORK")"
    T1_GW_READY="$T1_WORK/gw.ready"
    T1_UI_PORT="$ui_port"
    T1_BASE_URL="http://127.0.0.1:${ui_port}"
    T1_CFG="$T1_WORK/jumpup.toml"
    T1_LOG="$T1_WORK/jumpup.log"

    e2e_full_write_config "$T1_CFG" "$T1_WORK/dl" "$ui_port" "$extra_toml"
}

# --- F08: Interface Discovery ---
test_T1_F08_01() { e2e_full_in_netns _t1_f08_01; }
_t1_f08_01() {
    _t1_boot_env 18101
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"

    local ifaces_json ip_link_j ip_route_j idx0 idx1 idx2
    ifaces_json="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/interfaces")"
    ip_link_j="$(ip -j link show)"
    ip_route_j="$(ip -4 -j route show default)"
    idx0="$(e2e_get_ifindex wan0)"
    idx1="$(e2e_get_ifindex wan1)"
    idx2="$(e2e_get_ifindex wan2)"

    python3 - "$ifaces_json" "$ip_link_j" "$ip_route_j" "$idx0" "$idx1" "$idx2" <<'PY'
import json, sys
data = json.loads(sys.argv[1])
items = data if isinstance(data, list) else data.get("interfaces", [])
by_name = {it.get("ifname", it.get("name")): it for it in items}
k_links = {it["ifname"]: it for it in json.loads(sys.argv[2]) if "ifname" in it}
k_gws = {rt["dev"]: rt.get("gateway", "") for rt in json.loads(sys.argv[3]) if "dev" in rt and "gateway" in rt}

for name, exp_idx, exp_ip, exp_gw in [
    ("wan0", int(sys.argv[4]), "10.201.0.2", k_gws.get("wan0", "10.201.0.1")),
    ("wan1", int(sys.argv[5]), "10.202.0.2", k_gws.get("wan1", "10.202.0.1")),
    ("wan2", int(sys.argv[6]), "10.203.0.2", k_gws.get("wan2", "10.203.0.1")),
]:
    assert name in by_name, f"Missing {name} in {list(by_name)}"
    it = by_name[name]
    assert int(it["ifindex"]) == exp_idx, f"{name} ifindex {it['ifindex']} != {exp_idx}"
    s = json.dumps(it)
    assert exp_ip in s, f"{name} missing IP {exp_ip} in {s}"
    iface_type = str(it.get("type", it.get("nic_type", ""))).lower()
    assert iface_type in ("virtual", "ethernet", "veth", "unknown") and iface_type != "", f"{name} missing type field: {it}"
    exp_mac = str(k_links[name].get("address", "")).lower()
    mac_val = str(it.get("mac_addr", it.get("mac", ""))).lower()
    assert mac_val == exp_mac and len(mac_val) >= 17, f"{name} mac_addr mismatch: {mac_val} vs {exp_mac} ({it})"
    gw_val = str(it.get("gateway_v4", it.get("gateway", "")))
    assert gw_val == exp_gw, f"{name} gateway_v4 mismatch: {gw_val} vs {exp_gw} ({it})"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F08_02() { e2e_full_in_netns _t1_f08_02; }
_t1_f08_02() {
    _t1_boot_env 18102
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"

    ip link add veth_dyn0 type veth peer name gw_dyn0
    ip link set gw_dyn0 netns "$E2E_GW_PID"
    ip link set veth_dyn0 up
    ip addr add 10.210.0.2/24 dev veth_dyn0
    ip route replace default via 10.210.0.1 dev veth_dyn0 metric 150
    e2e_gw_exec ip link set gw_dyn0 up
    e2e_gw_exec ip addr add 10.210.0.1/24 dev gw_dyn0

    local tries=0 found=0
    while (( tries < 30 )); do
        if e2e_full_iface_json "$T1_BASE_URL" "veth_dyn0" >/dev/null 2>&1; then
            found=1; break
        fi
        sleep 0.2; tries=$((tries + 1))
    done
    (( found == 1 )) || { e2e_err "veth_dyn0 not discovered"; return 1; }
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F08_03() { e2e_full_in_netns _t1_f08_03; }
_t1_f08_03() {
    _t1_boot_env 18103
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"

    ip link add veth_dyn0 type veth peer name gw_dyn0
    ip link set gw_dyn0 netns "$E2E_GW_PID"
    ip link set veth_dyn0 up
    ip addr add 10.210.0.2/24 dev veth_dyn0
    ip route replace default via 10.210.0.1 dev veth_dyn0 metric 150
    e2e_gw_exec ip link set gw_dyn0 up
    e2e_gw_exec ip addr add 10.210.0.1/24 dev gw_dyn0
    sleep 0.8
    ip link del veth_dyn0

    local tries=0 gone=0
    while (( tries < 30 )); do
        if ! e2e_full_iface_json "$T1_BASE_URL" "veth_dyn0" >/dev/null 2>&1; then
            gone=1; break
        fi
        sleep 0.2; tries=$((tries + 1))
    done
    (( gone == 1 )) || { e2e_err "Removed veth_dyn0 still present in /api/v1/interfaces"; return 1; }
    e2e_full_api_get "$T1_BASE_URL" "/api/v1/status" >/dev/null
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F08_04() { e2e_full_in_netns _t1_f08_04; }
_t1_f08_04() {
    _t1_boot_env 18104
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_pbr_iface wan0

    e2e_full_change_wan_ip wan0 "10.201.0.2/24" "10.201.0.55/24"
    e2e_full_change_wan_ip wan0 "fd00:201::2/64" "fd00:201::55/64"
    ip route replace default via 10.201.0.1 dev wan0 metric 100
    ip -6 route replace default via fd00:201::1 dev wan0 metric 100

    local tries=0 ok=0
    while (( tries < 30 )); do
        local j r4 r6
        j="$(e2e_full_iface_json "$T1_BASE_URL" wan0 || true)"
        r4="$(ip -4 -N -j rule show)"
        r6="$(ip -6 -N -j rule show)"
        if python3 - "$j" "$r4" "$r6" <<'PY'
import json, sys
j_txt, r4_txt, r6_txt = sys.argv[1], sys.argv[2], sys.argv[3]
if not j_txt.strip():
    sys.exit(1)
r4 = json.loads(r4_txt)
r6 = json.loads(r6_txt)
srcs4 = {str(r.get("src", "")) for r in r4 if int(r.get("priority", 99999)) < 32766}
srcs6 = {str(r.get("src", "")) for r in r6 if int(r.get("priority", 99999)) < 32766}
assert "10.201.0.55" in j_txt and "10.201.0.2" not in j_txt
assert "fd00:201::55" in j_txt and "fd00:201::2" not in j_txt
assert "10.201.0.55" in srcs4 and "10.201.0.2" not in srcs4
assert "fd00:201::55" in srcs6 and "fd00:201::2" not in srcs6
PY
        then
            ok=1; break
        fi
        sleep 0.2; tries=$((tries + 1))
    done
    (( ok == 1 )) || { e2e_err "AddressChanged 10.201.0.55 / fd00:201::55 (and old rule removal) not reflected in PBR/API"; return 1; }
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F08_05() { e2e_full_in_netns _t1_f08_05; }
_t1_f08_05() {
    _t1_boot_env 18105
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10

    ip link set wan0 down
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "DOWN" 10
    ip link set wan0 up
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "WARMUP|UP_HEALTHY|HEALTHY" 15
    e2e_full_stop_daemon "$d_pid"
}

# --- F09: Per-WAN Health Monitoring ---
test_T1_F09_01() { e2e_full_in_netns _t1_f09_01; }
_t1_f09_01() {
    _t1_boot_env 18106
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010
    e2e_full_set_link_impairment gw0 12 1 0 "$T1_CTRL_SOCK" "http:198.51.100.10:19010|10.201.0.2"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T1_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10
    local j0
    j0="$(e2e_full_iface_json "$T1_BASE_URL" wan0)"
    python3 - "$j0" <<'PY'
import json, sys
it = json.loads(sys.argv[1])
assert float(it.get("ewma_rtt_ms", 0)) > 0.0, f"Expected ewma_rtt_ms > 0 in {it}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F09_02() { e2e_full_in_netns _t1_f09_02; }
_t1_f09_02() {
    _t1_boot_env 18107 $'[general]\nstrict_unmarked = true\n'
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010
    local stop_f="$T1_WORK/f09_02.stop" p0 p1 p2
    e2e_start_probe p0 wan0 "$T1_WORK/p0.txt" "$T1_WORK/p0.ready" "$stop_f"
    e2e_start_probe p1 wan1 "$T1_WORK/p1.txt" "$T1_WORK/p1.ready" "$stop_f"
    e2e_start_probe p2 wan2 "$T1_WORK/p2.txt" "$T1_WORK/p2.ready" "$stop_f"

    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    sleep 1.0
    e2e_stop_probes "$stop_f" "$p0" "$p1" "$p2"
    e2e_assert_probe_positive "$T1_WORK/p0.txt" total
    e2e_assert_probe_positive "$T1_WORK/p1.txt" total
    e2e_assert_probe_zero "$T1_WORK/p2.txt" total
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F09_03() { e2e_full_in_netns _t1_f09_03; }
_t1_f09_03() {
    _t1_boot_env 18108
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10

    e2e_full_set_link_impairment gw0 180 20 35 "$T1_CTRL_SOCK" "10.201.0.2"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "DEGRADED" 12
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F09_04() { e2e_full_in_netns _t1_f09_04; }
_t1_f09_04() {
    _t1_boot_env 18109
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10

    e2e_full_set_link_impairment gw0 0 0 100 "$T1_CTRL_SOCK" "10.201.0.2"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "DOWN" 12
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F09_05() { e2e_full_in_netns _t1_f09_05; }
_t1_f09_05() {
    _t1_boot_env 18110
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10

    e2e_full_set_link_impairment gw0 0 0 100 "$T1_CTRL_SOCK" "10.201.0.2"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "DOWN" 15
    e2e_full_clear_link_impairment gw0 "$T1_CTRL_SOCK" "10.201.0.2"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "WARMUP" 10
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 16
    e2e_full_stop_daemon "$d_pid"
}

# --- F10: Passive Bandwidth Measurement ---
test_T1_F10_01() { e2e_full_in_netns _t1_f10_01; }
_t1_f10_01() {
    _t1_boot_env 18111
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    sleep 1.5
    local j0
    j0="$(e2e_full_iface_json "$T1_BASE_URL" wan0)"
    python3 - "$j0" <<'PY'
import json, sys
it = json.loads(sys.argv[1])
assert float(it.get("rx_bps", 0)) < 100000, f"Unexpected idle synthetic traffic: {it}"
assert int(it.get("torrent_rx_bytes", 0)) == 0, f"Expected 0 torrent_rx_bytes when idle: {it}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F10_02() { e2e_full_in_netns _t1_f10_02; }
_t1_f10_02() {
    _t1_boot_env 18112
    local tmeta gw_pid d_pid
    tmeta="$(python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" --size-bytes 2097152 --tracker "http://198.51.100.10:19030/announce")"
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|524288"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10

    local rx0_b rx1_b tx0_b tx1_b rx0_a rx1_a tx0_a tx1_a resp tid
    rx0_b="$(e2e_full_sysfs_rx_bytes wan0)"
    rx1_b="$(e2e_full_sysfs_rx_bytes wan1)"
    tx0_b="$(e2e_full_sysfs_tx_bytes wan0)"
    tx1_b="$(e2e_full_sysfs_tx_bytes wan1)"
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"

    local samples_file="$T1_WORK/bw_samples.jsonl"
    python3 - "$T1_BASE_URL" "$tid" "$samples_file" <<'PY'
import json, requests, sys, time
base, tid, out_path = sys.argv[1], sys.argv[2], sys.argv[3]
deadline = time.monotonic() + 25.0
samples = []
done = False
while time.monotonic() < deadline:
    try:
        ifaces = requests.get(base + "/api/v1/interfaces", timeout=2).json()
        samples.append(ifaces)
        torrents = requests.get(base + "/api/v1/torrents", timeout=2).json()
        items = torrents if isinstance(torrents, list) else torrents.get("torrents", [])
        for it in items:
            cur_id = str(it.get("id", it.get("infohash", ""))).lower()
            if tid and cur_id != tid.lower():
                continue
            prog = float(it.get("progress", 0.0))
            tot = int(it.get("total_bytes", 0))
            ver = int(it.get("verified_bytes", 0))
            st = str(it.get("state", "")).lower()
            if prog >= 0.9999 or (tot > 0 and ver >= tot) or st in ("seeding", "finished", "completed"):
                done = True
                break
    except Exception:
        pass
    if done:
        break
    time.sleep(0.25)
with open(out_path, "w", encoding="utf-8") as fh:
    for s in samples:
        fh.write(json.dumps(s) + "\n")
if not done:
    sys.stderr.write("Timed out waiting for torrent completion in T1-F10-02\n")
    sys.exit(1)
PY

    rx0_a="$(e2e_full_sysfs_rx_bytes wan0)"
    rx1_a="$(e2e_full_sysfs_rx_bytes wan1)"
    tx0_a="$(e2e_full_sysfs_tx_bytes wan0)"
    tx1_a="$(e2e_full_sysfs_tx_bytes wan1)"
    local j0 j1 sysfs_rx_tot sysfs_tx_tot
    j0="$(e2e_full_iface_json "$T1_BASE_URL" wan0)"
    j1="$(e2e_full_iface_json "$T1_BASE_URL" wan1)"
    sysfs_rx_tot="$(((rx0_a - rx0_b) + (rx1_a - rx1_b)))"
    sysfs_tx_tot="$(((tx0_a - tx0_b) + (tx1_a - tx1_b)))"
    python3 - "$j0" "$j1" "$sysfs_rx_tot" "$sysfs_tx_tot" "$samples_file" <<'PY'
import json, sys
j0, j1 = json.loads(sys.argv[1]), json.loads(sys.argv[2])
sysfs_rx = int(sys.argv[3])
sysfs_tx = int(sys.argv[4])
samples = [json.loads(ln) for ln in open(sys.argv[5], encoding="utf-8") if ln.strip()]

tot_tr = int(j0.get("torrent_rx_bytes", 0)) + int(j1.get("torrent_rx_bytes", 0))
assert sysfs_rx >= 2097152, f"Expected sysfs rx delta >= 2MiB, got {sysfs_rx}"
assert 1500000 <= tot_tr <= sysfs_rx + 131072, f"torrent_rx_bytes={tot_tr} inconsistent with sysfs_rx={sysfs_rx}"

peak_rx_bps = 0.0
peak_tx_bps = 0.0
for snap in samples:
    items = snap if isinstance(snap, list) else snap.get("interfaces", [])
    rx_sum = sum(float(it.get("rx_bps", 0.0)) for it in items if it.get("ifname", it.get("name")) in ("wan0", "wan1"))
    tx_sum = sum(float(it.get("tx_bps", 0.0)) for it in items if it.get("ifname", it.get("name")) in ("wan0", "wan1"))
    peak_rx_bps = max(peak_rx_bps, rx_sum)
    peak_tx_bps = max(peak_tx_bps, tx_sum)

assert peak_rx_bps > 100000.0, f"Expected active rx_bps > 100000 matching sysfs_rx={sysfs_rx}, got {peak_rx_bps}"
assert peak_tx_bps > 0.0 and sysfs_tx > 0, f"Expected positive tx_bps ({peak_tx_bps}) and sysfs_tx ({sysfs_tx})"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F10_03() { e2e_full_in_netns _t1_f10_03; }
_t1_f10_03() {
    _t1_boot_env 18113
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --http-bulk 198.51.100.10:19020
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10

    curl -fsS --interface 10.201.0.2 --max-time 10 "http://198.51.100.10:19020/bulk/2097152?rate_kbps=8000" -o "$T1_WORK/curl.bin" &
    local cpid=$!
    sleep 1.2
    local j0
    j0="$(e2e_full_iface_json "$T1_BASE_URL" wan0)"
    wait "$cpid"
    python3 - "$j0" <<'PY'
import json, sys
it = json.loads(sys.argv[1])
assert float(it.get("rx_bps", 0)) > 100000, f"Expected non-torrent rx_bps > 100kbps, got {it}"
assert int(it.get("torrent_rx_bytes", 0)) == 0, f"Background curl leaked into torrent_rx_bytes: {it}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F10_04() { e2e_full_in_netns _t1_f10_04; }
_t1_f10_04() {
    _t1_boot_env 18114
    e2e_full_set_bw_cap gw gw0 8
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" --size-bytes 2097152 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|1048576"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 30
    local j0
    j0="$(e2e_full_iface_json "$T1_BASE_URL" wan0)"
    python3 - "$j0" <<'PY'
import json, sys
it = json.loads(sys.argv[1])
assert "ul_utilization" in it and "ewma_dl_capacity_mbps" in it, f"Missing bw fields: {it}"
cap = float(it["ewma_dl_capacity_mbps"])
assert 0.0 < cap <= 15.0, f"Expected ewma_dl_capacity_mbps in (0, 15.0] for 8 Mbit cap: {it}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F10_05() { e2e_full_in_netns _t1_f10_05; }
_t1_f10_05() {
    _t1_boot_env 18115 $'[interfaces.wan0]\nenabled = true\nmetered = true\nmetered_cap_mb = 50\n[interfaces.wan1]\nenabled = false\n'
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" --size-bytes 2097152 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|0"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 25
    local j0
    j0="$(e2e_full_iface_json "$T1_BASE_URL" wan0)"
    python3 - "$j0" <<'PY'
import json, sys
it = json.loads(sys.argv[1])
assert it.get("metered", it.get("is_metered")) is True, f"Expected metered=true in {it}"
assert int(it.get("metered_bytes_used", 0)) >= 2097152, f"Expected metered_bytes_used >= 2MiB: {it}"
assert it.get("metered_cap_reached") is False, f"Expected metered_cap_reached=false under 50 MiB cap: {it}"
PY
    e2e_full_stop_daemon "$d_pid"
}

# --- F11: Cross-OS Platform Abstraction, CI & R4 Compliance ---
test_T1_F11_01() { e2e_full_in_netns _t1_f11_01; }
_t1_f11_01() {
    _t1_boot_env 18116
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    local st
    st="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/status")"
    python3 - "$st" <<'PY'
import json, sys
d = json.loads(sys.argv[1])
s = json.dumps(d).lower()
assert "linux" in s, f"Expected linux platform in /api/v1/status: {d}"
assert any(k in s for k in ("pbr", "antileak", "mptcp")), f"Missing capability flags in {d}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F11_02() { e2e_full_in_netns _t1_f11_02; }
_t1_f11_02() {
    _t1_boot_env 18117
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_pbr_iface wan0
    e2e_assert_nft_antileak_present
    ip -N -j rule show | python3 -c '
import json, sys
rules = json.load(sys.stdin)
assert any(str(r.get("protocol")) == "208" and int(r.get("table", 0)) >= 200 for r in rules), f"Missing proto 208 rules: {rules}"
'
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F11_03() {
    python3 - "$REPO_ROOT" <<'PY'
import glob, os, sys, yaml

root = sys.argv[1]
pal_inc = os.path.join(root, "include", "jumpup", "platform")
assert os.path.isdir(pal_inc), f"Missing {pal_inc}"
hdr_text = "\n".join(
    open(p, encoding="utf-8").read()
    for p in sorted(glob.glob(os.path.join(pal_inc, "*.hpp")))
)
for iface_cls in (
    "INetDiscovery",
    "IProbeTransport",
    "IBwCounters",
    "IRouteController",
    "IAntiLeakController",
    "ISocketBinder",
):
    assert f"class {iface_cls}" in hdr_text, f"Missing PAL interface class {iface_cls} in {pal_inc}"

for sub in ("common", "linux", "windows", "macos"):
    d = os.path.join(root, "src", "platform", sub)
    assert os.path.isdir(d), f"Missing PAL source dir {d}"
    cpps = glob.glob(os.path.join(d, "*.cpp"))
    assert len(cpps) >= 1, f"Expected >= 1 .cpp file in {d}"

ci_path = os.path.join(root, ".github", "workflows", "ci.yml")
assert os.path.isfile(ci_path), f"Missing {ci_path}"
ci = yaml.safe_load(open(ci_path, encoding="utf-8"))
assert isinstance(ci, dict) and isinstance(ci.get("jobs"), dict), f"Invalid CI workflow structure: {ci}"
jobs_txt = "\n".join(
    f"{jname} {jval.get('runs-on', '')} {yaml.safe_dump(jval)}"
    for jname, jval in ci["jobs"].items()
).lower()
for token in ("g++", "clang++", "asan", "netns", "windows", "macos"):
    assert token in jobs_txt, f"CI workflow {ci_path} missing expected coverage token '{token}'"
PY
}

test_T1_F11_04() {
    python3 - "$REPO_ROOT" <<'PY'
import os, re, sys
root = sys.argv[1]
spec = open(os.path.join(root, "docs", "MULTI_WAN_BITTORRENT_SPEC.md"), encoding="utf-8").read()
deps = open(os.path.join(root, "docs", "DEPENDENCIES.md"), encoding="utf-8").read()
assert "windows" in spec.lower() and "macos" in spec.lower(), "MULTI_WAN_BITTORRENT_SPEC.md missing Windows/macOS docs"
assert re.search(r"IP_UNICAST_IF|Winsock|WFP", spec, re.I), "Spec missing Windows socket/firewall mechanisms"
assert re.search(r"IP_BOUND_IF|NetworkExtension|pf\b", spec, re.I), "Spec missing macOS socket/firewall mechanisms"
assert "windows" in deps.lower() and "macos" in deps.lower(), "DEPENDENCIES.md missing cross-OS notes"
PY
}

test_T1_F11_05() {
    [[ "$(uname -s)" == "Linux" ]]
    e2e_full_assert_cross_os_not_tested_docs
}

test_T1_F11_06() {
    local work="$E2E_TMP/${E2E_CURRENT_TEST_ID:-t1_f11_06}"
    local build_dir="$work/build_no_engine"
    mkdir -p "$build_dir"

    python3 - "$REPO_ROOT" <<'PY'
import glob, json, os, re, sys

root = sys.argv[1]

# 1. Verify ui and config headers/sources exist and have no unguarded Linux/POSIX-only headers.
forbidden_inc = re.compile(r'^\s*#\s*include\s*[<"](?:sys/|linux/|unistd\.h|netlink/)')
if_guard = re.compile(r'^\s*#\s*(if|ifdef|ifndef)\b(.*)$')
endif_re = re.compile(r'^\s*#\s*endif\b')
plat_tok = re.compile(r'(_WIN32|__linux__|__APPLE__|__unix__)')

for rel in ("include/jumpup/config", "src/config", "include/jumpup/ui", "src/ui"):
    d = os.path.join(root, rel)
    assert os.path.isdir(d), f"Missing cross-platform module directory: {d}"
    files = sorted(
        p for p in glob.glob(os.path.join(d, "**", "*"), recursive=True)
        if os.path.isfile(p) and p.endswith((".h", ".hpp", ".c", ".cpp"))
    )
    assert len(files) >= 1, f"Expected >= 1 header/source file in {d}"
    for fpath in files:
        guard_stack = []
        for lineno, line in enumerate(open(fpath, encoding="utf-8"), 1):
            m_if = if_guard.match(line)
            if m_if:
                guard_stack.append(bool(plat_tok.search(m_if.group(2))))
            elif endif_re.match(line) and guard_stack:
                guard_stack.pop()
            elif forbidden_inc.match(line):
                if not any(guard_stack):
                    raise AssertionError(
                        f"Unguarded Linux/POSIX-only include in {fpath}:{lineno}: {line.strip()}"
                    )

# 2. Verify CMakePresets.json exists with Linux, Windows, and macOS presets.
presets_path = os.path.join(root, "CMakePresets.json")
assert os.path.isfile(presets_path), f"Missing {presets_path}"
presets = json.load(open(presets_path, encoding="utf-8"))
preset_txt = json.dumps(presets).lower()
for os_tok in ("linux", "windows", "macos"):
    assert os_tok in preset_txt, f"CMakePresets.json missing '{os_tok}' preset coverage"

# 3. Verify cmake/toolchains/ exists with >= 1 toolchain file.
tc_dir = os.path.join(root, "cmake", "toolchains")
assert os.path.isdir(tc_dir), f"Missing {tc_dir}"
tcs = glob.glob(os.path.join(tc_dir, "*.cmake"))
assert len(tcs) >= 1, f"Expected >= 1 .cmake toolchain file in {tc_dir}"

# 4. Verify ui/config CMake fragments do not reference libnftables.
for cm in ("cmake/ui.cmake", "cmake/config.cmake"):
    p = os.path.join(root, cm)
    if os.path.isfile(p):
        txt = open(p, encoding="utf-8").read().lower()
        assert "nftables" not in txt, f"GPL libnftables referenced in {p}"
PY

    # 5. Configure and build jumpup_ui + jumpup_config with JUMPUP_ENABLE_ENGINE=OFF.
    local -a gen_args=()
    if command -v ninja >/dev/null 2>&1; then
        gen_args=(-G Ninja)
    fi
    cmake -S "$REPO_ROOT" -B "$build_dir" "${gen_args[@]}" \
        -DJUMPUP_ENABLE_ENGINE=OFF -DJUMPUP_BUILD_TESTS=ON
    cmake --build "$build_dir" --target jumpup_config jumpup_ui -j"$(nproc)"

    # 6. Verify zero libnftables linkage or nft_* undefined symbols in built artifacts.
    local art_count=0 art ldd_out nm_out
    while IFS= read -r -d '' art; do
        art_count=$((art_count + 1))
        if [[ "$art" == *.so* ]] || [[ -x "$art" && "$art" != *.a ]]; then
            if command -v ldd >/dev/null 2>&1; then
                ldd_out="$(ldd "$art" 2>/dev/null || true)"
                if grep -i "libnftables" <<<"$ldd_out" >/dev/null; then
                    e2e_err "Unexpected libnftables linkage in $art"
                    return 1
                fi
            fi
        fi
        if command -v nm >/dev/null 2>&1; then
            nm_out="$(nm -u "$art" 2>/dev/null || true)"
            if grep -E "nft_ctx_|nft_run_cmd" <<<"$nm_out" >/dev/null; then
                e2e_err "Unexpected libnftables symbol reference in $art"
                return 1
            fi
        fi
    done < <(find "$build_dir" -maxdepth 4 -type f \( -name '*jumpup_ui*' -o -name '*jumpup_config*' \) \( -name '*.a' -o -name '*.so*' -o -executable \) -print0)
    (( art_count >= 2 )) || { e2e_err "Expected built jumpup_config and jumpup_ui artifacts in $build_dir (found $art_count)"; return 1; }
}

# --- F12: Unified libtorrent Torrent Engine ---
test_T1_F12_01() { e2e_full_in_netns _t1_f12_01; }
_t1_f12_01() {
    _t1_boot_env 18118
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" --name "f12.bin" --size-bytes 1048576 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|0"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 25
    [[ "$(sha256sum "$T1_WORK/seed1/f12.bin" | awk '{print $1}')" == "$(sha256sum "$T1_WORK/dl/f12.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F12_02() { e2e_full_in_netns _t1_f12_02; }
_t1_f12_02() {
    _t1_boot_env 18119 $'[interfaces.wan1]\nenabled = false\n'
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" --size-bytes 2097152 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|262144"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local m0 ss_found=0 tries=0 ss_now=""
    m0="$(e2e_mark_for_iface wan0)"
    e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl" >/dev/null
    while (( tries < 40 )); do
        ss_now="$(ss -tnemp 2>/dev/null || true)"
        if e2e_assert_ss_fwmark "$m0" >/dev/null 2>&1 && python3 - "$ss_now" "$m0" <<'PY'
import re, sys
ss_txt, exp_m = sys.argv[1], int(sys.argv[2], 0)
lines = ss_txt.splitlines()
for i, ln in enumerate(lines):
    if ":19050" in ln:
        blk = ln
        j = i + 1
        while j < len(lines) and lines[j].startswith((" ", "\t")):
            blk += "\n" + lines[j]
            j += 1
        m = re.search(r'fwmark:(0x[0-9a-fA-F]+|\d+)', blk)
        if m and int(m.group(1), 0) == exp_m:
            sys.exit(0)
sys.exit(1)
PY
        then
            ss_found=1; break
        fi
        sleep 0.2; tries=$((tries + 1))
    done
    (( ss_found == 1 )) || { e2e_err "Expected TCP peer socket to :19050 with fwmark $m0 in ss -tnemp:\n$ss_now"; return 1; }
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F12_03() { e2e_full_in_netns _t1_f12_03; }
_t1_f12_03() {
    _t1_boot_env 18120
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T1_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10
    local m0 m1 ss_txt
    m0="$(e2e_mark_for_iface wan0)"
    m1="$(e2e_mark_for_iface wan1)"
    ss_txt="$(ss -aunemp)"
    python3 - "$ss_txt" "$m0" "$m1" <<'PY'
import re, sys
txt, m0, m1 = sys.argv[1], int(sys.argv[2], 0), int(sys.argv[3], 0)
marks = {int(m.group(1), 0) for m in re.finditer(r'fwmark:(0x[0-9a-fA-F]+|\d+)', txt)}
assert m0 in marks and m1 in marks, f"Expected both UDP marks {hex(m0)}, {hex(m1)} in ss -aunemp:\n{txt}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F12_04() { e2e_full_in_netns _t1_f12_04; }
_t1_f12_04() {
    _t1_boot_env 18121 $'[general]\nstrict_unmarked = true\n'
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" --size-bytes 524288 \
        --tracker "http://198.51.100.10:19030/announce" --tracker "udp://198.51.100.10:19031/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 --tracker-udp 198.51.100.10:19031 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|0"
    local stop_f="$T1_WORK/f12_04.stop" p2
    e2e_start_probe p2 wan2 "$T1_WORK/p2.txt" "$T1_WORK/p2.ready" "$stop_f"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 20
    e2e_stop_probes "$stop_f" "$p2"
    e2e_assert_probe_zero "$T1_WORK/p2.txt" total
    local tlog
    tlog="$(python3 "$E2E_FULL_GW_SVC" ctl --sock "$T1_CTRL_SOCK" get_tracker_log)"
    python3 - "$tlog" <<'PY'
import json, sys
entries = json.loads(sys.argv[1])["entries"]
assert any(e["client_ip"] in ("10.201.0.2", "10.202.0.2") for e in entries), f"No approved tracker announce: {entries}"
assert all(e["client_ip"] != "10.203.0.2" for e in entries), f"Disallowed wan2 announced to tracker: {entries}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F12_05() { e2e_full_in_netns _t1_f12_05; }
_t1_f12_05() {
    _t1_boot_env 18122
    local tmeta magnet_uri
    tmeta="$(python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" \
        --name "magnet_dl.bin" --size-bytes 1048576 --tracker "http://198.51.100.10:19030/announce")"
    magnet_uri="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["magnet"])' "$tmeta")"
    [[ "$magnet_uri" == magnet:\?* ]]

    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|0"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10

    local payload resp tid
    payload="$(python3 -c 'import json,sys; print(json.dumps({"magnet": sys.argv[1], "save_dir": sys.argv[2]}))' "$magnet_uri" "$T1_WORK/dl")"
    resp="$(e2e_full_api_post "$T1_BASE_URL" "/api/v1/torrents" "$payload")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 30
    [[ "$(sha256sum "$T1_WORK/seed1/magnet_dl.bin" | awk '{print $1}')" == "$(sha256sum "$T1_WORK/dl/magnet_dl.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F12_06() { e2e_full_in_netns _t1_f12_06; }
_t1_f12_06() {
    _t1_boot_env 18191 $'[general]\nenable_tcp = true\nenable_utp = false\n'
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" \
        --name "tcp_only.bin" --size-bytes 1572864 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|262144"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid tcp_seen=0 tries=0
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    while (( tries < 30 )); do
        if ss -tnemp | grep -q ":19050"; then
            tcp_seen=1; break
        fi
        sleep 0.15; tries=$((tries + 1))
    done
    (( tcp_seen == 1 )) || { e2e_err "Expected TCP peer socket to :19050 in TCP-only mode"; return 1; }
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 25
    [[ "$(sha256sum "$T1_WORK/seed1/tcp_only.bin" | awk '{print $1}')" == "$(sha256sum "$T1_WORK/dl/tcp_only.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"

    # Second phase: uTP-only (enable_tcp = false, enable_utp = true)
    mkdir -p "$T1_WORK/utp"
    local utp_cfg="$T1_WORK/utp.toml" utp_log="$T1_WORK/utp/utp.log" utp_dl="$T1_WORK/dl_utp"
    local utp_port
    utp_port=18192
    e2e_full_write_config "$utp_cfg" "$utp_dl" "$utp_port" $'[general]\nenable_tcp = false\nenable_utp = true\n'
    e2e_full_start_daemon d_pid "$utp_cfg" 127.0.0.1 "$utp_port" "$utp_log"
    local utp_url="http://127.0.0.1:${utp_port}"
    e2e_full_wait_wan_state "$utp_url" wan0 "UP_HEALTHY|HEALTHY" 10
    resp="$(e2e_full_post_torrent_b64 "$utp_url" "$T1_WORK/t.torrent" "$utp_dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    sleep 0.8
    if ss -tnemp | grep -qE '^ESTAB\b.*:19050\b'; then
        e2e_err "Unexpected TCP peer socket to :19050 in uTP-only mode"
        return 1
    fi
    e2e_full_wait_torrent "$utp_url" "$tid" 25
    [[ "$(sha256sum "$T1_WORK/seed1/tcp_only.bin" | awk '{print $1}')" == "$(sha256sum "$utp_dl/tcp_only.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F12_07() { e2e_full_in_netns _t1_f12_07; }
_t1_f12_07() {
    _t1_boot_env 18193 $'[general]\nenable_dht = true\ndht_bootstrap_nodes = ["198.51.100.10:19068"]\n[interfaces.wan0]\nenabled = true\nmetered = false\n[interfaces.wan1]\nenabled = true\nmetered = true\n'
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" \
        --name "non_metered.bin" --size-bytes 1048576 \
        --tracker "http://198.51.100.10:19030/announce" \
        --tracker "udp://198.51.100.10:19031/announce" \
        --dht-node "198.51.100.10:19068" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 \
        --tracker-http 198.51.100.10:19030 --tracker-udp 198.51.100.10:19031 \
        --dht-udp 198.51.100.10:19068 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|0"

    local stop_f="$T1_WORK/f12_07.stop" p2 td_pid="" td_pcap="$T1_WORK/wan1_tr_dht.pcap"
    e2e_start_probe p2 wan2 "$T1_WORK/p2.txt" "$T1_WORK/p2.ready" "$stop_f"
    if command -v tcpdump >/dev/null 2>&1; then
        tcpdump -ni wan1 -w "$td_pcap" 'port 19030 or port 19031 or port 19068' >/dev/null 2>&1 &
        td_pid=$!
        e2e_ns_register_pid "$td_pid"
    fi

    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T1_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10

    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 25

    # Poll briefly for DHT query/bootstrap log entries to arrive on gw_services.
    local tries=0 tlog="" dlog=""
    while (( tries < 25 )); do
        tlog="$(python3 "$E2E_FULL_GW_SVC" ctl --sock "$T1_CTRL_SOCK" get_tracker_log)"
        dlog="$(python3 "$E2E_FULL_GW_SVC" ctl --sock "$T1_CTRL_SOCK" get_dht_log)"
        if python3 - "$tlog" "$dlog" <<'PY'
import json, sys
tl = json.loads(sys.argv[1]).get("entries", [])
dl = json.loads(sys.argv[2]).get("entries", [])
sys.exit(0 if len(tl) >= 1 and len(dl) >= 1 else 1)
PY
        then
            break
        fi
        sleep 0.2; tries=$((tries + 1))
    done

    e2e_stop_probes "$stop_f" "$p2"
    e2e_assert_probe_zero "$T1_WORK/p2.txt" total
    if [[ -n "$td_pid" ]]; then
        kill -INT "$td_pid" 2>/dev/null || true
        wait "$td_pid" 2>/dev/null || true
        if [[ -f "$td_pcap" ]]; then
            local td_lines
            td_lines="$(tcpdump -nn -r "$td_pcap" 2>/dev/null | wc -l)"
            (( td_lines == 0 )) || {
                e2e_err "Metered wan1 emitted $td_lines tracker/DHT packet(s):"
                tcpdump -nn -r "$td_pcap" >&2 || true
                return 1
            }
        fi
    fi

    python3 - "$tlog" "$dlog" <<'PY'
import json, sys
t_entries = json.loads(sys.argv[1]).get("entries", [])
d_entries = json.loads(sys.argv[2]).get("entries", [])

assert any(e.get("client_ip") in ("10.201.0.2", "fd00:201::2") for e in t_entries), (
    f"Expected tracker announce from non-metered wan0 (10.201.0.2): {t_entries}"
)
assert all(e.get("client_ip") not in ("10.202.0.2", "fd00:202::2", "10.203.0.2", "fd00:203::2") for e in t_entries), (
    f"Tracker announce leaked onto metered wan1 or disabled wan2: {t_entries}"
)

assert any(e.get("client_ip") in ("10.201.0.2", "fd00:201::2") for e in d_entries), (
    f"Expected DHT UDP query from non-metered wan0 (10.201.0.2): {d_entries}"
)
assert all(e.get("client_ip") not in ("10.202.0.2", "fd00:202::2", "10.203.0.2", "fd00:203::2") for e in d_entries), (
    f"DHT UDP query leaked onto metered wan1 or disabled wan2: {d_entries}"
)
PY
    [[ "$(sha256sum "$T1_WORK/seed1/non_metered.bin" | awk '{print $1}')" == "$(sha256sum "$T1_WORK/dl/non_metered.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

# --- F13: Dynamic Weighted Peer Scheduler ---
test_T1_F13_01() { e2e_full_in_netns _t1_f13_01; }
_t1_f13_01() {
    _t1_boot_env 18123
    e2e_full_set_bw_cap gw gw0 40
    e2e_full_set_bw_cap gw gw1 2
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" --name "w.bin" --size-bytes 4194304 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    cp "$T1_WORK/seed1/w.bin" "$T1_WORK/seed2/w.bin"
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|1572864" \
        --seed "198.51.100.11:19051|${T1_WORK}/t.torrent|${T1_WORK}/seed2|1572864"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T1_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10

    local rx0_b rx1_b rx0_a rx1_a resp tid m0 m1
    m0="$(e2e_mark_for_iface wan0)"
    m1="$(e2e_mark_for_iface wan1)"
    rx0_b="$(e2e_full_sysfs_rx_bytes wan0)"
    rx1_b="$(e2e_full_sysfs_rx_bytes wan1)"
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"

    local saw_w0=0 saw_w1=0 saw_both_peers=0 deadline=$((SECONDS + 30))
    while (( SECONDS < deadline )); do
        local ss_now tor_j peer_seen
        ss_now="$(ss -tnemp 2>/dev/null || true)"
        tor_j="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/torrents" 2>/dev/null || echo '{}')"
        peer_seen="$(python3 - "$ss_now" "$tor_j" "$m0" "$m1" "$tid" <<'PY'
import json, re, sys
ss_txt, tor_raw, m0, m1, tid = sys.argv[1], sys.argv[2], int(sys.argv[3], 0), int(sys.argv[4], 0), sys.argv[5].lower()
w0, w1 = 0, 0
lines = ss_txt.splitlines()
i = 0
while i < len(lines):
    ln = lines[i]
    j = i + 1
    while j < len(lines) and lines[j].startswith((" ", "\t")):
        j += 1
    if ln.startswith("ESTAB") and (":19050" in ln or ":19051" in ln):
        blk = "\n".join(lines[i:j])
        m = re.search(r'fwmark:(0x[0-9a-fA-F]+|\d+)', blk)
        if m:
            mk = int(m.group(1), 0)
            if mk == m0:
                w0 = 1
            elif mk == m1:
                w1 = 1
    i = j
data = json.loads(tor_raw)
items = data if isinstance(data, list) else data.get("torrents", [])
for it in items:
    if tid and str(it.get("id", it.get("infohash", ""))).lower() != tid:
        continue
    pbw = it.get("peers_by_wan", {})
    if int(pbw.get("wan0", 0)) >= 1:
        w0 = 1
    if int(pbw.get("wan1", 0)) >= 1:
        w1 = 1
print(f"{w0} {w1}")
PY
)"
        [[ "${peer_seen%% *}" == "1" ]] && saw_w0=1
        [[ "${peer_seen##* }" == "1" ]] && saw_w1=1
        (( saw_w0 == 1 && saw_w1 == 1 )) && saw_both_peers=1
        if python3 - "$tor_j" "$tid" <<'PY'
import json, sys
data = json.loads(sys.argv[1])
tid = sys.argv[2].lower()
items = data if isinstance(data, list) else data.get("torrents", [])
for it in items:
    if tid and str(it.get("id", it.get("infohash", ""))).lower() != tid:
        continue
    prog = float(it.get("progress", 0.0))
    tot = int(it.get("total_bytes", 0))
    ver = int(it.get("verified_bytes", 0))
    st = str(it.get("state", "")).lower()
    if prog >= 0.9999 or (tot > 0 and ver >= tot) or st in ("seeding", "finished", "completed"):
        sys.exit(0)
sys.exit(1)
PY
        then
            break
        fi
        sleep 0.08
    done
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 15

    rx0_a="$(e2e_full_sysfs_rx_bytes wan0)"
    rx1_a="$(e2e_full_sysfs_rx_bytes wan1)"
    local j0 j1
    j0="$(e2e_full_iface_json "$T1_BASE_URL" wan0)"
    j1="$(e2e_full_iface_json "$T1_BASE_URL" wan1)"
    (( saw_both_peers == 1 )) || { e2e_err "Expected active BitTorrent peer connections observed on BOTH wan0 and wan1"; return 1; }
    (( rx1_a - rx1_b >= 131072 )) || { e2e_err "Expected wan1 sysfs rx >= 131072, got $((rx1_a - rx1_b))"; return 1; }
    (( rx0_a - rx0_b > rx1_a - rx1_b )) || { e2e_err "Expected fast wan0 rx > slow wan1 rx"; return 1; }
    python3 - "$j0" "$j1" <<'PY'
import json, sys
j0, j1 = json.loads(sys.argv[1]), json.loads(sys.argv[2])
r0 = int(j0.get("torrent_rx_bytes", 0))
r1 = int(j1.get("torrent_rx_bytes", 0))
assert r1 >= 131072, f"Expected wan1 torrent_rx_bytes >= 131072, got {j1}"
assert r0 > r1, f"Expected wan0 torrent_rx_bytes ({r0}) > wan1 ({r1})"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F13_02() { e2e_full_in_netns _t1_f13_02; }
_t1_f13_02() {
    _t1_boot_env 18124 $'[general]\nenable_utp = false\n'
    mkdir -p "$T1_WORK/seed3" "$T1_WORK/seed4" "$T1_WORK/seed5" "$T1_WORK/seed6"
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" --name "t1_f13_02.bin" --size-bytes 4194304 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local sdir
    for sdir in seed2 seed3 seed4 seed5 seed6; do
        cp "$T1_WORK/seed1/t1_f13_02.bin" "$T1_WORK/${sdir}/t1_f13_02.bin"
    done
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|524288" \
        --seed "198.51.100.11:19051|${T1_WORK}/t.torrent|${T1_WORK}/seed2|524288" \
        --seed "198.51.100.10:19052|${T1_WORK}/t.torrent|${T1_WORK}/seed3|524288" \
        --seed "198.51.100.11:19053|${T1_WORK}/t.torrent|${T1_WORK}/seed4|524288" \
        --seed "198.51.100.10:19054|${T1_WORK}/t.torrent|${T1_WORK}/seed5|524288" \
        --seed "198.51.100.11:19055|${T1_WORK}/t.torrent|${T1_WORK}/seed6|524288"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T1_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10

    python3 "$E2E_FULL_GW_SVC" ctl --sock "$T1_CTRL_SOCK" set_impairment --key "10.202.0.2" --drop-pct 100 >/dev/null
    e2e_full_wait_wan_state "$T1_BASE_URL" wan1 "DOWN" 15
    python3 "$E2E_FULL_GW_SVC" ctl --sock "$T1_CTRL_SOCK" clear_impairment --key "10.202.0.2" >/dev/null
    e2e_full_wait_wan_state "$T1_BASE_URL" wan1 "WARMUP" 10
    local t_enter
    t_enter="$(python3 -c 'import time; print(time.monotonic())')"

    local score_ready=0 tries=0
    while (( tries < 20 )); do
        local if_json
        if_json="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/interfaces" 2>/dev/null || echo '[]')"
        if python3 - "$if_json" <<'PY'
import json, sys
data = json.loads(sys.argv[1])
items = data if isinstance(data, list) else data.get("interfaces", [])
by_n = {it.get("ifname", it.get("name")): it for it in items}
j0, j1 = by_n.get("wan0", {}), by_n.get("wan1", {})
s0, s1 = float(j0.get("score", 0.0)), float(j1.get("score", 0.0))
st1 = str(j1.get("state", "")).upper()
sys.exit(0 if ("WARMUP" in st1 and s0 > 0.0 and s1 > 0.0 and s1 <= s0 * 0.5 + 1e-6) else 1)
PY
        then
            score_ready=1; break
        fi
        sleep 0.1; tries=$((tries + 1))
    done
    (( score_ready == 1 )) || { e2e_err "Expected wan1 score <= 0.5x wan0 upon entering WARMUP"; return 1; }

    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    sleep 2.0
    local diag
    diag="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/interfaces")"
    python3 - "$diag" <<'PY'
import json, sys
data = json.loads(sys.argv[1])
items = data if isinstance(data, list) else data.get("interfaces", [])
by_n = {it.get("ifname", it.get("name")): it for it in items}
w0, w1 = by_n["wan0"], by_n["wan1"]
assert "WARMUP" in str(w1.get("state", "")).upper(), f"Expected wan1 still in WARMUP at +2s: {w1}"
if "score" in w0 and "score" in w1:
    assert float(w1["score"]) <= float(w0["score"]) * 0.5 + 1e-6, f"Expected WARMUP score ramp <= 0.5x of healthy wan0: {w0} vs {w1}"
assert int(w0.get("torrent_rx_bytes", 0)) >= int(w1.get("torrent_rx_bytes", 0)), f"Expected healthy wan0 >= WARMUP wan1 rx bytes: {w0} vs {w1}"
PY
    e2e_full_wait_wan_state "$T1_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 16
    local t_done
    t_done="$(python3 -c 'import time; print(time.monotonic())')"
    python3 - "$t_enter" "$t_done" <<'PY'
import sys
dt = float(sys.argv[2]) - float(sys.argv[1])
assert 6.0 <= dt <= 16.0, f"Expected ~10s WARMUP duration before UP_HEALTHY, got {dt:.2f}s"
PY
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 25
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F13_03() { e2e_full_in_netns _t1_f13_03; }
_t1_f13_03() {
    _t1_boot_env 18125 $'[health]\nprobe_interval_ms = 200\n[interfaces.wan1]\nenabled = true\nmax_peers = 0\n'
    mkdir -p "$T1_WORK/dl2"
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t1.torrent" --name "t1_pin.bin" --size-bytes 3145728 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed2" --out-torrent "$T1_WORK/t2.torrent" --name "t2_new.bin" --size-bytes 1048576 --seed 1303 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t1.torrent|${T1_WORK}/seed1|196608" \
        --seed "198.51.100.11:19052|${T1_WORK}/t2.torrent|${T1_WORK}/seed2|262144"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T1_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10

    local m0 m1 resp1 tid1 pinned_local="" tries=0
    m0="$(e2e_mark_for_iface wan0)"
    m1="$(e2e_mark_for_iface wan1)"
    resp1="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t1.torrent" "$T1_WORK/dl")"
    tid1="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp1")"

    # Observe active ESTAB peer socket on wan0 (fwmark:$m0) BEFORE impairing wan0 to DEGRADED.
    while (( tries < 40 )); do
        local ss_probe_txt
        ss_probe_txt="$(ss -tnemp 2>/dev/null || true)"
        pinned_local="$(python3 - "$m0" "$ss_probe_txt" <<'PY'
import re, sys
exp_m = int(sys.argv[1], 0)
lines = sys.argv[2].splitlines()
for i, ln in enumerate(lines):
    if ln.startswith("ESTAB") and ":19050" in ln:
        blk = ln
        j = i + 1
        while j < len(lines) and lines[j].startswith((" ", "\t")):
            blk += "\n" + lines[j]
            j += 1
        m = re.search(r'fwmark:(0x[0-9a-fA-F]+|\d+)', blk)
        if m and int(m.group(1), 0) == exp_m:
            parts = ln.split()
            if len(parts) >= 4:
                print(parts[3])
                sys.exit(0)
sys.exit(1)
PY
        )" && break || pinned_local=""
        sleep 0.15; tries=$((tries + 1))
    done
    [[ -n "$pinned_local" ]] || { e2e_err "Expected active ESTAB socket on wan0 (fwmark:$m0 -> :19050) before DEGRADED"; return 1; }

    # Unlock wan1 and impair wan0 to DEGRADED while t1 is active on wan0.
    e2e_full_api_post "$T1_BASE_URL" "/api/v1/interfaces/wan1/config" '{"max_peers":32}' >/dev/null
    e2e_full_set_link_impairment gw0 180 15 2 "$T1_CTRL_SOCK" "10.201.0.2"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "DEGRADED" 12

    # Verify the pre-existing wan0 ESTAB socket remains pinned and alive (not aborted by DEGRADED).
    local ss_deg
    ss_deg="$(ss -tnemp 2>/dev/null || true)"
    python3 - "$ss_deg" "$pinned_local" "$m0" <<'PY'
import re, sys
ss_txt, local_ep, exp_m = sys.argv[1], sys.argv[2], int(sys.argv[3], 0)
lines = ss_txt.splitlines()
for i, ln in enumerate(lines):
    if ln.startswith("ESTAB") and local_ep in ln and ":19050" in ln:
        blk = ln
        j = i + 1
        while j < len(lines) and lines[j].startswith((" ", "\t")):
            blk += "\n" + lines[j]
            j += 1
        m = re.search(r'fwmark:(0x[0-9a-fA-F]+|\d+)', blk)
        if m and int(m.group(1), 0) == exp_m:
            sys.exit(0)
sys.stderr.write(f"Pre-existing wan0 socket {local_ep} (fwmark {hex(exp_m)}) did not stay pinned across DEGRADED:\n{ss_txt}\n")
sys.exit(1)
PY

    # Now add a second torrent; new peer assignments must avoid DEGRADED wan0 and use wan1.
    local stop_f="$T1_WORK/f13_03.stop" p1 resp2 tid2 t2_seen_w1=0
    e2e_start_probe p1 wan1 "$T1_WORK/p1.txt" "$T1_WORK/p1.ready" "$stop_f"
    resp2="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t2.torrent" "$T1_WORK/dl2")"
    tid2="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp2")"

    tries=0
    while (( tries < 35 )); do
        local ss_t2
        ss_t2="$(ss -tnemp 2>/dev/null || true)"
        if python3 - "$ss_t2" "$m0" "$m1" <<'PY'
import re, sys
ss_txt, m0, m1 = sys.argv[1], int(sys.argv[2], 0), int(sys.argv[3], 0)
lines = ss_txt.splitlines()
saw_m1 = False
for i, ln in enumerate(lines):
    if ":19052" in ln:
        blk = ln
        j = i + 1
        while j < len(lines) and lines[j].startswith((" ", "\t")):
            blk += "\n" + lines[j]
            j += 1
        m = re.search(r'fwmark:(0x[0-9a-fA-F]+|\d+)', blk)
        if m:
            val = int(m.group(1), 0)
            if val == m0:
                sys.stderr.write(f"New peer :19052 erroneously steered to DEGRADED wan0 ({hex(m0)}):\n{ss_txt}\n")
                sys.exit(2)
            if val == m1 and ln.startswith("ESTAB"):
                saw_m1 = True
sys.exit(0 if saw_m1 else 1)
PY
        then
            t2_seen_w1=1; break
        else
            local py_rc=$?
            if (( py_rc == 2 )); then
                return 1
            fi
        fi
        sleep 0.15; tries=$((tries + 1))
    done
    (( t2_seen_w1 == 1 )) || { e2e_err "Expected new torrent peer :19052 steered to wan1 (fwmark:$m1)"; return 1; }

    local tor_j
    tor_j="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/torrents")"
    python3 - "$tor_j" "$tid2" <<'PY'
import json, sys
data = json.loads(sys.argv[1])
tid2 = sys.argv[2].lower()
items = data if isinstance(data, list) else data.get("torrents", [])
for it in items:
    if str(it.get("id", it.get("infohash", ""))).lower() == tid2:
        pbw = it.get("peers_by_wan", {})
        assert int(pbw.get("wan0", 0)) == 0, f"DEGRADED wan0 assigned to new torrent {tid2}: {it}"
PY

    e2e_full_wait_torrent "$T1_BASE_URL" "$tid2" 25
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid1" 40
    e2e_stop_probes "$stop_f" "$p1"
    e2e_assert_probe_positive "$T1_WORK/p1.txt" ipv4_tcp
    [[ "$(sha256sum "$T1_WORK/seed1/t1_pin.bin" | awk '{print $1}')" == "$(sha256sum "$T1_WORK/dl/t1_pin.bin" | awk '{print $1}')" ]]
    [[ "$(sha256sum "$T1_WORK/seed2/t2_new.bin" | awk '{print $1}')" == "$(sha256sum "$T1_WORK/dl2/t2_new.bin" | awk '{print $1}')" ]]
    local j1
    j1="$(e2e_full_iface_json "$T1_BASE_URL" wan1)"
    python3 - "$j1" <<'PY'
import json, sys
j1 = json.loads(sys.argv[1])
assert int(j1.get("torrent_rx_bytes", 0)) >= 900000, f"Expected healthy wan1 to carry t2: {j1}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F13_04() { e2e_full_in_netns _t1_f13_04; }
_t1_f13_04() {
    _t1_boot_env 18126 $'[interfaces.wan1]\nenabled = true\nmax_peers = 1\n'
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" --size-bytes 2097152 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|262144" \
        --seed "198.51.100.11:19051|${T1_WORK}/t.torrent|${T1_WORK}/seed1|262144"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10
    e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl" >/dev/null
    sleep 1.5
    local j1
    j1="$(e2e_full_iface_json "$T1_BASE_URL" wan1)"
    python3 - "$j1" <<'PY'
import json, sys
it = json.loads(sys.argv[1])
assert int(it.get("active_peers", 0)) <= 1, f"max_peers=1 exceeded on wan1: {it}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F13_05() { e2e_full_in_netns _t1_f13_05; }
_t1_f13_05() {
    _t1_boot_env 18127 $'[general]\nenable_utp = false\n[interfaces.wan1]\nenabled = true\ncost_weight = 5.0\n'
    mkdir -p "$T1_WORK/seed3" "$T1_WORK/seed4" "$T1_WORK/seed5" "$T1_WORK/seed6"
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" --name "t1_f13_05.bin" --size-bytes 4194304 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local sdir
    for sdir in seed2 seed3 seed4 seed5 seed6; do
        cp "$T1_WORK/seed1/t1_f13_05.bin" "$T1_WORK/${sdir}/t1_f13_05.bin"
    done
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|524288" \
        --seed "198.51.100.11:19051|${T1_WORK}/t.torrent|${T1_WORK}/seed2|524288" \
        --seed "198.51.100.10:19052|${T1_WORK}/t.torrent|${T1_WORK}/seed3|524288" \
        --seed "198.51.100.11:19053|${T1_WORK}/t.torrent|${T1_WORK}/seed4|524288" \
        --seed "198.51.100.10:19054|${T1_WORK}/t.torrent|${T1_WORK}/seed5|524288" \
        --seed "198.51.100.11:19055|${T1_WORK}/t.torrent|${T1_WORK}/seed6|524288"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T1_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10

    local converged=0 tries=0
    while (( tries < 40 )); do
        if python3 - "$(e2e_full_iface_json "$T1_BASE_URL" wan0)" "$(e2e_full_iface_json "$T1_BASE_URL" wan1)" <<'PY'
import json, sys
j0, j1 = json.loads(sys.argv[1]), json.loads(sys.argv[2])
s0, s1 = float(j0.get("score", 0.0)), float(j1.get("score", 0.0))
cw1 = float(j1.get("cost_weight", 1.0))
sys.exit(0 if (cw1 >= 5.0 and s0 > 0.0 and s1 > 0.0 and s1 <= 0.35 * s0) else 1)
PY
        then
            converged=1; break
        fi
        sleep 0.15; tries=$((tries + 1))
    done
    (( converged == 1 )) || { e2e_err "Expected wan1 score to reflect cost_weight=5.0 (<= 0.35x wan0)"; return 1; }

    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 25
    local j0 j1
    j0="$(e2e_full_iface_json "$T1_BASE_URL" wan0)"
    j1="$(e2e_full_iface_json "$T1_BASE_URL" wan1)"
    python3 - "$j0" "$j1" <<'PY'
import json, sys
j0, j1 = json.loads(sys.argv[1]), json.loads(sys.argv[2])
assert float(j1.get("cost_weight", 1.0)) >= 5.0
assert int(j0.get("torrent_rx_bytes", 0)) >= int(j1.get("torrent_rx_bytes", 0)), f"Expected wan0 >= wan1: {j0} vs {j1}"
PY
    e2e_full_stop_daemon "$d_pid"
}

# --- F14: Connection Recovery & Failover ---
test_T1_F14_01() { e2e_full_in_netns _t1_f14_01; }
_t1_f14_01() {
    _t1_boot_env 18128 $'[interfaces.wan1]\nenabled = false\n'
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" --size-bytes 4194304 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|262144"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl" >/dev/null
    local m0 ss_out pre_seen=0 tries=0
    m0="$(e2e_mark_for_iface wan0)"
    while (( tries < 40 )); do
        ss_out="$(ss -tnemp 2>/dev/null || true)"
        if python3 - "$m0" "$ss_out" <<'PY'
import re, sys
exp_m = int(sys.argv[1], 0)
lines = sys.argv[2].splitlines()
for i, ln in enumerate(lines):
    if ln.startswith("ESTAB") and ":19050" in ln:
        blk = ln
        j = i + 1
        while j < len(lines) and lines[j].startswith((" ", "\t")):
            blk += "\n" + lines[j]
            j += 1
        m = re.search(r'fwmark:(0x[0-9a-fA-F]+|\d+)', blk)
        if m and int(m.group(1), 0) == exp_m:
            sys.exit(0)
sys.exit(1)
PY
        then
            pre_seen=1; break
        fi
        sleep 0.2; tries=$((tries + 1))
    done
    (( pre_seen == 1 )) || { e2e_err "Expected active wan0 ESTAB peer socket (fwmark:${m0} -> :19050) before DOWN"; return 1; }
    e2e_full_set_link_impairment gw0 0 0 100 "$T1_CTRL_SOCK" "10.201.0.2"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "DOWN" 15
    ss_out="$(ss -tnemp 2>/dev/null || true)"
    python3 - "$m0" "$ss_out" <<'PY'
import re, sys
exp_m = int(sys.argv[1], 0)
lines = sys.argv[2].splitlines()
survivors = []
i = 0
while i < len(lines):
    ln = lines[i]
    j = i + 1
    while j < len(lines) and lines[j].startswith((" ", "\t")):
        j += 1
    blk = "\n".join(lines[i:j])
    i = j
    if not (ln.startswith("ESTAB") or ln.startswith("SYN-SENT")):
        continue
    # Exclude intentional out-of-band HealthMonitor probe sockets (:19010)
    # on an interface that remains admin_up && carrier_up.
    if ":19010" in ln:
        continue
    m = re.search(r'fwmark:(0x[0-9a-fA-F]+|\d+)', blk)
    if m and int(m.group(1), 0) == exp_m:
        survivors.append(blk)
if survivors:
    sys.stderr.write(f"Expected zero active/connecting peer sockets on DOWN wan0 (fwmark {hex(exp_m)}), found:\n" + "\n".join(survivors) + "\n")
    sys.exit(1)
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F14_02() { e2e_full_in_netns _t1_f14_02; }
_t1_f14_02() {
    _t1_boot_env 18129
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" --size-bytes 4194304 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|524288"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T1_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10

    local m0 resp tid
    m0="$(e2e_mark_for_iface wan0)"
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    sleep 1.0

    local log_before
    log_before="$(python3 "$E2E_FULL_GW_SVC" ctl --sock "$T1_CTRL_SOCK" get_tracker_log)"
    e2e_full_api_post "$T1_BASE_URL" "/api/v1/interfaces/wan0/disable" >/dev/null
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "DISABLED" 8

    local ss_after
    ss_after="$(ss -tnemp 2>/dev/null || true)"
    python3 - "$m0" "$ss_after" <<'PY'
import re, sys
exp_m = int(sys.argv[1], 0)
lines = sys.argv[2].splitlines()
survivors = []
i = 0
while i < len(lines):
    ln = lines[i]
    j = i + 1
    while j < len(lines) and lines[j].startswith((" ", "\t")):
        j += 1
    blk = "\n".join(lines[i:j])
    i = j
    # Ignore kernel-orphaned TCP teardown states (ino:0 FIN-WAIT-1/TIME-WAIT/LAST-ACK)
    # whose FIN/RST is dropped by jumpup_antileak after close().
    if not (ln.startswith("ESTAB") or ln.startswith("SYN-SENT") or "users:" in blk):
        continue
    m = re.search(r'fwmark:(0x[0-9a-fA-F]+|\d+)', blk)
    has_m0 = bool(m and int(m.group(1), 0) == exp_m)
    has_w0_peer = bool(re.search(r'10\.201\.0\.2(?:%[^:\s]+)?:\d+\s+\S+:19050\b', ln))
    if has_m0 or has_w0_peer:
        survivors.append(blk)
if survivors:
    sys.stderr.write("Expected 0 active/process-owned wan0 peer sockets after disable, found:\n" + "\n".join(survivors) + "\n")
    sys.exit(1)
PY

    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 25
    local log_after
    log_after="$(python3 "$E2E_FULL_GW_SVC" ctl --sock "$T1_CTRL_SOCK" get_tracker_log)"
    python3 - "$log_before" "$log_after" <<'PY'
import json, sys
before_n = len(json.loads(sys.argv[1]).get("entries", []))
entries_after = json.loads(sys.argv[2]).get("entries", [])
new_entries = entries_after[before_n:]
assert any(e.get("client_ip") in ("10.202.0.2", "fd00:202::2") for e in new_entries), (
    f"Expected tracker re-announce from wan1 (10.202.0.2) after wan0 disable, new_entries={new_entries}"
)
assert all(e.get("client_ip") not in ("10.201.0.2", "fd00:201::2") for e in new_entries), (
    f"Disabled wan0 emitted tracker announce after disable: {new_entries}"
)
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F14_03() { e2e_full_in_netns _t1_f14_03; }
_t1_f14_03() {
    _t1_boot_env 18130
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" --name "failover.bin" --size-bytes 3145728 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|524288"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T1_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10

    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    sleep 1.0
    ip link set wan0 down
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "DOWN" 10
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 30
    [[ "$(sha256sum "$T1_WORK/seed1/failover.bin" | awk '{print $1}')" == "$(sha256sum "$T1_WORK/dl/failover.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F14_04() { e2e_full_in_netns _t1_f14_04; }
_t1_f14_04() {
    _t1_boot_env 18131
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10

    ip link set wan0 down
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "DOWN" 10
    ip link set wan0 up
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "WARMUP" 10
    local t_enter t_done
    t_enter="$(python3 -c 'import time; print(time.monotonic())')"
    sleep 2.0
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "WARMUP" 3
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 16
    t_done="$(python3 -c 'import time; print(time.monotonic())')"
    python3 - "$t_enter" "$t_done" <<'PY'
import sys
dt = float(sys.argv[2]) - float(sys.argv[1])
assert 6.0 <= dt <= 16.0, f"Expected ~10s WARMUP duration before UP_HEALTHY, got {dt:.2f}s"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F14_05() { e2e_full_in_netns _t1_f14_05; }
_t1_f14_05() {
    _t1_boot_env 18132 $'[general]\nstrict_unmarked = true\n'
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" --size-bytes 1048576 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|262144"
    local stop_f="$T1_WORK/f14_05.stop" p2
    e2e_start_probe p2 wan2 "$T1_WORK/p2.txt" "$T1_WORK/p2.ready" "$stop_f"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl" >/dev/null
    sleep 0.8
    ip link set wan0 down
    sleep 1.5
    e2e_stop_probes "$stop_f" "$p2"
    e2e_assert_probe_zero "$T1_WORK/p2.txt" total
    e2e_full_stop_daemon "$d_pid"
}

# --- F15: Download Verification Engine (verifier) ---
test_T1_F15_01() { e2e_full_in_netns _t1_f15_01; }
_t1_f15_01() {
    _t1_boot_env 18133
    python3 "$E2E_FULL_GW_SVC" make-torrent --version v1 --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/v1.torrent" --name "bep3.bin" --size-bytes 1048576 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/v1.torrent|${T1_WORK}/seed1|0"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/v1.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 20
    [[ "$(sha256sum "$T1_WORK/seed1/bep3.bin" | awk '{print $1}')" == "$(sha256sum "$T1_WORK/dl/bep3.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F15_02() { e2e_full_in_netns _t1_f15_02; }
_t1_f15_02() {
    _t1_boot_env 18134
    python3 "$E2E_FULL_GW_SVC" make-torrent --version v2 --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/v2.torrent" --name "bep52.bin" --size-bytes 1048576 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/v2.torrent|${T1_WORK}/seed1|0"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/v2.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 20
    [[ "$(sha256sum "$T1_WORK/seed1/bep52.bin" | awk '{print $1}')" == "$(sha256sum "$T1_WORK/dl/bep52.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F15_03() { e2e_full_in_netns _t1_f15_03; }
_t1_f15_03() {
    _t1_boot_env 18135
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" \
        --name "quarantine.bin" --size-bytes 1048576 --piece-size 16384 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid c_ready="$T1_WORK/corrupt.ready"
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|131072"
    e2e_full_peer_exec python3 "$E2E_FULL_GW_SVC" seed --listen 198.51.100.11:19051 --torrent "$T1_WORK/t.torrent" --save-dir "$T1_WORK/seed2" --corrupt --ready-file "$c_ready" --timeout-sec 30 &
    e2e_ns_register_pid $!
    local i=0; while [[ ! -f "$c_ready" ]] && (( i < 100 )); do sleep 0.02; i=$((i+1)); done

    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 25

    # Verify corrupt peer 198.51.100.11 is quarantined (0 active sockets + quarantine/ban alert)
    local ss_now alerts diag
    ss_now="$(ss -tnemp)"
    if printf '%s\n' "$ss_now" | grep -qE '^ESTAB\b.*198\.51\.100\.11:19051\b'; then
        e2e_err "Quarantined corrupt peer 198.51.100.11:19051 still has active ESTAB socket"
        return 1
    fi
    alerts="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/alerts")"
    diag="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/diagnostics")"
    python3 - "$alerts" "$diag" <<'PY'
import sys
combined = (sys.argv[1] + "\n" + sys.argv[2]).lower()
assert any(k in combined for k in ("hash_fail", "hash fail", "peer_ban", "quarantin", "bad_piece")), (
    f"Expected hash_fail / peer_ban / quarantine event:\nALERTS={sys.argv[1]}\nDIAG={sys.argv[2]}"
)
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F15_04() { e2e_full_in_netns _t1_f15_04; }
_t1_f15_04() {
    _t1_boot_env 18136
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" \
        --name "mixed_swarm.bin" --size-bytes 1048576 --piece-size 16384 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid c_ready="$T1_WORK/corrupt.ready"
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|262144"
    e2e_full_peer_exec python3 "$E2E_FULL_GW_SVC" seed --listen 198.51.100.11:19051 --torrent "$T1_WORK/t.torrent" --save-dir "$T1_WORK/seed2" --corrupt --ready-file "$c_ready" --timeout-sec 30 &
    e2e_ns_register_pid $!
    local i=0; while [[ ! -f "$c_ready" ]] && (( i < 100 )); do sleep 0.02; i=$((i+1)); done

    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 25
    [[ "$(sha256sum "$T1_WORK/seed1/mixed_swarm.bin" | awk '{print $1}')" == "$(sha256sum "$T1_WORK/dl/mixed_swarm.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F15_05() { e2e_full_in_netns _t1_f15_05; }
_t1_f15_05() {
    _t1_boot_env 18137
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" \
        --name "verified_bytes.bin" --size-bytes 1572864 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|0"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid st tor
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 20
    st="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/status")"
    tor="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/torrents")"
    python3 - "$st" "$tor" "$tid" <<'PY'
import json, sys
st = json.loads(sys.argv[1])
tor = json.loads(sys.argv[2])
tid = sys.argv[3].lower()
items = tor if isinstance(tor, list) else tor.get("torrents", [])
match = [it for it in items if str(it.get("id", it.get("infohash", ""))).lower() == tid]
assert len(match) == 1, f"Missing torrent {tid}: {items}"
assert int(match[0].get("verified_bytes", 0)) == 1572864, f"Expected verified_bytes==1572864: {match[0]}"
assert int(st.get("verified_bytes", 0)) >= 1572864, f"Expected status verified_bytes>=1572864: {st}"
PY
    e2e_full_stop_daemon "$d_pid"
}

# --- F16: Web Dashboard UI & HTTP/WS API ---
test_T1_F16_01() { e2e_full_in_netns _t1_f16_01; }
_t1_f16_01() {
    _t1_boot_env 18138
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    local html
    html="$(e2e_full_api_get "$T1_BASE_URL" "/")"
    [[ -n "$html" ]]
    grep -qiE "<html|<!doctype" <<<"$html" >/dev/null
    grep -F "/api/v1/" <<<"$html" >/dev/null
    e2e_full_run_spa_check --url "$T1_BASE_URL" --verbose
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F16_02() { e2e_full_in_netns _t1_f16_02; }
_t1_f16_02() {
    _t1_boot_env 18139
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T1_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10

    local st ifaces k_addr k_link
    st="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/status")"
    ifaces="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/interfaces")"
    k_addr="$(ip -j addr show)"
    k_link="$(ip -j link show)"
    python3 - "$st" "$ifaces" "$k_addr" "$k_link" <<'PY'
import json, sys
st = json.loads(sys.argv[1])
if_raw = json.loads(sys.argv[2])
ifaces = if_raw if isinstance(if_raw, list) else if_raw.get("interfaces", [])
by_name = {it.get("ifname", it.get("name")): it for it in ifaces}
k_addr = {it["ifname"]: it for it in json.loads(sys.argv[3]) if "ifname" in it}
k_link = {it["ifname"]: it for it in json.loads(sys.argv[4]) if "ifname" in it}

assert "linux" in json.dumps(st).lower(), f"Expected linux platform in /api/v1/status: {st}"
assert int(st.get("active_torrents", 0)) == 0
assert int(st.get("verified_bytes", 0)) == 0
for w in ("wan0", "wan1", "wan2"):
    assert w in by_name, f"Missing {w} in /api/v1/interfaces: {list(by_name)}"
    it = by_name[w]
    assert int(it["ifindex"]) == int(k_link[w]["ifindex"]), f"{w} ifindex mismatch"
    mac_k = str(k_link[w].get("address", "")).lower()
    mac_api = str(it.get("mac_addr", it.get("mac", ""))).lower()
    if mac_api:
        assert mac_api == mac_k, f"{w} mac mismatch: {mac_api} vs {mac_k}"
    k_v4 = [a["local"] for a in k_addr[w].get("addr_info", []) if a.get("family") == "inet"]
    for ip4 in k_v4:
        assert ip4 in json.dumps(it), f"{w} IPv4 {ip4} missing in API {it}"
assert by_name["wan0"].get("enabled") is True and "HEALTHY" in str(by_name["wan0"].get("state", "")).upper()
assert by_name["wan2"].get("enabled") is False or "DISABLED" in str(by_name["wan2"].get("state", "")).upper()
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F16_03() { e2e_full_in_netns _t1_f16_03; }
_t1_f16_03() {
    _t1_boot_env 18140
    mkdir -p "$T1_WORK/dl2"
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t1.torrent" \
        --name "keep_me.bin" --size-bytes 524288 --seed 16031 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed2" --out-torrent "$T1_WORK/t2.torrent" \
        --name "delete_me.bin" --size-bytes 524288 --seed 16032 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t1.torrent|${T1_WORK}/seed1|0" \
        --seed "198.51.100.10:19051|${T1_WORK}/t2.torrent|${T1_WORK}/seed2|0"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10

    # Phase A: pause, resume, complete, then remove with delete_files=false (preserves disk payload).
    local resp1 tid1
    resp1="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t1.torrent" "$T1_WORK/dl")"
    tid1="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp1")"
    e2e_full_api_post "$T1_BASE_URL" "/api/v1/torrents/${tid1}/pause" >/dev/null
    e2e_full_api_post "$T1_BASE_URL" "/api/v1/torrents/${tid1}/resume" >/dev/null
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid1" 20
    [[ -f "$T1_WORK/dl/keep_me.bin" ]] || { e2e_err "Expected $T1_WORK/dl/keep_me.bin on disk before remove"; return 1; }
    e2e_full_api_post "$T1_BASE_URL" "/api/v1/torrents/${tid1}/remove" '{"delete_files":false}' >/dev/null
    local list_j
    list_j="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/torrents")"
    python3 - "$tid1" "$list_j" <<'PY'
import json, sys
tid, data = sys.argv[1], json.loads(sys.argv[2])
items = data if isinstance(data, list) else data.get("torrents", [])
assert all(str(it.get("id", it.get("infohash", ""))) != tid for it in items), f"Removed torrent {tid} still listed: {items}"
PY
    [[ -f "$T1_WORK/dl/keep_me.bin" ]] || { e2e_err "delete_files=false unexpectedly removed $T1_WORK/dl/keep_me.bin"; return 1; }

    # Phase B: complete second torrent, then remove with delete_files=true (removes disk payload).
    local resp2 tid2 tries=0 deleted=0
    resp2="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t2.torrent" "$T1_WORK/dl2")"
    tid2="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp2")"
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid2" 20
    [[ -f "$T1_WORK/dl2/delete_me.bin" ]] || { e2e_err "Expected $T1_WORK/dl2/delete_me.bin on disk before delete_files=true"; return 1; }
    e2e_full_api_post "$T1_BASE_URL" "/api/v1/torrents/${tid2}/remove" '{"delete_files":true}' >/dev/null
    list_j="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/torrents")"
    python3 - "$tid2" "$list_j" <<'PY'
import json, sys
tid, data = sys.argv[1], json.loads(sys.argv[2])
items = data if isinstance(data, list) else data.get("torrents", [])
assert all(str(it.get("id", it.get("infohash", ""))) != tid for it in items), f"Removed torrent {tid} still listed: {items}"
PY
    while (( tries < 50 )); do
        if [[ ! -e "$T1_WORK/dl2/delete_me.bin" ]]; then
            deleted=1; break
        fi
        sleep 0.1; tries=$((tries + 1))
    done
    (( deleted == 1 )) || { e2e_err "delete_files=true did not remove $T1_WORK/dl2/delete_me.bin from disk"; return 1; }
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F16_04() { e2e_full_in_netns _t1_f16_04; }
_t1_f16_04() {
    _t1_boot_env 18141
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"

    e2e_full_api_post "$T1_BASE_URL" "/api/v1/interfaces/wan0/config" '{"cost_weight":3.5,"max_peers":12,"metered":true,"metered_cap_mb":100}' >/dev/null
    local j0
    j0="$(e2e_full_iface_json "$T1_BASE_URL" wan0)"
    python3 - "$j0" <<'PY'
import json, sys
it = json.loads(sys.argv[1])
assert abs(float(it["cost_weight"]) - 3.5) < 0.01, f"cost_weight mismatch: {it}"
assert int(it["max_peers"]) == 12, f"max_peers mismatch: {it}"
assert it.get("metered", it.get("is_metered")) is True, f"metered mismatch: {it}"
cap_mb = int(it.get("metered_cap_mb", 0))
lim_b = int(it.get("metered_limit_bytes", 0))
assert cap_mb == 100 or lim_b == 104857600, f"metered cap mismatch: {it}"
PY
    e2e_full_api_post "$T1_BASE_URL" "/api/v1/interfaces/wan0/disable" >/dev/null
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "DISABLED" 8
    e2e_full_api_post "$T1_BASE_URL" "/api/v1/interfaces/wan0/enable" >/dev/null
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "WARMUP|UP_HEALTHY|HEALTHY" 10
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F16_05() { e2e_full_in_netns _t1_f16_05; }
_t1_f16_05() {
    _t1_boot_env 18142
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10

    local ws_out="$T1_WORK/ws.jsonl" rest_st rest_if
    e2e_full_ws_collect "ws://127.0.0.1:${T1_UI_PORT}/api/v1/ws" 3 8 "$ws_out"
    rest_st="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/status")"
    rest_if="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/interfaces")"
    python3 - "$ws_out" "$rest_st" "$rest_if" <<'PY'
import json, sys
lines = [json.loads(ln) for ln in open(sys.argv[1], encoding="utf-8") if ln.strip()]
rest_st = json.loads(sys.argv[2])
rest_if_raw = json.loads(sys.argv[3])
rest_if = {it.get("ifname", it.get("name")): it for it in (rest_if_raw if isinstance(rest_if_raw, list) else rest_if_raw.get("interfaces", []))}

assert len(lines) == 3, f"Expected 3 WS frames, got {len(lines)}"
for item in lines:
    p = item["payload"]
    assert isinstance(p, dict), f"WS payload not dict: {p}"
    ifaces = p.get("interfaces", [])
    assert isinstance(ifaces, list) and len(ifaces) >= 2, f"Expected interfaces list in WS frame: {p}"
    ws_by_n = {it.get("ifname", it.get("name")): it for it in ifaces}
    for w in ("wan0", "wan1", "wan2"):
        assert w in ws_by_n, f"Missing {w} in WS frame: {p}"
    assert str(ws_by_n["wan0"].get("state", "")).upper() == str(rest_if["wan0"].get("state", "")).upper()
    st_block = p.get("status", p)
    assert int(st_block.get("verified_bytes", 0)) == int(rest_st.get("verified_bytes", 0))
dt = lines[-1]["ts"] - lines[0]["ts"]
assert 1.2 <= dt <= 3.5, f"Expected ~1s interval across 2 gaps, got total dt={dt:.2f}s"
PY
    e2e_full_run_spa_check --url "$T1_BASE_URL" --check-ws --ws-count 2 --verbose
    e2e_full_stop_daemon "$d_pid"
}

# --- F17: Optional MPTCP / VPS Tunnel ---
test_T1_F17_01() { e2e_full_in_netns _t1_f17_01; }
_t1_f17_01() {
    _t1_boot_env 18143
    sysctl -qw net.mptcp.enabled=1
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    local st
    st="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/status")"
    python3 - "$st" "$REPO_ROOT" <<'PY'
import json, os, sys
d = json.loads(sys.argv[1])
m = d.get("mptcp", d)
assert m.get("supported") is True or m.get("mptcp_supported") is True, f"Expected mptcp supported=true: {d}"
root = sys.argv[2]
for sub in ("windows", "macos"):
    src_txt = "\n".join(
        open(os.path.join(root, "src", "platform", sub, f), encoding="utf-8").read()
        for f in sorted(os.listdir(os.path.join(root, "src", "platform", sub)))
        if f.endswith((".cpp", ".hpp"))
    )
    assert "mptcp_supported = false" in src_txt, f"Expected {sub} PAL capabilities to report mptcp_supported = false"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F17_02() { e2e_full_in_netns _t1_f17_02; }
_t1_f17_02() {
    _t1_boot_env 18144
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" --name "arch_a.bin" --size-bytes 1048576 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|0"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    local st
    st="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/status")"
    python3 - "$st" <<'PY'
import json, sys
d = json.loads(sys.argv[1])
m = d.get("mptcp", d)
assert m.get("tunnel_active") is False, f"Expected tunnel_active=false when unconfigured: {d}"
PY
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 20
    [[ "$(sha256sum "$T1_WORK/seed1/arch_a.bin" | awk '{print $1}')" == "$(sha256sum "$T1_WORK/dl/arch_a.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F17_03() { e2e_full_in_netns _t1_f17_03; }
_t1_f17_03() {
    _t1_boot_env 18145
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010 --mptcp-echo 198.51.100.10:19040
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_api_post "$T1_BASE_URL" "/api/v1/mptcp" '{"enabled":true,"vps_host":"198.51.100.10","vps_port":19040}' >/dev/null
    local st
    st="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/status")"
    python3 - "$st" <<'PY'
import json, sys
d = json.loads(sys.argv[1])
assert d.get("mptcp", {}).get("enabled") is True, f"Expected mptcp.enabled=true: {d}"
PY
    e2e_full_api_post "$T1_BASE_URL" "/api/v1/mptcp" '{"enabled":false}' >/dev/null
    st="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/status")"
    python3 - "$st" <<'PY'
import json, sys
d = json.loads(sys.argv[1])
assert d.get("mptcp", {}).get("enabled") is False, f"Expected mptcp.enabled=false: {d}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F17_04() { e2e_full_in_netns _t1_f17_04; }
_t1_f17_04() {
    _t1_boot_env 18146 $'[mptcp]\nenabled = true\nvps_host = "198.51.100.10"\nvps_port = 19045\npath_manager = "kernel"\n'
    sysctl -qw net.mptcp.enabled=1
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" --name "mptcp.bin" --size-bytes 4194304 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 \
        --tracker-http 198.51.100.10:19030 \
        --tcp-echo 198.51.100.10:19041 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|524288" \
        --mptcp-relay "198.51.100.10:19045=198.51.100.10:19050" \
        --mptcp-socks5 "198.51.100.10:19046"

    nstat -az MPTcp* >/dev/null 2>&1 || true
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T1_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10

    # Wait for mptcp_mod VPS probe to bring tunnel_active == true before starting the torrent
    local tries=0 active=0 st=""
    while (( tries < 40 )); do
        st="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/status")"
        if python3 - "$st" <<'PY'
import json, sys
d = json.loads(sys.argv[1])
m = d.get("mptcp", {})
sys.exit(0 if m.get("enabled") is True and m.get("tunnel_active") is True else 1)
PY
        then
            active=1; break
        fi
        sleep 0.2; tries=$((tries + 1))
    done
    (( active == 1 )) || { e2e_err "Expected mptcp.tunnel_active == true for reachable VPS relay: $st"; return 1; }

    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    local ss_txt nstat_txt
    e2e_full_wait_mptcp_subflows ss_txt "10.201.0.2,10.202.0.2" 10
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 30
    nstat_txt="$(nstat -az MPTcp*)"
    e2e_full_assert_mptcp_subflows "$ss_txt" "$nstat_txt" "10.201.0.2,10.202.0.2"
    [[ "$(sha256sum "$T1_WORK/seed1/mptcp.bin" | awk '{print $1}')" == "$(sha256sum "$T1_WORK/dl/mptcp.bin" | awk '{print $1}')" ]]

    # Also verify pure SOCKS5-over-IPPROTO_MPTCP endpoint on 19046 and inspect mptcp_relay_stats
    local s5_out gw_stats mptcp_mark
    mptcp_mark="${E2E_FULL_MPTCP_MARK:-0x2000}"
    s5_out="$(python3 "$E2E_FULL_GW_SVC" mptcp-client \
        --target 198.51.100.10:19046 --socks5-target 198.51.100.10:19041 \
        --mark "$mptcp_mark" --payload "t1-f17-socks5")"
    [[ "$s5_out" == "TCP:t1-f17-socks5" ]]
    gw_stats="$(python3 "$E2E_FULL_GW_SVC" ctl --sock "$T1_CTRL_SOCK" get_stats)"
    python3 - "$gw_stats" <<'PY'
import json, sys
st = json.loads(sys.argv[1])
rs = st.get("mptcp_relay_stats", {})
assert rs.get("connections", 0) >= 2, f"Expected >= 2 relay connections in {st}"
assert rs.get("socks5_connections", 0) >= 1, f"Expected socks5_connections >= 1 in {st}"
assert rs.get("bytes_up", 0) > 0 and rs.get("bytes_down", 0) > 0, f"Expected positive relay bytes in {st}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F17_05() { e2e_full_in_netns _t1_f17_05; }
_t1_f17_05() {
    _t1_boot_env 18147 $'[mptcp]\nenabled = true\nvps_host = "198.51.100.250"\nvps_port = 19999\n'
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" --name "fallback.bin" --size-bytes 1048576 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|0"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 20
    local st
    st="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/status")"
    python3 - "$st" <<'PY'
import json, sys
d = json.loads(sys.argv[1])
assert d.get("mptcp", {}).get("tunnel_active") is False, f"Unreachable VPS must fallback tunnel_active=false: {d}"
PY
    [[ "$(sha256sum "$T1_WORK/seed1/fallback.bin" | awk '{print $1}')" == "$(sha256sum "$T1_WORK/dl/fallback.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F17_06() { e2e_full_in_netns _t1_f17_06; }
_t1_f17_06() {
    _t1_boot_env 18194 $'[mptcp]\nenabled = true\nvps_host = "198.51.100.10"\nvps_port = 19045\npath_manager = "kernel"\n'
    sysctl -qw net.mptcp.enabled=1
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" --name "mptcp_mod.bin" --size-bytes 1048576 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 \
        --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|0" \
        --mptcp-relay "198.51.100.10:19045=198.51.100.10:19050"

    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T1_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10

    # Wait for mptcp_mod VPS probe to bring tunnel_active == true
    local tries=0 active=0 st=""
    while (( tries < 40 )); do
        st="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/status")"
        if python3 - "$st" <<'PY'
import json, sys
d = json.loads(sys.argv[1])
m = d.get("mptcp", {})
sys.exit(0 if m.get("enabled") is True and m.get("tunnel_active") is True else 1)
PY
        then
            active=1; break
        fi
        sleep 0.2; tries=$((tries + 1))
    done
    (( active == 1 )) || { e2e_err "Expected mptcp.tunnel_active == true for reachable VPS relay: $st"; return 1; }

    # 1. Verify priority 20000 fwmark 0x2000 ip rule (after 15000+ from-rules) and active ip mptcp endpoints.
    local rules_j ep_j ss_udp m0 m1
    rules_j="$(ip -N -j rule show)"
    ep_j="$(ip -j mptcp endpoint show)"
    ss_udp="$(ss -aunemp)"
    m0="$(e2e_mark_for_iface wan0)"
    m1="$(e2e_mark_for_iface wan1)"

    python3 - "$rules_j" "$ep_j" "$ss_udp" "$m0" "$m1" <<'PY'
import json, re, sys
rules = json.loads(sys.argv[1])
eps = json.loads(sys.argv[2])
ss_udp = sys.argv[3]
m0, m1 = int(sys.argv[4], 0), int(sys.argv[5], 0)

from_prios = [
    int(r.get("priority", 0))
    for r in rules
    if r.get("src") in ("10.201.0.2", "10.202.0.2") and int(r.get("priority", 99999)) < 32766
]
assert len(from_prios) >= 2, f"Expected per-WAN from-rules >= 15000: {rules}"
assert all(p >= 15000 for p in from_prios), f"Expected from-rules at priority >= 15000: {from_prios}"

mptcp_rules = [
    r for r in rules
    if "fwmark" in r and int(str(r["fwmark"]), 0) == 0x2000 and int(r.get("priority", -1)) == 20000
]
assert len(mptcp_rules) >= 1, f"Expected fwmark 0x2000 ip rule at priority 20000: {rules}"
assert 20000 > max(from_prios), f"Expected priority 20000 after from-rules {from_prios}"

ep_addrs = {(e.get("address"), e.get("dev")) for e in eps}
assert ("10.201.0.2", "wan0") in ep_addrs and ("10.202.0.2", "wan1") in ep_addrs, (
    f"Expected active MPTCP endpoints for wan0 & wan1 in ip mptcp endpoint show: {eps}"
)

# Guard settings_pack::proxy_type caveat: per-WAN UDP listen_interfaces sockets must remain bound & marked.
lines = ss_udp.splitlines()
found_w0 = False
found_w1 = False
for i, ln in enumerate(lines):
    blk = ln
    j = i + 1
    while j < len(lines) and lines[j].startswith((" ", "\t")):
        blk += "\n" + lines[j]
        j += 1
    m = re.search(r'fwmark:(0x[0-9a-fA-F]+|\d+)', blk)
    mark_val = int(m.group(1), 0) if m else None
    if re.search(r'(?<!\d)10\.201\.0\.2(?:%[^:\s]+)?:\d+', ln) and mark_val == m0:
        found_w0 = True
    if re.search(r'(?<!\d)10\.202\.0\.2(?:%[^:\s]+)?:\d+', ln) and mark_val == m1:
        found_w1 = True
assert found_w0 and found_w1, (
    f"Expected per-WAN UDP listen_interfaces sockets on 10.201.0.2 ({hex(m0)}) and 10.202.0.2 ({hex(m1)}) "
    f"preserved when MPTCP tunnel is active:\n{ss_udp}"
)
PY

    # 2. Disable MPTCP via API -> verify fwmark 0x2000 rule & ip mptcp endpoints are removed.
    e2e_full_api_post "$T1_BASE_URL" "/api/v1/mptcp" '{"enabled":false}' >/dev/null
    tries=0
    local cleaned=0
    while (( tries < 30 )); do
        st="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/status")"
        rules_j="$(ip -N -j rule show)"
        ep_j="$(ip -j mptcp endpoint show)"
        if python3 - "$st" "$rules_j" "$ep_j" <<'PY'
import json, sys
d = json.loads(sys.argv[1])
rules = json.loads(sys.argv[2])
eps = json.loads(sys.argv[3])
m = d.get("mptcp", {})
if m.get("enabled") is not False or m.get("tunnel_active") is not False:
    sys.exit(1)
if any("fwmark" in r and int(str(r["fwmark"]), 0) == 0x2000 for r in rules):
    sys.exit(1)
if any(e.get("address") in ("10.201.0.2", "10.202.0.2") for e in eps):
    sys.exit(1)
sys.exit(0)
PY
        then
            cleaned=1; break
        fi
        sleep 0.15; tries=$((tries + 1))
    done
    (( cleaned == 1 )) || { e2e_err "Expected fwmark 0x2000 rule and MPTCP endpoints removed on disable"; return 1; }

    # 3. Re-enable MPTCP, wait for rule/endpoints, then stop daemon and verify shutdown cleanup.
    e2e_full_api_post "$T1_BASE_URL" "/api/v1/mptcp" '{"enabled":true,"vps_host":"198.51.100.10","vps_port":19045}' >/dev/null
    tries=0
    local re_enabled=0
    while (( tries < 30 )); do
        rules_j="$(ip -N -j rule show)"
        ep_j="$(ip -j mptcp endpoint show)"
        if python3 - "$rules_j" "$ep_j" <<'PY'
import json, sys
rules = json.loads(sys.argv[1])
eps = json.loads(sys.argv[2])
has_rule = any("fwmark" in r and int(str(r["fwmark"]), 0) == 0x2000 and int(r.get("priority", -1)) == 20000 for r in rules)
ep_addrs = {e.get("address") for e in eps}
sys.exit(0 if has_rule and "10.201.0.2" in ep_addrs else 1)
PY
        then
            re_enabled=1; break
        fi
        sleep 0.15; tries=$((tries + 1))
    done
    (( re_enabled == 1 )) || { e2e_err "Expected fwmark 0x2000 rule and MPTCP endpoints restored on re-enable"; return 1; }

    e2e_full_stop_daemon "$d_pid" 8
    rules_j="$(ip -N -j rule show)"
    ep_j="$(ip -j mptcp endpoint show)"
    python3 - "$rules_j" "$ep_j" <<'PY'
import json, sys
rules = json.loads(sys.argv[1])
eps = json.loads(sys.argv[2])
assert not any("fwmark" in r and int(str(r["fwmark"]), 0) == 0x2000 for r in rules), f"Residual 0x2000 rule after shutdown: {rules}"
assert not any(e.get("address") in ("10.201.0.2", "10.202.0.2") for e in eps), f"Residual MPTCP endpoints after shutdown: {eps}"
PY
}

# --- F18: Configuration Management (config) ---
test_T1_F18_01() { e2e_full_in_netns _t1_f18_01; }
_t1_f18_01() {
    _t1_boot_env 18148 $'[interfaces.wan1]\nenabled = true\nmetered = true\nmetered_cap_mb = 25\ncost_weight = 4.5\nmax_peers = 9\ntarget_peers = 5\nfwmark = 4660\ntable_id = 250\n'
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10
    local j1 rules4
    j1="$(e2e_full_iface_json "$T1_BASE_URL" wan1)"
    rules4="$(ip -N -j rule show)"
    python3 - "$j1" "$rules4" <<'PY'
import json, sys
it = json.loads(sys.argv[1])
rules = json.loads(sys.argv[2])
assert abs(float(it["cost_weight"]) - 4.5) < 0.01, f"cost_weight mismatch: {it}"
assert int(it["max_peers"]) == 9, f"max_peers mismatch: {it}"
assert int(it.get("target_peers", 5)) == 5, f"target_peers mismatch: {it}"
assert it.get("metered", it.get("is_metered")) is True, f"metered mismatch: {it}"
assert int(it.get("metered_cap_mb", 0)) == 25 or int(it.get("metered_limit_bytes", 0)) == 25 * 1024 * 1024, f"cap mismatch: {it}"
assert any(int(str(r.get("fwmark", "0")), 0) == 4660 and int(r.get("table", 0)) == 250 for r in rules), (
    f"Explicit fwmark=4660 / table_id=250 not programmed in ip rule: {rules}"
)
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F18_02() { e2e_full_in_netns _t1_f18_02; }
_t1_f18_02() {
    _t1_boot_env 18149 $'[health]\nprobe_targets = ["198.51.100.10:19010"]\nprobe_interval_ms = 200\nprobe_timeout_ms = 500\ndegraded_rtt_ms = 40\ndegraded_loss = 0.2\ndown_failures = 2\nrecovery_successes = 2\n'
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_set_link_impairment gw0 70 0 0 "$T1_CTRL_SOCK" "10.201.0.2"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "DEGRADED" 8
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F18_03() { e2e_full_in_netns _t1_f18_03; }
_t1_f18_03() {
    _t1_boot_env 18150 $'[scheduler]\ntick_interval_ms = 500\nwarmup_duration_sec = 3\newma_alpha = 0.5\ninitial_capacity_mbps = 15.0\n'
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    ip link set wan0 down
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "DOWN" 8
    ip link set wan0 up
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "WARMUP" 6
    local t0 t1
    t0="$(python3 -c 'import time; print(time.monotonic())')"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 8
    t1="$(python3 -c 'import time; print(time.monotonic())')"
    python3 - "$t0" "$t1" <<'PY'
import sys
dt = float(sys.argv[2]) - float(sys.argv[1])
assert dt <= 6.5, f"Expected configured warmup_duration_sec=3 to finish <6.5s, got {dt:.2f}s"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F18_04() { e2e_full_in_netns _t1_f18_04; }
_t1_f18_04() {
    _t1_boot_env 18151
    mkdir -p "$T1_WORK/custom_dl" "$T1_WORK/logs"
    local extra_toml
    extra_toml="$(printf '[general]\nsave_dir = "%s"\nlog_level = "debug"\nlog_dir = "%s"\nlisten_port = 17881\nenable_dht = false\n' "$T1_WORK/custom_dl" "$T1_WORK/logs")"
    e2e_full_write_config "$T1_CFG" "$T1_WORK/custom_dl" "$T1_UI_PORT" "$extra_toml"
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" --name "gen_cfg.bin" --size-bytes 524288 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|0"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    ss -tln | grep -q ":17881" || { e2e_err "Expected listen_port 17881 in ss -tln"; return 1; }
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 20
    [[ -f "$T1_WORK/custom_dl/gen_cfg.bin" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F18_05() { e2e_full_in_netns _t1_f18_05; }
_t1_f18_05() {
    _t1_boot_env 18152
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_api_post "$T1_BASE_URL" "/api/v1/interfaces/wan1/config" '{"cost_weight":2.75,"max_peers":6,"target_peers":3,"outbound_only":true}' >/dev/null
    local j1
    j1="$(e2e_full_iface_json "$T1_BASE_URL" wan1)"
    python3 - "$j1" <<'PY'
import json, sys
it = json.loads(sys.argv[1])
assert abs(float(it["cost_weight"]) - 2.75) < 0.01
assert int(it["max_peers"]) == 6
assert int(it.get("target_peers", 3)) == 3
assert it.get("outbound_only") is True
PY
    e2e_full_stop_daemon "$d_pid"
}

# --- F19: Piece Scheduler (piece_sched) ---
test_T1_F19_01() { e2e_full_in_netns _t1_f19_01; }
_t1_f19_01() {
    _t1_boot_env 18153
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" \
        --name "pieces_multi.bin" --size-bytes 2097152 --piece-size 32768 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    cp "$T1_WORK/seed1/pieces_multi.bin" "$T1_WORK/seed2/pieces_multi.bin"
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|524288" \
        --seed "198.51.100.11:19051|${T1_WORK}/t.torrent|${T1_WORK}/seed2|524288"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T1_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 25
    [[ "$(sha256sum "$T1_WORK/seed1/pieces_multi.bin" | awk '{print $1}')" == "$(sha256sum "$T1_WORK/dl/pieces_multi.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F19_02() { e2e_full_in_netns _t1_f19_02; }
_t1_f19_02() {
    _t1_boot_env 18154
    e2e_full_set_bw_cap gw gw0 40
    e2e_full_set_bw_cap gw gw1 1
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" \
        --name "endgame.bin" --size-bytes 2097152 --piece-size 32768 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    cp "$T1_WORK/seed1/endgame.bin" "$T1_WORK/seed2/endgame.bin"
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|0" \
        --seed "198.51.100.11:19051|${T1_WORK}/t.torrent|${T1_WORK}/seed2|65536"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 20
    [[ "$(sha256sum "$T1_WORK/seed1/endgame.bin" | awk '{print $1}')" == "$(sha256sum "$T1_WORK/dl/endgame.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F19_03() { e2e_full_in_netns _t1_f19_03; }
_t1_f19_03() {
    _t1_boot_env 18155
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" \
        --name "rtt_asym.bin" --size-bytes 2097152 --piece-size 32768 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|0" \
        --seed "198.51.100.11:19051|${T1_WORK}/t.torrent|${T1_WORK}/seed1|0"
    e2e_full_set_link_impairment gw1 150 10 0 "$T1_CTRL_SOCK" "10.202.0.2"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 25
    local j0 j1
    j0="$(e2e_full_iface_json "$T1_BASE_URL" wan0)"
    j1="$(e2e_full_iface_json "$T1_BASE_URL" wan1)"
    python3 - "$j0" "$j1" <<'PY'
import json, sys
j0, j1 = json.loads(sys.argv[1]), json.loads(sys.argv[2])
assert int(j0.get("torrent_rx_bytes", 0)) > int(j1.get("torrent_rx_bytes", 0)), f"Expected low-RTT wan0 > high-RTT wan1: {j0} vs {j1}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F19_04() { e2e_full_in_netns _t1_f19_04; }
_t1_f19_04() {
    _t1_boot_env 18156
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" \
        --name "reassign.bin" --size-bytes 2097152 --piece-size 65536 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|262144" \
        --seed "198.51.100.11:19051|${T1_WORK}/t.torrent|${T1_WORK}/seed1|524288"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T1_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    sleep 1.0
    ip link set wan0 down
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "DOWN" 10
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 25
    [[ "$(sha256sum "$T1_WORK/seed1/reassign.bin" | awk '{print $1}')" == "$(sha256sum "$T1_WORK/dl/reassign.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F19_05() { e2e_full_in_netns _t1_f19_05; }
_t1_f19_05() {
    _t1_boot_env 18157
    e2e_full_set_bw_cap gw gw0 30
    e2e_full_set_bw_cap gw gw1 4
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" \
        --name "p192.bin" --size-bytes 3145728 --piece-size 16384 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|0" \
        --seed "198.51.100.11:19051|${T1_WORK}/t.torrent|${T1_WORK}/seed1|131072"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 30
    [[ "$(sha256sum "$T1_WORK/seed1/p192.bin" | awk '{print $1}')" == "$(sha256sum "$T1_WORK/dl/p192.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

# --- F20: Logging & Diagnostics (diag) ---
test_T1_F20_01() { e2e_full_in_netns _t1_f20_01; }
_t1_f20_01() {
    _t1_boot_env 18158
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_pbr_iface wan0
    local diag
    diag="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/diagnostics")"
    python3 - "$diag" <<'PY'
import json, sys
d = json.loads(sys.argv[1])
s = json.dumps(d).lower()
assert "208" in s or "rule" in s, f"Missing PBR info in diagnostics: {d}"
assert "antileak" in s or "nft" in s, f"Missing antileak info in diagnostics: {d}"
assert "libtorrent" in s or "2.1" in s, f"Missing libtorrent info in diagnostics: {d}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F20_02() { e2e_full_in_netns _t1_f20_02; }
_t1_f20_02() {
    _t1_boot_env 18159
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" --size-bytes 3145728 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|262144"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl" >/dev/null

    local ss_now="" diag="" saw_ss=0 diag_ok=0 tries=0
    while (( tries < 40 )); do
        ss_now="$(ss -tnemp 2>/dev/null || true)"
        if printf '%s\n' "$ss_now" | grep -q ":19050"; then
            saw_ss=1
            diag="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/diagnostics")"
            if python3 - "$diag" <<'PY'
import json, sys
d = json.loads(sys.argv[1])
socks = d.get("sockets")
if isinstance(socks, list):
    ok = any("19050" in json.dumps(entry) for entry in socks)
else:
    ok = "19050" in json.dumps(d)
sys.exit(0 if ok else 1)
PY
            then
                diag_ok=1; break
            fi
        fi
        sleep 0.15; tries=$((tries + 1))
    done
    (( saw_ss == 1 )) || { e2e_err "Timed out waiting for :19050 in ss -tnemp during transfer:\n$ss_now"; return 1; }
    (( diag_ok == 1 )) || { e2e_err "Expected active peer socket :19050 in /api/v1/diagnostics:\n$diag"; return 1; }
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F20_03() { e2e_full_in_netns _t1_f20_03; }
_t1_f20_03() {
    _t1_boot_env 18160
    mkdir -p "$T1_WORK/log_sink"
    local extra_toml
    extra_toml="$(printf '[general]\nlog_level = "debug"\nlog_dir = "%s"\n' "$T1_WORK/log_sink")"
    e2e_full_write_config "$T1_CFG" "$T1_WORK/dl" "$T1_UI_PORT" "$extra_toml"
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_api_post "$T1_BASE_URL" "/api/v1/interfaces/wan0/disable" >/dev/null
    e2e_full_api_post "$T1_BASE_URL" "/api/v1/interfaces/wan0/enable" >/dev/null
    sleep 0.5
    e2e_full_stop_daemon "$d_pid"
    local nlogs
    nlogs="$(find "$T1_WORK/log_sink" -type f -size +0c | wc -l)"
    (( nlogs >= 1 )) || { e2e_err "Expected non-empty log file(s) in $T1_WORK/log_sink"; return 1; }
}

test_T1_F20_04() { e2e_full_in_netns _t1_f20_04; }
_t1_f20_04() {
    _t1_boot_env 18161 $'[general]\nlog_level = "error"\n'
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    sleep 0.6
    e2e_full_stop_daemon "$d_pid"
    if grep -qE '\[(TRACE|DEBUG)\]' "$T1_LOG"; then
        e2e_err "Expected zero TRACE/DEBUG records when log_level=error"
        return 1
    fi
}

test_T1_F20_05() { e2e_full_in_netns _t1_f20_05; }
_t1_f20_05() {
    _t1_boot_env 18162
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_api_post "$T1_BASE_URL" "/api/v1/interfaces/wan0/disable" >/dev/null
    sleep 0.2
    e2e_full_api_post "$T1_BASE_URL" "/api/v1/interfaces/wan0/enable" >/dev/null
    sleep 0.3
    local alerts
    alerts="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/alerts")"
    python3 - "$alerts" <<'PY'
import json, sys
al = json.loads(sys.argv[1])
arr = al if isinstance(al, list) else al.get("alerts", [])
assert len(arr) >= 2, f"Expected >= 2 alerts after disable/enable: {al}"
ids = [int(a.get("id", i)) for i, a in enumerate(arr)]
assert ids == sorted(ids) or ids == sorted(ids, reverse=True), f"Alert ring buffer IDs not ordered: {ids}"
PY
    e2e_full_stop_daemon "$d_pid"
}

# --- F21: Real-Time Statistics Aggregator (stats) ---
test_T1_F21_01() { e2e_full_in_netns _t1_f21_01; }
_t1_f21_01() {
    _t1_boot_env 18163
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" --size-bytes 2097152 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|524288"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"

    python3 - "$T1_BASE_URL" "$tid" <<'PY'
import json, requests, sys, time
base, tid = sys.argv[1], sys.argv[2].lower()
peak_dl = 0.0
saw_peer = False
deadline = time.monotonic() + 25.0
done = False
while time.monotonic() < deadline:
    st = requests.get(base + "/api/v1/status", timeout=2).json()
    peak_dl = max(peak_dl, float(st.get("dl_rate", 0.0)))
    if int(st.get("active_peers", 0)) >= 1:
        saw_peer = True
    assert int(st.get("active_torrents", 0)) >= 1
    tors = requests.get(base + "/api/v1/torrents", timeout=2).json()
    items = tors if isinstance(tors, list) else tors.get("torrents", [])
    for it in items:
        if str(it.get("id", it.get("infohash", ""))).lower() == tid:
            if float(it.get("progress", 0.0)) >= 0.9999 or int(it.get("verified_bytes", 0)) >= 2097152:
                done = True
    if done:
        break
    time.sleep(0.25)
assert done, "Timed out waiting for torrent completion"
st_end = requests.get(base + "/api/v1/status", timeout=2).json()
assert saw_peer, "Expected active_peers >= 1 during transfer"
assert peak_dl > 0.0, f"Expected positive dl_rate during transfer, got {peak_dl}"
assert int(st_end.get("verified_bytes", 0)) >= 2097152, f"Expected verified_bytes >= 2MiB: {st_end}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F21_02() { e2e_full_in_netns _t1_f21_02; }
_t1_f21_02() {
    _t1_boot_env 18164
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" --size-bytes 3145728 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|524288" \
        --seed "198.51.100.11:19051|${T1_WORK}/t.torrent|${T1_WORK}/seed1|524288"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T1_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    python3 - "$T1_BASE_URL" "$tid" <<'PY'
import json, requests, sys, time
base, tid = sys.argv[1], sys.argv[2].lower()
saw_pbw = False
deadline = time.monotonic() + 25.0
while time.monotonic() < deadline:
    tors = requests.get(base + "/api/v1/torrents", timeout=2).json()
    items = tors if isinstance(tors, list) else tors.get("torrents", [])
    for it in items:
        if str(it.get("id", it.get("infohash", ""))).lower() == tid:
            pbw = it.get("peers_by_wan")
            if isinstance(pbw, dict) and sum(int(v) for v in pbw.values()) >= 1:
                saw_pbw = True
            if float(it.get("progress", 0.0)) >= 0.9999 or int(it.get("verified_bytes", 0)) >= 3145728:
                assert saw_pbw, f"Expected peers_by_wan map with >= 1 peer during download: {it}"
                sys.exit(0)
    time.sleep(0.25)
sys.exit("Timed out waiting for torrent")
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F21_03() { e2e_full_in_netns _t1_f21_03; }
_t1_f21_03() {
    _t1_boot_env 18165
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" --size-bytes 2097152 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|0"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 25
    local st ifaces tors
    st="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/status")"
    ifaces="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/interfaces")"
    tors="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/torrents")"
    python3 - "$st" "$ifaces" "$tors" <<'PY'
import json, sys
st = json.loads(sys.argv[1])
ifs = json.loads(sys.argv[2])
ifs = ifs if isinstance(ifs, list) else ifs.get("interfaces", [])
tors = json.loads(sys.argv[3])
tors = tors if isinstance(tors, list) else tors.get("torrents", [])
tot_tor_ver = sum(int(t.get("verified_bytes", 0)) for t in tors)
tot_if_rx = sum(int(i.get("torrent_rx_bytes", 0)) for i in ifs)
assert int(st.get("verified_bytes", 0)) == tot_tor_ver, f"status.verified_bytes != sum(torrents.verified_bytes): {st} vs {tors}"
assert tot_if_rx >= tot_tor_ver - 65536, f"Sum of interface torrent_rx_bytes ({tot_if_rx}) < verified_bytes ({tot_tor_ver})"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F21_04() { e2e_full_in_netns _t1_f21_04; }
_t1_f21_04() {
    _t1_boot_env 18166
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_ws_collect "ws://127.0.0.1:${T1_UI_PORT}/api/v1/ws" 2 6 "$T1_WORK/ws.jsonl"
    local st
    st="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/status")"
    python3 - "$T1_WORK/ws.jsonl" "$st" <<'PY'
import json, sys
frames = [json.loads(ln)["payload"] for ln in open(sys.argv[1], encoding="utf-8") if ln.strip()]
st = json.loads(sys.argv[2])
last = frames[-1]
blk = last.get("status", last)
assert int(blk.get("active_torrents", -1)) == int(st.get("active_torrents", -2))
assert int(blk.get("verified_bytes", -1)) == int(st.get("verified_bytes", -2))
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F21_05() { e2e_full_in_netns _t1_f21_05; }
_t1_f21_05() {
    _t1_boot_env 18167
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" --size-bytes 1048576 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|0"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 20
    e2e_full_api_post "$T1_BASE_URL" "/api/v1/torrents/${tid}/remove" '{"delete_files":true}' >/dev/null
    sleep 0.5
    local st
    st="$(e2e_full_api_get "$T1_BASE_URL" "/api/v1/status")"
    python3 - "$st" <<'PY'
import json, sys
st = json.loads(sys.argv[1])
assert int(st.get("active_torrents", -1)) == 0, f"Expected active_torrents=0: {st}"
assert int(st.get("active_peers", -1)) == 0, f"Expected active_peers=0: {st}"
assert float(st.get("dl_rate", -1)) < 1024.0, f"Expected dl_rate~0: {st}"
PY
    e2e_full_stop_daemon "$d_pid"
}

# --- F22: In-Process Steering Bridge (steer / SteerPolicyBridge) ---
test_T1_F22_01() { e2e_full_in_netns _t1_f22_01; }
_t1_f22_01() {
    _t1_boot_env 18168 $'[interfaces.wan1]\nenabled = false\n'
    unset LD_PRELOAD JUMPUP_STEER_POLICY || true
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" --size-bytes 2097152 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|262144"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl" >/dev/null
    local m0 found=0 tries=0
    m0="$(e2e_mark_for_iface wan0)"
    while (( tries < 40 )); do
        if ss -tnemp | grep -q "fwmark:${m0}"; then
            found=1; break
        fi
        sleep 0.15; tries=$((tries + 1))
    done
    (( found == 1 )) || { e2e_err "SteerPolicyBridge did not apply fwmark:${m0} without LD_PRELOAD env"; return 1; }
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F22_02() { e2e_full_in_netns _t1_f22_02; }
_t1_f22_02() {
    _t1_boot_env 18169
    unset LD_PRELOAD JUMPUP_STEER_POLICY || true
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" --size-bytes 3145728 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|524288" \
        --seed "198.51.100.11:19051|${T1_WORK}/t.torrent|${T1_WORK}/seed1|524288"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T1_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10
    local resp tid m0 m1 saw0=0 saw1=0 tries=0
    m0="$(e2e_mark_for_iface wan0)"
    m1="$(e2e_mark_for_iface wan1)"
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    while (( tries < 40 )); do
        local ss_now
        ss_now="$(ss -tnemp)"
        printf '%s\n' "$ss_now" | grep -q "fwmark:${m0}" && saw0=1
        printf '%s\n' "$ss_now" | grep -q "fwmark:${m1}" && saw1=1
        (( saw0 == 1 && saw1 == 1 )) && break
        sleep 0.15; tries=$((tries + 1))
    done
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 25
    (( saw0 == 1 && saw1 == 1 )) || { e2e_err "Expected SteerPolicyBridge to steer peers across both wan0 ($m0) and wan1 ($m1)"; return 1; }
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F22_03() { e2e_full_in_netns _t1_f22_03; }
_t1_f22_03() {
    _t1_boot_env 18170
    unset LD_PRELOAD JUMPUP_STEER_POLICY || true
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" --size-bytes 2097152 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|524288"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T1_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10
    e2e_full_api_post "$T1_BASE_URL" "/api/v1/interfaces/wan0/disable" >/dev/null
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "DISABLED" 8
    local resp tid m0 m1 saw1=0 tries=0 ss_now
    m0="$(e2e_mark_for_iface wan0)"
    m1="$(e2e_mark_for_iface wan1)"
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    while (( tries < 40 )); do
        ss_now="$(ss -tnemp 2>/dev/null || true)"
        if printf '%s\n' "$ss_now" | grep -q "fwmark:${m0}"; then
            e2e_err "Unexpected outbound socket with disabled wan0 fwmark:${m0}"
            return 1
        fi
        if printf '%s\n' "$ss_now" | grep -q "fwmark:${m1}"; then
            saw1=1
            break
        fi
        sleep 0.15
        tries=$((tries + 1))
    done
    (( saw1 == 1 )) || { e2e_err "Expected outbound socket with wan1 fwmark:${m1} after disabling wan0"; return 1; }
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 25
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F22_04() { e2e_full_in_netns _t1_f22_04; }
_t1_f22_04() {
    _t1_boot_env 18171 $'[interfaces.wan1]\nenabled = false\n'
    unset LD_PRELOAD JUMPUP_STEER_POLICY || true
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" --size-bytes 2097152 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|262144"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl" >/dev/null
    local m0 ok=0 tries=0 ss_out ss_match
    m0="$(e2e_mark_for_iface wan0)"
    while (( tries < 40 )); do
        ss_out="$(ss -tnemp 2>/dev/null || true)"
        ss_match="$(grep -E -A1 '(^|[[:space:]])10\.201\.0\.2(%[^:[:space:]]+)?:' <<<"$ss_out" || true)"
        if grep "fwmark:${m0}" <<<"$ss_match" >/dev/null; then
            ok=1; break
        fi
        sleep 0.15; tries=$((tries + 1))
    done
    (( ok == 1 )) || { e2e_err "Expected outbound socket bound to 10.201.0.2 AND fwmark:${m0}"; return 1; }
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F22_05() { e2e_full_in_netns _t1_f22_05; }
_t1_f22_05() {
    _t1_boot_env 18172 $'[health]\nprobe_targets = ["http://[fd00:9999::10]:19010/health"]\n[interfaces.wan1]\nenabled = false\n'
    unset LD_PRELOAD JUMPUP_STEER_POLICY || true
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T1_WORK/seed1" --out-torrent "$T1_WORK/t.torrent" --name "v6_steer.bin" --size-bytes 1048576 --tracker "http://[fd00:9999::10]:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" \
        --probe-http "[fd00:9999::10]:19010" --tracker-http "[fd00:9999::10]:19030" \
        --seed "[fd00:9999::10]:19050|${T1_WORK}/t.torrent|${T1_WORK}/seed1|262144"
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_wan_state "$T1_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid m0 v6_seen=0 tries=0 ss_out ss_match
    m0="$(e2e_mark_for_iface wan0)"
    resp="$(e2e_full_post_torrent_b64 "$T1_BASE_URL" "$T1_WORK/t.torrent" "$T1_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    while (( tries < 40 )); do
        ss_out="$(ss -6 -tnemp 2>/dev/null || true)"
        ss_match="$(grep -A1 "fd00:201::2" <<<"$ss_out" || true)"
        if grep "fwmark:${m0}" <<<"$ss_match" >/dev/null; then
            v6_seen=1; break
        fi
        sleep 0.15; tries=$((tries + 1))
    done
    e2e_full_wait_torrent "$T1_BASE_URL" "$tid" 25
    (( v6_seen == 1 )) || { e2e_err "Expected IPv6 peer socket bound to fd00:201::2 with fwmark:${m0}"; return 1; }
    [[ "$(sha256sum "$T1_WORK/seed1/v6_steer.bin" | awk '{print $1}')" == "$(sha256sum "$T1_WORK/dl/v6_steer.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

# --- F23: Main Application CLI (jumpup) ---
test_T1_F23_01() {
    local out rc=0
    out="$("$JUMPUP_DAEMON" --help 2>&1)" || rc=$?
    (( rc == 0 )) || { e2e_err "jumpup --help exited $rc"; return 1; }
    printf '%s\n' "$out" | grep -q -- "--config"
    printf '%s\n' "$out" | grep -q -- "--ui-bind"
    printf '%s\n' "$out" | grep -q -- "--ui-port"
}

test_T1_F23_02() {
    local out rc=0
    out="$("$JUMPUP_DAEMON" --version 2>&1)" || rc=$?
    (( rc == 0 )) || { e2e_err "jumpup --version exited $rc"; return 1; }
    printf '%s\n' "$out" | grep -qiE "jumpup|[0-9]+\.[0-9]+"
}

test_T1_F23_03() { e2e_full_in_netns _t1_f23_03; }
_t1_f23_03() {
    _t1_boot_env 18173 $'[ui]\nbind = "127.0.0.2"\n'
    local override_port=18193
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$override_port" "$T1_LOG"
    e2e_full_api_get "http://127.0.0.1:${override_port}" "/api/v1/status" | jq -e . >/dev/null
    ! curl -fsS --max-time 1 "http://127.0.0.1:18173/api/v1/status" >/dev/null 2>&1
    ! curl -fsS --max-time 1 "http://127.0.0.2:${override_port}/api/v1/status" >/dev/null 2>&1
    ! curl -fsS --max-time 1 "http://127.0.0.2:18173/api/v1/status" >/dev/null 2>&1
    e2e_full_stop_daemon "$d_pid"
}

test_T1_F23_04() { e2e_full_in_netns _t1_f23_04; }
_t1_f23_04() {
    _t1_boot_env 18174
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T1_CFG" 127.0.0.1 "$T1_UI_PORT" "$T1_LOG"
    e2e_full_wait_pbr_iface wan0
    kill -INT "$d_pid"
    local rc=0 tries=0
    while kill -0 "$d_pid" 2>/dev/null && (( tries < 100 )); do
        sleep 0.05; tries=$((tries + 1))
    done
    wait "$d_pid" || rc=$?
    (( rc == 0 )) || { e2e_err "Expected SIGINT graceful exit 0, got $rc"; return 1; }
    ! nft list table inet jumpup_antileak >/dev/null 2>&1
    ip -N -j rule show | python3 -c '
import json, sys
for r in json.load(sys.stdin):
    assert str(r.get("protocol", "")) != "208", f"Residual proto 208 rule after SIGINT: {r}"
'
}

test_T1_F23_05() { e2e_full_in_netns _t1_f23_05; }
_t1_f23_05() {
    _t1_boot_env 18175
    local gw_pid
    e2e_full_start_gw_services gw_pid "$T1_CTRL_SOCK" "$T1_GW_READY" --probe-http 198.51.100.10:19010
    mkdir -p "$T1_WORK/xdg/jumpup" "$T1_WORK/xdg_env/data" "$T1_WORK/xdg_env/state" "$T1_WORK/xdg_env/runtime"
    chmod 0700 "$T1_WORK/xdg_env/runtime"
    cp "$T1_CFG" "$T1_WORK/xdg/jumpup/config.toml"

    HOME="$T1_WORK" \
    XDG_CONFIG_HOME="$T1_WORK/xdg" \
    XDG_DATA_HOME="$T1_WORK/xdg_env/data" \
    XDG_STATE_HOME="$T1_WORK/xdg_env/state" \
    XDG_RUNTIME_DIR="$T1_WORK/xdg_env/runtime" \
    "$JUMPUP_DAEMON" >"$T1_LOG" 2>&1 &
    local d_pid=$!
    e2e_ns_register_pid "$d_pid"
    local tries=0 ok=0
    while (( tries < 100 )); do
        if curl -fsS --max-time 1 "$T1_BASE_URL/api/v1/status" >/dev/null 2>&1; then
            ok=1; break
        fi
        sleep 0.05; tries=$((tries + 1))
    done
    (( ok == 1 )) || { e2e_err "jumpup did not load default \$XDG_CONFIG_HOME/jumpup/config.toml"; cat "$T1_LOG" >&2 || true; return 1; }
    e2e_full_stop_daemon "$d_pid"
}
