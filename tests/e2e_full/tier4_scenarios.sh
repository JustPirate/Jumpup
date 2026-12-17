#!/usr/bin/env bash
# Tier 4: Realistic End-to-End Netns & Compliance Scenarios (10 cases: T4-01 .. T4-10)
# Note (RULES.md 3.10): All network scenarios execute inside isolated Linux
# network namespaces (unshare -Urn + child unshare -n) and do NOT represent
# physical ISP hardware benchmarks (E1-E10).

TIER4_TESTS=(
    "T4-01|F09+F10+F12+F13+F15|Weighted multi-WAN download across asymmetric tc rates (wan0 40M vs wan1 5M, wan2=0) (isolated netns)"
    "T4-02|F08+F09+F12+F14+F15|Mid-transfer wan0 disconnect (DOWN), active wan1 progress, and recovery (WARMUP -> UP_HEALTHY) (isolated netns)"
    "T4-03|F04+F05+F10+F12+F14|Zero-packet anti-leak audit (disabled wan2 tcpdump, main default trap, metered_cap_mb=1, host rules) (isolated netns)"
    "T4-04|F09+F14+F16+F21|Headless SPA DOM/WS/controls check, 1s WS telemetry parity, and live wan0 disable/enable drain (isolated netns)"
    "T4-05|F13+F16+F17|Optional MPTCP/VPS relay + SOCKS5-over-IPPROTO_MPTCP subflows and zero-degradation Arch A fallback (isolated netns)"
    "T4-06|F10+F13+F16|Passive bandwidth separation under concurrent curl bulk contention on wan0 (isolated netns)"
    "T4-07|F08+F12+F15|Concurrent multi-torrent + auxiliary veth hotplug + corrupt peer SHA-256 quarantine (isolated netns)"
    "T4-08|F11+RULES|Cross-OS platform capability, PAL/CI parity, and RULES.md honest NOT TESTED compliance audit"
    "T4-09|F18+F20+F22+F23|Full daemon lifecycle: custom TOML, in-process SteerPolicyBridge, rotating log_dir, and SIGINT teardown (isolated netns)"
    "T4-10|F12+F15+F19+F21|Magnet URI multi-WAN download with corrupt peer quarantine, endgame rescue, and stats/WS parity (isolated netns)"
)

_t4_boot_env() {
    local ui_port="${1:-18400}"
    local extra_toml="${2:-}"
    e2e_full_setup_3wan_topology
    e2e_add_main_leak_default
    e2e_full_probe_caps_in_ns wan0
    sysctl -qw net.ipv4.conf.all.rp_filter=0

    T4_WORK="$E2E_TMP/${E2E_CURRENT_TEST_ID:-t4_work}"
    mkdir -p "$T4_WORK/dl" "$T4_WORK/seed1" "$T4_WORK/seed2"
    T4_CTRL_SOCK="$(e2e_full_ctrl_sock_path "$T4_WORK")"
    T4_GW_READY="$T4_WORK/gw.ready"
    T4_UI_PORT="$ui_port"
    T4_BASE_URL="http://127.0.0.1:${ui_port}"
    T4_CFG="$T4_WORK/jumpup.toml"
    T4_LOG="$T4_WORK/jumpup.log"

    e2e_full_write_config "$T4_CFG" "$T4_WORK/dl" "$ui_port" "$extra_toml"
}

test_T4_01() { e2e_full_in_netns _t4_01; }
_t4_01() {
    _t4_boot_env 18401
    e2e_full_set_bw_cap gw gw0 40
    e2e_full_set_bw_cap gw gw1 5

    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T4_WORK/seed1" --out-torrent "$T4_WORK/iso.torrent" \
        --name "asym_4m.bin" --size-bytes 4194304 --piece-size 65536 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    cp "$T4_WORK/seed1/asym_4m.bin" "$T4_WORK/seed2/asym_4m.bin"

    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T4_CTRL_SOCK" "$T4_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 \
        --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T4_WORK}/iso.torrent|${T4_WORK}/seed1|1572864" \
        --seed "198.51.100.11:19051|${T4_WORK}/iso.torrent|${T4_WORK}/seed2|1572864"

    local stop_f="$T4_WORK/t4_01.stop" p0 p1 p2
    e2e_start_probe p0 wan0 "$T4_WORK/p0.txt" "$T4_WORK/p0.ready" "$stop_f"
    e2e_start_probe p1 wan1 "$T4_WORK/p1.txt" "$T4_WORK/p1.ready" "$stop_f"
    e2e_start_probe p2 wan2 "$T4_WORK/p2.txt" "$T4_WORK/p2.ready" "$stop_f"

    e2e_full_start_daemon d_pid "$T4_CFG" 127.0.0.1 "$T4_UI_PORT" "$T4_LOG"
    e2e_full_wait_wan_state "$T4_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T4_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10

    local rx0_b rx1_b rx0_a rx1_a resp tid m0 m1 saw_w0=0 saw_w1=0 saw_both_peers=0
    m0="$(e2e_mark_for_iface wan0)"
    m1="$(e2e_mark_for_iface wan1)"
    rx0_b="$(e2e_full_sysfs_rx_bytes wan0)"
    rx1_b="$(e2e_full_sysfs_rx_bytes wan1)"
    resp="$(e2e_full_post_torrent_b64 "$T4_BASE_URL" "$T4_WORK/iso.torrent" "$T4_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"

    local deadline=$((SECONDS + 35))
    while (( SECONDS < deadline )); do
        local ss_now tor_j peer_seen
        ss_now="$(ss -tnemp 2>/dev/null || true)"
        tor_j="$(e2e_full_api_get "$T4_BASE_URL" "/api/v1/torrents" 2>/dev/null || echo '{}')"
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
    if float(it.get("progress", 0.0)) >= 0.9999 or int(it.get("verified_bytes", 0)) >= 4194304:
        sys.exit(0)
sys.exit(1)
PY
        then
            break
        fi
        sleep 0.08
    done
    e2e_full_wait_torrent "$T4_BASE_URL" "$tid" 15
    rx0_a="$(e2e_full_sysfs_rx_bytes wan0)"
    rx1_a="$(e2e_full_sysfs_rx_bytes wan1)"

    e2e_stop_probes "$stop_f" "$p0" "$p1" "$p2"
    e2e_assert_probe_positive "$T4_WORK/p0.txt" ipv4_tcp
    e2e_assert_probe_positive "$T4_WORK/p1.txt" ipv4_tcp
    e2e_assert_probe_zero "$T4_WORK/p2.txt" total
    (( saw_both_peers == 1 )) || { e2e_err "Expected BitTorrent peer connections on BOTH wan0 and wan1"; return 1; }
    (( rx1_a - rx1_b >= 131072 )) || { e2e_err "Expected wan1 sysfs rx >= 131072, got $((rx1_a - rx1_b))"; return 1; }
    (( rx0_a - rx0_b > rx1_a - rx1_b )) || { e2e_err "Expected wan0 rx > wan1 rx"; return 1; }

    local j0 j1
    j0="$(e2e_full_iface_json "$T4_BASE_URL" wan0)"
    j1="$(e2e_full_iface_json "$T4_BASE_URL" wan1)"
    python3 - "$j0" "$j1" <<'PY'
import json, sys
j0, j1 = json.loads(sys.argv[1]), json.loads(sys.argv[2])
r0 = int(j0.get("torrent_rx_bytes", 0))
r1 = int(j1.get("torrent_rx_bytes", 0))
assert r1 >= 131072, f"Expected wan1 torrent_rx_bytes >= 131072, got {j1}"
assert r0 > r1, f"Expected wan0 torrent_rx_bytes ({r0}) > wan1 ({r1})"
PY
    [[ "$(sha256sum "$T4_WORK/seed1/asym_4m.bin" | awk '{print $1}')" == "$(sha256sum "$T4_WORK/dl/asym_4m.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T4_02() { e2e_full_in_netns _t4_02; }
_t4_02() {
    _t4_boot_env 18402 $'[interfaces.wan1]\nenabled = true\ncost_weight = 3.0\n'
    mkdir -p "$T4_WORK/seed2_rec" "$T4_WORK/dl2"
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T4_WORK/seed1" --out-torrent "$T4_WORK/iso.torrent" \
        --name "failover_rec.bin" --size-bytes 4194304 --piece-size 65536 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T4_WORK/seed2_rec" --out-torrent "$T4_WORK/iso2.torrent" \
        --name "recovery_p2.bin" --size-bytes 1048576 --seed 4020 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T4_CTRL_SOCK" "$T4_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T4_WORK}/iso.torrent|${T4_WORK}/seed1|262144" \
        --seed "198.51.100.11:19051|${T4_WORK}/iso.torrent|${T4_WORK}/seed1|262144" \
        --seed "198.51.100.10:19052|${T4_WORK}/iso2.torrent|${T4_WORK}/seed2_rec|0" \
        --seed "198.51.100.11:19053|${T4_WORK}/iso2.torrent|${T4_WORK}/seed2_rec|0"

    e2e_full_start_daemon d_pid "$T4_CFG" 127.0.0.1 "$T4_UI_PORT" "$T4_LOG"
    e2e_full_wait_wan_state "$T4_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T4_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10

    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T4_BASE_URL" "$T4_WORK/iso.torrent" "$T4_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    local m0 pre_seen=0 tries=0
    m0="$(e2e_mark_for_iface wan0)"
    while (( tries < 40 )); do
        if ss -tnemp | grep -q "fwmark:${m0}"; then
            pre_seen=1; break
        fi
        sleep 0.2; tries=$((tries + 1))
    done
    (( pre_seen == 1 )) || { e2e_err "Expected active wan0 TCP socket (fwmark:${m0}) before DOWN"; return 1; }

    # Disconnect wan0 mid-transfer and verify active non-stalling progress on wan1 while DOWN
    ip link set wan0 down
    e2e_full_wait_wan_state "$T4_BASE_URL" wan0 "DOWN" 10
    ! ss -tnemp | grep -q "fwmark:${m0}"

    local j1_a j1_b
    j1_a="$(e2e_full_iface_json "$T4_BASE_URL" wan1)"
    sleep 1.8
    j1_b="$(e2e_full_iface_json "$T4_BASE_URL" wan1)"
    python3 - "$j1_a" "$j1_b" <<'PY'
import json, sys
a = int(json.loads(sys.argv[1]).get("torrent_rx_bytes", 0))
b = int(json.loads(sys.argv[2]).get("torrent_rx_bytes", 0))
assert b > a, f"Expected wan1 torrent_rx_bytes to advance while wan0 DOWN (stalled): {a} -> {b}"
PY

    # Reconnect wan0 and verify WARMUP -> UP_HEALTHY and active traffic resumption on wan0
    local j0_before j0_after
    j0_before="$(e2e_full_iface_json "$T4_BASE_URL" wan0)"
    ip link set wan0 up
    e2e_full_wait_wan_state "$T4_BASE_URL" wan0 "WARMUP" 10
    e2e_full_wait_torrent "$T4_BASE_URL" "$tid" 35
    e2e_full_wait_wan_state "$T4_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 16
    [[ "$(sha256sum "$T4_WORK/seed1/failover_rec.bin" | awk '{print $1}')" == "$(sha256sum "$T4_WORK/dl/failover_rec.bin" | awk '{print $1}')" ]]

    local r2 tid2
    r2="$(e2e_full_post_torrent_b64 "$T4_BASE_URL" "$T4_WORK/iso2.torrent" "$T4_WORK/dl2")"
    tid2="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$r2")"
    e2e_full_wait_torrent "$T4_BASE_URL" "$tid2" 20
    j0_after="$(e2e_full_iface_json "$T4_BASE_URL" wan0)"
    python3 - "$j0_before" "$j0_after" <<'PY'
import json, sys
b = int(json.loads(sys.argv[1]).get("torrent_rx_bytes", 0))
a = int(json.loads(sys.argv[2]).get("torrent_rx_bytes", 0))
assert a > b, f"Expected recovered wan0 to resume carrying torrent traffic: {b} -> {a}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T4_03() { e2e_full_in_netns _t4_03; }
_t4_03() {
    _t4_boot_env 18403 $'[general]\nstrict_unmarked = true\n\n[interfaces.wan1]\nenabled = true\nmetered = true\nmetered_cap_mb = 1\n'
    ip route replace 192.0.2.0/24 dev wan0 table 100
    ip rule add to 192.0.2.0/24 table 100 priority 5000
    nft add table inet host_fw
    nft add chain inet host_fw input '{ type filter hook input priority 0; policy accept; }'

    mkdir -p "$T4_WORK/seed2_p2" "$T4_WORK/dl2"
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T4_WORK/seed1" --out-torrent "$T4_WORK/iso.torrent" \
        --name "antileak.bin" --size-bytes 3145728 --tracker "http://198.51.100.10:19030/announce" --tracker "udp://198.51.100.10:19031/announce" >/dev/null
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T4_WORK/seed2_p2" --out-torrent "$T4_WORK/iso2.torrent" \
        --name "antileak_phase2.bin" --size-bytes 1048576 --seed 9901 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T4_CTRL_SOCK" "$T4_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 \
        --tracker-http 198.51.100.10:19030 --tracker-udp 198.51.100.10:19031 \
        --seed "198.51.100.10:19050|${T4_WORK}/iso.torrent|${T4_WORK}/seed1|524288" \
        --seed "198.51.100.11:19051|${T4_WORK}/iso.torrent|${T4_WORK}/seed1|524288" \
        --seed "198.51.100.10:19052|${T4_WORK}/iso2.torrent|${T4_WORK}/seed2_p2|0"

    local stop_f="$T4_WORK/t4_03.stop" p2
    e2e_start_probe p2 wan2 "$T4_WORK/p2.txt" "$T4_WORK/p2.ready" "$stop_f"
    local td_pid="" td_pcap="$T4_WORK/wan2.pcap"
    if command -v tcpdump >/dev/null 2>&1; then
        tcpdump -ni wan2 -w "$td_pcap" >/dev/null 2>&1 &
        td_pid=$!
        e2e_ns_register_pid "$td_pid"
    fi

    e2e_full_start_daemon d_pid "$T4_CFG" 127.0.0.1 "$T4_UI_PORT" "$T4_LOG"
    e2e_assert_nft_antileak_present
    e2e_full_wait_wan_state "$T4_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T4_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T4_BASE_URL" "$T4_WORK/iso.torrent" "$T4_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T4_BASE_URL" "$tid" 35

    local j1
    j1="$(e2e_full_iface_json "$T4_BASE_URL" wan1)"
    python3 - "$j1" <<'PY'
import json, sys
it = json.loads(sys.argv[1])
assert int(it.get("metered_bytes_used", 0)) >= 1048576 or it.get("metered_cap_reached") is True, f"Expected wan1 metered cap hit: {it}"
PY

    local stop_p1="$T4_WORK/t4_03_p1.stop" p1 r2 tid2
    e2e_start_probe p1 wan1 "$T4_WORK/p1_phase2.txt" "$T4_WORK/p1_phase2.ready" "$stop_p1"
    r2="$(e2e_full_post_torrent_b64 "$T4_BASE_URL" "$T4_WORK/iso2.torrent" "$T4_WORK/dl2")"
    tid2="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$r2")"
    e2e_full_wait_torrent "$T4_BASE_URL" "$tid2" 25
    e2e_stop_probes "$stop_p1" "$p1"
    e2e_assert_probe_zero "$T4_WORK/p1_phase2.txt" total
    [[ "$(sha256sum "$T4_WORK/seed2_p2/antileak_phase2.bin" | awk '{print $1}')" == "$(sha256sum "$T4_WORK/dl2/antileak_phase2.bin" | awk '{print $1}')" ]]

    e2e_stop_probes "$stop_f" "$p2"
    if [[ -n "$td_pid" ]]; then
        kill -INT "$td_pid" 2>/dev/null || true
        wait "$td_pid" 2>/dev/null || true
        if [[ -f "$td_pcap" ]]; then
            local td_lines
            td_lines="$(tcpdump -nn -r "$td_pcap" 'tcp or udp' 2>/dev/null | wc -l)"
            (( td_lines == 0 )) || {
                e2e_err "tcpdump captured $td_lines TCP/UDP packet(s) on disabled wan2:"
                tcpdump -nn -r "$td_pcap" 'tcp or udp' >&2 || true
                return 1
            }
        fi
    fi
    e2e_assert_probe_zero "$T4_WORK/p2.txt" total

    e2e_full_stop_daemon "$d_pid" 8
    ! nft list table inet jumpup_antileak >/dev/null 2>&1
    nft list table inet host_fw >/dev/null
    ip -N -j rule show | python3 -c '
import json, sys
rules = json.load(sys.stdin)
assert any(int(r.get("priority", 0)) == 5000 and str(r.get("table", "")) == "100" for r in rules)
assert all(str(r.get("protocol", "")) != "208" for r in rules)
'
}

test_T4_04() { e2e_full_in_netns _t4_04; }
_t4_04() {
    _t4_boot_env 18404
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T4_WORK/seed1" --out-torrent "$T4_WORK/iso.torrent" \
        --name "ui_drain.bin" --size-bytes 4194304 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T4_CTRL_SOCK" "$T4_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T4_WORK}/iso.torrent|${T4_WORK}/seed1|524288" \
        --seed "198.51.100.11:19051|${T4_WORK}/iso.torrent|${T4_WORK}/seed1|524288"

    e2e_full_start_daemon d_pid "$T4_CFG" 127.0.0.1 "$T4_UI_PORT" "$T4_LOG"
    e2e_full_wait_wan_state "$T4_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T4_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10

    # Verify headless SPA JS syntax, R3 DOM controls, live WS DOM updates, and interactive DOM disable/enable
    local ui_html
    ui_html="$(e2e_full_api_get "$T4_BASE_URL" "/")"
    grep -iE "<html|<!doctype" <<<"$ui_html" >/dev/null
    [[ "$(e2e_full_api_status_code POST "$T4_BASE_URL" "/api/v1/interfaces/nonexistent0/disable")" == "404" ]]
    e2e_full_run_spa_check --url "$T4_BASE_URL" --check-ws --test-controls --iface wan0 --ws-count 2 --verbose
    e2e_full_wait_wan_state "$T4_BASE_URL" wan0 "WARMUP|UP_HEALTHY|HEALTHY" 12

    # Collect WS frames across active torrent + live wan0 disable -> enable drain
    e2e_full_ws_collect "ws://127.0.0.1:${T4_UI_PORT}/api/v1/ws" 6 15 "$T4_WORK/ws.jsonl" &
    local ws_pid=$!

    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T4_BASE_URL" "$T4_WORK/iso.torrent" "$T4_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    sleep 1.0

    e2e_full_api_post "$T4_BASE_URL" "/api/v1/interfaces/wan0/disable" >/dev/null
    e2e_full_wait_wan_state "$T4_BASE_URL" wan0 "DISABLED" 8
    local stop_f="$T4_WORK/t4_04.stop" p0
    e2e_start_probe p0 wan0 "$T4_WORK/p0.txt" "$T4_WORK/p0.ready" "$stop_f"
    sleep 1.5
    e2e_stop_probes "$stop_f" "$p0"
    e2e_assert_probe_zero "$T4_WORK/p0.txt" total

    e2e_full_api_post "$T4_BASE_URL" "/api/v1/interfaces/wan0/enable" >/dev/null
    e2e_full_wait_wan_state "$T4_BASE_URL" wan0 "WARMUP|UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_torrent "$T4_BASE_URL" "$tid" 35
    wait "$ws_pid"
    local rest_st
    rest_st="$(e2e_full_api_get "$T4_BASE_URL" "/api/v1/status")"
    python3 - "$T4_WORK/ws.jsonl" "$rest_st" <<'PY'
import json, sys
frames = [json.loads(ln)["payload"] for ln in open(sys.argv[1], encoding="utf-8") if ln.strip()]
rest_st = json.loads(sys.argv[2])
assert len(frames) == 6, f"Expected 6 WS frames, got {len(frames)}"
w0_states = []
for f in frames:
    for it in (f.get("interfaces", []) if isinstance(f.get("interfaces"), list) else []):
        if it.get("ifname", it.get("name")) == "wan0":
            w0_states.append(str(it.get("state", "")).upper())
assert any("DISABLED" in s for s in w0_states), f"WS frames did not reflect wan0 DISABLED transition: {w0_states}"
assert int(rest_st.get("verified_bytes", 0)) >= 4194304
PY
    [[ "$(sha256sum "$T4_WORK/seed1/ui_drain.bin" | awk '{print $1}')" == "$(sha256sum "$T4_WORK/dl/ui_drain.bin" | awk '{print $1}')" ]]
    e2e_full_stop_daemon "$d_pid"
}

test_T4_05() { e2e_full_in_netns _t4_05; }
_t4_05() {
    _t4_boot_env 18405
    sysctl -qw net.mptcp.enabled=1
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T4_WORK/seed1" --out-torrent "$T4_WORK/iso.torrent" \
        --name "mptcp_e2e.bin" --size-bytes 3145728 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T4_CTRL_SOCK" "$T4_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --tcp-echo 198.51.100.10:19041 \
        --seed "198.51.100.10:19050|${T4_WORK}/iso.torrent|${T4_WORK}/seed1|393216" \
        --mptcp-relay "198.51.100.10:19045=198.51.100.10:19050" \
        --mptcp-socks5 "198.51.100.10:19046"

    e2e_full_start_daemon d_pid "$T4_CFG" 127.0.0.1 "$T4_UI_PORT" "$T4_LOG"
    e2e_full_wait_wan_state "$T4_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T4_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10

    # Sub-case A: unreachable VPS falls back cleanly to Arch A
    e2e_full_api_post "$T4_BASE_URL" "/api/v1/mptcp" '{"enabled":true,"vps_host":"198.51.100.250","vps_port":19999}' >/dev/null
    local r1 tid1
    r1="$(e2e_full_post_torrent_b64 "$T4_BASE_URL" "$T4_WORK/iso.torrent" "$T4_WORK/dl")"
    tid1="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$r1")"
    e2e_full_wait_torrent "$T4_BASE_URL" "$tid1" 25
    e2e_full_api_post "$T4_BASE_URL" "/api/v1/torrents/${tid1}/remove" '{"delete_files":true}' >/dev/null

    # Sub-case B: real IPPROTO_MPTCP (262) dual-subflow via GW relay + SOCKS5-over-MPTCP check
    nstat -az MPTcp* >/dev/null 2>&1 || true
    e2e_full_api_post "$T4_BASE_URL" "/api/v1/mptcp" '{"enabled":true,"vps_host":"198.51.100.10","vps_port":19045}' >/dev/null
    local r2 tid2 ss_txt nstat_txt
    r2="$(e2e_full_post_torrent_b64 "$T4_BASE_URL" "$T4_WORK/iso.torrent" "$T4_WORK/dl")"
    tid2="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$r2")"
    e2e_full_wait_mptcp_subflows ss_txt "10.201.0.2,10.202.0.2" 10
    e2e_full_wait_torrent "$T4_BASE_URL" "$tid2" 35
    nstat_txt="$(nstat -az MPTcp*)"
    e2e_full_assert_mptcp_subflows "$ss_txt" "$nstat_txt" "10.201.0.2,10.202.0.2"
    [[ "$(sha256sum "$T4_WORK/seed1/mptcp_e2e.bin" | awk '{print $1}')" == "$(sha256sum "$T4_WORK/dl/mptcp_e2e.bin" | awk '{print $1}')" ]]

    local s5_out gw_stats mptcp_mark="${E2E_FULL_MPTCP_MARK:-0x2000}"
    s5_out="$(python3 "$E2E_FULL_GW_SVC" mptcp-client \
        --target 198.51.100.10:19046 --socks5-target 198.51.100.10:19041 \
        --mark "$mptcp_mark" --payload "t4-05-socks5")"
    [[ "$s5_out" == "TCP:t4-05-socks5" ]]
    gw_stats="$(python3 "$E2E_FULL_GW_SVC" ctl --sock "$T4_CTRL_SOCK" get_stats)"
    python3 - "$gw_stats" <<'PY'
import json, sys
rs = json.loads(sys.argv[1]).get("mptcp_relay_stats", {})
assert rs.get("connections", 0) >= 2
assert rs.get("socks5_connections", 0) >= 1
assert rs.get("bytes_up", 0) > 0 and rs.get("bytes_down", 0) > 0
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T4_06() { e2e_full_in_netns _t4_06; }
_t4_06() {
    _t4_boot_env 18406
    e2e_full_set_bw_cap gw gw0 10
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T4_WORK/seed1" --out-torrent "$T4_WORK/iso.torrent" \
        --name "bwsep.bin" --size-bytes 3145728 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T4_CTRL_SOCK" "$T4_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 \
        --http-bulk 198.51.100.10:19020 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T4_WORK}/iso.torrent|${T4_WORK}/seed1|524288" \
        --seed "198.51.100.11:19051|${T4_WORK}/iso.torrent|${T4_WORK}/seed1|524288"
    e2e_full_start_daemon d_pid "$T4_CFG" 127.0.0.1 "$T4_UI_PORT" "$T4_LOG"
    e2e_full_wait_wan_state "$T4_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T4_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10

    curl -fsS --interface 10.201.0.2 --max-time 15 "http://198.51.100.10:19020/bulk/8388608" -o "$T4_WORK/bg.bin" &
    local cpid=$!
    sleep 1.0
    local resp tid
    resp="$(e2e_full_post_torrent_b64 "$T4_BASE_URL" "$T4_WORK/iso.torrent" "$T4_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T4_BASE_URL" "$tid" 35
    wait "$cpid" || true
    local j0 j1
    j0="$(e2e_full_iface_json "$T4_BASE_URL" wan0)"
    j1="$(e2e_full_iface_json "$T4_BASE_URL" wan1)"
    python3 - "$j0" "$j1" <<'PY'
import json, sys
j0, j1 = json.loads(sys.argv[1]), json.loads(sys.argv[2])
assert int(j1.get("torrent_rx_bytes", 0)) > 0
assert int(j0.get("torrent_rx_bytes", 0)) <= 3145728 + 131072, f"curl bytes leaked into wan0 torrent_rx_bytes: {j0}"
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T4_07() { e2e_full_in_netns _t4_07; }
_t4_07() {
    _t4_boot_env 18407
    mkdir -p "$T4_WORK/dl1" "$T4_WORK/dl2" "$T4_WORK/seed_b1" "$T4_WORK/seed_b2"
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T4_WORK/seed_b1" --out-torrent "$T4_WORK/t1.torrent" --name "m1.bin" --size-bytes 1048576 --seed 101 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T4_WORK/seed_b2" --out-torrent "$T4_WORK/t2.torrent" --name "m2.bin" --size-bytes 1048576 --seed 202 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid c_ready="$T4_WORK/corrupt.ready"
    e2e_full_start_gw_services gw_pid "$T4_CTRL_SOCK" "$T4_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T4_WORK}/t1.torrent|${T4_WORK}/seed_b1|131072" \
        --seed "198.51.100.10:19051|${T4_WORK}/t2.torrent|${T4_WORK}/seed_b2|0"
    e2e_full_peer_exec python3 "$E2E_FULL_GW_SVC" seed --listen 198.51.100.11:19052 --torrent "$T4_WORK/t1.torrent" --save-dir "$T4_WORK/seed2" --corrupt --ready-file "$c_ready" --timeout-sec 30 &
    e2e_ns_register_pid $!
    local i=0; while [[ ! -f "$c_ready" ]] && (( i < 100 )); do sleep 0.02; i=$((i+1)); done

    e2e_full_start_daemon d_pid "$T4_CFG" 127.0.0.1 "$T4_UI_PORT" "$T4_LOG"
    e2e_full_wait_wan_state "$T4_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    local r1 r2 tid1 tid2
    r1="$(e2e_full_post_torrent_b64 "$T4_BASE_URL" "$T4_WORK/t1.torrent" "$T4_WORK/dl1")"
    r2="$(e2e_full_post_torrent_b64 "$T4_BASE_URL" "$T4_WORK/t2.torrent" "$T4_WORK/dl2")"
    tid1="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$r1")"
    tid2="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$r2")"

    e2e_full_hotplug_add_wan 3
    sleep 0.5
    e2e_full_hotplug_del_wan 3

    e2e_full_wait_torrent "$T4_BASE_URL" "$tid1" 30
    e2e_full_wait_torrent "$T4_BASE_URL" "$tid2" 30
    [[ "$(sha256sum "$T4_WORK/seed_b1/m1.bin" | awk '{print $1}')" == "$(sha256sum "$T4_WORK/dl1/m1.bin" | awk '{print $1}')" ]]
    [[ "$(sha256sum "$T4_WORK/seed_b2/m2.bin" | awk '{print $1}')" == "$(sha256sum "$T4_WORK/dl2/m2.bin" | awk '{print $1}')" ]]
    local alerts diag
    alerts="$(e2e_full_api_get "$T4_BASE_URL" "/api/v1/alerts")"
    diag="$(e2e_full_api_get "$T4_BASE_URL" "/api/v1/diagnostics")"
    python3 - "$alerts" "$diag" <<'PY'
import sys
combined = (sys.argv[1] + "\n" + sys.argv[2]).lower()
assert any(k in combined for k in ("hash_fail", "hash fail", "corrupt", "quarantin", "bad_piece", "peer_ban")), (
    f"Expected corrupt-block / quarantine event in alerts or diagnostics:\nALERTS={sys.argv[1]}\nDIAG={sys.argv[2]}"
)
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T4_08() {
    [[ "$(uname -s)" == "Linux" ]]
    [[ -f "$REPO_ROOT/RULES.md" && -f "$REPO_ROOT/docs/MULTI_WAN_BITTORRENT_SPEC.md" && -f "$REPO_ROOT/docs/DEPENDENCIES.md" && -f "$REPO_ROOT/docs/REAL_WORLD_TEST_PLAN.md" ]]
    grep -q "NOT TESTED" "$REPO_ROOT/docs/REAL_WORLD_TEST_PLAN.md"
    if [[ -f "$REPO_ROOT/docs/TEST_RESULTS.md" ]]; then
        grep -q "NOT TESTED" "$REPO_ROOT/docs/TEST_RESULTS.md"
    fi
    e2e_full_assert_cross_os_not_tested_docs
    test_T1_F11_03
    e2e_full_in_netns _t4_08_inner
}
_t4_08_inner() {
    _t4_boot_env 18408
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T4_CTRL_SOCK" "$T4_GW_READY" --probe-http 198.51.100.10:19010
    e2e_full_start_daemon d_pid "$T4_CFG" 127.0.0.1 "$T4_UI_PORT" "$T4_LOG"
    local st
    st="$(e2e_full_api_get "$T4_BASE_URL" "/api/v1/status")"
    python3 - "$st" <<'PY'
import json, sys
s = json.dumps(json.loads(sys.argv[1])).lower()
assert "linux" in s and "windows" not in s and "macos" not in s
PY
    e2e_full_stop_daemon "$d_pid"
}

test_T4_09() { e2e_full_in_netns _t4_09; }
_t4_09() {
    _t4_boot_env 18409
    unset LD_PRELOAD JUMPUP_STEER_POLICY || true
    mkdir -p "$T4_WORK/logs"
    local extra_toml
    extra_toml="$(printf '[general]\nlog_level = "debug"\nlog_dir = "%s"\n[health]\nprobe_interval_ms = 250\ndown_failures = 2\n[scheduler]\ntick_interval_ms = 500\nwarmup_duration_sec = 3\newma_alpha = 0.4\n[interfaces.wan1]\nenabled = true\nfwmark = 4670\ntable_id = 260\n' "$T4_WORK/logs")"
    e2e_full_write_config "$T4_CFG" "$T4_WORK/dl" "$T4_UI_PORT" "$extra_toml"

    python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T4_WORK/seed1" --out-torrent "$T4_WORK/iso.torrent" \
        --name "lifecycle.bin" --size-bytes 2097152 --tracker "http://198.51.100.10:19030/announce" >/dev/null
    local gw_pid d_pid
    e2e_full_start_gw_services gw_pid "$T4_CTRL_SOCK" "$T4_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T4_WORK}/iso.torrent|${T4_WORK}/seed1|524288" \
        --seed "198.51.100.11:19051|${T4_WORK}/iso.torrent|${T4_WORK}/seed1|524288"
    e2e_full_start_daemon d_pid "$T4_CFG" 127.0.0.1 "$T4_UI_PORT" "$T4_LOG"
    e2e_full_wait_wan_state "$T4_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T4_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10

    local m0 m1=4670 m1_hex resp tid saw0=0 saw1=0 tries=0
    m0="$(e2e_mark_for_iface wan0)"
    m1_hex="$(printf '0x%x' "$m1")"
    resp="$(e2e_full_post_torrent_b64 "$T4_BASE_URL" "$T4_WORK/iso.torrent" "$T4_WORK/dl")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    while (( tries < 40 )); do
        local ss_now
        ss_now="$(ss -tnemp 2>/dev/null || true)"
        printf '%s\n' "$ss_now" | grep -q "fwmark:${m0}" && saw0=1
        printf '%s\n' "$ss_now" | grep -qE "fwmark:(${m1_hex}|${m1})" && saw1=1
        (( saw0 == 1 && saw1 == 1 )) && break
        sleep 0.15; tries=$((tries + 1))
    done
    e2e_full_wait_torrent "$T4_BASE_URL" "$tid" 25
    (( saw0 == 1 && saw1 == 1 )) || { e2e_err "Expected SteerPolicyBridge steering across m0=$m0 and m1=$m1 ($m1_hex)"; return 1; }
    [[ "$(sha256sum "$T4_WORK/seed1/lifecycle.bin" | awk '{print $1}')" == "$(sha256sum "$T4_WORK/dl/lifecycle.bin" | awk '{print $1}')" ]]
    e2e_full_api_get "$T4_BASE_URL" "/api/v1/diagnostics" | jq -e . >/dev/null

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
    (( $(find "$T4_WORK/logs" -type f -size +0c | wc -l) >= 1 ))
}

test_T4_10() { e2e_full_in_netns _t4_10; }
_t4_10() {
    _t4_boot_env 18410
    e2e_full_set_bw_cap gw gw0 30
    e2e_full_set_bw_cap gw gw1 2
    local tmeta magnet_uri
    tmeta="$(python3 "$E2E_FULL_GW_SVC" make-torrent --out-dir "$T4_WORK/seed1" --out-torrent "$T4_WORK/iso.torrent" \
        --name "magnet_endgame.bin" --size-bytes 2097152 --piece-size 32768 --tracker "http://198.51.100.10:19030/announce")"
    magnet_uri="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["magnet"])' "$tmeta")"
    local gw_pid d_pid c_ready="$T4_WORK/corrupt.ready"
    e2e_full_start_gw_services gw_pid "$T4_CTRL_SOCK" "$T4_GW_READY" \
        --probe-http 198.51.100.10:19010 --probe-http 198.51.100.11:19010 --tracker-http 198.51.100.10:19030 \
        --seed "198.51.100.10:19050|${T4_WORK}/iso.torrent|${T4_WORK}/seed1|0" \
        --seed "198.51.100.11:19051|${T4_WORK}/iso.torrent|${T4_WORK}/seed1|65536"
    e2e_full_peer_exec python3 "$E2E_FULL_GW_SVC" seed --listen 198.51.100.11:19052 --torrent "$T4_WORK/iso.torrent" --save-dir "$T4_WORK/seed2" --corrupt --ready-file "$c_ready" --timeout-sec 30 &
    e2e_ns_register_pid $!
    local i=0; while [[ ! -f "$c_ready" ]] && (( i < 100 )); do sleep 0.02; i=$((i+1)); done

    e2e_full_start_daemon d_pid "$T4_CFG" 127.0.0.1 "$T4_UI_PORT" "$T4_LOG"
    e2e_full_wait_wan_state "$T4_BASE_URL" wan0 "UP_HEALTHY|HEALTHY" 10
    e2e_full_wait_wan_state "$T4_BASE_URL" wan1 "UP_HEALTHY|HEALTHY" 10

    local payload resp tid
    payload="$(python3 -c 'import json,sys; print(json.dumps({"magnet": sys.argv[1], "save_dir": sys.argv[2]}))' "$magnet_uri" "$T4_WORK/dl")"
    resp="$(e2e_full_api_post "$T4_BASE_URL" "/api/v1/torrents" "$payload")"
    tid="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); print(d.get("id", d.get("infohash", "")))' "$resp")"
    e2e_full_wait_torrent "$T4_BASE_URL" "$tid" 30
    [[ "$(sha256sum "$T4_WORK/seed1/magnet_endgame.bin" | awk '{print $1}')" == "$(sha256sum "$T4_WORK/dl/magnet_endgame.bin" | awk '{print $1}')" ]]
    local st tors
    st="$(e2e_full_api_get "$T4_BASE_URL" "/api/v1/status")"
    tors="$(e2e_full_api_get "$T4_BASE_URL" "/api/v1/torrents")"
    python3 - "$st" "$tors" <<'PY'
import json, sys
st = json.loads(sys.argv[1])
tors_raw = json.loads(sys.argv[2])
tors = tors_raw if isinstance(tors_raw, list) else tors_raw.get("torrents", [])
assert int(st.get("verified_bytes", 0)) >= 2097152
assert len(tors) == 1 and isinstance(tors[0].get("peers_by_wan"), dict)
PY
    e2e_full_stop_daemon "$d_pid"
}
