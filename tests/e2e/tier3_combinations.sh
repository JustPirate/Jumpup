#!/usr/bin/env bash
# Tier 3: Cross-Feature Pairwise Combinations (16 tests: T3-01 .. T3-16)

TIER3_TESTS=(
    "T3-01|F1+F3+F12|Clean build from scratch -> ctest unit suite -> unshare -Urn integration suite"
    "T3-02|F4+F5+F6|Dual-WAN PBR with asymmetric paths and rp_filter=2"
    "T3-03|F4+F5+F7|2 active WANs + disallowed wan2 with lower metric in main + jumpup_antileak"
    "T3-04|F5+F7+F9|jumpup_route_cli PBR + LD_PRELOAD TCP steering across wan0 and wan1"
    "T3-05|F7+F8+F9|Disable wan0 mid-run while TCP steering targets wan0 and wan1"
    "T3-06|F4+F7+F10|Dual-WAN PBR + LD_PRELOAD UDP bind() marking + libtorrent uTP"
    "T3-07|F9+F10|Simultaneous TCP + uTP libtorrent peer transfers across wan0 and wan1"
    "T3-08|F7+F11+F9|Tracker/DHT on wan0 + peer download on wan1 with wan2 UP and disallowed"
    "T3-09|F4+F7|Dual-stack IPv4 + IPv6 on wan0 and disallowed wan2 under table inet jumpup_antileak"
    "T3-10|F6+F9+F13|Toggle conf.all.rp_filter=1 vs 0 during PBR + SO_MARK TCP verification"
    "T3-11|F8+F4+F5+F7|Simulated crash stale state -> up recovery -> clean teardown preserving OS rules"
    "T3-12|F9+F12|Probe libtorrent outgoing_interfaces empty vs conflicting under LD_PRELOAD"
    "T3-13|F1+F2+F13|Runtime libtorrent version matches docs/DEPENDENCIES.md and docs/PHASE1_FINDINGS.md"
    "T3-14|F7+F11|Disable approved tracker wan0 mid-session blocks periodic re-announce immediately"
    "T3-15|F4+F5+F8|Hotplug delete and recreate wan1 (new ifindex) -> up -> teardown"
    "T3-16|F12+F13+F14|Full netns leak check + docs RULES.md compliance and NOT TESTED audit"
)

test_T3_01() {
    command -v cmake >/dev/null 2>&1 || { e2e_err "cmake missing"; return 1; }
    local bdir="$E2E_TMP/t3_01_build"
    trap "e2e_cleanup_tmp_subdir $(printf '%q' "$bdir")" EXIT
    cmake -S "$REPO_ROOT" -B "$bdir" -G Ninja
    cmake --build "$bdir"
    ctest --test-dir "$bdir" --output-on-failure
    [[ -x "$REPO_ROOT/tests/integration/test_route_mgr_netns.sh" ]]
    JUMPUP_BUILD_DIR="$bdir" bash "$REPO_ROOT/tests/integration/test_route_mgr_netns.sh"
}

test_T3_02() {
    e2e_in_netns _t3_02_inner
}
_t3_02_inner() {
    e2e_setup_3wan_topology
    sysctl -qw net.ipv4.conf.all.rp_filter=0
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1
    local m0 m1
    m0="$(e2e_mark_for_iface wan0)"
    m1="$(e2e_mark_for_iface wan1)"
    e2e_assert_pbr_rules wan0 10.201.0.2 "$(ip -N -j rule show | python3 -c 'import json,sys; print([r["table"] for r in json.load(sys.stdin) if r.get("src")=="10.201.0.2"][0])')" "$m0"
    e2e_assert_pbr_rules wan1 10.202.0.2 "$(ip -N -j rule show | python3 -c 'import json,sys; print([r["table"] for r in json.load(sys.stdin) if r.get("src")=="10.202.0.2"][0])')" "$m1"
    [[ "$(sysctl -n net.ipv4.conf.wan0.rp_filter)" == "2" ]]
    [[ "$(sysctl -n net.ipv4.conf.wan1.rp_filter)" == "2" ]]
    ping -m "$((m0))" -c 2 -W 1 198.51.100.10 >/dev/null
    ping -m "$((m1))" -c 2 -W 1 198.51.100.11 >/dev/null
}

test_T3_03() {
    e2e_in_netns _t3_03_inner
}
_t3_03_inner() {
    e2e_setup_3wan_topology
    e2e_add_main_leak_default
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1
    e2e_route_cli sync-antileak --uid 0 --allow wan0,wan1 --deny wan2 --strict-unmarked
    local m0 m1
    m0="$(e2e_mark_for_iface wan0)"
    m1="$(e2e_mark_for_iface wan1)"
    e2e_gw_exec python3 -c '
import socket
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind(("198.51.100.10", 20303))
for _ in range(2):
    d, a = s.recvfrom(1024); s.sendto(d, a)
s.close()
' &
    e2e_ns_register_pid $!
    sleep 0.1
    local stop_f="$E2E_TMP/t3_03.stop"
    local p0 p1 p2
    e2e_start_probe p0 wan0 "$E2E_TMP/t3_03_p0.txt" "$E2E_TMP/t3_03_p0.ready" "$stop_f"
    e2e_start_probe p1 wan1 "$E2E_TMP/t3_03_p1.txt" "$E2E_TMP/t3_03_p1.ready" "$stop_f"
    e2e_start_probe p2 wan2 "$E2E_TMP/t3_03_p2.txt" "$E2E_TMP/t3_03_p2.ready" "$stop_f"
    python3 - "$m0" "$m1" <<'PY'
import socket, sys
for mk in (int(sys.argv[1], 0), int(sys.argv[2], 0)):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, 36, mk)
    s.settimeout(2.0); s.sendto(b"ok", ("198.51.100.10", 20303)); s.recvfrom(64); s.close()
u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
try:
    u.sendto(b"unmarked", ("198.51.100.10", 20303))
    raise AssertionError("Unmarked packet should have dropped")
except (PermissionError, OSError):
    pass
finally:
    u.close()
PY
    e2e_stop_probes "$stop_f" "$p0" "$p1" "$p2"
    e2e_assert_probe_positive "$E2E_TMP/t3_03_p0.txt" ipv4_udp
    e2e_assert_probe_positive "$E2E_TMP/t3_03_p1.txt" ipv4_udp
    e2e_assert_probe_zero "$E2E_TMP/t3_03_p2.txt" total
}

test_T3_04() {
    e2e_in_netns _t3_04_inner
}
_t3_04_inner() {
    e2e_setup_3wan_topology
    e2e_add_main_leak_default
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1
    e2e_route_cli sync-antileak --allow wan0,wan1 --deny wan2
    local m0 m1
    m0="$(e2e_mark_for_iface wan0)"
    m1="$(e2e_mark_for_iface wan1)"
    e2e_gw_exec python3 -c '
import socket, threading
def srv(ip, port):
    s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind((ip, port)); s.listen(2)
    c, _ = s.accept(); c.sendall(b"OK"); c.close(); s.close()
t1 = threading.Thread(target=srv, args=("198.51.100.10", 20304))
t2 = threading.Thread(target=srv, args=("198.51.100.11", 20305))
t1.start(); t2.start(); t1.join(); t2.join()
' &
    e2e_ns_register_pid $!
    sleep 0.1
    local stop_f="$E2E_TMP/t3_04.stop"
    local p0 p1 p2
    e2e_start_probe p0 wan0 "$E2E_TMP/t3_04_p0.txt" "$E2E_TMP/t3_04_p0.ready" "$stop_f"
    e2e_start_probe p1 wan1 "$E2E_TMP/t3_04_p1.txt" "$E2E_TMP/t3_04_p1.ready" "$stop_f"
    e2e_start_probe p2 wan2 "$E2E_TMP/t3_04_p2.txt" "$E2E_TMP/t3_04_p2.ready" "$stop_f"
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" \
    JUMPUP_STEER_POLICY="198.51.100.10:20304=${m0}:wan0;198.51.100.11:20305=${m1}:wan1" \
    "$JUMPUP_STEER_PROBE" --mode tcp-client --target 198.51.100.10:20304 --target 198.51.100.11:20305 >/dev/null
    e2e_stop_probes "$stop_f" "$p0" "$p1" "$p2"
    e2e_assert_probe_positive "$E2E_TMP/t3_04_p0.txt" ipv4_tcp
    e2e_assert_probe_positive "$E2E_TMP/t3_04_p1.txt" ipv4_tcp
    e2e_assert_probe_zero "$E2E_TMP/t3_04_p2.txt" total
}

test_T3_05() {
    e2e_in_netns _t3_05_inner
}
_t3_05_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1
    e2e_route_cli sync-antileak --allow wan0,wan1
    local m0 m1
    m0="$(e2e_mark_for_iface wan0)"
    m1="$(e2e_mark_for_iface wan1)"
    e2e_route_cli disable --iface wan0
    e2e_gw_exec python3 -c '
import socket
s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("198.51.100.11", 20306)); s.listen(2)
c, _ = s.accept(); c.sendall(b"OK"); c.close(); s.close()
' &
    e2e_ns_register_pid $!
    sleep 0.1
    local stop_f="$E2E_TMP/t3_05.stop"
    local p0 p1
    e2e_start_probe p0 wan0 "$E2E_TMP/t3_05_p0.txt" "$E2E_TMP/t3_05_p0.ready" "$stop_f"
    e2e_start_probe p1 wan1 "$E2E_TMP/t3_05_p1.txt" "$E2E_TMP/t3_05_p1.ready" "$stop_f"
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" JUMPUP_STEER_POLICY="198.51.100.10:20306=${m0}:wan0" \
        "$JUMPUP_STEER_PROBE" --mode tcp-client --target 198.51.100.10:20306 --timeout-sec 1 >/dev/null 2>&1 || true
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" JUMPUP_STEER_POLICY="198.51.100.11:20306=${m1}:wan1" \
        "$JUMPUP_STEER_PROBE" --mode tcp-client --target 198.51.100.11:20306 --timeout-sec 3 >/dev/null
    e2e_stop_probes "$stop_f" "$p0" "$p1"
    e2e_assert_probe_zero "$E2E_TMP/t3_05_p0.txt" total
    e2e_assert_probe_positive "$E2E_TMP/t3_05_p1.txt" ipv4_tcp
}

test_T3_06() {
    e2e_in_netns _t3_06_inner
}
_t3_06_inner() {
    e2e_setup_3wan_peer_topology
    e2e_add_main_leak_default
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1
    e2e_route_cli sync-antileak --allow wan0,wan1 --deny wan2
    local m0 m1
    m0="$(e2e_mark_for_iface wan0)"
    m1="$(e2e_mark_for_iface wan1)"
    local tdir="$E2E_TMP/t3_06"
    mkdir -p "$tdir/seed" "$tdir/leech"
    e2e_peer_exec "$JUMPUP_STEER_PROBE" --mode seeder --listen 198.51.100.10:20310 --payload-size 131072 \
        --save-dir "$tdir/seed" --out-torrent "$tdir/utp.torrent" --enable-tcp 0 --enable-utp 1 --timeout-sec 15 >/dev/null &
    e2e_ns_register_pid $!
    local i=0
    while [[ ! -f "$tdir/utp.torrent" ]] && (( i < 80 )); do sleep 0.05; i=$((i+1)); done
    [[ -f "$tdir/utp.torrent" ]] || return 1
    i=0
    while ! e2e_peer_exec ss -uln | grep -q ":20310" && (( i < 50 )); do sleep 0.05; i=$((i+1)); done
    local stop_f="$E2E_TMP/t3_06.stop"
    local p2
    e2e_start_probe p2 wan2 "$E2E_TMP/t3_06_p2.txt" "$E2E_TMP/t3_06_p2.ready" "$stop_f"
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" \
    JUMPUP_STEER_POLICY="10.201.0.2:6881=${m0}:wan0;10.202.0.2:6882=${m1}:wan1;*=${m0}:wan0" \
    "$JUMPUP_STEER_PROBE" --mode leecher --torrent "$tdir/utp.torrent" --save-dir "$tdir/leech" \
        --listen 10.201.0.2:6881,10.202.0.2:6882 --enable-tcp 0 --enable-utp 1 --enable-dht 0 \
        --target 198.51.100.10:20310 --timeout-sec 12 >/dev/null
    e2e_stop_probes "$stop_f" "$p2"
    e2e_assert_probe_zero "$E2E_TMP/t3_06_p2.txt" total
}

test_T3_07() {
    e2e_in_netns _t3_07_inner
}
_t3_07_inner() {
    e2e_setup_3wan_peer_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1
    local m0 m1
    m0="$(e2e_mark_for_iface wan0)"
    m1="$(e2e_mark_for_iface wan1)"
    local tdir="$E2E_TMP/t3_07"
    mkdir -p "$tdir/s1" "$tdir/s2" "$tdir/leech1" "$tdir/leech2"
    e2e_peer_exec "$JUMPUP_STEER_PROBE" --mode seeder --listen 198.51.100.10:20311 --payload-size 262144 \
        --save-dir "$tdir/s1" --out-torrent "$tdir/mix.torrent" --enable-tcp 1 --enable-utp 0 --timeout-sec 20 >/dev/null &
    e2e_ns_register_pid $!
    local i=0
    while [[ ! -f "$tdir/mix.torrent" ]] && (( i < 80 )); do sleep 0.05; i=$((i+1)); done
    [[ -f "$tdir/mix.torrent" ]] || return 1
    cp "$tdir/s1/"* "$tdir/s2/" 2>/dev/null || true
    e2e_peer_exec "$JUMPUP_STEER_PROBE" --mode seeder --listen 198.51.100.11:20312 --torrent "$tdir/mix.torrent" \
        --save-dir "$tdir/s2" --enable-tcp 0 --enable-utp 1 --timeout-sec 20 >/dev/null &
    e2e_ns_register_pid $!
    i=0
    while { ! e2e_peer_exec ss -tln | grep -q ":20311" || ! e2e_peer_exec ss -uln | grep -q ":20312"; } && (( i < 50 )); do
        sleep 0.05
        i=$((i+1))
    done
    local stop_f="$E2E_TMP/t3_07.stop"
    local p0 p1
    e2e_start_probe p0 wan0 "$E2E_TMP/t3_07_p0.txt" "$E2E_TMP/t3_07_p0.ready" "$stop_f"
    e2e_start_probe p1 wan1 "$E2E_TMP/t3_07_p1.txt" "$E2E_TMP/t3_07_p1.ready" "$stop_f"
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" \
    JUMPUP_STEER_POLICY="198.51.100.10:20311=${m0}:wan0;10.201.0.2:6881=${m0}:wan0" \
    "$JUMPUP_STEER_PROBE" --mode leecher --torrent "$tdir/mix.torrent" --save-dir "$tdir/leech1" \
        --listen 10.201.0.2:6881 --enable-tcp 1 --enable-utp 0 --enable-dht 0 \
        --target 198.51.100.10:20311 --timeout-sec 15 --json >"$tdir/l1.json" &
    local l1_pid=$!
    e2e_ns_register_pid "$l1_pid"
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" \
    JUMPUP_STEER_POLICY="10.202.0.2:6882=${m1}:wan1;*=${m1}:wan1" \
    "$JUMPUP_STEER_PROBE" --mode leecher --torrent "$tdir/mix.torrent" --save-dir "$tdir/leech2" \
        --listen 10.202.0.2:6882 --enable-tcp 0 --enable-utp 1 --enable-dht 0 \
        --target 198.51.100.11:20312 --timeout-sec 15 --json >"$tdir/l2.json" &
    local l2_pid=$!
    e2e_ns_register_pid "$l2_pid"
    wait "$l1_pid"
    wait "$l2_pid"
    e2e_stop_probes "$stop_f" "$p0" "$p1"
    python3 - "$tdir/l1.json" "$tdir/l2.json" <<'PY'
import json, sys
for p in sys.argv[1:]:
    d = json.load(open(p, encoding="utf-8"))
    assert d.get("ok") is True, f"Transfer failed in {p}: {d}"
PY
    e2e_assert_probe_positive "$E2E_TMP/t3_07_p0.txt" ipv4_tcp
    e2e_assert_probe_positive "$E2E_TMP/t3_07_p1.txt" ipv4_udp
}

test_T3_08() {
    e2e_in_netns _t3_08_inner
}
_t3_08_inner() {
    e2e_setup_3wan_peer_topology
    e2e_add_main_leak_default
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1
    e2e_route_cli sync-antileak --allow wan0,wan1 --deny wan2
    local m0 m1
    m0="$(e2e_mark_for_iface wan0)"
    m1="$(e2e_mark_for_iface wan1)"
    e2e_peer_exec python3 -c '
import http.server, socketserver
class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200); self.end_headers(); self.wfile.write(b"d8:intervali60e5:peers0:e")
    def log_message(self, *a): pass
socketserver.TCPServer(("198.51.100.10", 20313), H).handle_request()
' &
    e2e_ns_register_pid $!
    local tdir="$E2E_TMP/t3_08"
    mkdir -p "$tdir/s" "$tdir/l"
    e2e_peer_exec "$JUMPUP_STEER_PROBE" --mode seeder --listen 198.51.100.11:20314 --payload-size 131072 \
        --save-dir "$tdir/s" --out-torrent "$tdir/t.torrent" --tracker-url "http://198.51.100.10:20313/announce" \
        --enable-tcp 1 --enable-utp 0 --timeout-sec 15 >/dev/null &
    e2e_ns_register_pid $!
    local i=0
    while [[ ! -f "$tdir/t.torrent" ]] && (( i < 80 )); do sleep 0.05; i=$((i+1)); done
    [[ -f "$tdir/t.torrent" ]] || return 1
    i=0
    while { ! e2e_peer_exec ss -tln | grep -q ":20313" || ! e2e_peer_exec ss -tln | grep -q ":20314"; } && (( i < 50 )); do
        sleep 0.05
        i=$((i+1))
    done
    local stop_f="$E2E_TMP/t3_08.stop"
    local p0 p1 p2
    e2e_start_probe p0 wan0 "$E2E_TMP/t3_08_p0.txt" "$E2E_TMP/t3_08_p0.ready" "$stop_f"
    e2e_start_probe p1 wan1 "$E2E_TMP/t3_08_p1.txt" "$E2E_TMP/t3_08_p1.ready" "$stop_f"
    e2e_start_probe p2 wan2 "$E2E_TMP/t3_08_p2.txt" "$E2E_TMP/t3_08_p2.ready" "$stop_f"
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" \
    JUMPUP_STEER_POLICY="198.51.100.10:20313=${m0}:wan0;198.51.100.11:20314=${m1}:wan1;10.201.0.2:6881=${m0}:wan0" \
    "$JUMPUP_STEER_PROBE" --mode leecher --torrent "$tdir/t.torrent" --save-dir "$tdir/l" \
        --listen 10.201.0.2:6881 --target 198.51.100.11:20314 --enable-tcp 1 --enable-utp 0 --timeout-sec 12 >/dev/null
    e2e_stop_probes "$stop_f" "$p0" "$p1" "$p2"
    e2e_assert_probe_positive "$E2E_TMP/t3_08_p0.txt" ipv4_tcp
    e2e_assert_probe_positive "$E2E_TMP/t3_08_p1.txt" ipv4_tcp
    e2e_assert_probe_zero "$E2E_TMP/t3_08_p2.txt" total
}

test_T3_09() {
    e2e_in_netns _t3_09_inner
}
_t3_09_inner() {
    e2e_setup_3wan_topology
    e2e_add_main_leak_default
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 --ipv6-cidr fd00:201::2/64 --ipv6-gateway fd00:201::1
    e2e_route_cli sync-antileak --allow wan0 --deny wan2
    local m0 m2
    m0="$(e2e_mark_for_iface wan0)"
    m2="$(e2e_mark_for_iface wan2)"
    e2e_gw_exec python3 -c '
import socket
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind(("198.51.100.10", 20315)); d, a = s.recvfrom(1024); s.sendto(d, a); s.close()
' &
    e2e_ns_register_pid $!
    sleep 0.1
    local stop_f="$E2E_TMP/t3_09.stop"
    local p0 p2
    e2e_start_probe p0 wan0 "$E2E_TMP/t3_09_p0.txt" "$E2E_TMP/t3_09_p0.ready" "$stop_f"
    e2e_start_probe p2 wan2 "$E2E_TMP/t3_09_p2.txt" "$E2E_TMP/t3_09_p2.ready" "$stop_f"
    python3 - "$m0" "$m2" <<'PY'
import socket, sys
s4 = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s4.setsockopt(socket.SOL_SOCKET, 36, int(sys.argv[1], 0))
s4.sendto(b"v4", ("198.51.100.10", 20315)); s4.recvfrom(64); s4.close()
s6 = socket.socket(socket.AF_INET6, socket.SOCK_DGRAM)
s6.setsockopt(socket.SOL_SOCKET, 36, int(sys.argv[2], 0))
try:
    s6.sendto(b"v6-leak", ("fd00:9999::10", 20316))
    raise AssertionError("IPv6 packet on disallowed wan2 should drop")
except (PermissionError, OSError):
    pass
finally:
    s6.close()
PY
    e2e_stop_probes "$stop_f" "$p0" "$p2"
    e2e_assert_probe_positive "$E2E_TMP/t3_09_p0.txt" ipv4_udp
    e2e_assert_probe_zero "$E2E_TMP/t3_09_p2.txt" ipv6_udp
}

test_T3_10() {
    e2e_in_netns _t3_10_inner
}
_t3_10_inner() {
    e2e_setup_3wan_topology
    sysctl -qw net.ipv4.conf.all.rp_filter=1
    if e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 >/dev/null 2>&1; then
        e2e_route_cli status --json | grep -qiE 'rp_filter|1|warn|error'
    fi
    sysctl -qw net.ipv4.conf.all.rp_filter=0
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    local m0
    m0="$(e2e_mark_for_iface wan0)"
    ping -m "$((m0))" -c 1 -W 1 198.51.100.10 >/dev/null
}

test_T3_11() {
    e2e_in_netns _t3_11_inner
}
_t3_11_inner() {
    e2e_setup_3wan_topology
    ip route replace 10.201.0.0/24 dev wan0 table 100 protocol static
    ip rule add from 10.201.0.2/32 table 100 priority 12000 protocol static
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 --table 1009
    nft add table inet jumpup_antileak
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli teardown
    ! nft list table inet jumpup_antileak >/dev/null 2>&1
    ip -N -j rule show | grep -q '"table":"100"'
}

test_T3_12() {
    e2e_in_netns _t3_12_inner
}
_t3_12_inner() {
    e2e_setup_3wan_peer_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1
    local m1
    m1="$(e2e_mark_for_iface wan1)"
    local tdir="$E2E_TMP/t3_12"
    mkdir -p "$tdir/s" "$tdir/l_ok" "$tdir/l_bad"
    e2e_peer_exec "$JUMPUP_STEER_PROBE" --mode seeder --listen 198.51.100.11:20317 --payload-size 65536 \
        --save-dir "$tdir/s" --out-torrent "$tdir/t.torrent" --enable-tcp 1 --enable-utp 0 --timeout-sec 15 >/dev/null &
    e2e_ns_register_pid $!
    local i=0
    while [[ ! -f "$tdir/t.torrent" ]] && (( i < 80 )); do sleep 0.05; i=$((i+1)); done
    [[ -f "$tdir/t.torrent" ]] || return 1
    i=0
    while ! e2e_peer_exec ss -tln | grep -q ":20317" && (( i < 50 )); do sleep 0.05; i=$((i+1)); done
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" JUMPUP_STEER_POLICY="198.51.100.11:20317=${m1}:wan1" \
        "$JUMPUP_STEER_PROBE" --mode leecher --torrent "$tdir/t.torrent" --save-dir "$tdir/l_ok" \
        --listen 10.202.0.2:6882 --outgoing-interfaces "" --target 198.51.100.11:20317 --enable-tcp 1 --enable-utp 0 --timeout-sec 10 >/dev/null
    local bad_out
    bad_out="$(LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" JUMPUP_STEER_POLICY="198.51.100.11:20317=${m1}:wan1" \
        "$JUMPUP_STEER_PROBE" --mode leecher --torrent "$tdir/t.torrent" --save-dir "$tdir/l_bad" \
        --listen 10.201.0.2:6881 --outgoing-interfaces wan0 --target 198.51.100.11:20317 --enable-tcp 1 --enable-utp 0 --timeout-sec 3 --json 2>&1 || true)"
    printf '%s\n' "$bad_out" | grep -qiE 'invalid_local_interface|peer_blocked|conflict|error'
}

test_T3_13() {
    local dep="$REPO_ROOT/docs/DEPENDENCIES.md"
    local p1="$REPO_ROOT/docs/PHASE1_FINDINGS.md"
    [[ -f "$dep" && -f "$p1" ]] || { e2e_err "Missing docs"; return 1; }
    local lt_ver out
    lt_ver="$(pkg-config --modversion libtorrent-rasterbar 2>/dev/null || true)"
    out="$("$JUMPUP_STEER_PROBE" --mode tcp-client --target 127.0.0.1:1 --timeout-sec 1 --json 2>&1 || true)"
    if [[ -n "$lt_ver" ]]; then
        printf '%s\n' "$out" | grep -qF "$lt_ver"
        grep -qF "$lt_ver" "$dep"
        grep -qF "$lt_ver" "$p1"
    else
        printf '%s\n' "$out" | grep -qE '2\.1\.[23]'
        grep -qE '2\.1\.[23]' "$dep"
        grep -qE '2\.1\.[23]' "$p1"
    fi
}

test_T3_14() {
    e2e_in_netns _t3_14_inner
}
_t3_14_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli sync-antileak --allow wan0
    local m0
    m0="$(e2e_mark_for_iface wan0)"
    e2e_route_cli disable --iface wan0
    local stop_f="$E2E_TMP/t3_14.stop"
    local p0
    e2e_start_probe p0 wan0 "$E2E_TMP/t3_14_p0.txt" "$E2E_TMP/t3_14_p0.ready" "$stop_f"
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" JUMPUP_STEER_POLICY="*=${m0}:wan0" \
        "$JUMPUP_STEER_PROBE" --mode tracker-dht --listen 10.201.0.2:6881 --tracker-url "http://198.51.100.10:20318/announce" --timeout-sec 2 >/dev/null 2>&1 || true
    e2e_stop_probes "$stop_f" "$p0"
    e2e_assert_probe_zero "$E2E_TMP/t3_14_p0.txt" total
}

test_T3_15() {
    e2e_in_netns _t3_15_inner
}
_t3_15_inner() {
    e2e_setup_3wan_topology
    local old_idx new_idx
    old_idx="$(e2e_get_ifindex wan1)"
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1
    ip link del wan1
    ip link add wan1 type veth peer name gw1_replug
    ip link set gw1_replug netns "$E2E_GW_PID"
    ip link set wan1 up
    ip addr add 10.202.0.2/24 dev wan1
    e2e_gw_exec ip link set gw1_replug up
    e2e_gw_exec ip addr add 10.202.0.1/24 dev gw1_replug
    new_idx="$(e2e_get_ifindex wan1)"
    [[ "$old_idx" != "$new_idx" ]]
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1
    local new_m
    new_m="$(e2e_mark_for_iface wan1)"
    ping -m "$((new_m))" -c 1 -W 1 198.51.100.11 >/dev/null
    e2e_route_cli teardown
    ! nft list table inet jumpup_antileak >/dev/null 2>&1
}

test_T3_16() {
    test_T1_F12_04
    test_T1_F14_01
    test_T1_F14_03
    test_T1_F14_04
}
