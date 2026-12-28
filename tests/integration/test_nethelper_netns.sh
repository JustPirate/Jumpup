#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$SCRIPT_DIR/../.." && pwd)"

TMP_DIR=""
GW_PID=""
PEER_PID=""
NETHELPER_PID=""
JUMPUP_PID=""
declare -a BG_PIDS=()

cleanup_inner() {
    local rc=$?
    local pid f
    local -a pids=("${JUMPUP_PID:-}" "${NETHELPER_PID:-}" "${BG_PIDS[@]:-}" "${PEER_PID:-}" "${GW_PID:-}")
    if [[ -n "${TMP_DIR:-}" && -d "${TMP_DIR}" ]]; then
        for f in "${TMP_DIR}"/*.pid; do
            [[ -r "$f" ]] || continue
            pid="$(cat "$f" 2>/dev/null || true)"
            [[ -n "$pid" ]] && pids+=("$pid")
        done
    fi
    for pid in "${pids[@]}"; do
        if [[ -n "$pid" ]] && kill -0 "$pid" 2>/dev/null; then
            kill "$pid" 2>/dev/null || true
        fi
    done
    sleep 0.05
    for pid in "${pids[@]}"; do
        if [[ -n "$pid" ]]; then
            if kill -0 "$pid" 2>/dev/null; then
                kill -9 "$pid" 2>/dev/null || true
            fi
            wait "$pid" 2>/dev/null || true
        fi
    done
    return "$rc"
}

cleanup_outer() {
    local rc=$?
    if [[ -n "${TMP_DIR:-}" && -d "${TMP_DIR}" ]]; then
        rm -rf -- "$TMP_DIR"
    fi
    return "$rc"
}

log() {
    printf '[test_nethelper_netns] %s\n' "$*"
}

fail() {
    printf '[test_nethelper_netns:ERROR] %s\n' "$*" >&2
    exit 1
}

find_exec_in_dir() {
    local dir="$1"
    local name="$2"
    local candidate
    for candidate in \
        "$dir/$name" \
        "$dir/bin/$name" \
        "$dir/src/tools/$name" \
        "$dir/tools/$name"; do
        if [[ -x "$candidate" && ! -d "$candidate" ]]; then
            printf '%s\n' "$candidate"
            return 0
        fi
    done
    return 1
}

find_lib_in_dir() {
    local dir="$1"
    local name="$2"
    local candidate
    for candidate in \
        "$dir/$name" \
        "$dir/lib/$name" \
        "$dir/src/steer/$name" \
        "$dir/steer/$name"; do
        if [[ -f "$candidate" && -r "$candidate" ]]; then
            printf '%s\n' "$candidate"
            return 0
        fi
    done
    return 1
}

discover_or_build_targets() {
    local jumpup_bin="${JUMPUP_BIN:-}"
    local nethelper_bin="${JUMPUP_NETHELPER_BIN:-}"
    local steer_shim="${JUMPUP_STEER_SHIM:-}"

    if [[ -n "$jumpup_bin" ]] && { [[ ! -x "$jumpup_bin" ]] || [[ -d "$jumpup_bin" ]]; }; then
        fail "JUMPUP_BIN is set but not executable: $jumpup_bin"
    fi
    if [[ -n "$nethelper_bin" ]] && { [[ ! -x "$nethelper_bin" ]] || [[ -d "$nethelper_bin" ]]; }; then
        fail "JUMPUP_NETHELPER_BIN is set but not executable: $nethelper_bin"
    fi
    if [[ -n "$steer_shim" ]] && { [[ ! -f "$steer_shim" ]] || [[ ! -r "$steer_shim" ]]; }; then
        fail "JUMPUP_STEER_SHIM is set but not readable: $steer_shim"
    fi

    local explicit_build="${JUMPUP_BUILD_DIR:-${E2E_BUILD_DIR:-${BUILD_DIR:-}}}"
    if [[ -n "$explicit_build" ]]; then
        if [[ ! -d "$explicit_build" ]]; then
            fail "Explicit build directory does not exist: $explicit_build"
        fi
        [[ -n "$jumpup_bin" ]] || jumpup_bin="$(find_exec_in_dir "$explicit_build" jumpup || true)"
        [[ -n "$nethelper_bin" ]] || nethelper_bin="$(find_exec_in_dir "$explicit_build" jumpup-nethelper || true)"
        [[ -n "$steer_shim" ]] || steer_shim="$(find_lib_in_dir "$explicit_build" libjumpup_steer.so || true)"
        [[ -n "$jumpup_bin" ]] || fail "jumpup not found under explicit build directory: $explicit_build"
        [[ -n "$nethelper_bin" ]] || fail "jumpup-nethelper not found under explicit build directory: $explicit_build"
        [[ -n "$steer_shim" ]] || fail "libjumpup_steer.so not found under explicit build directory: $explicit_build"
        printf '%s\n%s\n%s\n' "$jumpup_bin" "$nethelper_bin" "$steer_shim"
        return 0
    fi

    local d
    shopt -s nullglob
    for d in \
        "$REPO_ROOT/build" \
        "$REPO_ROOT"/build/* \
        "$REPO_ROOT"/build-* \
        "$REPO_ROOT"/cmake-build-*; do
        [[ -d "$d" ]] || continue
        [[ -n "$jumpup_bin" ]] || jumpup_bin="$(find_exec_in_dir "$d" jumpup || true)"
        [[ -n "$nethelper_bin" ]] || nethelper_bin="$(find_exec_in_dir "$d" jumpup-nethelper || true)"
        [[ -n "$steer_shim" ]] || steer_shim="$(find_lib_in_dir "$d" libjumpup_steer.so || true)"
    done
    shopt -u nullglob

    if [[ -z "$jumpup_bin" || -z "$nethelper_bin" || -z "$steer_shim" ]]; then
        if command -v cmake >/dev/null 2>&1; then
            local cm_dir="$TMP_DIR/cmake_build"
            mkdir -p "$cm_dir"
            chmod 700 "$cm_dir"
            local gen_args=()
            if command -v ninja >/dev/null 2>&1; then
                gen_args=(-G Ninja)
            fi
            log "Building jumpup, jumpup-nethelper, jumpup_steer in temporary CMake dir: $cm_dir" >&2
            cmake -S "$REPO_ROOT" -B "$cm_dir" "${gen_args[@]}" \
                -DJUMPUP_ENABLE_ENGINE=ON -DJUMPUP_BUILD_TESTS=OFF >/dev/null
            cmake --build "$cm_dir" --target jumpup jumpup-nethelper jumpup_steer >/dev/null
            [[ -n "$jumpup_bin" ]] || jumpup_bin="$(find_exec_in_dir "$cm_dir" jumpup || true)"
            [[ -n "$nethelper_bin" ]] || nethelper_bin="$(find_exec_in_dir "$cm_dir" jumpup-nethelper || true)"
            [[ -n "$steer_shim" ]] || steer_shim="$(find_lib_in_dir "$cm_dir" libjumpup_steer.so || true)"
        fi
    fi

    [[ -n "$jumpup_bin" ]] || fail "Could not locate or build jumpup"
    [[ -n "$nethelper_bin" ]] || fail "Could not locate or build jumpup-nethelper"
    [[ -n "$steer_shim" ]] || fail "Could not locate or build libjumpup_steer.so"

    printf '%s\n%s\n%s\n' "$jumpup_bin" "$nethelper_bin" "$steer_shim"
}

gw_exec() {
    nsenter -n -t "$GW_PID" "$@"
}

peer_exec() {
    nsenter -n -t "$PEER_PID" "$@"
}

verify_binary_linking_and_symbols() {
    local jumpup_bin="$1"
    local steer_shim="$2"

    log "Step 1: Verifying libjumpup_steer.so exported symbol hygiene"
    local nm_out
    nm_out="$(nm -D --defined-only "$steer_shim")"
    python3 - "$nm_out" <<'PY'
import sys
t_syms = set()
for line in sys.argv[1].splitlines():
    parts = line.split()
    if len(parts) >= 3 and parts[1] == "T":
        t_syms.add(parts[2])
expected = {
    "bind",
    "close",
    "connect",
    "getaddrinfo",
    "jumpup_steer_bridge_clear_callback",
    "jumpup_steer_bridge_set_callback",
    "sendmsg",
    "sendto",
    "setsockopt",
}
assert t_syms == expected, f"Expected exported T symbols {expected}, got {t_syms}"
PY

    log "Step 2: Verifying jumpup dynamic linkage (NEEDED libjumpup_steer.so & RPATH/RUNPATH)"
    local dyn_out
    dyn_out="$(readelf -d "$jumpup_bin")"
    python3 - "$dyn_out" <<'PY'
import re, sys
txt = sys.argv[1]
assert re.search(r'\(NEEDED\).*\[libjumpup_steer\.so\]', txt), f"Missing NEEDED libjumpup_steer.so:\n{txt}"
assert re.search(r'\((RPATH|RUNPATH)\)', txt), f"Missing RPATH/RUNPATH on jumpup:\n{txt}"
PY
}

verify_socket_permissions_and_rejection() {
    local nethelper_bin="$1"
    local work_dir="$2"

    log "Step 2b: Verifying jumpup-nethelper default restricted socket mode and non-member rejection"
    local sec_dir="$work_dir/sec_check"
    mkdir -p "$sec_dir"
    chmod 0755 "$sec_dir"
    local sec_sock="$sec_dir/default.sock"
    local sec_log="$sec_dir/helper.log"

    "$nethelper_bin" --socket "$sec_sock" --idle-exit-sec 15 </dev/null >"$sec_log" 2>&1 &
    local sec_pid=$!

    local tries=0
    while [[ ! -S "$sec_sock" ]] && (( tries < 100 )); do
        if ! kill -0 "$sec_pid" 2>/dev/null; then
            cat "$sec_log" >&2 || true
            fail "jumpup-nethelper exited prematurely during Step 2b"
        fi
        sleep 0.05
        tries=$((tries + 1))
    done
    [[ -S "$sec_sock" ]] || fail "jumpup-nethelper socket did not appear at $sec_sock"

    local mode
    mode="$(stat -c '%a' "$sec_sock")"
    if [[ "$mode" == "666" ]]; then
        kill -TERM "$sec_pid" 2>/dev/null || true
        wait "$sec_pid" 2>/dev/null || true
        fail "Socket $sec_sock unexpectedly has world-writable mode 0666"
    fi
    if [[ "$mode" != "660" && "$mode" != "600" ]]; then
        kill -TERM "$sec_pid" 2>/dev/null || true
        wait "$sec_pid" 2>/dev/null || true
        fail "Expected socket mode 660 or 600, got $mode"
    fi

    if [[ "$(id -u)" -ne 0 ]]; then
        if ! id -nG | tr ' ' '\n' | grep -qx "jumpup"; then
            python3 - "$sec_sock" <<'PY'
import errno, json, socket, sys

sock_path = sys.argv[1]
s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
s.settimeout(3.0)
try:
    s.connect(sock_path)
except PermissionError as e:
    assert e.errno in (errno.EACCES, errno.EPERM), e
    sys.exit(0)

s.sendall(b'{"id":1,"op":"ping","params":{}}\n')
chunks = []
while True:
    data = s.recv(4096)
    if not data:
        break
    chunks.append(data)
    if b"\n" in data:
        break
s.close()
line = b"".join(chunks).split(b"\n", 1)[0].decode("utf-8")
resp = json.loads(line)
assert resp.get("ok") is False, f"Expected unauthorized client rejection, got {resp}"
assert resp.get("error", {}).get("errno") == errno.EPERM, f"Expected EPERM, got {resp}"
PY
        else
            log "Note: invoking user is already a member of 'jumpup'; skipping host non-member client probe"
        fi
    else
        # Running as real root: probe as unprivileged uid/gid 65534
        if command -v setpriv >/dev/null 2>&1; then
            setpriv --reuid 65534 --regid 65534 --clear-groups python3 - "$sec_sock" <<'PY'
import errno, json, socket, sys

sock_path = sys.argv[1]
s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
s.settimeout(3.0)
try:
    s.connect(sock_path)
except PermissionError as e:
    assert e.errno in (errno.EACCES, errno.EPERM), e
    sys.exit(0)

s.sendall(b'{"id":1,"op":"ping","params":{}}\n')
data = s.recv(4096)
s.close()
resp = json.loads(data.split(b"\n", 1)[0].decode("utf-8"))
assert resp.get("ok") is False and resp.get("error", {}).get("errno") == errno.EPERM, resp
PY
        fi
    fi

    kill -TERM "$sec_pid" 2>/dev/null || true
    wait "$sec_pid" 2>/dev/null || true
    rm -rf -- "$sec_dir"
}

run_inner_tests() {
    local jumpup_bin="$1"
    local nethelper_bin="$2"
    local work_dir="$3"
    trap cleanup_inner EXIT INT TERM

    ip link set lo up

    unshare -n sleep 300 >/dev/null 2>&1 </dev/null &
    GW_PID=$!

    local self_ns gw_ns="" tries=0
    self_ns="$(readlink /proc/self/ns/net)"
    while (( tries < 100 )); do
        if [[ -e "/proc/$GW_PID/ns/net" ]]; then
            gw_ns="$(readlink "/proc/$GW_PID/ns/net" 2>/dev/null || true)"
            if [[ -n "$gw_ns" && "$gw_ns" != "$self_ns" ]]; then
                break
            fi
        fi
        sleep 0.02
        tries=$((tries + 1))
    done
    [[ -n "$gw_ns" && "$gw_ns" != "$self_ns" ]] || fail "Failed to initialize child gateway netns"

    unshare -n sleep 300 >/dev/null 2>&1 </dev/null &
    PEER_PID=$!

    local peer_ns=""
    tries=0
    while (( tries < 100 )); do
        if [[ -e "/proc/$PEER_PID/ns/net" ]]; then
            peer_ns="$(readlink "/proc/$PEER_PID/ns/net" 2>/dev/null || true)"
            if [[ -n "$peer_ns" && "$peer_ns" != "$self_ns" && "$peer_ns" != "$gw_ns" ]]; then
                break
            fi
        fi
        sleep 0.02
        tries=$((tries + 1))
    done
    [[ -n "$peer_ns" && "$peer_ns" != "$self_ns" && "$peer_ns" != "$gw_ns" ]] || fail "Failed to initialize child peer netns"

    ip link add wan0 type veth peer name gw0
    ip link add wan1 type veth peer name gw1
    ip link add wan2 type veth peer name gw2

    ip link set gw0 netns "$GW_PID"
    ip link set gw1 netns "$GW_PID"
    ip link set gw2 netns "$GW_PID"

    sysctl -qw \
        net.ipv6.conf.wan0.accept_dad=0 \
        net.ipv6.conf.wan1.accept_dad=0 \
        net.ipv6.conf.wan2.accept_dad=0 \
        net.ipv4.conf.all.rp_filter=0

    ip addr add 10.201.0.2/24 dev wan0
    ip link set wan0 up
    ip addr add 10.202.0.2/24 dev wan1
    ip link set wan1 up
    ip addr add 10.203.0.2/24 dev wan2
    ip link set wan2 up

    gw_exec ip link set lo up
    gw_exec sysctl -qw \
        net.ipv6.conf.gw0.accept_dad=0 \
        net.ipv6.conf.gw1.accept_dad=0 \
        net.ipv6.conf.gw2.accept_dad=0 \
        net.ipv4.ip_forward=1 \
        net.ipv4.conf.all.rp_filter=0 \
        net.ipv4.conf.gw0.rp_filter=0 \
        net.ipv4.conf.gw1.rp_filter=0 \
        net.ipv4.conf.gw2.rp_filter=0

    gw_exec ip addr add 10.201.0.1/24 dev gw0
    gw_exec ip link set gw0 up
    gw_exec ip addr add 10.202.0.1/24 dev gw1
    gw_exec ip link set gw1 up
    gw_exec ip addr add 10.203.0.1/24 dev gw2
    gw_exec ip link set gw2 up

    gw_exec ip link add gw_core type veth peer name peer0
    gw_exec ip link set peer0 netns "$PEER_PID"
    gw_exec sysctl -qw net.ipv6.conf.gw_core.accept_dad=0 net.ipv4.conf.gw_core.rp_filter=0
    gw_exec ip addr add 198.51.100.1/24 dev gw_core
    gw_exec ip link set gw_core up

    peer_exec ip link set lo up
    peer_exec sysctl -qw net.ipv6.conf.peer0.accept_dad=0 net.ipv4.conf.all.rp_filter=0 net.ipv4.conf.peer0.rp_filter=0
    peer_exec ip addr add 198.51.100.10/24 dev peer0
    peer_exec ip addr add 198.51.100.11/24 dev peer0
    peer_exec ip link set peer0 up
    peer_exec ip route replace default via 198.51.100.1 dev peer0

    # Per-WAN gateway routes + wan2 main-table default leak trap (metric 10 < 201/202)
    ip route replace default via 10.203.0.1 dev wan2 metric 10
    ip route append default via 10.201.0.1 dev wan0 metric 201
    ip route append default via 10.202.0.1 dev wan1 metric 202

    # Start HTTP health/tracker, UDP tracker, DHT KRPC responder, and TCP + uTP seeders inside PEER_PID
    local probe_ready="$work_dir/probe.ready"
    local peer_pidfile="$work_dir/peer_services.pid"
    local peer_log="$work_dir/peer_services.log"
    local peer_script="$work_dir/peer_services.py"
    local seed_dir="$work_dir/seed"
    mkdir -p "$seed_dir/tcp" "$seed_dir/utp"
    cat >"$peer_script" <<'PY'
import hashlib
import http.server
import os
import socket
import socketserver
import struct
import sys
import threading
import time
import urllib.parse

import libtorrent as lt

ready_file, pid_file, seed_dir, work_dir = sys.argv[1:5]
with open(pid_file, "w", encoding="utf-8") as fh:
    fh.write(f"{os.getpid()}\n")

tcp_payload = os.path.join(seed_dir, "tcp", "tcp_payload.bin")
utp_payload = os.path.join(seed_dir, "utp", "utp_payload.bin")
with open(tcp_payload, "wb") as fh:
    fh.write((b"JUMPUP-TCP-PAYLOAD-" * 14000)[:262144])
with open(utp_payload, "wb") as fh:
    fh.write((b"JUMPUP-UTP-PAYLOAD-" * 14000)[:262144])

def make_torrent(payload_path, tracker_url, out_torrent_path):
    fs = lt.list_files(payload_path)
    ct = lt.create_torrent(fs, flags=lt.create_torrent.v1_only)
    ct.add_tracker(tracker_url)
    lt.set_piece_hashes(ct, os.path.dirname(payload_path))
    raw = lt.bencode(ct.generate())
    with open(out_torrent_path, "wb") as fh:
        fh.write(raw)
    ti = lt.torrent_info(raw)
    return ti, ti.info_hashes().v1.to_bytes()

tcp_ti, tcp_ih = make_torrent(
    tcp_payload, "http://198.51.100.10:25080/announce", os.path.join(work_dir, "tcp.torrent")
)
utp_ti, utp_ih = make_torrent(
    utp_payload, "udp://198.51.100.10:25081/announce", os.path.join(work_dir, "utp.torrent")
)

peer_map = {
    tcp_ih: ("198.51.100.10", 25001),
    utp_ih: ("198.51.100.11", 25002),
}

def make_seeder(bind_ip, port, enable_tcp, enable_utp, ti, save_dir):
    ses = lt.session({
        "listen_interfaces": f"{bind_ip}:{port}",
        "enable_incoming_tcp": enable_tcp,
        "enable_outgoing_tcp": enable_tcp,
        "enable_incoming_utp": enable_utp,
        "enable_outgoing_utp": enable_utp,
        "enable_dht": False,
        "enable_lsd": False,
        "enable_upnp": False,
        "enable_natpmp": False,
        "allow_multiple_connections_per_ip": True,
    })
    atp = lt.add_torrent_params()
    atp.ti = ti
    atp.save_path = save_dir
    atp.flags |= lt.torrent_flags.seed_mode
    h = ses.add_torrent(atp)
    return ses, h

tcp_ses, tcp_h = make_seeder("198.51.100.10", 25001, True, False, tcp_ti, os.path.join(seed_dir, "tcp"))
utp_ses, utp_h = make_seeder("198.51.100.11", 25002, False, True, utp_ti, os.path.join(seed_dir, "utp"))

log_lock = threading.Lock()
http_log = os.path.join(work_dir, "http_tracker_ips.log")
udp_log = os.path.join(work_dir, "udp_tracker_ips.log")
dht_log = os.path.join(work_dir, "dht_ips.log")

def append_ip(path, ip):
    if ip.startswith("198.51.100."):
        return
    with log_lock:
        with open(path, "a", encoding="utf-8") as fh:
            fh.write(ip + "\n")

class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        parsed = urllib.parse.urlsplit(self.path)
        if parsed.path.startswith("/announce"):
            append_ip(http_log, self.client_address[0])
            ih = b""
            for part in parsed.query.split("&"):
                if part.startswith("info_hash="):
                    ih = urllib.parse.unquote_to_bytes(part[len("info_hash="):])
                    break
            peers = b""
            if ih in peer_map:
                ip, port = peer_map[ih]
                peers = socket.inet_aton(ip) + struct.pack(">H", port)
            body = b"d8:intervali15e5:peers" + str(len(peers)).encode("ascii") + b":" + peers + b"e"
            self.send_response(200)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        self.send_response(200)
        self.send_header("Content-Length", "2")
        self.end_headers()
        self.wfile.write(b"ok")
    def log_message(self, *args):
        pass

class HttpServer(socketserver.ThreadingTCPServer):
    allow_reuse_address = True

http_srv = HttpServer(("198.51.100.10", 25080), Handler)
threading.Thread(target=http_srv.serve_forever, daemon=True).start()

udp_sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
udp_sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
udp_sock.bind(("198.51.100.10", 25081))

def udp_tracker_loop():
    conn_id = 0x1122334455667788
    while True:
        try:
            data, addr = udp_sock.recvfrom(4096)
        except OSError:
            break
        if len(data) < 16:
            continue
        _, action, tx_id = struct.unpack(">QII", data[:16])
        if action == 0:
            udp_sock.sendto(struct.pack(">IIQ", 0, tx_id, conn_id), addr)
        elif action == 1 and len(data) >= 98:
            append_ip(udp_log, addr[0])
            ih = data[16:36]
            peers = b""
            if ih in peer_map:
                ip, port = peer_map[ih]
                peers = socket.inet_aton(ip) + struct.pack(">H", port)
            resp = struct.pack(">IIIII", 1, tx_id, 15, 0, 1 if peers else 0) + peers
            udp_sock.sendto(resp, addr)

threading.Thread(target=udp_tracker_loop, daemon=True).start()

dht_sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
dht_sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
dht_sock.bind(("198.51.100.10", 25082))

def dht_loop():
    node_id = b"JUMPUP-DHT-NODE-0001"
    while True:
        try:
            data, addr = dht_sock.recvfrom(4096)
        except OSError:
            break
        try:
            msg = lt.bdecode(data)
        except Exception:
            continue
        if isinstance(msg, dict) and msg.get(b"y") == b"q":
            append_ip(dht_log, addr[0])
            t = msg.get(b"t", b"aa")
            reply = lt.bencode({b"t": t, b"y": b"r", b"r": {b"id": node_id, b"nodes": b""}})
            dht_sock.sendto(reply, addr)

threading.Thread(target=dht_loop, daemon=True).start()

with open(ready_file, "w", encoding="utf-8") as fh:
    fh.write("ready\n")

while True:
    time.sleep(1)
PY
    peer_exec python3 "$peer_script" "$probe_ready" "$peer_pidfile" "$seed_dir" "$work_dir" </dev/null >"$peer_log" 2>&1 &
    BG_PIDS+=("$!")

    tries=0
    while [[ ! -f "$probe_ready" ]] && (( tries < 100 )); do
        sleep 0.05
        tries=$((tries + 1))
    done
    if [[ ! -f "$probe_ready" ]]; then
        cat "$peer_log" >&2 || true
        fail "Probe HTTP target failed to become ready"
    fi

    local unpriv_dir="$work_dir/unpriv"
    local dl_dir="$unpriv_dir/downloads"
    local log_dir="$unpriv_dir/logs"
    local home_dir="$unpriv_dir/home"
    local cfg_home="$unpriv_dir/xdg_cfg"
    local state_home="$unpriv_dir/xdg_state"
    local data_home="$unpriv_dir/xdg_data"
    local cfg_path="$unpriv_dir/config.toml"
    local sock_path="$unpriv_dir/nethelper.sock"
    local helper_log="$work_dir/nethelper.log"
    mkdir -p "$dl_dir" "$log_dir" "$home_dir" "$cfg_home" "$state_home" "$data_home"
    chmod 0777 "$unpriv_dir" "$dl_dir" "$log_dir" "$home_dir" "$cfg_home" "$state_home" "$data_home"

    log "Step 3: Starting jumpup-nethelper inside isolated netns with CAP_NET_ADMIN"
    "$nethelper_bin" --socket "$sock_path" --idle-exit-sec 30 --allow-uid 0 --allow-uid 65534 </dev/null >"$helper_log" 2>&1 &
    NETHELPER_PID=$!

    tries=0
    while [[ ! -S "$sock_path" ]] && (( tries < 100 )); do
        if ! kill -0 "$NETHELPER_PID" 2>/dev/null; then
            cat "$helper_log" >&2 || true
            fail "jumpup-nethelper exited prematurely"
        fi
        sleep 0.05
        tries=$((tries + 1))
    done
    [[ -S "$sock_path" ]] || fail "jumpup-nethelper socket did not appear at $sock_path"

    local inner_mode
    inner_mode="$(stat -c '%a' "$sock_path")"
    [[ "$inner_mode" == "660" || "$inner_mode" == "600" ]] || fail "Expected restricted helper socket mode (660/600), got $inner_mode"
    # Allow nested unshare -U (overflowuid=65534) client to connect in test harness
    chmod 0666 "$sock_path"

    cat >"$cfg_path" <<EOF
[general]
save_dir = "$dl_dir"
log_dir = "$log_dir"
listen_port = 16881
enable_tcp = true
enable_utp = true
enable_dht = true
dht_bootstrap_nodes = ["198.51.100.10:25082"]

[ui]
bind = "127.0.0.1"
port = 18991

[health]
probe_targets = ["198.51.100.10:25080"]
probe_interval_ms = 250
probe_timeout_ms = 500

[scheduler]
warmup_duration_sec = 1

[interfaces.wan0]
enabled = true

[interfaces.wan1]
enabled = true

[interfaces.wan2]
enabled = false
EOF
    chmod 0644 "$cfg_path"

    log "Step 4: Launching unprivileged jumpup (uid=65534/no-caps) without LD_PRELOAD"
    local jumpup_log="$work_dir/jumpup.log"
    local -a unpriv_prefix=()
    if unshare -U true 2>/dev/null; then
        unpriv_prefix=(unshare -U)
    elif command -v setpriv >/dev/null 2>&1 &&
         setpriv --bounding-set=-all --inh-caps=-all --ambient-caps=-all true 2>/dev/null; then
        unpriv_prefix=(setpriv --bounding-set=-all --inh-caps=-all --ambient-caps=-all)
    elif command -v capsh >/dev/null 2>&1 &&
         capsh --drop=cap_net_admin -- -c true 2>/dev/null; then
        unpriv_prefix=(capsh --drop=cap_net_admin --)
    else
        log "Warning: neither unshare -U, setpriv, nor capsh could drop caps; relying on --nethelper-sock"
    fi

    env -u LD_PRELOAD \
        HOME="$home_dir" \
        XDG_CONFIG_HOME="$cfg_home" \
        XDG_STATE_HOME="$state_home" \
        XDG_DATA_HOME="$data_home" \
        JUMPUP_STEER_LOG="$unpriv_dir/steer.log" \
        "${unpriv_prefix[@]}" \
        "$jumpup_bin" \
        --non-interactive \
        --no-pkexec \
        --nethelper-sock "$sock_path" \
        --config "$cfg_path" \
        --ui-bind 127.0.0.1 \
        --ui-port 18991 </dev/null >"$jumpup_log" 2>&1 &
    JUMPUP_PID=$!

    local ifaces_json=""
    local ready_ok=0
    tries=0
    while (( tries < 120 )); do
        if ! kill -0 "$JUMPUP_PID" 2>/dev/null; then
            cat "$jumpup_log" >&2 || true
            cat "$helper_log" >&2 || true
            fail "jumpup exited prematurely"
        fi
        ifaces_json="$(python3 - <<'PY' 2>/dev/null || true
import urllib.request
with urllib.request.urlopen("http://127.0.0.1:18991/api/v1/interfaces", timeout=1) as r:
    print(r.read().decode("utf-8"))
PY
)"
        if [[ -n "$ifaces_json" ]] &&
           nft list table inet jumpup_antileak >/dev/null 2>&1 &&
           ip -N -j rule show | grep -q '"protocol":208\|"protocol":"208"'; then
            ready_ok="$(python3 - "$ifaces_json" <<'PY' 2>/dev/null || echo 0
import json, sys
data = json.loads(sys.argv[1])
ifaces = {x["ifname"]: x for x in data.get("interfaces", [])}
if (ifaces.get("wan0", {}).get("state") == "UP_HEALTHY" and
    ifaces.get("wan1", {}).get("state") == "UP_HEALTHY"):
    print(1)
else:
    print(0)
PY
)"
            if [[ "$ready_ok" == "1" ]]; then
                break
            fi
        fi
        sleep 0.1
        tries=$((tries + 1))
    done

    if [[ "$ready_ok" != "1" ]]; then
        printf 'ifaces_json=%s\n' "$ifaces_json" >&2
        cat "$jumpup_log" >&2 || true
        cat "$helper_log" >&2 || true
        ip -N -j rule show >&2 || true
        nft list table inet jumpup_antileak >&2 || true
        fail "Timed out waiting for jumpup + jumpup-nethelper to program PBR + nftables + UP_HEALTHY WANs"
    fi

    log "Step 5: Verifying unprivileged jumpup caps, ip rule, and nftables jumpup_antileak"
    if (( ${#unpriv_prefix[@]} > 0 )) && [[ -r "/proc/$JUMPUP_PID/status" ]]; then
        local cap_eff
        cap_eff="$(awk '/^CapEff:/ {print $2}' "/proc/$JUMPUP_PID/status" 2>/dev/null || true)"
        if [[ -n "$cap_eff" && "$cap_eff" != "0000000000000000" ]]; then
            fail "Expected jumpup CapEff=0000000000000000, got $cap_eff"
        fi
    fi
    if grep -q "Operation not permitted" "$jumpup_log"; then
        cat "$jumpup_log" >&2 || true
        fail "Unexpected Operation not permitted in unprivileged jumpup log"
    fi
    local nft_dump
    nft_dump="$(nft list table inet jumpup_antileak)"
    python3 - "$nft_dump" "$(ip -N -j rule show)" <<'PY'
import json, re, sys
nft_txt = sys.argv[1]
rules = json.loads(sys.argv[2])
assert "table inet jumpup_antileak" in nft_txt, nft_txt
assert re.search(r'oifname\s+"wan2".*\bdrop\b', nft_txt), f"Expected wan2 anti-leak drop in nftables:\n{nft_txt}"
proto_rules = [r for r in rules if str(r.get("protocol")) == "208"]
assert len(proto_rules) >= 2, f"Expected >= 2 proto 208 ip rules, got {rules}"
PY

    log "Step 6: Verifying unprivileged TCP, uTP, HTTP tracker, UDP tracker, and DHT packet flow without LD_PRELOAD"
    local link_before link_after
    link_before="$(ip -s -j link show)"

    local engine_check
    engine_check="$(python3 - "$work_dir/tcp.torrent" <<'PY'
import base64, json, sys, urllib.error, urllib.request

with open(sys.argv[1], "rb") as fh:
    b64 = base64.b64encode(fh.read()).decode("ascii")
req = urllib.request.Request(
    "http://127.0.0.1:18991/api/v1/torrents",
    data=json.dumps({"torrent_base64": b64}).encode("utf-8"),
    headers={"Content-Type": "application/json"},
    method="POST",
)
try:
    with urllib.request.urlopen(req, timeout=5) as resp:
        print("ADDED" if resp.status in (200, 201) else f"ERR:{resp.status}")
except urllib.error.HTTPError as e:
    if e.code == 501:
        print("NO_ENGINE")
    else:
        print(f"ERR:{e.code}:{e.read().decode('utf-8', 'replace')}")
PY
)"
    if [[ "$engine_check" == "NO_ENGINE" ]]; then
        log "Engine disabled in jumpup binary; skipping live torrent/tracker/DHT transfer step"
    else
        [[ "$engine_check" == "ADDED" ]] || fail "Failed to add tcp.torrent via UI API: $engine_check"

        local tcp_ok=0
        tries=0
        while (( tries < 100 )); do
            tcp_ok="$(python3 - <<'PY' 2>/dev/null || echo 0
import json, urllib.request
with urllib.request.urlopen("http://127.0.0.1:18991/api/v1/torrents", timeout=2) as r:
    data = json.loads(r.read().decode("utf-8"))
done = [t for t in data.get("torrents", []) if t.get("name") == "tcp_payload.bin" and t.get("verified_bytes", 0) >= 262144 and t.get("progress", 0.0) >= 0.999]
print(1 if done else 0)
PY
)"
            if [[ "$tcp_ok" == "1" ]]; then
                break
            fi
            sleep 0.1
            tries=$((tries + 1))
        done
        [[ "$tcp_ok" == "1" ]] || fail "Timed out waiting for unprivileged TCP torrent download"

        # Switch engine to uTP-only dynamically and add utp.torrent (UDP tracker + uTP seeder)
        local utp_add_check
        utp_add_check="$(python3 - "$work_dir/utp.torrent" <<'PY'
import base64, json, sys, urllib.error, urllib.request

sreq = urllib.request.Request(
    "http://127.0.0.1:18991/api/v1/settings",
    data=json.dumps({"enable_tcp": False, "enable_utp": True}).encode("utf-8"),
    headers={"Content-Type": "application/json"},
    method="POST",
)
with urllib.request.urlopen(sreq, timeout=5) as sresp:
    if sresp.status != 200:
        print(f"SETTINGS_ERR:{sresp.status}")
        sys.exit(0)

with open(sys.argv[1], "rb") as fh:
    b64 = base64.b64encode(fh.read()).decode("ascii")
treq = urllib.request.Request(
    "http://127.0.0.1:18991/api/v1/torrents",
    data=json.dumps({"torrent_base64": b64}).encode("utf-8"),
    headers={"Content-Type": "application/json"},
    method="POST",
)
with urllib.request.urlopen(treq, timeout=5) as tresp:
    print("ADDED" if tresp.status in (200, 201) else f"ERR:{tresp.status}")
PY
)"
        [[ "$utp_add_check" == "ADDED" ]] || fail "Failed to switch to uTP and add utp.torrent: $utp_add_check"

        local xfer_ok=0
        tries=0
        while (( tries < 100 )); do
            xfer_ok="$(python3 - "$work_dir" <<'PY' 2>/dev/null || echo 0
import json, os, sys, urllib.request
work_dir = sys.argv[1]
with urllib.request.urlopen("http://127.0.0.1:18991/api/v1/torrents", timeout=2) as r:
    data = json.loads(r.read().decode("utf-8"))
tors = data.get("torrents", [])
done = [t for t in tors if t.get("verified_bytes", 0) >= 262144 and t.get("progress", 0.0) >= 0.999]
if (len(done) >= 2 and
    os.path.exists(os.path.join(work_dir, "http_tracker_ips.log")) and
    os.path.exists(os.path.join(work_dir, "udp_tracker_ips.log")) and
    os.path.exists(os.path.join(work_dir, "dht_ips.log"))):
    print(1)
else:
    print(0)
PY
)"
            if [[ "$xfer_ok" == "1" ]]; then
                break
            fi
            sleep 0.1
            tries=$((tries + 1))
        done

        if [[ "$xfer_ok" != "1" ]]; then
            curl -fsS http://127.0.0.1:18991/api/v1/torrents >&2 || true
            printf '\nhttp_log:\n' >&2; cat "$work_dir/http_tracker_ips.log" >&2 || true
            printf '\nudp_log:\n' >&2; cat "$work_dir/udp_tracker_ips.log" >&2 || true
            printf '\ndht_log:\n' >&2; cat "$work_dir/dht_ips.log" >&2 || true
            printf '\nsteer_log_tail:\n' >&2; tail -n 60 "$unpriv_dir/steer.log" >&2 || true
            cat "$jumpup_log" >&2 || true
            cat "$peer_log" >&2 || true
            fail "Timed out waiting for unprivileged TCP + uTP + HTTP/UDP tracker + DHT flow"
        fi

        link_after="$(ip -s -j link show)"

        python3 - "$work_dir" "$dl_dir" "$seed_dir" "$unpriv_dir/steer.log" "$link_before" "$link_after" <<'PY'
import hashlib, json, os, sys

work_dir, dl_dir, seed_dir, steer_log_path = sys.argv[1:5]
before = {d["ifname"]: d["stats64"] for d in json.loads(sys.argv[5])}
after = {d["ifname"]: d["stats64"] for d in json.loads(sys.argv[6])}

for name, sub in (("tcp_payload.bin", "tcp"), ("utp_payload.bin", "utp")):
    src = open(os.path.join(seed_dir, sub, name), "rb").read()
    dst = open(os.path.join(dl_dir, name), "rb").read()
    assert hashlib.sha256(src).digest() == hashlib.sha256(dst).digest(), f"SHA-256 mismatch for {name}"

allowed_src_ips = {"10.201.0.2", "10.202.0.2"}
for proto_name, fname in (
    ("HTTP tracker", "http_tracker_ips.log"),
    ("UDP tracker", "udp_tracker_ips.log"),
    ("DHT", "dht_ips.log"),
):
    ips = {line.strip() for line in open(os.path.join(work_dir, fname), encoding="utf-8") if line.strip()}
    assert ips, f"No {proto_name} packets observed"
    assert ips.issubset(allowed_src_ips), f"Unexpected/leaked source IPs for {proto_name}: {ips}"

steer_txt = open(steer_log_path, encoding="utf-8").read()
assert "mode=bind" in steer_txt, f"Expected SteerMode::Bind in steer log:\n{steer_txt[:500]}"

wan0_tx = after["wan0"]["tx"]["packets"] - before["wan0"]["tx"]["packets"]
wan0_rx = after["wan0"]["rx"]["packets"] - before["wan0"]["rx"]["packets"]
wan1_tx = after["wan1"]["tx"]["packets"] - before["wan1"]["tx"]["packets"]
wan1_rx = after["wan1"]["rx"]["packets"] - before["wan1"]["rx"]["packets"]
wan2_tx = after["wan2"]["tx"]["packets"] - before["wan2"]["tx"]["packets"]

assert (wan0_tx + wan1_tx) > 0 and (wan0_rx + wan1_rx) > 0, (
    f"Expected positive steered traffic on wan0/wan1, got wan0=({wan0_tx},{wan0_rx}) wan1=({wan1_tx},{wan1_rx})"
)
assert wan2_tx == 0, f"LEAK on wan2 during unprivileged multi-protocol flow: tx_packets_delta={wan2_tx}"
PY
    fi

    log "Step 7: Stopping unprivileged jumpup and verifying automatic nethelper teardown"
    kill -TERM "$JUMPUP_PID"
    wait "$JUMPUP_PID" || true
    JUMPUP_PID=""

    local teardown_ok=0
    tries=0
    while (( tries < 80 )); do
        if ! nft list table inet jumpup_antileak >/dev/null 2>&1; then
            local rem_rules
            rem_rules="$(ip -N -j rule show | python3 -c 'import json,sys; print(sum(1 for r in json.load(sys.stdin) if str(r.get("protocol")) == "208"))')"
            if [[ "$rem_rules" == "0" ]]; then
                teardown_ok=1
                break
            fi
        fi
        sleep 0.05
        tries=$((tries + 1))
    done

    if [[ "$teardown_ok" != "1" ]]; then
        ip -N -j rule show >&2 || true
        nft list table inet jumpup_antileak >&2 || true
        fail "jumpup-nethelper did not cleanly tear down ip rules and nftables table on daemon exit"
    fi

    if kill -0 "$NETHELPER_PID" 2>/dev/null; then
        kill -TERM "$NETHELPER_PID" 2>/dev/null || true
        wait "$NETHELPER_PID" 2>/dev/null || true
    fi
    NETHELPER_PID=""

    log "Step 8: Verifying jumpup-nethelper EADDRINUSE protection and startup crash-recovery cleanup"
    local live_sock="$unpriv_dir/nethelper_live.sock"
    local fresh_sock="$unpriv_dir/nethelper_fresh.sock"
    local live_log="$work_dir/nethelper_live.log"
    local probe_log="$work_dir/nethelper_probe.log"
    local fresh_log="$work_dir/nethelper_fresh.log"

    "$nethelper_bin" --socket "$live_sock" --idle-exit-sec 30 </dev/null >"$live_log" 2>&1 &
    NETHELPER_PID=$!

    tries=0
    while [[ ! -S "$live_sock" ]] && (( tries < 100 )); do
        if ! kill -0 "$NETHELPER_PID" 2>/dev/null; then
            cat "$live_log" >&2 || true
            fail "Live jumpup-nethelper exited prematurely during Step 8"
        fi
        sleep 0.05
        tries=$((tries + 1))
    done
    [[ -S "$live_sock" ]] || fail "Live jumpup-nethelper socket did not appear at $live_sock"

    # Seed simulated active JumpUp state while live instance holds <live_sock>.
    nft add table inet jumpup_antileak
    nft add chain inet jumpup_antileak output '{ type filter hook output priority 0; policy accept; }'
    nft add rule inet jumpup_antileak output oifname "wan2" drop
    ip rule add fwmark 0x1099 table 1099 proto 208 priority 10099
    ip rule add from 10.203.0.2/32 table 1099 proto 208 priority 15099
    ip route add 10.203.0.0/24 dev wan2 table 1099 proto 208

    # Starting a second instance on <live_sock> must fail (EADDRINUSE) without
    # tearing down the live instance's nftables table or proto-208 rules/routes.
    local probe_rc=0
    "$nethelper_bin" --socket "$live_sock" </dev/null >"$probe_log" 2>&1 || probe_rc=$?
    [[ "$probe_rc" -ne 0 ]] || fail "Second jumpup-nethelper on live socket $live_sock unexpectedly succeeded"
    if ! grep -q "another jumpup-nethelper is already listening" "$probe_log"; then
        cat "$probe_log" >&2 || true
        fail "Second jumpup-nethelper did not report EADDRINUSE ('another jumpup-nethelper is already listening')"
    fi
    kill -0 "$NETHELPER_PID" 2>/dev/null || fail "Live jumpup-nethelper died during EADDRINUSE probe"
    nft list table inet jumpup_antileak | grep -Eq 'oifname\s+"wan2".*\bdrop\b' || \
        fail "EADDRINUSE probe tore down live table inet jumpup_antileak"
    python3 - "$(ip -N -j rule show)" "$(ip -N -j route show table all)" <<'PY'
import json, sys
rules = [r for r in json.loads(sys.argv[1]) if str(r.get("protocol")) == "208"]
routes = [r for r in json.loads(sys.argv[2]) if str(r.get("protocol")) == "208"]
assert len(rules) >= 2, f"Live proto-208 rules missing after EADDRINUSE probe: {rules}"
assert len(routes) >= 1, f"Live proto-208 routes missing after EADDRINUSE probe: {routes}"
PY

    # Simulate unclean crash (SIGKILL) leaving stale nftables + proto-208 state.
    kill -KILL "$NETHELPER_PID"
    wait "$NETHELPER_PID" 2>/dev/null || true
    NETHELPER_PID=""

    nft list table inet jumpup_antileak | grep -Eq 'oifname\s+"wan2".*\bdrop\b' || \
        fail "Expected simulated stale table inet jumpup_antileak after SIGKILL"

    # Start fresh jumpup-nethelper on <fresh_sock> and verify BEFORE any client
    # connects that stale table inet jumpup_antileak and proto-208 rules/routes are removed.
    "$nethelper_bin" --socket "$fresh_sock" --idle-exit-sec 30 </dev/null >"$fresh_log" 2>&1 &
    NETHELPER_PID=$!

    local recovery_ready=0
    tries=0
    while (( tries < 100 )); do
        if ! kill -0 "$NETHELPER_PID" 2>/dev/null; then
            cat "$fresh_log" >&2 || true
            fail "Fresh jumpup-nethelper exited prematurely during crash-recovery check"
        fi
        if [[ -S "$fresh_sock" ]] && grep -q "Startup crash-recovery cleanup completed" "$fresh_log" 2>/dev/null; then
            recovery_ready=1
            break
        fi
        sleep 0.05
        tries=$((tries + 1))
    done
    if [[ "$recovery_ready" != "1" ]]; then
        cat "$fresh_log" >&2 || true
        fail "Timed out waiting for fresh jumpup-nethelper startup crash-recovery cleanup"
    fi

    if nft list table inet jumpup_antileak >/dev/null 2>&1; then
        nft list table inet jumpup_antileak >&2 || true
        fail "Stale table inet jumpup_antileak remained after jumpup-nethelper startup recovery"
    fi
    python3 - "$(ip -N -j rule show)" "$(ip -N -j route show table all)" <<'PY'
import json, sys
rules = [r for r in json.loads(sys.argv[1]) if str(r.get("protocol")) == "208"]
routes = [r for r in json.loads(sys.argv[2]) if str(r.get("protocol")) == "208"]
assert len(rules) == 0, f"Stale proto-208 ip rules remained after startup recovery: {rules}"
assert len(routes) == 0, f"Stale proto-208 ip routes remained after startup recovery: {routes}"
PY

    if kill -0 "$NETHELPER_PID" 2>/dev/null; then
        kill -TERM "$NETHELPER_PID" 2>/dev/null || true
        wait "$NETHELPER_PID" 2>/dev/null || true
    fi
    NETHELPER_PID=""
    rm -f -- "$live_sock"

    log "All isolated netns privilege-separation assertions PASSED"
}

if [[ "${1:-}" == "--inner" ]]; then
    shift
    run_inner_tests "$@"
    exit 0
fi

main() {
    local tool
    for tool in unshare nsenter ip nft ss sysctl python3 readelf nm; do
        command -v "$tool" >/dev/null 2>&1 || fail "Missing required tool: $tool"
    done

    local base_tmp="${JUMPUP_NETHELPER_TEST_TMP:-${TMPDIR:-/tmp}}"
    TMP_DIR="$(mktemp -d "${base_tmp%/}/jumpup_nethelper_netns.XXXXXX")"
    chmod 711 "$TMP_DIR"
    trap cleanup_outer EXIT INT TERM

    local discovered jumpup_bin nethelper_bin steer_shim
    discovered="$(discover_or_build_targets)"
    {
        IFS= read -r jumpup_bin
        IFS= read -r nethelper_bin
        IFS= read -r steer_shim
    } <<<"$discovered"

    log "Using jumpup: $jumpup_bin"
    log "Using jumpup-nethelper: $nethelper_bin"
    log "Using libjumpup_steer.so: $steer_shim"

    verify_binary_linking_and_symbols "$jumpup_bin" "$steer_shim"
    verify_socket_permissions_and_rejection "$nethelper_bin" "$TMP_DIR"

    if ! unshare -Urn true 2>/dev/null; then
        log "SKIP: unshare -Urn is not permitted in this environment"
        exit 0
    fi

    local host_rules_before host_links_before host_rules_after host_links_after
    host_rules_before="$(ip -N -j rule show)"
    host_links_before="$(ip -o link show)"

    unshare -Urn bash "$0" --inner "$jumpup_bin" "$nethelper_bin" "$TMP_DIR"

    host_rules_after="$(ip -N -j rule show)"
    host_links_after="$(ip -o link show)"

    [[ "$host_rules_before" == "$host_rules_after" ]] || fail "Host ip rules changed!"
    if [[ "$host_links_before" != "$host_links_after" ]]; then
        if grep -E -q ': (wan[0-2]|gw[0-2]|gw_core|peer0)(@|:)' <<<"$host_links_after"; then
            fail "Test network interface leaked onto host!"
        fi
        log "Note: unrelated host link attributes changed during test (e.g. Wi-Fi state); no test interfaces leaked"
    fi

    log "Host namespace invariance verified (zero state leakage)"
}

main "$@"
