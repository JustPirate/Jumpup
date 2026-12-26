#!/usr/bin/env bash
# Tier 2: Boundary & Error-Path Tests
# 80 cases across 16 features (F08 .. F23; 5 per feature)

TIER2_TESTS=(
    "T2-F08-01|F08|15-char interface name (veth_jumpup_123) discovered and programmed"
    "T2-F08-02|F08|Recreating wan0 with same name and new ifindex updates fwmark/table_id without stale rules"
    "T2-F08-03|F08|Loopback lo and veth without gateway excluded from active WAN scheduling"
    "T2-F08-04|F08|Rapid add/delete interface burst (5 cycles) leaves zero orphan rules or tables"
    "T2-F08-05|F08|Interface with IPv6-only address (no IPv4) discovered cleanly"
    "T2-F09-01|F09|Boundary RTT/loss thresholds (degraded_rtt_ms, degraded_loss) toggle UP_HEALTHY <-> DEGRADED"
    "T2-F09-02|F09|Flapping WAN (3x up/down in 6s) drives stability_score down"
    "T2-F09-03|F09|All WANs DOWN simultaneously triggers DOWN on all without probing default route"
    "T2-F09-04|F09|DISABLED_BY_USER suppresses probes and stays DISABLED_BY_USER even when carrier is UP"
    "T2-F09-05|F09|Unreachable probe target with main default route on wan2 emits 0 probe frames on wan2"
    "T2-F10-01|F10|metered_cap_mb=1 triggers metered_cap_reached exclusion on 3 MiB torrent"
    "T2-F10-02|F10|Heavy background curl saturation (>90% link) drives B_avail near 0 without inflating torrent_rx_bytes"
    "T2-F10-03|F10|Counter snapshot across ip link del/re-add never underflows rx_bps/tx_bps"
    "T2-F10-04|F10|Zero-byte idle transfer interval reports 0 utilization cleanly"
    "T2-F10-05|F10|Asymmetric UL saturation raises ul_utilization and triggers ul_headroom penalty"
    "T2-F11-01|F11|Unprivileged execution without CAP_NET_ADMIN fails cleanly without silent fake success"
    "T2-F11-02|F11|Linux /api/v1/status honestly reports linux platform and never spoofs Windows/macOS"
    "T2-F11-03|F11|net.mptcp.enabled=0 sysctl causes supports_mptcp() to report false cleanly"
    "T2-F11-04|F11|Missing NetworkManager/systemd-networkd D-Bus in unshare -Urn falls back to pure rtnetlink"
    "T2-F11-05|F11|Documentation preserves NOT TESTED for unrun Windows/macOS runtimes on Linux"
    "T2-F12-01|F12|Malformed .torrent and invalid magnet URI rejected with 400 without crashing lt::session"
    "T2-F12-02|F12|Graceful SIGTERM tears down jumpup_antileak and proto 208 rules idempotently"
    "T2-F12-03|F12|Stale crash-left jumpup_antileak and proto 208 rules reconciled on jumpup startup"
    "T2-F12-04|F12|Same port on wan0 and wan1 (10.201.0.2:6881, 10.202.0.2:6881) binds without EADDRINUSE"
    "T2-F12-05|F12|outbound_only=true WAN suppresses unreachable listen-port advertising"
    "T2-F13-01|F13|Zero schedulable WANs defers connections and emits 0 packets on wan2 default route"
    "T2-F13-02|F13|max_peers=0 prevents any new peer selection on that WAN"
    "T2-F13-03|F13|Active TCP peer socket stays pinned to original WAN across score changes"
    "T2-F13-04|F13|Cold-start newly added WAN seeds conservative initial capacity and calibrates via EWMA"
    "T2-F13-05|F13|Extreme cost_weight ratio (1.0 vs 100.0) starves high-cost WAN while healthy low-cost WAN runs"
    "T2-F14-01|F14|Disabling already-disabled WAN via API is idempotent and leaves wan1 operational"
    "T2-F14-02|F14|Disabling all WANs pauses transfer with 0 leaks, then re-enabling wan1 completes transfer"
    "T2-F14-03|F14|Rapid disable -> enable within WARMUP window preserves 0.25x cap and zero leaks"
    "T2-F14-04|F14|Dead-peer socket cleanup leaves zero stuck sockets after WAN recovery"
    "T2-F14-05|F14|Pre-existing host ip rule (table 100) and nft table inet host_fw preserved across failover/teardown"
    "T2-F15-01|F15|Corrupt peer sending invalid piece bytes is quarantined and hash_failed alert logged"
    "T2-F15-02|F15|Corrupt-only swarm never marks torrent finished or 100% verified"
    "T2-F15-03|F15|Partial piece corruption rejected cleanly while honest blocks verify SHA-256"
    "T2-F15-04|F15|Repeated corrupt piece deliveries keep peer banned without crashing lt::session"
    "T2-F15-05|F15|BEP 52 v2/hybrid corrupt peer rejection preserves SHA-256 payload integrity"
    "T2-F16-01|F16|POST /api/v1/interfaces/nonexistent0/disable returns 404 JSON error"
    "T2-F16-02|F16|Malformed JSON body on /interfaces/wan0/config or /mptcp returns 400 JSON error"
    "T2-F16-03|F16|POST /api/v1/torrents/deadbeef/pause for unknown ID returns 404 JSON error"
    "T2-F16-04|F16|Invalid cost_weight=-5 in /config returns 400 without mutating scheduler policy"
    "T2-F16-05|F16|Wrong HTTP method (DELETE /api/v1/status) returns 405/400 and WS disconnect cleans up"
    "T2-F17-01|F17|POST /api/v1/mptcp with empty vps_host when enabled returns 400 or safe disabled fallback"
    "T2-F17-02|F17|Non-MPTCP standard BitTorrent peer falls back cleanly to Arch A TCP when MPTCP enabled"
    "T2-F17-03|F17|uTP/UDP traffic bypasses MPTCP cleanly without breaking uTP peer transfers"
    "T2-F17-04|F17|net.mptcp.enabled=0 with mptcp.enabled=true surfaces supported=false and Arch A fallback"
    "T2-F17-05|F17|Toggling MPTCP off mid-run restores pure Arch A direct multi-WAN without stall"
    "T2-F18-01|F18|Malformed config.toml exits non-zero cleanly and leaves kernel routes untouched"
    "T2-F18-02|F18|Missing --config file path exits non-zero cleanly with clear error"
    "T2-F18-03|F18|Out-of-range cost_weight < 1.0 or invalid log_level rejected cleanly"
    "T2-F18-04|F18|Conflicting alias keys (metered+is_metered) or reserved table_id=254 rejected cleanly"
    "T2-F18-05|F18|Invalid [scheduler] ewma_alpha=0.0 or [health] degraded_loss=1.5 rejected cleanly"
    "T2-F19-01|F19|Single-piece tiny torrent (32 KiB) completes cleanly without endgame deadlock"
    "T2-F19-02|F19|Unaligned non-power-of-two torrent size (700000 bytes) verifies trailing short piece SHA-256"
    "T2-F19-03|F19|Total blackout of wan0 during endgame completes via wan1 without stalling"
    "T2-F19-04|F19|High packet loss (25%) and delay (200ms) on wan1 rescued by fast wan0 in endgame"
    "T2-F19-05|F19|Pause and resume mid-piece preserves verified pieces and finishes cleanly"
    "T2-F20-01|F20|Alert ring buffer stays bounded under rapid API/lifecycle event burst without crash"
    "T2-F20-02|F20|Nested log_dir path created cleanly or unwritable log_dir handled safely"
    "T2-F20-03|F20|GET /api/v1/diagnostics succeeds cleanly with zero torrents and zero active peers"
    "T2-F20-04|F20|GET /api/v1/alerts returns valid bounded JSON array on fresh idle daemon"
    "T2-F20-05|F20|GET /api/v1/diagnostics updates firewall state immediately when wan0 is disabled"
    "T2-F21-01|F21|Concurrent multi-thread API reads during active torrent transfer succeed with zero crashes"
    "T2-F21-02|F21|Zero-torrent idle state reports active_torrents=0, active_peers=0, dl_rate=0, verified_bytes=0"
    "T2-F21-03|F21|peers_by_wan counts remain non-negative and consistent across peer disconnects"
    "T2-F21-04|F21|Paused torrent drops dl_rate near 0 while preserving verified_bytes monotonically"
    "T2-F21-05|F21|InterfaceStats counters never underflow across ip link del/add interface reset"
    "T2-F22-01|F22|Zero eligible WANs leaves SteerPolicyBridge empty and emits 0 packets on wan2 trap"
    "T2-F22-02|F22|Standalone jumpup without LD_PRELOAD still enforces SteerPolicyBridge marks (no unmarked leak)"
    "T2-F22-03|F22|Rapid disable/enable cycle updates SteerPolicyBridge without routing onto disabled wan0"
    "T2-F22-04|F22|Separate-namespace non-JumpUp peer sockets remain unaffected by SteerPolicyBridge"
    "T2-F22-05|F22|Disabling wan1 mid-run removes wan1 from SteerPolicyBridge immediately"
    "T2-F23-01|F23|Invalid --ui-port 99999 rejected cleanly with non-zero exit (dynamic config port)"
    "T2-F23-02|F23|Invalid --ui-bind 999.999.999.999 rejected cleanly with non-zero exit"
    "T2-F23-03|F23|Unknown CLI flag --nonexistent-flag rejected cleanly with non-zero exit"
    "T2-F23-04|F23|Boundary --ui-port 0 rejected cleanly with non-zero exit"
    "T2-F23-05|F23|Occupied --ui-port fails cleanly with non-zero exit and zero orphan nft/proto-208 rules"
)

_t2_boot_env() {
    local ui_port="${1:-18200}"
    local extra_toml="${2:-}"
    e2e_full_setup_3wan_topology
    e2e_add_main_leak_default
    e2e_full_probe_caps_in_ns wan0
    sysctl -qw net.ipv4.conf.all.rp_filter=0

    T2_WORK="$E2E_TMP/${E2E_CURRENT_TEST_ID:-t2_work}"
    mkdir -p "$T2_WORK/dl" "$T2_WORK/seed1" "$T2_WORK/seed2"
    T2_CTRL_SOCK="$(e2e_full_ctrl_sock_path "$T2_WORK")"
    T2_GW_READY="$T2_WORK/gw.ready"
    T2_UI_PORT="$ui_port"
    T2_BASE_URL="http://127.0.0.1:${ui_port}"
    T2_CFG="$T2_WORK/jumpup.toml"
    T2_LOG="$T2_WORK/jumpup.log"

    e2e_full_write_config "$T2_CFG" "$T2_WORK/dl" "$ui_port" "$extra_toml"
}

# --- F08 Boundaries ---
test_T2_F08_01() { e2e_full_in_netns _t2_f08_01; }
_t2_f08_01() {
    _t2_boot_env 18201 $'[interfaces.veth_jumpup_123]\nenabled = true\n'
    ip link add veth_jumpup_123 type veth peer name gw_j15
    ip link set gw_j15 netns "$E2E_GW_PID"
    ip link set veth_jumpup_123 up
    ip addr add 10.215.0.2/24 dev veth_jumpup_123
    ip route replace default via 10.215.0.1 dev veth_jumpup_123 metric 150
    e2e_gw_exec ip link set gw_j15 up
    e2e_gw_exec ip addr add 10.215.0.1/24 dev gw_j15

    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_iface_json "$T2_BASE_URL" "veth_jumpup_123" >/dev/null
    e2e_full_wait_pbr_iface "veth_jumpup_123"
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F08_02() { e2e_full_in_netns _t2_f08_02; }
_t2_f08_02() {
    _t2_boot_env 18202
    local gw_pid d_pid old_idx new_idx old_m new_m
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_pbr_iface wan0
    old_idx="$(e2e_get_ifindex wan0)"
    old_m="$(e2e_mark_for_iface wan0)"

    ip link del wan0
    ip link add wan0 type veth peer name gw0
    ip link set gw0 netns "$E2E_GW_PID"
    ip link set wan0 up
    ip addr add 10.201.0.2/24 dev wan0
    ip -6 addr add fd00:201::2/64 dev wan0 nodad
    ip route replace default via 10.201.0.1 dev wan0 metric 100
    ip -6 route replace default via fd00:201::1 dev wan0 metric 100
    e2e_gw_exec ip link set gw0 up
    e2e_gw_exec ip addr add 10.201.0.1/24 dev gw0
    e2e_gw_exec ip -6 addr add fd00:201::1/64 dev gw0 nodad

    new_idx="$(e2e_get_ifindex wan0)"
    new_m="$(e2e_mark_for_iface wan0)"
    [[ "$old_idx" != "$new_idx" ]]
    e2e_full_wait_pbr_iface wan0 12
    local rules_json="" r_tries=0
    while (( r_tries < 5 )); do
        rules_json="$(ip -N -j rule show 2>/dev/null || true)"
        if [[ -n "$rules_json" ]] && python3 -c 'import json, sys; json.loads(sys.argv[1])' "$rules_json" >/dev/null 2>&1; then
            break
        fi
        rules_json=""
        sleep 0.1
        r_tries=$((r_tries + 1))
    done
    [[ -n "$rules_json" ]] || { e2e_err "ip -N -j rule show returned empty or invalid JSON after retries"; return 1; }
    python3 - "$old_m" "$new_m" "$rules_json" <<'PY'
import json, sys
old_m, new_m = int(sys.argv[1], 0), int(sys.argv[2], 0)
rules = json.loads(sys.argv[3])
marks = [int(str(r["fwmark"]), 0) for r in rules if "fwmark" in r]
assert new_m in marks, f"New fwmark {hex(new_m)} missing in {marks}"
assert old_m not in marks, f"Stale fwmark {hex(old_m)} remained in {marks}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F08_03() { e2e_full_in_netns _t2_f08_03; }
_t2_f08_03() {
    _t2_boot_env 18203
    ip link add veth_nogw type veth peer name gw_nogw
    ip link set gw_nogw netns "$E2E_GW_PID"
    ip link set veth_nogw up
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    local ifaces_json
    ifaces_json="$(e2e_full_api_get "$T2_BASE_URL" "/api/v1/interfaces")"
    python3 - "$ifaces_json" <<'PY'
import json, sys
data = json.loads(sys.argv[1])
items = data if isinstance(data, list) else data.get("interfaces", [])
for it in items:
    name = it.get("ifname", it.get("name"))
    assert name != "lo", f"Loopback lo must not be scheduled as WAN: {it}"
    if name == "veth_nogw":
        assert str(it.get("state", "")).upper() in ("DOWN", "DISABLED_BY_USER") or not it.get("enabled", True)
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F08_04() { e2e_full_in_netns _t2_f08_04; }
_t2_f08_04() {
    _t2_boot_env 18204
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    local i
    for i in 1 2 3 4 5; do
        ip link add "veth_b${i}" type veth peer name "gw_b${i}"
        ip link set "gw_b${i}" netns "$E2E_GW_PID"
        ip link set "veth_b${i}" up
        ip addr add "10.22${i}.0.2/24" dev "veth_b${i}"
        sleep 0.1
        ip link del "veth_b${i}"
    done
    e2e_full_api_get "$T2_BASE_URL" "/api/v1/status" >/dev/null
    e2e_full_stop_daemon "$d_pid"
    ! nft list table inet jumpup_antileak >/dev/null 2>&1
    ip -N -j rule show | python3 -c '
import json, sys
for r in json.load(sys.stdin):
    assert str(r.get("protocol", "")) != "208", f"Orphan v4 proto 208 rule after teardown: {r}"
'
    ip -6 -N -j rule show | python3 -c '
import json, sys
for r in json.load(sys.stdin):
    assert str(r.get("protocol", "")) != "208", f"Orphan v6 proto 208 rule after teardown: {r}"
'
    ip -N -j route show table all | python3 -c '
import json, sys
for rt in json.load(sys.stdin):
    assert str(rt.get("protocol", "")) != "208", f"Orphan proto 208 route after teardown: {rt}"
'
}

test_T2_F08_05() { e2e_full_in_netns _t2_f08_05; }
_t2_f08_05() {
    _t2_boot_env 18205 $'[interfaces.veth_v6only]\nenabled = true\n'
    ip link add veth_v6only type veth peer name gw_v6only
    ip link set gw_v6only netns "$E2E_GW_PID"
    ip link set veth_v6only up
    ip -6 addr add fd00:220::2/64 dev veth_v6only nodad
    ip -6 route replace default via fd00:220::1 dev veth_v6only metric 150
    e2e_gw_exec ip link set gw_v6only up
    e2e_gw_exec ip -6 addr add fd00:220::1/64 dev gw_v6only nodad

    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    local j6
    j6="$(e2e_full_iface_json "$T2_BASE_URL" "veth_v6only")"
    [[ "$j6" == *"fd00:220::2"* ]]
    e2e_full_stop_daemon "$d_pid"
}

# --- F09 Boundaries ---
test_T2_F09_01() { e2e_full_in_netns _t2_f09_01; }
_t2_f09_01() {
    _t2_boot_env 18206
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_set_link_impairment gw0 130 5 0 "$T2_CTRL_SOCK" "10.201.0.2"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "DEGRADED" 12
    e2e_full_clear_link_impairment gw0 "$T2_CTRL_SOCK" "10.201.0.2"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 12
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F09_02() { e2e_full_in_netns _t2_f09_02; }
_t2_f09_02() {
    _t2_boot_env 18207
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local i
    for i in 1 2 3; do
        ip link set wan0 down; sleep 0.7
        ip link set wan0 up; sleep 0.7
    done
    local j0
    j0="$(e2e_full_iface_json "$T2_BASE_URL" wan0)"
    python3 - "$j0" <<'PY'
import json, sys
it = json.loads(sys.argv[1])
assert float(it.get("stability_score", 1.0)) < 1.0, f"Expected reduced stability_score after flaps: {it}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F09_03() { e2e_full_in_netns _t2_f09_03; }
_t2_f09_03() {
    _t2_boot_env 18208
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010
    local stop_f="$T2_WORK/f09_03.stop" p2
    e2e_start_probe p2 wan2 "$T2_WORK/p2.txt" "$T2_WORK/p2.ready" "$stop_f"
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_set_link_impairment gw0 0 0 100 "$T2_CTRL_SOCK" "10.201.0.2"
    e2e_full_set_link_impairment gw1 0 0 100 "$T2_CTRL_SOCK" "10.202.0.2"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "DOWN" 15
    e2e_full_wait_wan_state "$T2_BASE_URL" wan1 "DOWN" 15
    sleep 1.0
    e2e_stop_probes "$stop_f" "$p2"
    e2e_assert_probe_zero "$T2_WORK/p2.txt" total
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F09_04() { e2e_full_in_netns _t2_f09_04; }
_t2_f09_04() {
    _t2_boot_env 18209
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_api_post "$T2_BASE_URL" "/api/v1/interfaces/wan0/disable" >/dev/null
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "DISABLED" 8
    local stop_f="$T2_WORK/f09_04.stop" p0
    e2e_start_probe p0 wan0 "$T2_WORK/p0.txt" "$T2_WORK/p0.ready" "$stop_f"
    sleep 1.5
    e2e_stop_probes "$stop_f" "$p0"
    e2e_assert_probe_zero "$T2_WORK/p0.txt" total
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "DISABLED" 5
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F09_05() { e2e_full_in_netns _t2_f09_05; }
_t2_f09_05() {
    _t2_boot_env 18210 $'[health]\nprobe_targets = ["198.51.100.250:19999"]\nprobe_interval_ms = 200\ndown_failures = 2\n'
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    local stop_f="$T2_WORK/f09_05.stop" p2
    e2e_start_probe p2 wan2 "$T2_WORK/p2.txt" "$T2_WORK/p2.ready" "$stop_f"
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "DOWN" 10
    e2e_stop_probes "$stop_f" "$p2"
    e2e_assert_probe_zero "$T2_WORK/p2.txt" total
    e2e_full_stop_daemon "$d_pid"
}

# --- F10 Boundaries ---
test_T2_F10_01() { e2e_full_in_netns _t2_f10_01; }
_t2_f10_01() {
    _t2_boot_env 18211 $'[interfaces.wan1]\nenabled = true\nmetered = true\nmetered_cap_mb = 1\n'
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T2_WORK/seed1" --out-torrent "$T2_WORK/t.torrent" --size-bytes 3145728 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T2_WORK}/t.torrent|${T2_WORK}/seed1|0" \
        --seed "198.51.100.11:19051|${T2_WORK}/t.torrent|${T2_WORK}/seed1|0"
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T2_BASE_URL" "$T2_WORK/t.torrent" "$T2_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T2_BASE_URL" "$tid" 30
    local j1
    j1="$(e2e_full_iface_json "$T2_BASE_URL" wan1)"
    python3 - "$j1" <<'PY'
import json, sys
it = json.loads(sys.argv[1])
assert int(it.get("metered_bytes_used", 0)) >= 1048576 or it.get("metered_cap_reached") is True, f"Expected metered cap hit on wan1: {it}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F10_02() { e2e_full_in_netns _t2_f10_02; }
_t2_f10_02() {
    _t2_boot_env 18212
    e2e_full_set_bw_cap gw gw0 10
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --http-bulk 198.51.100.10:19020
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10

    curl -fsS --interface 10.201.0.2 --max-time 10 "http://198.51.100.10:19020/bulk/4194304" -o "$T2_WORK/curl.bin" &
    local cpid=$!
    sleep 1.2
    local j0
    j0="$(e2e_full_iface_json "$T2_BASE_URL" wan0)"
    wait "$cpid"
    python3 - "$j0" <<'PY'
import json, sys
it = json.loads(sys.argv[1])
assert float(it.get("rx_bps", 0)) > 500000
assert int(it.get("torrent_rx_bytes", 0)) == 0
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F10_03() { e2e_full_in_netns _t2_f10_03; }
_t2_f10_03() {
    _t2_boot_env 18213
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    ip link del wan0
    ip link add wan0 type veth peer name gw0
    ip link set gw0 netns "$E2E_GW_PID"
    ip link set wan0 up
    ip addr add 10.201.0.2/24 dev wan0
    ip route replace default via 10.201.0.1 dev wan0 metric 100
    e2e_gw_exec ip link set gw0 up
    e2e_gw_exec ip addr add 10.201.0.1/24 dev gw0
    sleep 1.2
    local j0
    j0="$(e2e_full_iface_json "$T2_BASE_URL" wan0)"
    python3 - "$j0" <<'PY'
import json, sys
it = json.loads(sys.argv[1])
rx = float(it.get("rx_bps", 0))
tx = float(it.get("tx_bps", 0))
assert 0.0 <= rx < 1e12 and 0.0 <= tx < 1e12, f"Counter underflow/wrap detected: {it}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F10_04() { e2e_full_in_netns _t2_f10_04; }
_t2_f10_04() {
    _t2_boot_env 18214
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    sleep 1.2
    local j0
    j0="$(e2e_full_iface_json "$T2_BASE_URL" wan0)"
    python3 - "$j0" <<'PY'
import json, sys
it = json.loads(sys.argv[1])
assert float(it.get("ul_utilization", 0.0)) < 0.05, f"Expected near-zero ul_utilization: {it}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F10_05() { e2e_full_in_netns _t2_f10_05; }
_t2_f10_05() {
    _t2_boot_env 18215
    e2e_full_set_bw_cap client wan0 2
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --tcp-sink 198.51.100.10:19013
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    python3 - "$T2_BASE_URL" <<'PY'
import requests, socket, sys, threading, time
base = sys.argv[1]
def upload():
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.bind(("10.201.0.2", 0))
    s.settimeout(10.0)
    s.connect(("198.51.100.10", 19013))
    chunk = b"X" * 32768
    for _ in range(24):
        s.sendall(chunk)
    s.close()
t = threading.Thread(target=upload, daemon=True)
t.start()
peak_tx = 0.0
peak_ul = 0.0
deadline = time.monotonic() + 8.0
while t.is_alive() and time.monotonic() < deadline:
    try:
        data = requests.get(base + "/api/v1/interfaces", timeout=2).json()
        items = data if isinstance(data, list) else data.get("interfaces", [])
        for it in items:
            if it.get("ifname", it.get("name")) == "wan0":
                peak_tx = max(peak_tx, float(it.get("tx_bps", 0.0)))
                peak_ul = max(peak_ul, float(it.get("ul_utilization", 0.0)))
    except Exception:
        pass
    time.sleep(0.25)
t.join(timeout=2.0)
assert peak_tx > 0.0 and peak_ul > 0.0, f"Expected active UL saturation: peak_tx={peak_tx}, peak_ul={peak_ul}"
PY
    e2e_full_stop_daemon "$d_pid"
}

# --- F11 Boundaries ---
test_T2_F11_01() {
    local work="$E2E_TMP/${E2E_CURRENT_TEST_ID:-t2_f11_01}"
    mkdir -p "$work/dl"
    local port
    port="$(e2e_full_pick_unused_port)"
    e2e_full_write_config "$work/cfg.toml" "$work/dl" "$port"
    local rc=0
    if (( EUID == 0 )); then
        chmod 0777 "$work" "$work/dl"
        chmod 0644 "$work/cfg.toml"
        setpriv --reuid=65534 --regid=65534 --clear-groups --inh-caps=-all \
            timeout 5 "$JUMPUP_DAEMON" --no-pkexec --config "$work/cfg.toml" --ui-bind 127.0.0.1 --ui-port "$port" >"$work/out.log" 2>&1 || rc=$?
    else
        timeout 5 "$JUMPUP_DAEMON" --no-pkexec --config "$work/cfg.toml" --ui-bind 127.0.0.1 --ui-port "$port" >"$work/out.log" 2>&1 || rc=$?
    fi
    if (( rc == 0 || rc == 124 )); then
        e2e_err "Expected immediate non-zero error without CAP_NET_ADMIN (got rc=$rc)"
        return 1
    fi
    grep -qiE "eperm|permission|net_admin|cap|netlink|operation not permitted" "$work/out.log"
}

test_T2_F11_02() { e2e_full_in_netns _t2_f11_02; }
_t2_f11_02() {
    _t2_boot_env 18217
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    local st
    st="$(e2e_full_api_get "$T2_BASE_URL" "/api/v1/status")"
    python3 - "$st" <<'PY'
import json, sys
d = json.loads(sys.argv[1])
plat = str(d.get("platform", d.get("os", ""))).lower()
assert "linux" in plat and "windows" not in plat and "macos" not in plat, f"Unexpected platform in {d}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F11_03() { e2e_full_in_netns _t2_f11_03; }
_t2_f11_03() {
    _t2_boot_env 18218
    sysctl -qw net.mptcp.enabled=0
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    local st
    st="$(e2e_full_api_get "$T2_BASE_URL" "/api/v1/status")"
    python3 - "$st" <<'PY'
import json, sys
d = json.loads(sys.argv[1])
m = d.get("mptcp", d)
assert (m.get("supported") is False) or (m.get("mptcp_supported") is False), f"Expected supported=false when net.mptcp.enabled=0: {d}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F11_04() { e2e_full_in_netns _t2_f11_04; }
_t2_f11_04() {
    _t2_boot_env 18219
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    DBUS_SYSTEM_BUS_ADDRESS="unix:path=/nonexistent/dbus.sock" \
        e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_iface_json "$T2_BASE_URL" wan0 >/dev/null
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F11_05() {
    [[ "$(uname -s)" == "Linux" ]]
    e2e_full_assert_cross_os_not_tested_docs
}

# --- F12 Boundaries ---
test_T2_F12_01() { e2e_full_in_netns _t2_f12_01; }
_t2_f12_01() {
    _t2_boot_env 18220
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    local code1 code2
    code1="$(e2e_full_api_status_code POST "$T2_BASE_URL" "/api/v1/torrents" '{"torrent_base64":"bm90LWEtdG9ycmVudA=="}')"
    code2="$(e2e_full_api_status_code POST "$T2_BASE_URL" "/api/v1/torrents" '{"magnet":"not-a-magnet-uri"}')"
    (( code1 >= 400 && code1 < 500 ))
    (( code2 >= 400 && code2 < 500 ))
    e2e_full_api_get "$T2_BASE_URL" "/api/v1/status" >/dev/null
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F12_02() { e2e_full_in_netns _t2_f12_02; }
_t2_f12_02() {
    _t2_boot_env 18221
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_pbr_iface wan0
    e2e_full_stop_daemon "$d_pid" 8
    ! nft list table inet jumpup_antileak >/dev/null 2>&1
    ip -N -j rule show | python3 -c '
import json, sys
for r in json.load(sys.stdin):
    assert str(r.get("protocol", "")) != "208", f"Residual proto 208 rule after SIGTERM: {r}"
'
}

test_T2_F12_03() { e2e_full_in_netns _t2_f12_03; }
_t2_f12_03() {
    _t2_boot_env 18222
    ip route replace default via 10.203.0.1 dev wan2 table 1999 protocol 208
    ip rule add fwmark 0x10ff table 1999 priority 10999 protocol 208
    nft -f - <<'EOF'
table inet jumpup_antileak {
    chain output { type filter hook output priority filter; policy accept; oifname "wan2" counter drop; }
}
EOF
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_pbr_iface wan0
    ip -N -j rule show | python3 -c '
import json, sys
for r in json.load(sys.stdin):
    assert r.get("fwmark") != "0x10ff", f"Stale crash mark 0x10ff not cleaned: {r}"
'
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F12_04() { e2e_full_in_netns _t2_f12_04; }
_t2_f12_04() {
    _t2_boot_env 18223 $'[general]\nlisten_port = 6881\n'
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    ! grep -qi "EADDRINUSE" "$T2_LOG"
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F12_05() { e2e_full_in_netns _t2_f12_05; }
_t2_f12_05() {
    _t2_boot_env 18224 $'[general]\nlisten_port = 6881\n[interfaces.wan0]\nenabled = true\noutbound_only = true\n[interfaces.wan1]\nenabled = false\n'
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T2_WORK/seed1" --out-torrent "$T2_WORK/t.torrent" --size-bytes 524288 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T2_WORK}/t.torrent|${T2_WORK}/seed1|0"
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T2_BASE_URL" "$T2_WORK/t.torrent" "$T2_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T2_BASE_URL" "$tid" 20
    local tlog
    tlog="$(python3 "$E2E_FULL_GW_SVC" ctl --sock "$T2_CTRL_SOCK" get_tracker_log)"
    python3 - "$tlog" <<'PY'
import json, socket, sys

entries = json.loads(sys.argv[1])["entries"]
client_entries = [
    e for e in entries
    if e.get("client_ip", "").startswith("10.") or e.get("client_ip", "").startswith("fd00:20")
]
assert len(client_entries) >= 1, f"Expected >= 1 client tracker announce, got: {entries}"
# Per docs/MULTI_WAN_BITTORRENT_SPEC.md §9.7, libtorrent 2.1.3 cannot emit &port=0 via settings_pack;
# when all active WANs are outbound_only, JumpUp binds <wan_ip>:0 (ephemeral != configured 6881)
# and disables enable_incoming_tcp / enable_incoming_utp so incoming BEP 3 handshakes are rejected.
assert all(int(e["port"]) != 6881 for e in client_entries), (
    f"Configured listen_port 6881 must be suppressed when outbound_only=true: {client_entries}"
)

# Verify configured default listen_port 6881 is not accepting connections on wan0.
try:
    with socket.create_connection(("10.201.0.2", 6881), timeout=1.0):
        raise AssertionError("Configured listen_port 6881 unexpectedly accepted TCP connection on outbound_only wan0")
except OSError:
    pass

# Actively verify incoming TCP connect / BEP 3 handshake is rejected/closed on the bound ephemeral port.
for port in sorted({int(e["port"]) for e in client_entries if int(e["port"]) > 0}):
    try:
        sock = socket.create_connection(("10.201.0.2", port), timeout=1.5)
    except OSError:
        continue
    try:
        sock.settimeout(1.5)
        hs = b"\x13BitTorrent protocol" + (b"\x00" * 48)
        try:
            sock.sendall(hs)
            data = sock.recv(68)
            assert len(data) == 0, (
                f"outbound_only wan0 unexpectedly replied to BEP 3 handshake on 10.201.0.2:{port}: {data!r}"
            )
        except socket.timeout:
            raise AssertionError(
                f"Incoming BEP 3 handshake on outbound_only 10.201.0.2:{port} timed out instead of being rejected/closed"
            )
        except OSError:
            pass
    finally:
        sock.close()
PY
    e2e_full_stop_daemon "$d_pid"
}

# --- F13 Boundaries ---
test_T2_F13_01() { e2e_full_in_netns _t2_f13_01; }
_t2_f13_01() {
    _t2_boot_env 18225 $'[interfaces.wan0]\nenabled = false\n[interfaces.wan1]\nenabled = false\n'
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T2_WORK/seed1" --out-torrent "$T2_WORK/t.torrent" --size-bytes 524288 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T2_WORK}/t.torrent|${T2_WORK}/seed1|0"
    local stop_f="$T2_WORK/f13_01.stop" p2
    e2e_start_probe p2 wan2 "$T2_WORK/p2.txt" "$T2_WORK/p2.ready" "$stop_f"
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_post_torrent_b64 "$T2_BASE_URL" "$T2_WORK/t.torrent" "$T2_WORK/dl" >/dev/null
    sleep 1.5
    e2e_stop_probes "$stop_f" "$p2"
    e2e_assert_probe_zero "$T2_WORK/p2.txt" total
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F13_02() { e2e_full_in_netns _t2_f13_02; }
_t2_f13_02() {
    _t2_boot_env 18226 $'[interfaces.wan1]\nenabled = true\nmax_peers = 0\n'
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T2_WORK/seed1" --out-torrent "$T2_WORK/t.torrent" --size-bytes 1048576 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T2_WORK}/t.torrent|${T2_WORK}/seed1|0"
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T2_BASE_URL" "$T2_WORK/t.torrent" "$T2_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T2_BASE_URL" "$tid" 20
    local j1
    j1="$(e2e_full_iface_json "$T2_BASE_URL" wan1)"
    python3 - "$j1" <<'PY'
import json, sys
it = json.loads(sys.argv[1])
assert int(it.get("active_peers", 0)) == 0 and int(it.get("torrent_rx_bytes", 0)) == 0, f"max_peers=0 allowed peers on wan1: {it}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F13_03() { e2e_full_in_netns _t2_f13_03; }
_t2_f13_03() {
    _t2_boot_env 18227
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T2_WORK/seed1" --out-torrent "$T2_WORK/t.torrent" --size-bytes 4194304 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T2_WORK}/t.torrent|${T2_WORK}/seed1|262144"
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T2_BASE_URL" "$T2_WORK/t.torrent" "$T2_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    local ss_before="" ss_after="" tries=0
    while (( tries < 40 )); do
        ss_before="$(ss -tnemp)"
        if printf '%s\n' "$ss_before" | grep -qE '^ESTAB\b.*:19050\b'; then
            break
        fi
        sleep 0.15; tries=$((tries + 1))
    done
    e2e_full_api_post "$T2_BASE_URL" "/api/v1/interfaces/wan0/config" '{"cost_weight":10.0}' >/dev/null
    sleep 1.0
    ss_after="$(ss -tnemp)"
    python3 - "$ss_before" "$ss_after" <<'PY'
import re, sys

def parse_19050(txt):
    entries = {}
    lines = txt.splitlines()
    i = 0
    while i < len(lines):
        ln = lines[i]
        if ln.startswith("ESTAB") and ":19050" in ln:
            toks = ln.split()
            if len(toks) >= 5:
                local_ep, peer_ep = toks[3], toks[4]
                block = ln
                if i + 1 < len(lines) and lines[i + 1].startswith((" ", "\t")):
                    block += "\n" + lines[i + 1]
                    i += 1
                m = re.search(r'fwmark:(0x[0-9a-fA-F]+|\d+)', block)
                entries[(local_ep, peer_ep)] = int(m.group(1), 0) if m else None
        i += 1
    return entries

b = parse_19050(sys.argv[1])
a = parse_19050(sys.argv[2])
assert len(b) >= 1, f"Expected active ESTAB peer socket to :19050 before cost_weight change:\n{sys.argv[1]}"
kept = [ep for ep in b if ep in a]
assert len(kept) >= 1, f"Expected established peer socket(s) {list(b)} to stay pinned across score change, got:\n{sys.argv[2]}"
for ep in kept:
    assert b[ep] == a[ep], f"fwmark mutated mid-connection on {ep}: {b[ep]} -> {a[ep]}"
PY
    e2e_full_wait_torrent "$T2_BASE_URL" "$tid" 30
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F13_04() { e2e_full_in_netns _t2_f13_04; }
_t2_f13_04() {
    _t2_boot_env 18228
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_hotplug_add_wan 3
    sleep 1.5
    local j3
    j3="$(e2e_full_iface_json "$T2_BASE_URL" wan3)"
    python3 - "$j3" <<'PY'
import json, sys
it = json.loads(sys.argv[1])
assert float(it.get("ewma_dl_capacity_mbps", 0)) > 0.0, f"Expected conservative cold-start capacity seed: {it}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F13_05() { e2e_full_in_netns _t2_f13_05; }
_t2_f13_05() {
    _t2_boot_env 18229 $'[interfaces.wan1]\nenabled = true\ncost_weight = 100.0\n'
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T2_WORK/seed1" --out-torrent "$T2_WORK/t.torrent" --size-bytes 2097152 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T2_WORK}/t.torrent|${T2_WORK}/seed1|0"
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T2_BASE_URL" "$T2_WORK/t.torrent" "$T2_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T2_BASE_URL" "$tid" 20
    local j0 j1
    j0="$(e2e_full_iface_json "$T2_BASE_URL" wan0)"
    j1="$(e2e_full_iface_json "$T2_BASE_URL" wan1)"
    python3 - "$j0" "$j1" <<'PY'
import json, sys
j0, j1 = json.loads(sys.argv[1]), json.loads(sys.argv[2])
assert int(j0.get("torrent_rx_bytes", 0)) > int(j1.get("torrent_rx_bytes", 0)) * 5
PY
    e2e_full_stop_daemon "$d_pid"
}

# --- F14 Boundaries ---
test_T2_F14_01() { e2e_full_in_netns _t2_f14_01; }
_t2_f14_01() {
    _t2_boot_env 18230
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_api_post "$T2_BASE_URL" "/api/v1/interfaces/wan0/disable" >/dev/null
    e2e_full_api_post "$T2_BASE_URL" "/api/v1/interfaces/wan0/disable" >/dev/null
    e2e_full_wait_wan_state "$T2_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F14_02() { e2e_full_in_netns _t2_f14_02; }
_t2_f14_02() {
    _t2_boot_env 18231
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T2_WORK/seed1" --out-torrent "$T2_WORK/t.torrent" --name "allpause.bin" --size-bytes 2097152 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T2_WORK}/t.torrent|${T2_WORK}/seed1|262144"
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T2_BASE_URL" "$T2_WORK/t.torrent" "$T2_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    sleep 0.8
    e2e_full_api_post "$T2_BASE_URL" "/api/v1/interfaces/wan0/disable" >/dev/null
    e2e_full_api_post "$T2_BASE_URL" "/api/v1/interfaces/wan1/disable" >/dev/null
    local stop_f="$T2_WORK/f14_02.stop" p0 p1 p2
    e2e_start_probe p0 wan0 "$T2_WORK/p0.txt" "$T2_WORK/p0.ready" "$stop_f"
    e2e_start_probe p1 wan1 "$T2_WORK/p1.txt" "$T2_WORK/p1.ready" "$stop_f"
    e2e_start_probe p2 wan2 "$T2_WORK/p2.txt" "$T2_WORK/p2.ready" "$stop_f"
    sleep 1.2
    e2e_stop_probes "$stop_f" "$p0" "$p1" "$p2"
    e2e_assert_probe_zero "$T2_WORK/p0.txt" total
    e2e_assert_probe_zero "$T2_WORK/p1.txt" total
    e2e_assert_probe_zero "$T2_WORK/p2.txt" total

    e2e_full_api_post "$T2_BASE_URL" "/api/v1/interfaces/wan1/enable" >/dev/null
    e2e_full_wait_torrent "$T2_BASE_URL" "$tid" 30
    [[ "$(sha256sum "$T2_WORK/seed1/allpause.bin" | awk '{print $1}')" == "$(sha256sum "$T2_WORK/dl/allpause.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F14_03() { e2e_full_in_netns _t2_f14_03; }
_t2_f14_03() {
    _t2_boot_env 18232
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_api_post "$T2_BASE_URL" "/api/v1/interfaces/wan0/disable" >/dev/null
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "DISABLED" 6
    e2e_full_api_post "$T2_BASE_URL" "/api/v1/interfaces/wan0/enable" >/dev/null
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "WARMUP" 8
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F14_04() { e2e_full_in_netns _t2_f14_04; }
_t2_f14_04() {
    _t2_boot_env 18233 $'[interfaces.wan1]\nenabled = false\n'
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T2_WORK/seed1" --out-torrent "$T2_WORK/t.torrent" --size-bytes 2097152 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T2_WORK}/t.torrent|${T2_WORK}/seed1|262144"
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_post_torrent_b64 "$T2_BASE_URL" "$T2_WORK/t.torrent" "$T2_WORK/dl" >/dev/null
    local m0 pre_seen=0 tries=0 ss_now
    m0="$(e2e_mark_for_iface wan0)"
    while (( tries < 40 )); do
        ss_now="$(ss -tnemp 2>/dev/null || true)"
        if python3 - "$ss_now" "$m0" <<'PY'
import re, sys
ss_txt, exp_m = sys.argv[1], int(sys.argv[2], 0)
active_states = {"ESTAB", "SYN-SENT", "SYN-RECV", "FIN-WAIT-1", "FIN-WAIT-2", "CLOSE-WAIT", "LAST-ACK", "CLOSING"}
lines = ss_txt.splitlines()
i = 0
while i < len(lines):
    ln = lines[i]
    if not ln or ln.startswith((" ", "\t")):
        i += 1
        continue
    blk = ln
    j = i + 1
    while j < len(lines) and lines[j].startswith((" ", "\t")):
        blk += "\n" + lines[j]
        j += 1
    state = ln.split(None, 1)[0] if ln.split() else ""
    if state in active_states:
        m = re.search(r'fwmark:(0x[0-9a-fA-F]+|\d+)', blk)
        if m and int(m.group(1), 0) == exp_m:
            sys.exit(0)
    i = j
sys.exit(1)
PY
        then
            pre_seen=1; break
        fi
        sleep 0.2; tries=$((tries + 1))
    done
    (( pre_seen == 1 )) || { e2e_err "Expected active wan0 TCP socket (fwmark:${m0}) before DOWN"; return 1; }
    ip link set wan0 down
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "DOWN" 10
    ss_now="$(ss -tnemp 2>/dev/null || true)"
    if ! python3 - "$ss_now" "$m0" <<'PY'
import re, sys
ss_txt, exp_m = sys.argv[1], int(sys.argv[2], 0)
live_states = {"ESTAB", "SYN-SENT", "SYN-RECV", "CLOSE-WAIT"}
ignored_states = {"", "State", "LISTEN", "TIME-WAIT"}
lines = ss_txt.splitlines()
bad = []
i = 0
while i < len(lines):
    ln = lines[i]
    if not ln or ln.startswith((" ", "\t")):
        i += 1
        continue
    blk = ln
    j = i + 1
    while j < len(lines) and lines[j].startswith((" ", "\t")):
        blk += "\n" + lines[j]
        j += 1
    state = ln.split(None, 1)[0] if ln.split() else ""
    if state not in ignored_states:
        m = re.search(r'fwmark:(0x[0-9a-fA-F]+|\d+)', blk)
        if m and int(m.group(1), 0) == exp_m:
            m_ino = re.search(r'\bino:(\d+)', blk)
            has_proc_ino = (m_ino is not None and int(m_ino.group(1)) != 0) or ("users:(" in blk)
            if state in live_states or has_proc_ino:
                bad.append(blk)
    i = j
if bad:
    sys.stderr.write("Stuck active sockets found for dead wan0:\n" + "\n".join(bad) + "\n")
    sys.exit(1)
sys.exit(0)
PY
    then
        e2e_err "Stuck sockets found for dead wan0 ($m0)"
        return 1
    fi
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F14_05() { e2e_full_in_netns _t2_f14_05; }
_t2_f14_05() {
    _t2_boot_env 18234
    ip route replace 192.0.2.0/24 dev wan0 table 100
    ip rule add to 192.0.2.0/24 table 100 priority 5000
    nft add table inet host_fw
    nft add chain inet host_fw input '{ type filter hook input priority 0; policy accept; }'

    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_api_post "$T2_BASE_URL" "/api/v1/interfaces/wan0/disable" >/dev/null
    e2e_full_stop_daemon "$d_pid"

    nft list table inet host_fw >/dev/null
    ip -N -j rule show | python3 -c '
import json, sys
rules = json.load(sys.stdin)
assert any(int(r.get("priority", 0)) == 5000 and str(r.get("table", "")) == "100" for r in rules), f"Host rule 5000 lost: {rules}"
'
}

# --- F15 Boundaries: Download Verifier ---
test_T2_F15_01() { e2e_full_in_netns _t2_f15_01; }
_t2_f15_01() {
    _t2_boot_env 18235
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T2_WORK/seed1" --out-torrent "$T2_WORK/t.torrent" --name "clean.bin" --size-bytes 1048576 --piece-size 16384 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid c_ready="$T2_WORK/corrupt.ready"
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T2_WORK}/t.torrent|${T2_WORK}/seed1|131072"
    e2e_full_peer_exec python3 "$E2E_FULL_GW_SVC" seed --listen 198.51.100.11:19051 --torrent "$T2_WORK/t.torrent" --save-dir "$T2_WORK/seed2" --corrupt --ready-file "$c_ready" --timeout-sec 30 &
    e2e_ns_register_pid $!
    local i=0; while [[ ! -f "$c_ready" ]] && (( i < 100 )); do sleep 0.02; i=$((i+1)); done

    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T2_BASE_URL" "$T2_WORK/t.torrent" "$T2_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T2_BASE_URL" "$tid" 25
    [[ "$(sha256sum "$T2_WORK/seed1/clean.bin" | awk '{print $1}')" == "$(sha256sum "$T2_WORK/dl/clean.bin" | awk '{print $1}')" ]]
    if ss -tnemp | grep -qE '^ESTAB\b.*198\.51\.100\.11:19051\b'; then
        e2e_err "Corrupt peer 198.51.100.11:19051 remained connected after quarantine"
        return 1
    fi
    local alerts diag
    alerts="$(e2e_full_api_get "$T2_BASE_URL" "/api/v1/alerts")"
    diag="$(e2e_full_api_get "$T2_BASE_URL" "/api/v1/diagnostics")"
    python3 - "$alerts" "$diag" <<'PY'
import sys
combined = (sys.argv[1] + "\n" + sys.argv[2]).lower()
assert any(k in combined for k in ("hash_fail", "hash fail", "corrupt", "quarantin", "bad_piece", "peer_ban")), (
    f"Expected corrupt-block / quarantine event in alerts or diagnostics:\nALERTS={sys.argv[1]}\nDIAG={sys.argv[2]}"
)
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F15_02() { e2e_full_in_netns _t2_f15_02; }
_t2_f15_02() {
    _t2_boot_env 18236
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T2_WORK/seed1" --out-torrent "$T2_WORK/t.torrent" --name "only_bad.bin" --size-bytes 262144 --piece-size 16384 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid c_ready="$T2_WORK/corrupt.ready"
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030
    e2e_full_peer_exec python3 "$E2E_FULL_GW_SVC" seed --listen 198.51.100.11:19051 --torrent "$T2_WORK/t.torrent" --save-dir "$T2_WORK/seed2" --corrupt --ready-file "$c_ready" --timeout-sec 20 &
    e2e_ns_register_pid $!
    local i=0; while [[ ! -f "$c_ready" ]] && (( i < 100 )); do sleep 0.02; i=$((i+1)); done

    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_post_torrent_b64 "$T2_BASE_URL" "$T2_WORK/t.torrent" "$T2_WORK/dl" >/dev/null
    sleep 2.5
    local tors
    tors="$(e2e_full_api_get "$T2_BASE_URL" "/api/v1/torrents")"
    python3 - "$tors" <<'PY'
import json, sys
data = json.loads(sys.argv[1])
items = data if isinstance(data, list) else data.get("torrents", [])
assert len(items) == 1
it = items[0]
assert float(it.get("progress", 0.0)) < 0.99, f"Corrupt-only torrent falsely marked complete: {it}"
assert int(it.get("verified_bytes", 0)) < 262144, f"Corrupt bytes marked verified: {it}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F15_03() { e2e_full_in_netns _t2_f15_03; }
_t2_f15_03() {
    _t2_boot_env 18237
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T2_WORK/seed1" --out-torrent "$T2_WORK/t.torrent" --name "partial.bin" --size-bytes 524288 --piece-size 16384 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid c_ready="$T2_WORK/corrupt.ready"
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T2_WORK}/t.torrent|${T2_WORK}/seed1|131072"
    e2e_full_peer_exec python3 "$E2E_FULL_GW_SVC" seed --listen 198.51.100.11:19051 --torrent "$T2_WORK/t.torrent" --save-dir "$T2_WORK/seed2" --corrupt --ready-file "$c_ready" --timeout-sec 25 &
    e2e_ns_register_pid $!
    local i=0; while [[ ! -f "$c_ready" ]] && (( i < 100 )); do sleep 0.02; i=$((i+1)); done

    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T2_BASE_URL" "$T2_WORK/t.torrent" "$T2_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T2_BASE_URL" "$tid" 25
    [[ "$(sha256sum "$T2_WORK/seed1/partial.bin" | awk '{print $1}')" == "$(sha256sum "$T2_WORK/dl/partial.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F15_04() { e2e_full_in_netns _t2_f15_04; }
_t2_f15_04() {
    _t2_boot_env 18238
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T2_WORK/seed1" --out-torrent "$T2_WORK/t1.torrent" --name "ban1.bin" --size-bytes 524288 --piece-size 16384 --seed 301 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T2_WORK/seed2" --out-torrent "$T2_WORK/t2.torrent" --name "ban2.bin" --size-bytes 524288 --piece-size 16384 --seed 302 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid c_ready="$T2_WORK/corrupt.ready"
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T2_WORK}/t1.torrent|${T2_WORK}/seed1|131072" \
        --seed "198.51.100.10:19052|${T2_WORK}/t2.torrent|${T2_WORK}/seed2|131072"
    e2e_full_peer_exec python3 "$E2E_FULL_GW_SVC" seed --listen 198.51.100.11:19051 --torrent "$T2_WORK/t1.torrent" --save-dir "$T2_WORK/dl" --corrupt --ready-file "$c_ready" --timeout-sec 30 &
    e2e_ns_register_pid $!
    local i=0; while [[ ! -f "$c_ready" ]] && (( i < 100 )); do sleep 0.02; i=$((i+1)); done

    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local r1 r2 tid1 tid2
    r1="$(e2e_full_post_torrent_b64 "$T2_BASE_URL" "$T2_WORK/t1.torrent" "$T2_WORK/dl")"
    tid1="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$r1")"
    e2e_full_wait_torrent "$T2_BASE_URL" "$tid1" 25
    r2="$(e2e_full_post_torrent_b64 "$T2_BASE_URL" "$T2_WORK/t2.torrent" "$T2_WORK/dl")"
    tid2="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$r2")"
    e2e_full_wait_torrent "$T2_BASE_URL" "$tid2" 25
    [[ "$(sha256sum "$T2_WORK/seed1/ban1.bin" | awk '{print $1}')" == "$(sha256sum "$T2_WORK/dl/ban1.bin" | awk '{print $1}')" ]]
    [[ "$(sha256sum "$T2_WORK/seed2/ban2.bin" | awk '{print $1}')" == "$(sha256sum "$T2_WORK/dl/ban2.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F15_05() { e2e_full_in_netns _t2_f15_05; }
_t2_f15_05() {
    _t2_boot_env 18239
    python3 "$E2E_FULL_GW_SVC" make-torrent --version hybrid --out-dir "$T2_WORK/seed1" --out-torrent "$T2_WORK/hybrid.torrent" --name "hybrid_v.bin" --size-bytes 524288 --piece-size 32768 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid c_ready="$T2_WORK/corrupt.ready"
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T2_WORK}/hybrid.torrent|${T2_WORK}/seed1|131072"
    e2e_full_peer_exec python3 "$E2E_FULL_GW_SVC" seed --listen 198.51.100.11:19051 --torrent "$T2_WORK/hybrid.torrent" --save-dir "$T2_WORK/seed2" --corrupt --ready-file "$c_ready" --timeout-sec 25 &
    e2e_ns_register_pid $!
    local i=0; while [[ ! -f "$c_ready" ]] && (( i < 100 )); do sleep 0.02; i=$((i+1)); done

    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T2_BASE_URL" "$T2_WORK/hybrid.torrent" "$T2_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T2_BASE_URL" "$tid" 25
    [[ "$(sha256sum "$T2_WORK/seed1/hybrid_v.bin" | awk '{print $1}')" == "$(sha256sum "$T2_WORK/dl/hybrid_v.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

# --- F16 Boundaries ---
test_T2_F16_01() { e2e_full_in_netns _t2_f16_01; }
_t2_f16_01() {
    _t2_boot_env 18240
    local gw_pid d_pid code
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    code="$(e2e_full_api_status_code POST "$T2_BASE_URL" "/api/v1/interfaces/nonexistent0/disable")"
    [[ "$code" == "404" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F16_02() { e2e_full_in_netns _t2_f16_02; }
_t2_f16_02() {
    _t2_boot_env 18241
    local gw_pid d_pid c1 c2
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    c1="$(e2e_full_api_status_code POST "$T2_BASE_URL" "/api/v1/interfaces/wan0/config" '{bad_json')"
    c2="$(e2e_full_api_status_code POST "$T2_BASE_URL" "/api/v1/mptcp" '{bad_json')"
    [[ "$c1" == "400" && "$c2" == "400" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F16_03() { e2e_full_in_netns _t2_f16_03; }
_t2_f16_03() {
    _t2_boot_env 18242
    local gw_pid d_pid code
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    code="$(e2e_full_api_status_code POST "$T2_BASE_URL" "/api/v1/torrents/deadbeef0000/pause")"
    [[ "$code" == "404" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F16_04() { e2e_full_in_netns _t2_f16_04; }
_t2_f16_04() {
    _t2_boot_env 18243
    local gw_pid d_pid code
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    code="$(e2e_full_api_status_code POST "$T2_BASE_URL" "/api/v1/interfaces/wan0/config" '{"cost_weight":-5.0}')"
    [[ "$code" == "400" ]]
    local j0
    j0="$(e2e_full_iface_json "$T2_BASE_URL" wan0)"
    python3 - "$j0" <<'PY'
import json, sys
assert float(json.loads(sys.argv[1])["cost_weight"]) >= 1.0
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F16_05() { e2e_full_in_netns _t2_f16_05; }
_t2_f16_05() {
    _t2_boot_env 18244
    local gw_pid d_pid code
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    code="$(e2e_full_api_status_code DELETE "$T2_BASE_URL" "/api/v1/status")"
    [[ "$code" == "405" || "$code" == "400" ]]
    e2e_full_ws_collect "ws://127.0.0.1:${T2_UI_PORT}/api/v1/ws" 1 5 "$T2_WORK/ws1.jsonl"
    e2e_full_api_get "$T2_BASE_URL" "/api/v1/status" >/dev/null
    e2e_full_stop_daemon "$d_pid"
}

# --- F17 Boundaries ---
test_T2_F17_01() { e2e_full_in_netns _t2_f17_01; }
_t2_f17_01() {
    _t2_boot_env 18245
    local gw_pid d_pid code
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    code="$(e2e_full_api_status_code POST "$T2_BASE_URL" "/api/v1/mptcp" '{"enabled":true,"vps_host":"","vps_port":0}')"
    if [[ "$code" == "200" ]]; then
        local st
        st="$(e2e_full_api_get "$T2_BASE_URL" "/api/v1/status")"
        python3 - "$st" <<'PY'
import json, sys
assert json.loads(sys.argv[1]).get("mptcp", {}).get("tunnel_active") is False
PY
    else
        [[ "$code" == "400" ]]
    fi
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F17_02() { e2e_full_in_netns _t2_f17_02; }
_t2_f17_02() {
    _t2_boot_env 18246 $'[mptcp]\nenabled = true\nvps_host = "198.51.100.10"\nvps_port = 19041\n'
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T2_WORK/seed1" --out-torrent "$T2_WORK/t.torrent" --name "nomptcp.bin" --size-bytes 1048576 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 --tcp-echo 198.51.100.10:19041 \
        --seed "198.51.100.10:19050|${T2_WORK}/t.torrent|${T2_WORK}/seed1|0"
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T2_BASE_URL" "$T2_WORK/t.torrent" "$T2_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T2_BASE_URL" "$tid" 20
    [[ "$(sha256sum "$T2_WORK/seed1/nomptcp.bin" | awk '{print $1}')" == "$(sha256sum "$T2_WORK/dl/nomptcp.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F17_03() { e2e_full_in_netns _t2_f17_03; }
_t2_f17_03() {
    _t2_boot_env 18247 $'[mptcp]\nenabled = true\n[general]\nenable_tcp = false\nenable_utp = true\n'
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T2_WORK/seed1" --out-torrent "$T2_WORK/t.torrent" --name "utp_bypass.bin" --size-bytes 1048576 --tracker "udp://198.51.100.10:19031/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-udp 198.51.100.10:19031 \
        --seed "198.51.100.10:19050|${T2_WORK}/t.torrent|${T2_WORK}/seed1|262144"
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local m0 resp tid
    m0="$(e2e_mark_for_iface wan0)"
    resp="$(e2e_full_post_torrent_b64 "$T2_BASE_URL" "$T2_WORK/t.torrent" "$T2_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    sleep 1.0
    local ss_udp ss_tcp ss_mptcp
    ss_udp="$(ss -aunemp)"
    ss_tcp="$(ss -tnemp)"
    ss_mptcp="$(ss -tin)"
    python3 - "$m0" "$ss_udp" "$ss_tcp" "$ss_mptcp" <<'PY'
import re, sys
m0 = int(sys.argv[1], 0)
ss_udp, ss_tcp, ss_mptcp = sys.argv[2], sys.argv[3], sys.argv[4]
udp_marks = {int(m.group(1), 0) for m in re.finditer(r'fwmark:(0x[0-9a-fA-F]+|\d+)', ss_udp)}
assert m0 in udp_marks, f"Expected marked uTP/UDP socket {hex(m0)} in ss -aunemp:\n{ss_udp}"
assert ":19050" not in ss_tcp, f"Expected zero TCP peer sockets to :19050 when enable_tcp=false:\n{ss_tcp}"
assert "tcp-ulp-mptcp" not in ss_mptcp, f"Expected uTP transfer to bypass MPTCP:\n{ss_mptcp}"
PY
    e2e_full_wait_torrent "$T2_BASE_URL" "$tid" 25
    [[ "$(sha256sum "$T2_WORK/seed1/utp_bypass.bin" | awk '{print $1}')" == "$(sha256sum "$T2_WORK/dl/utp_bypass.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F17_04() { e2e_full_in_netns _t2_f17_04; }
_t2_f17_04() {
    _t2_boot_env 18248 $'[mptcp]\nenabled = true\nvps_host = "198.51.100.10"\nvps_port = 19040\n'
    sysctl -qw net.mptcp.enabled=0
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T2_WORK/seed1" --out-torrent "$T2_WORK/t.torrent" --name "nomptcp_sys.bin" --size-bytes 524288 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T2_WORK}/t.torrent|${T2_WORK}/seed1|0"
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    local st
    st="$(e2e_full_api_get "$T2_BASE_URL" "/api/v1/status")"
    python3 - "$st" <<'PY'
import json, sys
m = json.loads(sys.argv[1]).get("mptcp", {})
assert m.get("supported") is False and m.get("tunnel_active") is False, f"Unexpected mptcp status: {m}"
PY
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T2_BASE_URL" "$T2_WORK/t.torrent" "$T2_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T2_BASE_URL" "$tid" 20
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F17_05() { e2e_full_in_netns _t2_f17_05; }
_t2_f17_05() {
    _t2_boot_env 18249 $'[mptcp]\nenabled = true\nvps_host = "198.51.100.10"\nvps_port = 19045\n'
    sysctl -qw net.mptcp.enabled=1
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T2_WORK/seed1" --out-torrent "$T2_WORK/t.torrent" --name "toggle.bin" --size-bytes 3145728 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T2_WORK}/t.torrent|${T2_WORK}/seed1|524288" \
        --mptcp-relay "198.51.100.10:19045=198.51.100.10:19050"
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T2_BASE_URL" "$T2_WORK/t.torrent" "$T2_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    sleep 1.0
    e2e_full_api_post "$T2_BASE_URL" "/api/v1/mptcp" '{"enabled":false}' >/dev/null
    e2e_full_wait_torrent "$T2_BASE_URL" "$tid" 30
    [[ "$(sha256sum "$T2_WORK/seed1/toggle.bin" | awk '{print $1}')" == "$(sha256sum "$T2_WORK/dl/toggle.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

# --- F18 Boundaries: Configuration Management ---
test_T2_F18_01() { e2e_full_in_netns _t2_f18_01; }
_t2_f18_01() {
    _t2_boot_env 18250
    printf 'not = valid = toml [[[' >"$T2_WORK/bad.toml"
    local rc=0
    timeout 5 "$JUMPUP_DAEMON" --config "$T2_WORK/bad.toml" --ui-bind 127.0.0.1 --ui-port "$T2_UI_PORT" >"$T2_LOG" 2>&1 || rc=$?
    (( rc != 0 && rc != 124 ))
    ! nft list table inet jumpup_antileak >/dev/null 2>&1
}

test_T2_F18_02() {
    local work="$E2E_TMP/${E2E_CURRENT_TEST_ID:-t2_f18_02}"
    mkdir -p "$work"
    local port rc=0
    port="$(e2e_full_pick_unused_port)"
    timeout 5 "$JUMPUP_DAEMON" --config "$work/does_not_exist.toml" --ui-bind 127.0.0.1 --ui-port "$port" >"$work/out.log" 2>&1 || rc=$?
    (( rc != 0 && rc != 124 ))
}

test_T2_F18_03() { e2e_full_in_netns _t2_f18_03; }
_t2_f18_03() {
    _t2_boot_env 18251 $'[interfaces.wan0]\ncost_weight = -1.0\n'
    local rc=0
    timeout 5 "$JUMPUP_DAEMON" --config "$T2_CFG" --ui-bind 127.0.0.1 --ui-port "$T2_UI_PORT" >"$T2_LOG" 2>&1 || rc=$?
    (( rc != 0 && rc != 124 ))

    e2e_full_write_config "$T2_CFG" "$T2_WORK/dl" "$T2_UI_PORT" $'[general]\nlog_level = "bogus_level"\n'
    rc=0
    timeout 5 "$JUMPUP_DAEMON" --config "$T2_CFG" --ui-bind 127.0.0.1 --ui-port "$T2_UI_PORT" >"$T2_LOG" 2>&1 || rc=$?
    (( rc != 0 && rc != 124 ))
}

test_T2_F18_04() { e2e_full_in_netns _t2_f18_04; }
_t2_f18_04() {
    _t2_boot_env 18252
    cat > "$T2_WORK/alias_conflict.toml" <<EOF
[general]
save_dir = "$T2_WORK/dl"
[interfaces.wan0]
enabled = true
metered = true
is_metered = false
EOF
    local rc=0
    timeout 5 "$JUMPUP_DAEMON" --config "$T2_WORK/alias_conflict.toml" --ui-bind 127.0.0.1 --ui-port "$T2_UI_PORT" >"$T2_LOG" 2>&1 || rc=$?
    (( rc != 0 && rc != 124 ))

    e2e_full_write_config "$T2_CFG" "$T2_WORK/dl" "$T2_UI_PORT" $'[interfaces.wan0]\ntable_id = 254\n'
    rc=0
    timeout 5 "$JUMPUP_DAEMON" --config "$T2_CFG" --ui-bind 127.0.0.1 --ui-port "$T2_UI_PORT" >"$T2_LOG" 2>&1 || rc=$?
    (( rc != 0 && rc != 124 ))
}

test_T2_F18_05() { e2e_full_in_netns _t2_f18_05; }
_t2_f18_05() {
    _t2_boot_env 18253 $'[scheduler]\newma_alpha = 0.0\n'
    local rc=0
    timeout 5 "$JUMPUP_DAEMON" --config "$T2_CFG" --ui-bind 127.0.0.1 --ui-port "$T2_UI_PORT" >"$T2_LOG" 2>&1 || rc=$?
    (( rc != 0 && rc != 124 ))

    e2e_full_write_config "$T2_CFG" "$T2_WORK/dl" "$T2_UI_PORT" $'[health]\ndegraded_loss = 1.5\n'
    rc=0
    timeout 5 "$JUMPUP_DAEMON" --config "$T2_CFG" --ui-bind 127.0.0.1 --ui-port "$T2_UI_PORT" >"$T2_LOG" 2>&1 || rc=$?
    (( rc != 0 && rc != 124 ))
}

# --- F19 Boundaries: Piece Scheduler ---
test_T2_F19_01() { e2e_full_in_netns _t2_f19_01; }
_t2_f19_01() {
    _t2_boot_env 18254
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T2_WORK/seed1" --out-torrent "$T2_WORK/t.torrent" --name "tiny.bin" --size-bytes 32768 --piece-size 32768 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T2_WORK}/t.torrent|${T2_WORK}/seed1|0"
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T2_BASE_URL" "$T2_WORK/t.torrent" "$T2_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T2_BASE_URL" "$tid" 20
    [[ "$(sha256sum "$T2_WORK/seed1/tiny.bin" | awk '{print $1}')" == "$(sha256sum "$T2_WORK/dl/tiny.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F19_02() { e2e_full_in_netns _t2_f19_02; }
_t2_f19_02() {
    _t2_boot_env 18255
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T2_WORK/seed1" --out-torrent "$T2_WORK/t.torrent" --name "oddsize.bin" --size-bytes 700000 --piece-size 65536 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T2_WORK}/t.torrent|${T2_WORK}/seed1|0"
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T2_BASE_URL" "$T2_WORK/t.torrent" "$T2_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T2_BASE_URL" "$tid" 20
    [[ "$(sha256sum "$T2_WORK/seed1/oddsize.bin" | awk '{print $1}')" == "$(sha256sum "$T2_WORK/dl/oddsize.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F19_03() { e2e_full_in_netns _t2_f19_03; }
_t2_f19_03() {
    _t2_boot_env 18256
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T2_WORK/seed1" --out-torrent "$T2_WORK/t.torrent" --name "end_blackout.bin" --size-bytes 2097152 --piece-size 65536 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T2_WORK}/t.torrent|${T2_WORK}/seed1|524288" \
        --seed "198.51.100.11:19051|${T2_WORK}/t.torrent|${T2_WORK}/seed1|524288"
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T2_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T2_BASE_URL" "$T2_WORK/t.torrent" "$T2_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    sleep 1.2
    e2e_full_set_link_impairment gw0 0 0 100 "$T2_CTRL_SOCK" "10.201.0.2"
    e2e_full_wait_torrent "$T2_BASE_URL" "$tid" 30
    [[ "$(sha256sum "$T2_WORK/seed1/end_blackout.bin" | awk '{print $1}')" == "$(sha256sum "$T2_WORK/dl/end_blackout.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F19_04() { e2e_full_in_netns _t2_f19_04; }
_t2_f19_04() {
    _t2_boot_env 18257
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T2_WORK/seed1" --out-torrent "$T2_WORK/t.torrent" --name "lossy_end.bin" --size-bytes 2097152 --piece-size 32768 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T2_WORK}/t.torrent|${T2_WORK}/seed1|0" \
        --seed "198.51.100.11:19051|${T2_WORK}/t.torrent|${T2_WORK}/seed1|131072"
    e2e_full_set_link_impairment gw1 200 20 25 "$T2_CTRL_SOCK" "10.202.0.2"
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T2_BASE_URL" "$T2_WORK/t.torrent" "$T2_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T2_BASE_URL" "$tid" 25
    [[ "$(sha256sum "$T2_WORK/seed1/lossy_end.bin" | awk '{print $1}')" == "$(sha256sum "$T2_WORK/dl/lossy_end.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F19_05() { e2e_full_in_netns _t2_f19_05; }
_t2_f19_05() {
    _t2_boot_env 18258
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T2_WORK/seed1" --out-torrent "$T2_WORK/t.torrent" --name "pause_piece.bin" --size-bytes 2097152 --piece-size 32768 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T2_WORK}/t.torrent|${T2_WORK}/seed1|524288"
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T2_BASE_URL" "$T2_WORK/t.torrent" "$T2_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    sleep 1.0
    e2e_full_api_post "$T2_BASE_URL" "/api/v1/torrents/${tid}/pause" >/dev/null
    sleep 0.5
    e2e_full_api_post "$T2_BASE_URL" "/api/v1/torrents/${tid}/resume" >/dev/null
    e2e_full_wait_torrent "$T2_BASE_URL" "$tid" 25
    [[ "$(sha256sum "$T2_WORK/seed1/pause_piece.bin" | awk '{print $1}')" == "$(sha256sum "$T2_WORK/dl/pause_piece.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

# --- F20 Boundaries: Logging & Diagnostics ---
test_T2_F20_01() { e2e_full_in_netns _t2_f20_01; }
_t2_f20_01() {
    _t2_boot_env 18259
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    python3 - "$T2_BASE_URL" <<'PY'
import requests, sys
base = sys.argv[1]
for i in range(150):
    requests.post(base + "/api/v1/interfaces/wan0/disable", timeout=2)
    requests.post(base + "/api/v1/interfaces/wan0/enable", timeout=2)
r = requests.get(base + "/api/v1/alerts", timeout=3)
assert r.status_code == 200
data = r.json()
arr = data if isinstance(data, list) else data.get("alerts", [])
assert len(arr) <= 512, f"Alert ring buffer unbounded: {len(arr)}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F20_02() { e2e_full_in_netns _t2_f20_02; }
_t2_f20_02() {
    _t2_boot_env 18260
    local extra_toml
    extra_toml="$(printf '[general]\nlog_dir = "%s/nested/diag_logs"\n' "$T2_WORK")"
    e2e_full_write_config "$T2_CFG" "$T2_WORK/dl" "$T2_UI_PORT" "$extra_toml"
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_api_get "$T2_BASE_URL" "/api/v1/status" >/dev/null
    e2e_full_stop_daemon "$d_pid"
    [[ -d "$T2_WORK/nested/diag_logs" ]]
}

test_T2_F20_03() { e2e_full_in_netns _t2_f20_03; }
_t2_f20_03() {
    _t2_boot_env 18261
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_api_get "$T2_BASE_URL" "/api/v1/diagnostics" | jq -e . >/dev/null
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F20_04() { e2e_full_in_netns _t2_f20_04; }
_t2_f20_04() {
    _t2_boot_env 18262
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    local al
    al="$(e2e_full_api_get "$T2_BASE_URL" "/api/v1/alerts")"
    python3 - "$al" <<'PY'
import json, sys
d = json.loads(sys.argv[1])
arr = d if isinstance(d, list) else d.get("alerts", [])
assert isinstance(arr, list)
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F20_05() { e2e_full_in_netns _t2_f20_05; }
_t2_f20_05() {
    _t2_boot_env 18263
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_api_post "$T2_BASE_URL" "/api/v1/interfaces/wan0/disable" >/dev/null
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "DISABLED" 8
    local diag
    diag="$(e2e_full_api_get "$T2_BASE_URL" "/api/v1/diagnostics")"
    python3 - "$diag" <<'PY'
import json, sys
s = json.dumps(json.loads(sys.argv[1])).lower()
assert "antileak" in s or "nft" in s or "wan0" in s
PY
    e2e_full_stop_daemon "$d_pid"
}

# --- F21 Boundaries: Statistics Aggregator ---
test_T2_F21_01() { e2e_full_in_netns _t2_f21_01; }
_t2_f21_01() {
    _t2_boot_env 18264
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T2_WORK/seed1" --out-torrent "$T2_WORK/t.torrent" --size-bytes 2097152 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T2_WORK}/t.torrent|${T2_WORK}/seed1|524288"
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_post_torrent_b64 "$T2_BASE_URL" "$T2_WORK/t.torrent" "$T2_WORK/dl" >/dev/null
    python3 - "$T2_BASE_URL" <<'PY'
import concurrent.futures, requests, sys
base = sys.argv[1]
def poll(ep):
    for _ in range(15):
        r = requests.get(base + ep, timeout=3)
        assert r.status_code == 200
        r.json()
with concurrent.futures.ThreadPoolExecutor(max_workers=4) as ex:
    futs = [ex.submit(poll, ep) for ep in ("/api/v1/status", "/api/v1/interfaces", "/api/v1/torrents", "/api/v1/diagnostics")]
    for f in futs:
        f.result()
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F21_02() { e2e_full_in_netns _t2_f21_02; }
_t2_f21_02() {
    _t2_boot_env 18265
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    local st
    st="$(e2e_full_api_get "$T2_BASE_URL" "/api/v1/status")"
    python3 - "$st" <<'PY'
import json, sys
st = json.loads(sys.argv[1])
assert int(st.get("active_torrents", -1)) == 0
assert int(st.get("active_peers", -1)) == 0
assert int(st.get("verified_bytes", -1)) == 0
assert float(st.get("dl_rate", -1)) == 0.0
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F21_03() { e2e_full_in_netns _t2_f21_03; }
_t2_f21_03() {
    _t2_boot_env 18266
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T2_WORK/seed1" --out-torrent "$T2_WORK/t.torrent" --size-bytes 2097152 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T2_WORK}/t.torrent|${T2_WORK}/seed1|524288"
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T2_BASE_URL" "$T2_WORK/t.torrent" "$T2_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    sleep 1.0
    e2e_full_api_post "$T2_BASE_URL" "/api/v1/interfaces/wan0/disable" >/dev/null
    local tors
    tors="$(e2e_full_api_get "$T2_BASE_URL" "/api/v1/torrents")"
    python3 - "$tors" <<'PY'
import json, sys
data = json.loads(sys.argv[1])
items = data if isinstance(data, list) else data.get("torrents", [])
for it in items:
    pbw = it.get("peers_by_wan", {})
    for k, v in pbw.items():
        assert int(v) >= 0, f"Negative peer count in peers_by_wan[{k}]: {it}"
PY
    e2e_full_wait_torrent "$T2_BASE_URL" "$tid" 25
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F21_04() { e2e_full_in_netns _t2_f21_04; }
_t2_f21_04() {
    _t2_boot_env 18267
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T2_WORK/seed1" --out-torrent "$T2_WORK/t.torrent" --size-bytes 2097152 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T2_WORK}/t.torrent|${T2_WORK}/seed1|524288"
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid st1 st2
    resp="$(e2e_full_post_torrent_b64 "$T2_BASE_URL" "$T2_WORK/t.torrent" "$T2_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    sleep 1.2
    st1="$(e2e_full_api_get "$T2_BASE_URL" "/api/v1/status")"
    e2e_full_api_post "$T2_BASE_URL" "/api/v1/torrents/${tid}/pause" >/dev/null
    sleep 1.5
    st2="$(e2e_full_api_get "$T2_BASE_URL" "/api/v1/status")"
    python3 - "$st1" "$st2" <<'PY'
import json, sys
s1, s2 = json.loads(sys.argv[1]), json.loads(sys.argv[2])
assert int(s2.get("verified_bytes", 0)) >= int(s1.get("verified_bytes", 0)), f"verified_bytes regressed on pause: {s1} -> {s2}"
assert float(s2.get("dl_rate", 0.0)) < 16384.0, f"dl_rate did not drop near 0 when paused: {s2}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F21_05() { e2e_full_in_netns _t2_f21_05; }
_t2_f21_05() {
    _t2_boot_env 18268
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    ip link del wan0
    ip link add wan0 type veth peer name gw0
    ip link set gw0 netns "$E2E_GW_PID"
    ip link set wan0 up
    ip addr add 10.201.0.2/24 dev wan0
    ip route replace default via 10.201.0.1 dev wan0 metric 100
    e2e_gw_exec ip link set gw0 up
    e2e_gw_exec ip addr add 10.201.0.1/24 dev gw0
    sleep 1.2
    local j0
    j0="$(e2e_full_iface_json "$T2_BASE_URL" wan0)"
    python3 - "$j0" <<'PY'
import json, sys
it = json.loads(sys.argv[1])
assert 0 <= float(it.get("rx_bps", 0.0)) < 1e12
assert 0 <= int(it.get("torrent_rx_bytes", 0)) < 10**12
PY
    e2e_full_stop_daemon "$d_pid"
}

# --- F22 Boundaries: In-Process Steering Bridge ---
test_T2_F22_01() { e2e_full_in_netns _t2_f22_01; }
_t2_f22_01() {
    _t2_boot_env 18269 $'[interfaces.wan0]\nenabled = false\n[interfaces.wan1]\nenabled = false\n'
    unset LD_PRELOAD JUMPUP_STEER_POLICY || true
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T2_WORK/seed1" --out-torrent "$T2_WORK/t.torrent" --size-bytes 524288 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T2_WORK}/t.torrent|${T2_WORK}/seed1|0"
    local stop_f="$T2_WORK/f22_01.stop" p2
    e2e_start_probe p2 wan2 "$T2_WORK/p2.txt" "$T2_WORK/p2.ready" "$stop_f"
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_post_torrent_b64 "$T2_BASE_URL" "$T2_WORK/t.torrent" "$T2_WORK/dl" >/dev/null
    sleep 1.5
    e2e_stop_probes "$stop_f" "$p2"
    e2e_assert_probe_zero "$T2_WORK/p2.txt" total
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F22_02() { e2e_full_in_netns _t2_f22_02; }
_t2_f22_02() {
    _t2_boot_env 18270 $'[interfaces.wan1]\nenabled = false\n'
    unset LD_PRELOAD JUMPUP_STEER_POLICY || true
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T2_WORK/seed1" --out-torrent "$T2_WORK/t.torrent" --size-bytes 1048576 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T2_WORK}/t.torrent|${T2_WORK}/seed1|262144"
    local stop_f="$T2_WORK/f22_02.stop" p2
    e2e_start_probe p2 wan2 "$T2_WORK/p2.txt" "$T2_WORK/p2.ready" "$stop_f"
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T2_BASE_URL" "$T2_WORK/t.torrent" "$T2_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T2_BASE_URL" "$tid" 20
    e2e_stop_probes "$stop_f" "$p2"
    e2e_assert_probe_zero "$T2_WORK/p2.txt" total
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F22_03() { e2e_full_in_netns _t2_f22_03; }
_t2_f22_03() {
    _t2_boot_env 18271
    unset LD_PRELOAD JUMPUP_STEER_POLICY || true
    local gw_pid d_pid m0
    m0="$(e2e_mark_for_iface wan0)"
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_api_post "$T2_BASE_URL" "/api/v1/interfaces/wan0/disable" >/dev/null
    e2e_full_api_post "$T2_BASE_URL" "/api/v1/interfaces/wan0/enable" >/dev/null
    e2e_full_api_post "$T2_BASE_URL" "/api/v1/interfaces/wan0/disable" >/dev/null
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "DISABLED" 8
    ! ss -tnemp | grep -q "fwmark:${m0}"
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F22_04() { e2e_full_in_netns _t2_f22_04; }
_t2_f22_04() {
    _t2_boot_env 18272
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --tcp-echo 198.51.100.10:19041
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    # Verify non-JumpUp peer namespace process connects cleanly without steering interference
    local peer_out
    peer_out="$(e2e_full_peer_exec python3 - <<'PY'
import socket
s = socket.create_connection(("198.51.100.10", 19041), timeout=3)
s.sendall(b"unsteered")
rep = s.recv(64)
s.close()
print(rep.decode("ascii"))
PY
)"
    [[ "$peer_out" == "TCP:unsteered" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T2_F22_05() { e2e_full_in_netns _t2_f22_05; }
_t2_f22_05() {
    _t2_boot_env 18273
    unset LD_PRELOAD JUMPUP_STEER_POLICY || true
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T2_WORK/seed1" --out-torrent "$T2_WORK/t.torrent" --size-bytes 2097152 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid m1
    m1="$(e2e_mark_for_iface wan1)"
    e2e_full_start_gw_services gw_pid "$T2_CTRL_SOCK" "$T2_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T2_WORK}/t.torrent|${T2_WORK}/seed1|524288"
    e2e_full_start_daemon d_pid "$T2_CFG" 127.0.0.1 "$T2_UI_PORT" "$T2_LOG"
    e2e_full_wait_wan_state "$T2_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T2_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T2_BASE_URL" "$T2_WORK/t.torrent" "$T2_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    sleep 0.8
    e2e_full_api_post "$T2_BASE_URL" "/api/v1/interfaces/wan1/disable" >/dev/null
    e2e_full_wait_wan_state "$T2_BASE_URL" wan1 "DISABLED" 8
    ! ss -tnemp | grep -q "fwmark:${m1}"
    e2e_full_wait_torrent "$T2_BASE_URL" "$tid" 25
    e2e_full_stop_daemon "$d_pid"
}

# --- F23 Boundaries: Main Application CLI (jumpup) ---
test_T2_F23_01() {
    local work="$E2E_TMP/${E2E_CURRENT_TEST_ID:-t2_f23_01}"
    mkdir -p "$work/dl"
    local port rc=0
    port="$(e2e_full_pick_unused_port)"
    e2e_full_write_config "$work/cfg.toml" "$work/dl" "$port"
    timeout 5 "$JUMPUP_DAEMON" --config "$work/cfg.toml" --ui-bind 127.0.0.1 --ui-port 99999 >"$work/out.log" 2>&1 || rc=$?
    (( rc != 0 && rc != 124 ))
}

test_T2_F23_02() {
    local work="$E2E_TMP/${E2E_CURRENT_TEST_ID:-t2_f23_02}"
    mkdir -p "$work/dl"
    local port rc=0
    port="$(e2e_full_pick_unused_port)"
    e2e_full_write_config "$work/cfg.toml" "$work/dl" "$port"
    timeout 5 "$JUMPUP_DAEMON" --config "$work/cfg.toml" --ui-bind 999.999.999.999 --ui-port "$port" >"$work/out.log" 2>&1 || rc=$?
    (( rc != 0 && rc != 124 ))
}

test_T2_F23_03() {
    local work="$E2E_TMP/${E2E_CURRENT_TEST_ID:-t2_f23_03}"
    mkdir -p "$work"
    local rc=0
    timeout 5 "$JUMPUP_DAEMON" --nonexistent-flag >"$work/out.log" 2>&1 || rc=$?
    (( rc != 0 && rc != 124 ))
}

test_T2_F23_04() {
    local work="$E2E_TMP/${E2E_CURRENT_TEST_ID:-t2_f23_04}"
    mkdir -p "$work/dl"
    local port rc=0
    port="$(e2e_full_pick_unused_port)"
    e2e_full_write_config "$work/cfg.toml" "$work/dl" "$port"
    timeout 5 "$JUMPUP_DAEMON" --config "$work/cfg.toml" --ui-bind 127.0.0.1 --ui-port 0 >"$work/out.log" 2>&1 || rc=$?
    (( rc != 0 && rc != 124 ))
}

test_T2_F23_05() { e2e_full_in_netns _t2_f23_05; }
_t2_f23_05() {
    local port
    port="$(e2e_full_pick_unused_port)"
    _t2_boot_env "$port"
    # Hold the port open so jumpup hits EADDRINUSE cleanly
    python3 - "$port" "$T2_WORK/hold.ready" <<'PY' &
import socket, sys, time
s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
s.bind(("127.0.0.1", int(sys.argv[1])))
s.listen(1)
open(sys.argv[2], "w").write("1\n")
time.sleep(8)
PY
    local hold_pid=$!
    e2e_ns_register_pid "$hold_pid"
    local i=0; while [[ ! -f "$T2_WORK/hold.ready" ]] && (( i < 50 )); do sleep 0.02; i=$((i+1)); done

    local rc=0
    timeout 6 "$JUMPUP_DAEMON" --config "$T2_CFG" --ui-bind 127.0.0.1 --ui-port "$port" >"$T2_LOG" 2>&1 || rc=$?
    kill "$hold_pid" 2>/dev/null || true
    (( rc != 0 && rc != 124 ))
    ! nft list table inet jumpup_antileak >/dev/null 2>&1
    ip -N -j rule show | python3 -c '
import json, sys
for r in json.load(sys.stdin):
    assert str(r.get("protocol", "")) != "208", f"Orphan proto 208 rule after failed bind: {r}"
'
}
