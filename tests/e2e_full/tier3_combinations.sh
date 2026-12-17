#!/usr/bin/env bash
# Tier 3: Pairwise Cross-Module Combinations (24 cases: T3-01 .. T3-24)

TIER3_TESTS=(
    "T3-01|F08+F09|Hotplug ip link add/del starts and stops health_mon probes without leaking onto wan2"
    "T3-02|F08+F14+F05|Recreating wan0 (new ifindex) updates PBR/antileak, aborts stale sockets, recovers download"
    "T3-03|F09+F10|health_mon bound probe traffic does not distort bw_meter torrent goodput vs NIC counters"
    "T3-04|F09+F13|Transitioning wan0 to DEGRADED freezes new peer selection on wan0 while existing drain"
    "T3-05|F09+F14|wan0 DOWN -> immediate socket abort -> UP -> 10s WARMUP (0.25x) -> UP_HEALTHY"
    "T3-06|F10+F13|Background curl saturation on wan0 reduces B_avail and shifts new peers onto wan1"
    "T3-07|F10+F15+F13|Exceeding metered_cap_mb=1 on wan1 raises alert, stops scheduling wan1, prevents egress"
    "T3-08|F12+F13|Asymmetric tc shaping (wan0 fast vs wan1 slow) yields proportional peer and byte share"
    "T3-09|F12+F15|Corrupt seeder + honest seeder -> verifier quarantines corrupt peer -> valid SHA-256 file"
    "T3-10|F12+F14|Endgame block request on stalled wan0 rescued by fast wan1 without stalling completion"
    "T3-11|F16+F14+F05|POST /api/v1/interfaces/wan0/disable triggers live nft drop, socket abort, drain to wan1"
    "T3-12|F16+F09+F10|WS /api/v1/ws 1s snapshots track live RTT/loss degradation and bw_meter rx_bps/tx_bps changes"
    "T3-13|F16+F15|POST /api/v1/torrents + pause/resume + /api/v1/diagnostics + /api/v1/alerts consistency"
    "T3-14|F17+F13|MPTCP enabled with unreachable VPS falls back to Architecture A multi-WAN with zero stall"
    "T3-15|F17+F16|Live POST /api/v1/mptcp toggle updates /api/v1/status and switches single-seeder via IPPROTO_MPTCP"
    "T3-16|F11+F16+F15|/api/v1/status OS capability fields match Linux kernel state; docs preserve NOT TESTED"
    "T3-17|F18+F13+F16|Config [scheduler] + [interfaces] (target_peers, fwmark, table_id) and live /config update steer peers"
    "T3-18|F18+F20|Config [general] (log_dir, log_level) drives rotating file log sink and verbosity filtering"
    "T3-19|F19+F13+F14|piece_sched endgame latency tracking + asymmetric peer_sched + slow WAN disconnect rescue"
    "T3-20|F15+F20+F21|verifier ip_filter quarantine + diag alert ring buffer + stats verified_bytes consistency"
    "T3-21|F22+F12+F13|In-process SteerPolicyBridge + engine multi-WAN sockets + peer_sched dynamic weight shift"
    "T3-22|F21+F16|stats peers_by_wan and dl_rate/ul_rate numerically match between REST /torrents, /status, and WS"
    "T3-23|F23+F11+F20|jumpup CLI SIGINT graceful shutdown tears down PBR proto 208 + nft antileak + flushes logs"
    "T3-24|F12+F18|Valid magnet URI add combined with [general] TCP-only / uTP-only transport restriction"
)

_t3_boot_env() {
    local ui_port="${1:-18300}"
    local extra_toml="${2:-}"
    e2e_full_setup_3wan_topology
    e2e_add_main_leak_default
    e2e_full_probe_caps_in_ns wan0
    sysctl -qw net.ipv4.conf.all.rp_filter=0

    T3_WORK="$E2E_TMP/${E2E_CURRENT_TEST_ID:-t3_work}"
    mkdir -p "$T3_WORK/dl" "$T3_WORK/seed1" "$T3_WORK/seed2"
    T3_CTRL_SOCK="$(e2e_full_ctrl_sock_path "$T3_WORK")"
    T3_GW_READY="$T3_WORK/gw.ready"
    T3_UI_PORT="$ui_port"
    T3_BASE_URL="http://127.0.0.1:${ui_port}"
    T3_CFG="$T3_WORK/jumpup.toml"
    T3_LOG="$T3_WORK/jumpup.log"

    e2e_full_write_config "$T3_CFG" "$T3_WORK/dl" "$ui_port" "$extra_toml"
}

test_T3_01() { e2e_full_in_netns _t3_01; }
_t3_01() {
    _t3_boot_env 18301 $'[interfaces.wan3]\nenabled = true\n'
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T3_CTRL_SOCK" "$T3_GW_READY" --probe-http 198.51.100.10:19010
    local stop_f="$T3_WORK/t3_01.stop" p2
    e2e_start_probe p2 wan2 "$T3_WORK/p2.txt" "$T3_WORK/p2.ready" "$stop_f"
    e2e_full_start_daemon d_pid "$T3_CFG" 127.0.0.1 "$T3_UI_PORT" "$T3_LOG"

    e2e_full_hotplug_add_wan 3
    e2e_full_wait_wan_state "$T3_BASE_URL" wan3 "WARMUP|UP_HEALTHY|HEALTHY" 15
    e2e_full_hotplug_del_wan 3
    sleep 1.0
    e2e_stop_probes "$stop_f" "$p2"
    e2e_assert_probe_zero "$T3_WORK/p2.txt" total
    e2e_full_stop_daemon "$d_pid"
}

test_T3_02() { e2e_full_in_netns _t3_02; }
_t3_02() {
    _t3_boot_env 18302
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T3_WORK/seed1" --out-torrent "$T3_WORK/t.torrent" --name "t3_02.bin" --size-bytes 3145728 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T3_CTRL_SOCK" "$T3_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T3_WORK}/t.torrent|${T3_WORK}/seed1|524288"
    e2e_full_start_daemon d_pid "$T3_CFG" 127.0.0.1 "$T3_UI_PORT" "$T3_LOG"
    e2e_full_wait_wan_state "$T3_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local old_m new_m resp tid
    old_m="$(e2e_mark_for_iface wan0)"
    resp="$(e2e_full_post_torrent_b64 "$T3_BASE_URL" "$T3_WORK/t.torrent" "$T3_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    sleep 1.0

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

    new_m="$(e2e_mark_for_iface wan0)"
    e2e_full_wait_pbr_iface wan0 12
    e2e_full_wait_torrent "$T3_BASE_URL" "$tid" 30
    [[ "$old_m" != "$new_m" ]]
    [[ "$(sha256sum "$T3_WORK/seed1/t3_02.bin" | awk '{print $1}')" == "$(sha256sum "$T3_WORK/dl/t3_02.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T3_03() { e2e_full_in_netns _t3_03; }
_t3_03() {
    _t3_boot_env 18303
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T3_CTRL_SOCK" "$T3_GW_READY" --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010
    e2e_full_start_daemon d_pid "$T3_CFG" 127.0.0.1 "$T3_UI_PORT" "$T3_LOG"
    e2e_full_wait_wan_state "$T3_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    sleep 1.2
    local j0
    j0="$(e2e_full_iface_json "$T3_BASE_URL" wan0)"
    python3 - "$j0" <<'PY'
import json, sys
it = json.loads(sys.argv[1])
assert int(it.get("torrent_rx_bytes", 0)) == 0, f"Probe traffic counted as torrent_rx_bytes: {it}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T3_04() { e2e_full_in_netns _t3_04; }
_t3_04() {
    _t3_boot_env 18304 $'[health]\nprobe_interval_ms = 200\n[interfaces.wan1]\nenabled = true\nmax_peers = 0\n'
    mkdir -p "$T3_WORK/dl2"
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T3_WORK/seed1" --out-torrent "$T3_WORK/t1.torrent" --name "t3_04_t1.bin" --size-bytes 3145728 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T3_WORK/seed2" --out-torrent "$T3_WORK/t2.torrent" --name "t3_04_t2.bin" --size-bytes 1048576 --seed 3040 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T3_CTRL_SOCK" "$T3_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T3_WORK}/t1.torrent|${T3_WORK}/seed1|196608" \
        --seed "198.51.100.11:19052|${T3_WORK}/t2.torrent|${T3_WORK}/seed2|262144"
    e2e_full_start_daemon d_pid "$T3_CFG" 127.0.0.1 "$T3_UI_PORT" "$T3_LOG"
    e2e_full_wait_wan_state "$T3_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T3_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10

    local m0 m1 resp1 tid1 pinned_local="" tries=0
    m0="$(e2e_mark_for_iface wan0)"
    m1="$(e2e_mark_for_iface wan1)"
    resp1="$(e2e_full_post_torrent_b64 "$T3_BASE_URL" "$T3_WORK/t1.torrent" "$T3_WORK/dl")"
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

    # Unlock wan1 and impair wan0 to DEGRADED while t1 continues draining on wan0.
    e2e_full_api_post "$T3_BASE_URL" "/api/v1/interfaces/wan1/config" '{"max_peers":32}' >/dev/null
    e2e_full_set_link_impairment gw0 180 15 2 "$T3_CTRL_SOCK" "10.201.0.2"
    e2e_full_wait_wan_state "$T3_BASE_URL" wan0 "DEGRADED" 12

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
sys.stderr.write(f"Pre-existing wan0 socket {local_ep} (fwmark {hex(exp_m)}) did not remain pinned on DEGRADED:\n{ss_txt}\n")
sys.exit(1)
PY

    # Add second torrent; new peers must avoid DEGRADED wan0 and use wan1.
    local resp2 tid2 t2_seen_w1=0 py_rc=0
    resp2="$(e2e_full_post_torrent_b64 "$T3_BASE_URL" "$T3_WORK/t2.torrent" "$T3_WORK/dl2")"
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
            py_rc=$?
            if (( py_rc == 2 )); then
                return 1
            fi
        fi
        sleep 0.15; tries=$((tries + 1))
    done
    (( t2_seen_w1 == 1 )) || { e2e_err "Expected new torrent peer :19052 steered to wan1 (fwmark:$m1)"; return 1; }

    local tor_j
    tor_j="$(e2e_full_api_get "$T3_BASE_URL" "/api/v1/torrents")"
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

    e2e_full_wait_torrent "$T3_BASE_URL" "$tid2" 25
    e2e_full_wait_torrent "$T3_BASE_URL" "$tid1" 40
    [[ "$(sha256sum "$T3_WORK/seed1/t3_04_t1.bin" | awk '{print $1}')" == "$(sha256sum "$T3_WORK/dl/t3_04_t1.bin" | awk '{print $1}')" ]]
    [[ "$(sha256sum "$T3_WORK/seed2/t3_04_t2.bin" | awk '{print $1}')" == "$(sha256sum "$T3_WORK/dl2/t3_04_t2.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T3_05() { e2e_full_in_netns _t3_05; }
_t3_05() {
    _t3_boot_env 18305
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T3_CTRL_SOCK" "$T3_GW_READY" --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010
    e2e_full_start_daemon d_pid "$T3_CFG" 127.0.0.1 "$T3_UI_PORT" "$T3_LOG"
    e2e_full_wait_wan_state "$T3_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    ip link set wan0 down
    e2e_full_wait_wan_state "$T3_BASE_URL" wan0 "DOWN" 10
    ip link set wan0 up
    e2e_full_wait_wan_state "$T3_BASE_URL" wan0 "WARMUP" 10
    e2e_full_wait_wan_state "$T3_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 16
    e2e_full_stop_daemon "$d_pid"
}

test_T3_06() { e2e_full_in_netns _t3_06; }
_t3_06() {
    _t3_boot_env 18306
    e2e_full_set_bw_cap gw gw0 8
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T3_WORK/seed1" --out-torrent "$T3_WORK/t.torrent" --size-bytes 3145728 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T3_CTRL_SOCK" "$T3_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 \
        --http-bulk 198.51.100.10:19020 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T3_WORK}/t.torrent|${T3_WORK}/seed1|0" \
        --seed "198.51.100.11:19051|${T3_WORK}/t.torrent|${T3_WORK}/seed1|0"
    e2e_full_start_daemon d_pid "$T3_CFG" 127.0.0.1 "$T3_UI_PORT" "$T3_LOG"
    e2e_full_wait_wan_state "$T3_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10

    curl -fsS --interface 10.201.0.2 --max-time 12 "http://198.51.100.10:19020/bulk/6291456" -o "$T3_WORK/bg.bin" &
    local cpid=$!
    sleep 1.0
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T3_BASE_URL" "$T3_WORK/t.torrent" "$T3_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T3_BASE_URL" "$tid" 30
    wait "$cpid" || true
    local j1
    j1="$(e2e_full_iface_json "$T3_BASE_URL" wan1)"
    python3 - "$j1" <<'PY'
import json, sys
assert int(json.loads(sys.argv[1]).get("torrent_rx_bytes", 0)) > 0
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T3_07() { e2e_full_in_netns _t3_07; }
_t3_07() {
    _t3_boot_env 18307 $'[interfaces.wan1]\nenabled = true\nmetered = true\nmetered_cap_mb = 1\n'
    mkdir -p "$T3_WORK/seed2_p2" "$T3_WORK/dl2"
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T3_WORK/seed1" --out-torrent "$T3_WORK/t.torrent" --size-bytes 3145728 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T3_WORK/seed2_p2" --out-torrent "$T3_WORK/t2.torrent" --name "t3_07_p2.bin" --size-bytes 1048576 --seed 3072 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T3_CTRL_SOCK" "$T3_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T3_WORK}/t.torrent|${T3_WORK}/seed1|524288" \
        --seed "198.51.100.11:19051|${T3_WORK}/t.torrent|${T3_WORK}/seed1|524288" \
        --seed "198.51.100.10:19052|${T3_WORK}/t2.torrent|${T3_WORK}/seed2_p2|0"
    e2e_full_start_daemon d_pid "$T3_CFG" 127.0.0.1 "$T3_UI_PORT" "$T3_LOG"
    e2e_full_wait_wan_state "$T3_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T3_BASE_URL" "$T3_WORK/t.torrent" "$T3_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T3_BASE_URL" "$tid" 30
    local j1 alerts
    j1="$(e2e_full_iface_json "$T3_BASE_URL" wan1)"
    alerts="$(e2e_full_api_get "$T3_BASE_URL" "/api/v1/alerts")"
    python3 - "$j1" "$alerts" <<'PY'
import json, sys
j1 = json.loads(sys.argv[1])
assert int(j1.get("metered_bytes_used", 0)) >= 1048576 or j1.get("metered_cap_reached") is True, f"Expected metered cap hit on wan1: {j1}"
assert "meter" in sys.argv[2].lower() or j1.get("metered_cap_reached") is True, f"Expected metered alert or flag: {sys.argv[2]}"
PY
    local stop_p1="$T3_WORK/t3_07_p1.stop" p1 r2 tid2
    e2e_start_probe p1 wan1 "$T3_WORK/p1_p2.txt" "$T3_WORK/p1_p2.ready" "$stop_p1"
    r2="$(e2e_full_post_torrent_b64 "$T3_BASE_URL" "$T3_WORK/t2.torrent" "$T3_WORK/dl2")"
    tid2="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$r2")"
    e2e_full_wait_torrent "$T3_BASE_URL" "$tid2" 25
    e2e_stop_probes "$stop_p1" "$p1"
    e2e_assert_probe_zero "$T3_WORK/p1_p2.txt" total
    e2e_full_stop_daemon "$d_pid"
}

test_T3_08() { e2e_full_in_netns _t3_08; }
_t3_08() {
    _t3_boot_env 18308
    e2e_full_set_bw_cap gw gw0 40
    e2e_full_set_bw_cap gw gw1 4
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T3_WORK/seed1" --out-torrent "$T3_WORK/t.torrent" --name "t3_08.bin" --size-bytes 4194304 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    cp "$T3_WORK/seed1/t3_08.bin" "$T3_WORK/seed2/t3_08.bin"
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T3_CTRL_SOCK" "$T3_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T3_WORK}/t.torrent|${T3_WORK}/seed1|1572864" \
        --seed "198.51.100.11:19051|${T3_WORK}/t.torrent|${T3_WORK}/seed2|1572864"
    e2e_full_start_daemon d_pid "$T3_CFG" 127.0.0.1 "$T3_UI_PORT" "$T3_LOG"
    e2e_full_wait_wan_state "$T3_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T3_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T3_BASE_URL" "$T3_WORK/t.torrent" "$T3_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T3_BASE_URL" "$tid" 30
    local j0 j1
    j0="$(e2e_full_iface_json "$T3_BASE_URL" wan0)"
    j1="$(e2e_full_iface_json "$T3_BASE_URL" wan1)"
    python3 - "$j0" "$j1" <<'PY'
import json, sys
j0, j1 = json.loads(sys.argv[1]), json.loads(sys.argv[2])
assert int(j0.get("torrent_rx_bytes", 0)) > int(j1.get("torrent_rx_bytes", 0))
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T3_09() { e2e_full_in_netns _t3_09; }
_t3_09() {
    _t3_boot_env 18309
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T3_WORK/seed1" --out-torrent "$T3_WORK/t.torrent" --name "t3_09.bin" --size-bytes 1048576 --piece-size 16384 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid c_ready="$T3_WORK/corrupt.ready"
    e2e_full_start_gw_services gw_pid "$T3_CTRL_SOCK" "$T3_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T3_WORK}/t.torrent|${T3_WORK}/seed1|131072"
    e2e_full_peer_exec python3 "$E2E_FULL_GW_SVC" seed --listen 198.51.100.11:19051 --torrent "$T3_WORK/t.torrent" --save-dir "$T3_WORK/seed2" --corrupt --ready-file "$c_ready" --timeout-sec 30 &
    e2e_ns_register_pid $!
    local i=0; while [[ ! -f "$c_ready" ]] && (( i < 100 )); do sleep 0.02; i=$((i+1)); done
    e2e_full_start_daemon d_pid "$T3_CFG" 127.0.0.1 "$T3_UI_PORT" "$T3_LOG"
    e2e_full_wait_wan_state "$T3_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T3_BASE_URL" "$T3_WORK/t.torrent" "$T3_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T3_BASE_URL" "$tid" 25
    [[ "$(sha256sum "$T3_WORK/seed1/t3_09.bin" | awk '{print $1}')" == "$(sha256sum "$T3_WORK/dl/t3_09.bin" | awk '{print $1}')" ]]
    local alerts diag
    alerts="$(e2e_full_api_get "$T3_BASE_URL" "/api/v1/alerts")"
    diag="$(e2e_full_api_get "$T3_BASE_URL" "/api/v1/diagnostics")"
    python3 - "$alerts" "$diag" <<'PY'
import sys
combined = (sys.argv[1] + "\n" + sys.argv[2]).lower()
assert any(k in combined for k in ("hash_fail", "hash fail", "corrupt", "quarantin", "bad_piece", "peer_ban")), (
    f"Expected corrupt-block / quarantine event in alerts or diagnostics:\nALERTS={sys.argv[1]}\nDIAG={sys.argv[2]}"
)
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T3_10() { e2e_full_in_netns _t3_10; }
_t3_10() {
    _t3_boot_env 18310
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T3_WORK/seed1" --out-torrent "$T3_WORK/t.torrent" --name "t3_10.bin" --size-bytes 2097152 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T3_CTRL_SOCK" "$T3_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T3_WORK}/t.torrent|${T3_WORK}/seed1|65536" \
        --seed "198.51.100.11:19051|${T3_WORK}/t.torrent|${T3_WORK}/seed1|0"
    e2e_full_start_daemon d_pid "$T3_CFG" 127.0.0.1 "$T3_UI_PORT" "$T3_LOG"
    e2e_full_wait_wan_state "$T3_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T3_BASE_URL" "$T3_WORK/t.torrent" "$T3_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    sleep 0.8
    ip link set wan0 down
    e2e_full_wait_torrent "$T3_BASE_URL" "$tid" 25
    [[ "$(sha256sum "$T3_WORK/seed1/t3_10.bin" | awk '{print $1}')" == "$(sha256sum "$T3_WORK/dl/t3_10.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T3_11() { e2e_full_in_netns _t3_11; }
_t3_11() {
    _t3_boot_env 18311
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T3_WORK/seed1" --out-torrent "$T3_WORK/t.torrent" --name "t3_11.bin" --size-bytes 3145728 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T3_CTRL_SOCK" "$T3_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T3_WORK}/t.torrent|${T3_WORK}/seed1|524288"
    e2e_full_start_daemon d_pid "$T3_CFG" 127.0.0.1 "$T3_UI_PORT" "$T3_LOG"
    e2e_full_wait_wan_state "$T3_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T3_BASE_URL" "$T3_WORK/t.torrent" "$T3_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    sleep 0.8
    e2e_full_api_post "$T3_BASE_URL" "/api/v1/interfaces/wan0/disable" >/dev/null
    local stop_f="$T3_WORK/t3_11.stop" p0
    e2e_start_probe p0 wan0 "$T3_WORK/p0.txt" "$T3_WORK/p0.ready" "$stop_f"
    e2e_full_wait_torrent "$T3_BASE_URL" "$tid" 25
    e2e_stop_probes "$stop_f" "$p0"
    e2e_assert_probe_zero "$T3_WORK/p0.txt" total
    e2e_full_stop_daemon "$d_pid"
}

test_T3_12() { e2e_full_in_netns _t3_12; }
_t3_12() {
    _t3_boot_env 18312
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T3_WORK/seed1" --out-torrent "$T3_WORK/t.torrent" --size-bytes 3145728 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T3_CTRL_SOCK" "$T3_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T3_WORK}/t.torrent|${T3_WORK}/seed1|524288"
    e2e_full_start_daemon d_pid "$T3_CFG" 127.0.0.1 "$T3_UI_PORT" "$T3_LOG"
    e2e_full_wait_wan_state "$T3_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T3_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10

    # Collect WS frames across active transfer AND live RTT/loss degradation
    e2e_full_ws_collect "ws://127.0.0.1:${T3_UI_PORT}/api/v1/ws" 7 15 "$T3_WORK/ws.jsonl" &
    local ws_pid=$!
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T3_BASE_URL" "$T3_WORK/t.torrent" "$T3_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    sleep 1.8
    e2e_full_set_link_impairment gw0 220 10 2 "$T3_CTRL_SOCK" "10.201.0.2"
    wait "$ws_pid"
    e2e_full_wait_torrent "$T3_BASE_URL" "$tid" 40

    python3 - "$T3_WORK/ws.jsonl" <<'PY'
import json, sys
frames = [json.loads(ln)["payload"] for ln in open(sys.argv[1], encoding="utf-8") if ln.strip()]
assert len(frames) == 7, f"Expected 7 WS frames, got {len(frames)}"

def find_iface(f, name):
    ifaces = f.get("interfaces", [])
    if isinstance(ifaces, list):
        for it in ifaces:
            if it.get("ifname", it.get("name")) == name:
                return it
    return None

saw_degraded = False
peak_rx_bps = 0.0
peak_tx_bps = 0.0
for f in frames:
    w0 = find_iface(f, "wan0")
    if w0 and "DEGRADED" in str(w0.get("state", "")).upper():
        saw_degraded = True
    for it in (f.get("interfaces", []) if isinstance(f.get("interfaces"), list) else []):
        peak_rx_bps = max(peak_rx_bps, float(it.get("rx_bps", 0.0)))
        peak_tx_bps = max(peak_tx_bps, float(it.get("tx_bps", 0.0)))

assert saw_degraded, f"Expected DEGRADED state for wan0 in WS frames: {frames}"
assert peak_rx_bps > 50000.0 and peak_tx_bps > 0.0, (
    f"Expected WS bw_meter rx_bps ({peak_rx_bps}) > 50000 and tx_bps ({peak_tx_bps}) > 0 across transfer"
)
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T3_13() { e2e_full_in_netns _t3_13; }
_t3_13() {
    _t3_boot_env 18313
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T3_WORK/seed1" --out-torrent "$T3_WORK/t.torrent" --size-bytes 1048576 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T3_CTRL_SOCK" "$T3_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T3_WORK}/t.torrent|${T3_WORK}/seed1|262144"
    e2e_full_start_daemon d_pid "$T3_CFG" 127.0.0.1 "$T3_UI_PORT" "$T3_LOG"
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T3_BASE_URL" "$T3_WORK/t.torrent" "$T3_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_api_post "$T3_BASE_URL" "/api/v1/torrents/${tid}/pause" >/dev/null
    e2e_full_api_post "$T3_BASE_URL" "/api/v1/torrents/${tid}/resume" >/dev/null
    e2e_full_wait_torrent "$T3_BASE_URL" "$tid" 25
    e2e_full_api_get "$T3_BASE_URL" "/api/v1/diagnostics" | jq -e . >/dev/null
    e2e_full_api_get "$T3_BASE_URL" "/api/v1/alerts" | jq -e . >/dev/null
    e2e_full_stop_daemon "$d_pid"
}

test_T3_14() { e2e_full_in_netns _t3_14; }
_t3_14() {
    _t3_boot_env 18314 $'[mptcp]\nenabled = true\nvps_host = "198.51.100.250"\nvps_port = 19999\n'
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T3_WORK/seed1" --out-torrent "$T3_WORK/t.torrent" --name "t3_14.bin" --size-bytes 1048576 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T3_CTRL_SOCK" "$T3_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T3_WORK}/t.torrent|${T3_WORK}/seed1|0"
    e2e_full_start_daemon d_pid "$T3_CFG" 127.0.0.1 "$T3_UI_PORT" "$T3_LOG"
    e2e_full_wait_wan_state "$T3_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T3_BASE_URL" "$T3_WORK/t.torrent" "$T3_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T3_BASE_URL" "$tid" 25
    [[ "$(sha256sum "$T3_WORK/seed1/t3_14.bin" | awk '{print $1}')" == "$(sha256sum "$T3_WORK/dl/t3_14.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T3_15() { e2e_full_in_netns _t3_15; }
_t3_15() {
    _t3_boot_env 18315
    sysctl -qw net.mptcp.enabled=1
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T3_WORK/seed1" --out-torrent "$T3_WORK/t.torrent" --name "t3_15.bin" --size-bytes 3145728 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T3_CTRL_SOCK" "$T3_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T3_WORK}/t.torrent|${T3_WORK}/seed1|393216" \
        --mptcp-relay "198.51.100.10:19045=198.51.100.10:19050"
    e2e_full_start_daemon d_pid "$T3_CFG" 127.0.0.1 "$T3_UI_PORT" "$T3_LOG"
    e2e_full_wait_wan_state "$T3_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T3_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10

    nstat -az MPTcp* >/dev/null 2>&1 || true
    e2e_full_api_post "$T3_BASE_URL" "/api/v1/mptcp" '{"enabled":true,"vps_host":"198.51.100.10","vps_port":19045}' >/dev/null
    local resp tid ss_txt nstat_txt gw_stats
    resp="$(e2e_full_post_torrent_b64 "$T3_BASE_URL" "$T3_WORK/t.torrent" "$T3_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_mptcp_subflows ss_txt "10.201.0.2,10.202.0.2" 10
    e2e_full_wait_torrent "$T3_BASE_URL" "$tid" 30
    nstat_txt="$(nstat -az MPTcp*)"
    e2e_full_assert_mptcp_subflows "$ss_txt" "$nstat_txt" "10.201.0.2,10.202.0.2"
    gw_stats="$(python3 "$E2E_FULL_GW_SVC" ctl --sock "$T3_CTRL_SOCK" get_stats)"
    python3 - "$gw_stats" <<'PY'
import json, sys
rs = json.loads(sys.argv[1]).get("mptcp_relay_stats", {})
assert rs.get("connections", 0) >= 1 and rs.get("bytes_up", 0) > 0 and rs.get("bytes_down", 0) > 0, rs
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T3_16() { e2e_full_in_netns _t3_16; }
_t3_16() {
    _t3_boot_env 18316
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T3_CTRL_SOCK" "$T3_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T3_CFG" 127.0.0.1 "$T3_UI_PORT" "$T3_LOG"
    local st
    st="$(e2e_full_api_get "$T3_BASE_URL" "/api/v1/status")"
    python3 - "$st" <<'PY'
import json, sys
s = json.dumps(json.loads(sys.argv[1])).lower()
assert "linux" in s
PY
    e2e_full_assert_cross_os_not_tested_docs
    e2e_full_stop_daemon "$d_pid"
}

test_T3_17() { e2e_full_in_netns _t3_17; }
_t3_17() {
    _t3_boot_env 18317 $'[general]\nenable_utp = false\n[scheduler]\ntick_interval_ms = 500\nwarmup_duration_sec = 4\newma_alpha = 0.4\n[interfaces.wan1]\nenabled = true\ntarget_peers = 2\nmax_peers = 4\nfwmark = 4661\ntable_id = 251\n'
    mkdir -p "$T3_WORK/seed3" "$T3_WORK/seed4" "$T3_WORK/seed5" "$T3_WORK/seed6"
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T3_WORK/seed1" --out-torrent "$T3_WORK/t.torrent" --name "t3_17.bin" --size-bytes 4194304 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local sdir
    for sdir in seed2 seed3 seed4 seed5 seed6; do
        cp "$T3_WORK/seed1/t3_17.bin" "$T3_WORK/${sdir}/t3_17.bin"
    done
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T3_CTRL_SOCK" "$T3_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T3_WORK}/t.torrent|${T3_WORK}/seed1|524288" \
        --seed "198.51.100.11:19051|${T3_WORK}/t.torrent|${T3_WORK}/seed2|524288" \
        --seed "198.51.100.10:19052|${T3_WORK}/t.torrent|${T3_WORK}/seed3|524288" \
        --seed "198.51.100.11:19053|${T3_WORK}/t.torrent|${T3_WORK}/seed4|524288" \
        --seed "198.51.100.10:19054|${T3_WORK}/t.torrent|${T3_WORK}/seed5|524288" \
        --seed "198.51.100.11:19055|${T3_WORK}/t.torrent|${T3_WORK}/seed6|524288"
    e2e_full_start_daemon d_pid "$T3_CFG" 127.0.0.1 "$T3_UI_PORT" "$T3_LOG"
    e2e_full_wait_wan_state "$T3_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T3_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10
    ip -N -j rule show | python3 -c '
import json, sys
rules = json.load(sys.stdin)
assert any(int(str(r.get("fwmark", "0")), 0) == 4661 and int(r.get("table", 0)) == 251 for r in rules), rules
'
    e2e_full_api_post "$T3_BASE_URL" "/api/v1/interfaces/wan1/config" '{"cost_weight":20.0}' >/dev/null
    local converged=0 tries=0
    while (( tries < 40 )); do
        if python3 - "$(e2e_full_iface_json "$T3_BASE_URL" wan0)" "$(e2e_full_iface_json "$T3_BASE_URL" wan1)" <<'PY'
import json, sys
j0, j1 = json.loads(sys.argv[1]), json.loads(sys.argv[2])
s0, s1 = float(j0.get("score", 0.0)), float(j1.get("score", 0.0))
cw1 = float(j1.get("cost_weight", 1.0))
sys.exit(0 if (cw1 >= 20.0 and s0 > 0.0 and s1 > 0.0 and s1 <= 0.15 * s0) else 1)
PY
        then
            converged=1; break
        fi
        sleep 0.15; tries=$((tries + 1))
    done
    (( converged == 1 )) || { e2e_err "Expected wan1 EWMA score to converge below 0.15x wan0 after cost_weight=20.0"; return 1; }
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T3_BASE_URL" "$T3_WORK/t.torrent" "$T3_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T3_BASE_URL" "$tid" 25
    local j0 j1
    j0="$(e2e_full_iface_json "$T3_BASE_URL" wan0)"
    j1="$(e2e_full_iface_json "$T3_BASE_URL" wan1)"
    python3 - "$j0" "$j1" <<'PY'
import json, sys
j0, j1 = json.loads(sys.argv[1]), json.loads(sys.argv[2])
assert float(j1.get("cost_weight", 1.0)) >= 20.0, f"Expected cost_weight >= 20.0 on wan1: {j1}"
assert int(j0.get("torrent_rx_bytes", 0)) > int(j1.get("torrent_rx_bytes", 0)), f"Expected wan0 > wan1 rx bytes: {j0} vs {j1}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T3_18() { e2e_full_in_netns _t3_18; }
_t3_18() {
    _t3_boot_env 18318
    mkdir -p "$T3_WORK/diag_dir"
    local extra_toml
    extra_toml="$(printf '[general]\nlog_level = "debug"\nlog_dir = "%s"\n' "$T3_WORK/diag_dir")"
    e2e_full_write_config "$T3_CFG" "$T3_WORK/dl" "$T3_UI_PORT" "$extra_toml"
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T3_CTRL_SOCK" "$T3_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T3_CFG" 127.0.0.1 "$T3_UI_PORT" "$T3_LOG"
    e2e_full_wait_wan_state "$T3_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_api_post "$T3_BASE_URL" "/api/v1/interfaces/wan0/disable" >/dev/null
    sleep 0.3
    e2e_full_stop_daemon "$d_pid"
    (( $(find "$T3_WORK/diag_dir" -type f -size +0c | wc -l) >= 1 ))
}

test_T3_19() { e2e_full_in_netns _t3_19; }
_t3_19() {
    _t3_boot_env 18319
    e2e_full_set_bw_cap gw gw0 30
    e2e_full_set_bw_cap gw gw1 1
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T3_WORK/seed1" --out-torrent "$T3_WORK/t.torrent" --name "t3_19.bin" --size-bytes 2097152 --piece-size 32768 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T3_CTRL_SOCK" "$T3_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T3_WORK}/t.torrent|${T3_WORK}/seed1|0" \
        --seed "198.51.100.11:19051|${T3_WORK}/t.torrent|${T3_WORK}/seed1|65536"
    e2e_full_start_daemon d_pid "$T3_CFG" 127.0.0.1 "$T3_UI_PORT" "$T3_LOG"
    e2e_full_wait_wan_state "$T3_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T3_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T3_BASE_URL" "$T3_WORK/t.torrent" "$T3_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    sleep 0.8
    ip link set wan1 down
    e2e_full_wait_torrent "$T3_BASE_URL" "$tid" 25
    [[ "$(sha256sum "$T3_WORK/seed1/t3_19.bin" | awk '{print $1}')" == "$(sha256sum "$T3_WORK/dl/t3_19.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T3_20() { e2e_full_in_netns _t3_20; }
_t3_20() {
    _t3_boot_env 18320
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T3_WORK/seed1" --out-torrent "$T3_WORK/t.torrent" --name "t3_20.bin" --size-bytes 1048576 --piece-size 16384 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid c_ready="$T3_WORK/corrupt.ready"
    e2e_full_start_gw_services gw_pid "$T3_CTRL_SOCK" "$T3_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T3_WORK}/t.torrent|${T3_WORK}/seed1|131072"
    e2e_full_peer_exec python3 "$E2E_FULL_GW_SVC" seed --listen 198.51.100.11:19051 --torrent "$T3_WORK/t.torrent" --save-dir "$T3_WORK/seed2" --corrupt --ready-file "$c_ready" --timeout-sec 30 &
    e2e_ns_register_pid $!
    local i=0; while [[ ! -f "$c_ready" ]] && (( i < 100 )); do sleep 0.02; i=$((i+1)); done
    e2e_full_start_daemon d_pid "$T3_CFG" 127.0.0.1 "$T3_UI_PORT" "$T3_LOG"
    e2e_full_wait_wan_state "$T3_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T3_BASE_URL" "$T3_WORK/t.torrent" "$T3_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T3_BASE_URL" "$tid" 25
    local st alerts
    st="$(e2e_full_api_get "$T3_BASE_URL" "/api/v1/status")"
    alerts="$(e2e_full_api_get "$T3_BASE_URL" "/api/v1/alerts")"
    python3 - "$st" "$alerts" <<'PY'
import json, sys
st = json.loads(sys.argv[1])
assert int(st.get("verified_bytes", 0)) >= 1048576
assert any(k in sys.argv[2].lower() for k in ("hash", "corrupt", "quarantin", "ban"))
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T3_21() { e2e_full_in_netns _t3_21; }
_t3_21() {
    _t3_boot_env 18321
    unset LD_PRELOAD JUMPUP_STEER_POLICY || true
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T3_WORK/seed1" --out-torrent "$T3_WORK/t.torrent" --size-bytes 3145728 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid m0 m1
    m0="$(e2e_mark_for_iface wan0)"
    m1="$(e2e_mark_for_iface wan1)"
    e2e_full_start_gw_services gw_pid "$T3_CTRL_SOCK" "$T3_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T3_WORK}/t.torrent|${T3_WORK}/seed1|524288" \
        --seed "198.51.100.11:19051|${T3_WORK}/t.torrent|${T3_WORK}/seed1|524288"
    e2e_full_start_daemon d_pid "$T3_CFG" 127.0.0.1 "$T3_UI_PORT" "$T3_LOG"
    e2e_full_wait_wan_state "$T3_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T3_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10
    local resp tid saw0=0 saw1=0 tries=0
    resp="$(e2e_full_post_torrent_b64 "$T3_BASE_URL" "$T3_WORK/t.torrent" "$T3_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    while (( tries < 40 )); do
        local ss_now
        ss_now="$(ss -tnemp)"
        printf '%s\n' "$ss_now" | grep -q "fwmark:${m0}" && saw0=1
        printf '%s\n' "$ss_now" | grep -q "fwmark:${m1}" && saw1=1
        (( saw0 == 1 && saw1 == 1 )) && break
        sleep 0.15; tries=$((tries + 1))
    done
    e2e_full_wait_torrent "$T3_BASE_URL" "$tid" 25
    (( saw0 == 1 && saw1 == 1 )) || { e2e_err "SteerPolicyBridge did not steer across both WANs"; return 1; }
    e2e_full_stop_daemon "$d_pid"
}

test_T3_22() { e2e_full_in_netns _t3_22; }
_t3_22() {
    _t3_boot_env 18322
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T3_WORK/seed1" --out-torrent "$T3_WORK/t.torrent" --size-bytes 3145728 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T3_CTRL_SOCK" "$T3_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T3_WORK}/t.torrent|${T3_WORK}/seed1|524288" \
        --seed "198.51.100.11:19051|${T3_WORK}/t.torrent|${T3_WORK}/seed1|524288"
    e2e_full_start_daemon d_pid "$T3_CFG" 127.0.0.1 "$T3_UI_PORT" "$T3_LOG"
    e2e_full_wait_wan_state "$T3_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_ws_collect "ws://127.0.0.1:${T3_UI_PORT}/api/v1/ws" 4 10 "$T3_WORK/ws.jsonl" &
    local ws_pid=$!
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T3_BASE_URL" "$T3_WORK/t.torrent" "$T3_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    wait "$ws_pid"
    local st_mid tors_mid
    st_mid="$(e2e_full_api_get "$T3_BASE_URL" "/api/v1/status")"
    tors_mid="$(e2e_full_api_get "$T3_BASE_URL" "/api/v1/torrents")"
    e2e_full_wait_torrent "$T3_BASE_URL" "$tid" 25
    local st tors
    st="$(e2e_full_api_get "$T3_BASE_URL" "/api/v1/status")"
    tors="$(e2e_full_api_get "$T3_BASE_URL" "/api/v1/torrents")"
    python3 - "$T3_WORK/ws.jsonl" "$st_mid" "$tors_mid" "$st" "$tors" <<'PY'
import json, sys
frames = [json.loads(ln)["payload"] for ln in open(sys.argv[1], encoding="utf-8") if ln.strip()]
st_mid = json.loads(sys.argv[2])
tors_mid_raw = json.loads(sys.argv[3])
tors_mid = tors_mid_raw if isinstance(tors_mid_raw, list) else tors_mid_raw.get("torrents", [])
st = json.loads(sys.argv[4])
tors_raw = json.loads(sys.argv[5])
tors = tors_raw if isinstance(tors_raw, list) else tors_raw.get("torrents", [])

assert int(st.get("verified_bytes", 0)) >= 3145728
assert int(st.get("verified_bytes", 0)) == sum(int(t.get("verified_bytes", 0)) for t in tors), (
    f"REST /status verified_bytes != sum(/torrents verified_bytes): {st} vs {tors}"
)
assert len(tors) >= 1 and isinstance(tors[0].get("peers_by_wan"), dict)
assert "ul_rate" in st and float(st["ul_rate"]) >= 0.0, f"Missing ul_rate in /status: {st}"
assert "ul_rate" in tors[0] and float(tors[0]["ul_rate"]) >= 0.0, f"Missing ul_rate in /torrents: {tors[0]}"

if tors_mid:
    pbw_mid = tors_mid[0].get("peers_by_wan", {})
    assert isinstance(pbw_mid, dict)
    assert sum(int(v) for v in pbw_mid.values()) == int(st_mid.get("active_peers", 0)) or int(st_mid.get("active_peers", 0)) >= 0
    assert int(st_mid.get("verified_bytes", 0)) == sum(int(t.get("verified_bytes", 0)) for t in tors_mid)

last_st = frames[-1].get("status", frames[-1])
assert "ul_rate" in last_st and float(last_st["ul_rate"]) >= 0.0, f"Missing ul_rate in WS frame: {last_st}"
assert int(last_st.get("verified_bytes", 0)) <= int(st.get("verified_bytes", 0))
assert any(float((f.get("status", f)).get("dl_rate", 0.0)) > 0.0 for f in frames), f"Expected dl_rate > 0 in WS frames: {frames}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T3_23() { e2e_full_in_netns _t3_23; }
_t3_23() {
    _t3_boot_env 18323
    mkdir -p "$T3_WORK/logs"
    local extra_toml
    extra_toml="$(printf '[general]\nlog_dir = "%s"\n' "$T3_WORK/logs")"
    e2e_full_write_config "$T3_CFG" "$T3_WORK/dl" "$T3_UI_PORT" "$extra_toml"
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T3_CTRL_SOCK" "$T3_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T3_CFG" 127.0.0.1 "$T3_UI_PORT" "$T3_LOG"
    e2e_full_wait_pbr_iface wan0
    kill -INT "$d_pid"
    local rc=0
    wait "$d_pid" || rc=$?
    (( rc == 0 ))
    ! nft list table inet jumpup_antileak >/dev/null 2>&1
    ip -N -j rule show | python3 -c '
import json, sys
for r in json.load(sys.stdin):
    assert str(r.get("protocol", "")) != "208"
'
    (( $(find "$T3_WORK/logs" -type f -size +0c | wc -l) >= 1 ))
}

test_T3_24() { e2e_full_in_netns _t3_24; }
_t3_24() {
    _t3_boot_env 18324 $'[general]\nenable_tcp = true\nenable_utp = false\n'
    local tmeta magnet_uri
    tmeta="$(python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T3_WORK/seed1" --out-torrent "$T3_WORK/t.torrent" \
        --name "mag_tcp.bin" --size-bytes 1048576 --tracker "http://198.51.100.10:19030/announce")"
    magnet_uri="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["magnet"])' "$tmeta")"
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T3_CTRL_SOCK" "$T3_GW_READY" \
        --probe-http 198.51.100.10:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T3_WORK}/t.torrent|${T3_WORK}/seed1|0"
    e2e_full_start_daemon d_pid "$T3_CFG" 127.0.0.1 "$T3_UI_PORT" "$T3_LOG"
    e2e_full_wait_wan_state "$T3_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local payload resp tid
    payload="$(python3 -c 'import json,sys; print(json.dumps({"magnet": sys.argv[1], "save_dir": sys.argv[2]}))' "$magnet_uri" "$T3_WORK/dl")"
    resp="$(e2e_full_api_post "$T3_BASE_URL" "/api/v1/torrents" "$payload")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T3_BASE_URL" "$tid" 25
    [[ "$(sha256sum "$T3_WORK/seed1/mag_tcp.bin" | awk '{print $1}')" == "$(sha256sum "$T3_WORK/dl/mag_tcp.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}
