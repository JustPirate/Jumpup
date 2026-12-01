#!/usr/bin/env bash
# Tier 4: Real-World Application Scenarios (8 scenarios: T4-01 .. T4-08)
# Note (RULES.md 3.10): All network scenarios execute inside isolated Linux
# network namespaces (unshare -Urn + child unshare -n) and do NOT represent
# physical ISP hardware benchmarks.

TIER4_TESTS=(
    "T4-01|F1+F3+F4+F5+F7+F8+F9+F12|Cold-Start Build -> PBR -> Dual-WAN TCP Torrent Transfer -> Clean Teardown (isolated netns)"
    "T4-02|F4+F5+F7+F8+F10+F12|uTP-Only Multi-WAN Transfer & Multiplexing Audit (isolated netns)"
    "T4-03|F4+F5+F7+F8+F9+F12|Mid-Download WAN Kill-Switch & Failover with Zero Leak (isolated netns)"
    "T4-04|F4+F5+F7+F11+F12|Tracker + DHT + Dual-Stack IPv6 Leak-Audit (isolated netns)"
    "T4-05|F4+F5+F7+F8+F9+F12|Crash-Recovery & Coexistence with Pre-Existing Host Rules (isolated netns)"
    "T4-06|F5+F6+F7+F9+F12|Unprivileged Error Handling & rp_filter=1 Safety Gate"
    "T4-07|F2+F10+F13+F14|Documentation & Section 8 Empirical Findings Integrity Audit"
    "T4-08|F14|Physical Hardware & CGNAT NOT TESTED Compliance Audit"
)

test_T4_01() {
    command -v cmake >/dev/null 2>&1 || { e2e_err "cmake missing"; return 1; }
    local bdir="$E2E_TMP/t4_01_build"
    trap "e2e_cleanup_tmp_subdir $(printf '%q' "$bdir")" EXIT
    cmake -S "$REPO_ROOT" -B "$bdir" -G Ninja
    cmake --build "$bdir"
    ctest --test-dir "$bdir" --output-on-failure

    local saved_rc="$JUMPUP_ROUTE_CLI" saved_sp="$JUMPUP_STEER_PROBE" saved_sh="$JUMPUP_STEER_SHIM" saved_bd="$E2E_BUILD_DIR"
    E2E_BUILD_DIR="$bdir"
    JUMPUP_ROUTE_CLI=""; JUMPUP_STEER_PROBE=""; JUMPUP_STEER_SHIM=""
    e2e_require_targets
    local rc=0
    e2e_in_netns _t4_01_inner || rc=$?
    JUMPUP_ROUTE_CLI="$saved_rc"; JUMPUP_STEER_PROBE="$saved_sp"; JUMPUP_STEER_SHIM="$saved_sh"; E2E_BUILD_DIR="$saved_bd"
    return "$rc"
}

_t4_01_inner() {
    e2e_setup_3wan_peer_topology
    e2e_add_main_leak_default
    sysctl -qw net.ipv4.conf.all.rp_filter=0
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1
    e2e_route_cli sync-antileak --allow wan0,wan1 --deny wan2 --strict-unmarked

    local m0 m1
    m0="$(e2e_mark_for_iface wan0)"
    m1="$(e2e_mark_for_iface wan1)"

    local tdir="$E2E_TMP/t4_01_swarm"
    mkdir -p "$tdir/seed1" "$tdir/seed2" "$tdir/leech"
    e2e_peer_exec "$JUMPUP_STEER_PROBE" --mode seeder --listen 198.51.100.10:24001 --payload-size 2097152 \
        --save-dir "$tdir/seed1" --out-torrent "$tdir/iso.torrent" --enable-tcp 1 --enable-utp 0 --timeout-sec 30 >/dev/null &
    e2e_ns_register_pid $!
    local i=0
    while [[ ! -f "$tdir/iso.torrent" ]] && (( i < 100 )); do sleep 0.05; i=$((i+1)); done
    [[ -f "$tdir/iso.torrent" ]] || { e2e_err "Seeder 1 failed to write torrent"; return 1; }
    cp "$tdir/seed1/"* "$tdir/seed2/" 2>/dev/null || true
    e2e_peer_exec "$JUMPUP_STEER_PROBE" --mode seeder --listen 198.51.100.11:24002 --torrent "$tdir/iso.torrent" \
        --save-dir "$tdir/seed2" --enable-tcp 1 --enable-utp 0 --timeout-sec 30 >/dev/null &
    e2e_ns_register_pid $!
    i=0
    while { ! e2e_peer_exec ss -tln | grep -q ":24001" || ! e2e_peer_exec ss -tln | grep -q ":24002"; } && (( i < 50 )); do
        sleep 0.05
        i=$((i+1))
    done

    local stop_f="$E2E_TMP/t4_01.stop"
    local p0 p1 p2
    e2e_start_probe p0 wan0 "$E2E_TMP/t4_01_p0.txt" "$E2E_TMP/t4_01_p0.ready" "$stop_f"
    e2e_start_probe p1 wan1 "$E2E_TMP/t4_01_p1.txt" "$E2E_TMP/t4_01_p1.ready" "$stop_f"
    e2e_start_probe p2 wan2 "$E2E_TMP/t4_01_p2.txt" "$E2E_TMP/t4_01_p2.ready" "$stop_f"

    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" \
    JUMPUP_STEER_POLICY="198.51.100.10:24001=${m0}:wan0;198.51.100.11:24002=${m1}:wan1;10.201.0.2:6881=${m0}:wan0;10.202.0.2:6882=${m1}:wan1" \
    "$JUMPUP_STEER_PROBE" --mode leecher --torrent "$tdir/iso.torrent" --save-dir "$tdir/leech" \
        --listen 10.201.0.2:6881,10.202.0.2:6882 --target 198.51.100.10:24001 --target 198.51.100.11:24002 \
        --enable-tcp 1 --enable-utp 0 --enable-dht 0 --timeout-sec 20 --json >"$tdir/leech.json"

    e2e_stop_probes "$stop_f" "$p0" "$p1" "$p2"
    e2e_assert_probe_positive "$E2E_TMP/t4_01_p0.txt" ipv4_tcp
    e2e_assert_probe_positive "$E2E_TMP/t4_01_p1.txt" ipv4_tcp
    e2e_assert_probe_zero "$E2E_TMP/t4_01_p2.txt" total

    e2e_route_cli teardown
    ! nft list table inet jumpup_antileak >/dev/null 2>&1
    ip -N -j rule show | python3 -c '
import json, sys
for r in json.load(sys.stdin):
    assert int(r.get("priority", 0)) in (0, 32766, 32767), f"Residual JumpUp rule: {r}"
'
}

test_T4_02() {
    e2e_in_netns _t4_02_inner
}
_t4_02_inner() {
    e2e_setup_3wan_peer_topology
    e2e_add_main_leak_default
    sysctl -qw net.ipv4.conf.all.rp_filter=0
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1
    e2e_route_cli sync-antileak --allow wan0,wan1 --deny wan2
    local m0 m1
    m0="$(e2e_mark_for_iface wan0)"
    m1="$(e2e_mark_for_iface wan1)"

    local tdir="$E2E_TMP/t4_02_utp"
    mkdir -p "$tdir/s1" "$tdir/s2" "$tdir/leech_multi" "$tdir/leech0" "$tdir/leech1"
    e2e_peer_exec "$JUMPUP_STEER_PROBE" --mode seeder --listen 198.51.100.10:24101 --payload-size 524288 \
        --save-dir "$tdir/s1" --out-torrent "$tdir/utp.torrent" --enable-tcp 0 --enable-utp 1 --timeout-sec 30 >/dev/null &
    e2e_ns_register_pid $!
    local i=0
    while [[ ! -f "$tdir/utp.torrent" ]] && (( i < 100 )); do sleep 0.05; i=$((i+1)); done
    [[ -f "$tdir/utp.torrent" ]] || { e2e_err "uTP seeder 1 failed to write utp.torrent"; return 1; }
    cp "$tdir/s1/"* "$tdir/s2/" 2>/dev/null || true
    e2e_peer_exec "$JUMPUP_STEER_PROBE" --mode seeder --listen 198.51.100.11:24102 --torrent "$tdir/utp.torrent" \
        --save-dir "$tdir/s2" --enable-tcp 0 --enable-utp 1 --timeout-sec 30 >/dev/null &
    e2e_ns_register_pid $!
    i=0
    while { ! e2e_peer_exec ss -uln | grep -q ":24101" || ! e2e_peer_exec ss -uln | grep -q ":24102"; } && (( i < 50 )); do
        sleep 0.05
        i=$((i+1))
    done

    # Phase 1: Single-session multi-listen_interfaces uTP multiplexing & leak audit
    local stop_m="$E2E_TMP/t4_02_m.stop"
    local p0_m p1_m p2_m
    e2e_start_probe p0_m wan0 "$E2E_TMP/t4_02_p0_m.txt" "$E2E_TMP/t4_02_p0_m.ready" "$stop_m"
    e2e_start_probe p1_m wan1 "$E2E_TMP/t4_02_p1_m.txt" "$E2E_TMP/t4_02_p1_m.ready" "$stop_m"
    e2e_start_probe p2_m wan2 "$E2E_TMP/t4_02_p2_m.txt" "$E2E_TMP/t4_02_p2_m.ready" "$stop_m"

    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" \
    JUMPUP_STEER_LOG="$tdir/multi_steer.log" \
    JUMPUP_STEER_POLICY="10.201.0.2:6881=${m0}:wan0;10.202.0.2:6882=${m1}:wan1;*=${m0}:wan0" \
    "$JUMPUP_STEER_PROBE" --mode leecher --torrent "$tdir/utp.torrent" --save-dir "$tdir/leech_multi" \
        --listen 10.201.0.2:6881,10.202.0.2:6882 --target 198.51.100.10:24101 --target 198.51.100.11:24102 \
        --enable-tcp 0 --enable-utp 1 --enable-dht 0 --timeout-sec 20 --json >"$tdir/utp_multi.json"

    e2e_stop_probes "$stop_m" "$p0_m" "$p1_m" "$p2_m"
    python3 - "$tdir/utp_multi.json" "$tdir/s1/payload.bin" "$tdir/leech_multi/payload.bin" \
        "$tdir/multi_steer.log" "$m0" "$m1" <<'PY'
import hashlib, json, re, sys
j = json.load(open(sys.argv[1], encoding="utf-8"))
src_b = open(sys.argv[2], "rb").read()
dst_b = open(sys.argv[3], "rb").read()
log_txt = open(sys.argv[4], encoding="utf-8").read()
m0, m1 = int(sys.argv[5], 16), int(sys.argv[6], 16)

assert j.get("ok") is True, j
assert j.get("utp_stream_set_option_noop") is True, j
assert j.get("bytes_downloaded", 0) >= 524288, j
ls = set(j.get("listen_succeeded", []))
assert "10.201.0.2:6881 (utp)" in ls, f"Missing wan0 uTP listen socket in {ls}"
assert "10.202.0.2:6882 (utp)" in ls, f"Missing wan1 uTP listen socket in {ls}"
assert hashlib.sha256(src_b).digest() == hashlib.sha256(dst_b).digest(), "Phase 1 uTP SHA-256 mismatch"
assert re.search(rf'bind 10\.201\.0\.2:6881 -> mark={hex(m0)}\b.*iface=wan0\b', log_txt), log_txt
assert re.search(rf'bind 10\.202\.0\.2:6882 -> mark={hex(m1)}\b.*iface=wan1\b', log_txt), log_txt
PY

    local u0_m u1_m
    u0_m="$(e2e_probe_get_field "$E2E_TMP/t4_02_p0_m.txt" ipv4_udp)"
    u1_m="$(e2e_probe_get_field "$E2E_TMP/t4_02_p1_m.txt" ipv4_udp)"
    (( u0_m + u1_m > 0 )) || { e2e_err "Expected Phase 1 (wan0+wan1) ipv4_udp > 0, got $u0_m + $u1_m"; return 1; }
    e2e_assert_probe_zero "$E2E_TMP/t4_02_p0_m.txt" ipv4_tcp
    e2e_assert_probe_zero "$E2E_TMP/t4_02_p1_m.txt" ipv4_tcp
    e2e_assert_probe_zero "$E2E_TMP/t4_02_p2_m.txt" total

    # Phase 2: Concurrent per-WAN dual-WAN uTP transfers (wan0 AND wan1)
    local stop_f="$E2E_TMP/t4_02.stop"
    local p0 p1 p2
    e2e_start_probe p0 wan0 "$E2E_TMP/t4_02_p0.txt" "$E2E_TMP/t4_02_p0.ready" "$stop_f"
    e2e_start_probe p1 wan1 "$E2E_TMP/t4_02_p1.txt" "$E2E_TMP/t4_02_p1.ready" "$stop_f"
    e2e_start_probe p2 wan2 "$E2E_TMP/t4_02_p2.txt" "$E2E_TMP/t4_02_p2.ready" "$stop_f"

    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" \
    JUMPUP_STEER_POLICY="10.201.0.2:16881=${m0}:wan0;*=${m0}:wan0" \
    "$JUMPUP_STEER_PROBE" --mode leecher --torrent "$tdir/utp.torrent" --save-dir "$tdir/leech0" \
        --listen 10.201.0.2:16881 --target 198.51.100.10:24101 \
        --enable-tcp 0 --enable-utp 1 --enable-dht 0 --timeout-sec 20 --json >"$tdir/utp0.json" &
    local lp0=$!
    e2e_ns_register_pid "$lp0"

    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" \
    JUMPUP_STEER_POLICY="10.202.0.2:16882=${m1}:wan1;*=${m1}:wan1" \
    "$JUMPUP_STEER_PROBE" --mode leecher --torrent "$tdir/utp.torrent" --save-dir "$tdir/leech1" \
        --listen 10.202.0.2:16882 --target 198.51.100.11:24102 \
        --enable-tcp 0 --enable-utp 1 --enable-dht 0 --timeout-sec 20 --json >"$tdir/utp1.json" &
    local lp1=$!
    e2e_ns_register_pid "$lp1"

    wait "$lp0"
    wait "$lp1"

    e2e_stop_probes "$stop_f" "$p0" "$p1" "$p2"
    python3 - "$tdir/utp0.json" "$tdir/utp1.json" "$tdir/s1/payload.bin" \
        "$tdir/leech0/payload.bin" "$tdir/leech1/payload.bin" <<'PY'
import hashlib, json, sys
j0 = json.load(open(sys.argv[1], encoding="utf-8"))
j1 = json.load(open(sys.argv[2], encoding="utf-8"))
src_h = hashlib.sha256(open(sys.argv[3], "rb").read()).digest()
h0 = hashlib.sha256(open(sys.argv[4], "rb").read()).digest()
h1 = hashlib.sha256(open(sys.argv[5], "rb").read()).digest()
assert j0.get("ok") is True and j0.get("bytes_downloaded", 0) >= 524288, j0
assert j1.get("ok") is True and j1.get("bytes_downloaded", 0) >= 524288, j1
assert h0 == src_h, "Phase 2 wan0 uTP payload SHA-256 mismatch"
assert h1 == src_h, "Phase 2 wan1 uTP payload SHA-256 mismatch"
PY
    e2e_assert_probe_positive "$E2E_TMP/t4_02_p0.txt" ipv4_udp
    e2e_assert_probe_positive "$E2E_TMP/t4_02_p1.txt" ipv4_udp
    e2e_assert_probe_zero "$E2E_TMP/t4_02_p0.txt" ipv4_tcp
    e2e_assert_probe_zero "$E2E_TMP/t4_02_p1.txt" ipv4_tcp
    e2e_assert_probe_zero "$E2E_TMP/t4_02_p2.txt" total

    e2e_route_cli teardown
    ! nft list table inet jumpup_antileak >/dev/null 2>&1
    ip -N -j rule show | python3 -c '
import json, sys
for r in json.load(sys.stdin):
    assert int(r.get("priority", 0)) in (0, 32766, 32767), f"Residual JumpUp rule: {r}"
'
}

test_T4_03() {
    e2e_in_netns _t4_03_inner
}
_t4_03_inner() {
    e2e_setup_3wan_peer_topology
    e2e_add_main_leak_default
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1
    e2e_route_cli sync-antileak --allow wan0,wan1 --deny wan2
    local m0 m1
    m0="$(e2e_mark_for_iface wan0)"
    m1="$(e2e_mark_for_iface wan1)"

    if command -v tc >/dev/null 2>&1; then
        e2e_gw_exec tc qdisc replace dev gw0 root fq maxrate 4mbit 2>/dev/null || true
        e2e_gw_exec tc qdisc replace dev gw1 root fq maxrate 8mbit 2>/dev/null || true
    fi

    local tdir="$E2E_TMP/t4_03_failover"
    mkdir -p "$tdir/s1" "$tdir/s2" "$tdir/leech"
    e2e_peer_exec "$JUMPUP_STEER_PROBE" --mode seeder --listen 198.51.100.10:24201 --payload-size 2097152 \
        --save-dir "$tdir/s1" --out-torrent "$tdir/fo.torrent" --enable-tcp 1 --enable-utp 0 --timeout-sec 30 >/dev/null &
    e2e_ns_register_pid $!
    local i=0
    while [[ ! -f "$tdir/fo.torrent" ]] && (( i < 100 )); do sleep 0.05; i=$((i+1)); done
    [[ -f "$tdir/fo.torrent" ]] || return 1
    cp "$tdir/s1/"* "$tdir/s2/" 2>/dev/null || true
    e2e_peer_exec "$JUMPUP_STEER_PROBE" --mode seeder --listen 198.51.100.11:24202 --torrent "$tdir/fo.torrent" \
        --save-dir "$tdir/s2" --enable-tcp 1 --enable-utp 0 --timeout-sec 30 >/dev/null &
    e2e_ns_register_pid $!
    i=0
    while { ! e2e_peer_exec ss -tln | grep -q ":24201" || ! e2e_peer_exec ss -tln | grep -q ":24202"; } && (( i < 50 )); do
        sleep 0.05
        i=$((i+1))
    done

    local stop_post="$E2E_TMP/t4_03_post.stop"
    local p2
    e2e_start_probe p2 wan2 "$E2E_TMP/t4_03_p2.txt" "$E2E_TMP/t4_03_p2.ready" "$stop_post"

    local rx0_before rx0_now
    rx0_before="$(ip -s link show dev wan0 | awk '/RX:/{getline; print $1}')"

    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" \
    JUMPUP_STEER_POLICY="198.51.100.10:24201=${m0}:wan0;198.51.100.11:24202=${m1}:wan1" \
    "$JUMPUP_STEER_PROBE" --mode leecher --torrent "$tdir/fo.torrent" --save-dir "$tdir/leech" \
        --listen 10.201.0.2:6881,10.202.0.2:6882 --target 198.51.100.10:24201 --target 198.51.100.11:24202 \
        --enable-tcp 1 --enable-utp 0 --enable-dht 0 --timeout-sec 25 --json >"$tdir/fo.json" &
    local leech_pid=$!
    e2e_ns_register_pid "$leech_pid"

    i=0
    while (( i < 100 )); do
        rx0_now="$(ip -s link show dev wan0 | awk '/RX:/{getline; print $1}')"
        if (( rx0_now > rx0_before + 1024 )); then
            break
        fi
        if ! kill -0 "$leech_pid" 2>/dev/null; then
            break
        fi
        sleep 0.02
        i=$((i+1))
    done
    kill -0 "$leech_pid" 2>/dev/null || { e2e_err "Leecher exited before mid-download wan0 disable"; return 1; }

    e2e_route_cli disable --iface wan0
    local p0_after
    e2e_start_probe p0_after wan0 "$E2E_TMP/t4_03_p0_after.txt" "$E2E_TMP/t4_03_p0_after.ready" "$stop_post"

    wait "$leech_pid"
    e2e_stop_probes "$stop_post" "$p2" "$p0_after"
    python3 - "$tdir/fo.json" "$tdir/s1" "$tdir/leech" <<'PY'
import hashlib, json, pathlib, sys
data = json.load(open(sys.argv[1], encoding="utf-8"))
assert data.get("ok") is True, f"Failover download failed: {data}"
assert data.get("bytes_downloaded", 0) >= 2097152, f"Expected bytes_downloaded >= 2097152, got {data}"
src_files = list(pathlib.Path(sys.argv[2]).iterdir())
dst_files = list(pathlib.Path(sys.argv[3]).iterdir())
assert len(src_files) == 1 and len(dst_files) == 1, (src_files, dst_files)
src_bytes = src_files[0].read_bytes()
dst_bytes = dst_files[0].read_bytes()
assert len(dst_bytes) == 2097152, f"Expected 2097152 file bytes, got {len(dst_bytes)}"
assert hashlib.sha256(src_bytes).digest() == hashlib.sha256(dst_bytes).digest(), "Downloaded payload SHA-256 mismatch"
PY
    e2e_assert_probe_zero "$E2E_TMP/t4_03_p0_after.txt" total
    e2e_assert_probe_zero "$E2E_TMP/t4_03_p2.txt" total
}

test_T4_04() {
    e2e_in_netns _t4_04_inner
}
_t4_04_inner() {
    e2e_setup_3wan_topology
    e2e_add_main_leak_default
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 --ipv6-cidr fd00:201::2/64 --ipv6-gateway fd00:201::1
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1 --ipv6-cidr fd00:202::2/64 --ipv6-gateway fd00:202::1
    e2e_route_cli sync-antileak --uid 0 --allow wan0,wan1 --deny wan2 --strict-unmarked
    local m0
    m0="$(e2e_mark_for_iface wan0)"
    e2e_gw_exec python3 -c '
import http.server, socketserver
class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200); self.end_headers(); self.wfile.write(b"d8:intervali60e5:peers0:e")
    def log_message(self, *a): pass
socketserver.TCPServer(("198.51.100.10", 24301), H).handle_request()
' &
    e2e_ns_register_pid $!
    sleep 0.1
    local stop_f="$E2E_TMP/t4_04.stop"
    local p0 p2
    e2e_start_probe p0 wan0 "$E2E_TMP/t4_04_p0.txt" "$E2E_TMP/t4_04_p0.ready" "$stop_f"
    e2e_start_probe p2 wan2 "$E2E_TMP/t4_04_p2.txt" "$E2E_TMP/t4_04_p2.ready" "$stop_f"
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" JUMPUP_STEER_POLICY="10.201.0.2:6881=${m0}:wan0;*=${m0}:wan0" \
        "$JUMPUP_STEER_PROBE" --mode tracker-dht --listen 10.201.0.2:6881 \
        --tracker-url "http://198.51.100.10:24301/announce" --dht-node 198.51.100.10:16889 --enable-dht 1 --timeout-sec 3 >/dev/null || true
    e2e_stop_probes "$stop_f" "$p0" "$p2"
    e2e_assert_probe_positive "$E2E_TMP/t4_04_p0.txt" total
    e2e_assert_probe_zero "$E2E_TMP/t4_04_p2.txt" total
}

test_T4_05() {
    e2e_in_netns _t4_05_inner
}
_t4_05_inner() {
    e2e_setup_3wan_topology
    ip route replace 10.201.0.0/24 dev wan0 table 100 protocol static
    ip rule add from 10.201.0.2/32 table 100 priority 12000 protocol static
    nft -f - <<'EOF'
table inet host_fw {
    chain input { type filter hook input priority filter; policy accept; counter accept; }
}
EOF
    # Stale JumpUp crash state
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 --table 1008
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_gw_exec python3 -c '
import socket
s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("198.51.100.10", 24401)); s.listen(2)
c, _ = s.accept(); c.sendall(b"OK"); c.close(); s.close()
' &
    e2e_ns_register_pid $!
    sleep 0.1
    local m0
    m0="$(e2e_mark_for_iface wan0)"
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" JUMPUP_STEER_POLICY="198.51.100.10:24401=${m0}:wan0" \
        "$JUMPUP_STEER_PROBE" --mode tcp-client --target 198.51.100.10:24401 --timeout-sec 3 >/dev/null
    e2e_route_cli teardown
    nft list table inet host_fw >/dev/null
    ip -N -j rule show | grep -q '"table":"100"'
    ! nft list table inet jumpup_antileak >/dev/null 2>&1
}

test_T4_06() {
    test_T2_F05_05
    test_T2_F06_01
}

test_T4_07() {
    test_T1_F02_01
    test_T1_F13_01
    test_T1_F13_02
    test_T1_F13_03
    test_T1_F13_04
    test_T2_F13_01
    test_T2_F13_02
    test_T2_F13_03
    test_T2_F14_04
}

test_T4_08() {
    test_T1_F14_01
    test_T1_F14_02
    test_T1_F14_03
    test_T1_F14_04
    test_T1_F14_05
    test_T2_F14_01
    test_T2_F14_02
    test_T2_F14_03
    test_T2_F14_05
}
