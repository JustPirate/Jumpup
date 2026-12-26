#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$SCRIPT_DIR/../.." && pwd)"

TMP_DIR=""
GW_PID=""
PEER_PID=""
declare -a BG_PIDS=()

cleanup_inner() {
    local rc=$?
    local pid
    for pid in "${BG_PIDS[@]:-}"; do
        if [[ -n "$pid" ]] && kill -0 "$pid" 2>/dev/null; then
            kill "$pid" 2>/dev/null || true
        fi
    done
    if [[ -n "${PEER_PID:-}" ]] && kill -0 "$PEER_PID" 2>/dev/null; then
        kill "$PEER_PID" 2>/dev/null || true
    fi
    if [[ -n "${GW_PID:-}" ]] && kill -0 "$GW_PID" 2>/dev/null; then
        kill "$GW_PID" 2>/dev/null || true
    fi
    sleep 0.05
    for pid in "${BG_PIDS[@]:-}"; do
        if [[ -n "$pid" ]] && kill -0 "$pid" 2>/dev/null; then
            kill -9 "$pid" 2>/dev/null || true
        fi
        wait "$pid" 2>/dev/null || true
    done
    if [[ -n "${PEER_PID:-}" ]]; then
        if kill -0 "$PEER_PID" 2>/dev/null; then
            kill -9 "$PEER_PID" 2>/dev/null || true
        fi
        wait "$PEER_PID" 2>/dev/null || true
    fi
    if [[ -n "${GW_PID:-}" ]]; then
        if kill -0 "$GW_PID" 2>/dev/null; then
            kill -9 "$GW_PID" 2>/dev/null || true
        fi
        wait "$GW_PID" 2>/dev/null || true
    fi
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
    printf '[test_libtorrent_steering] %s\n' "$*"
}

fail() {
    printf '[test_libtorrent_steering:ERROR] %s\n' "$*" >&2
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
    local route_cli="${JUMPUP_ROUTE_CLI:-}"
    local steer_probe="${JUMPUP_STEER_PROBE:-}"
    local steer_shim="${JUMPUP_STEER_SHIM:-}"

    if [[ -n "$route_cli" ]] && { [[ ! -x "$route_cli" ]] || [[ -d "$route_cli" ]]; }; then
        fail "JUMPUP_ROUTE_CLI is set but not executable: $route_cli"
    fi
    if [[ -n "$steer_probe" ]] && { [[ ! -x "$steer_probe" ]] || [[ -d "$steer_probe" ]]; }; then
        fail "JUMPUP_STEER_PROBE is set but not executable: $steer_probe"
    fi
    if [[ -n "$steer_shim" ]] && { [[ ! -f "$steer_shim" ]] || [[ ! -r "$steer_shim" ]]; }; then
        fail "JUMPUP_STEER_SHIM is set but not readable: $steer_shim"
    fi

    local explicit_build="${JUMPUP_BUILD_DIR:-${E2E_BUILD_DIR:-${BUILD_DIR:-}}}"
    if [[ -n "$explicit_build" ]]; then
        if [[ ! -d "$explicit_build" ]]; then
            fail "Explicit build directory does not exist: $explicit_build"
        fi
        [[ -n "$route_cli" ]] || route_cli="$(find_exec_in_dir "$explicit_build" jumpup_route_cli || true)"
        [[ -n "$steer_probe" ]] || steer_probe="$(find_exec_in_dir "$explicit_build" jumpup_steer_probe || true)"
        [[ -n "$steer_shim" ]] || steer_shim="$(find_lib_in_dir "$explicit_build" libjumpup_steer.so || true)"
        [[ -n "$route_cli" ]] || fail "jumpup_route_cli not found under explicit build directory: $explicit_build"
        [[ -n "$steer_probe" ]] || fail "jumpup_steer_probe not found under explicit build directory: $explicit_build"
        [[ -n "$steer_shim" ]] || fail "libjumpup_steer.so not found under explicit build directory: $explicit_build"
        printf '%s\n%s\n%s\n' "$route_cli" "$steer_probe" "$steer_shim"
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
        [[ -n "$route_cli" ]] || route_cli="$(find_exec_in_dir "$d" jumpup_route_cli || true)"
        [[ -n "$steer_probe" ]] || steer_probe="$(find_exec_in_dir "$d" jumpup_steer_probe || true)"
        [[ -n "$steer_shim" ]] || steer_shim="$(find_lib_in_dir "$d" libjumpup_steer.so || true)"
    done
    shopt -u nullglob

    if [[ -z "$route_cli" ]] && command -v jumpup_route_cli >/dev/null 2>&1; then
        route_cli="$(command -v jumpup_route_cli)"
    fi
    if [[ -z "$steer_probe" ]] && command -v jumpup_steer_probe >/dev/null 2>&1; then
        steer_probe="$(command -v jumpup_steer_probe)"
    fi

    if [[ -z "$route_cli" || -z "$steer_probe" || -z "$steer_shim" ]]; then
        if command -v cmake >/dev/null 2>&1; then
            local cm_dir="$TMP_DIR/cmake_build"
            mkdir -p "$cm_dir"
            chmod 700 "$cm_dir"
            local gen_args=()
            if command -v ninja >/dev/null 2>&1; then
                gen_args=(-G Ninja)
            fi
            log "Building jumpup_route_cli, jumpup_steer_probe, jumpup_steer in temporary CMake dir: $cm_dir" >&2
            cmake -S "$REPO_ROOT" -B "$cm_dir" "${gen_args[@]}" \
                -DJUMPUP_ENABLE_ENGINE=ON -DJUMPUP_BUILD_TESTS=OFF >/dev/null
            cmake --build "$cm_dir" --target jumpup_route_cli jumpup_steer_probe jumpup_steer >/dev/null
            [[ -n "$route_cli" ]] || route_cli="$(find_exec_in_dir "$cm_dir" jumpup_route_cli || true)"
            [[ -n "$steer_probe" ]] || steer_probe="$(find_exec_in_dir "$cm_dir" jumpup_steer_probe || true)"
            [[ -n "$steer_shim" ]] || steer_shim="$(find_lib_in_dir "$cm_dir" libjumpup_steer.so || true)"
        fi
    fi

    [[ -n "$route_cli" ]] || fail "Could not locate or build jumpup_route_cli"
    [[ -n "$steer_probe" ]] || fail "Could not locate or build jumpup_steer_probe"
    [[ -n "$steer_shim" ]] || fail "Could not locate or build libjumpup_steer.so"

    printf '%s\n%s\n%s\n' "$route_cli" "$steer_probe" "$steer_shim"
}

gw_exec() {
    nsenter -n -t "$GW_PID" "$@"
}

peer_exec() {
    nsenter -n -t "$PEER_PID" "$@"
}

link_stats_snapshot() {
    ip -s -j link show
}

run_inner_tests() {
    local route_cli="$1"
    local steer_probe="$2"
    local steer_shim="$3"
    local work_dir="$4"
    trap cleanup_inner EXIT INT TERM

    ip link set lo up

    # Spawn child GW_PID and behind-gateway PEER_PID namespaces
    unshare -n sleep 300 &
    GW_PID=$!

    local self_ns gw_ns tries=0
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
    [[ -n "${gw_ns:-}" && "$gw_ns" != "$self_ns" ]] || fail "Failed to initialize child gateway netns"

    unshare -n sleep 300 &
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
    [[ -n "${peer_ns:-}" && "$peer_ns" != "$self_ns" && "$peer_ns" != "$gw_ns" ]] || fail "Failed to initialize child peer netns"

    # Set up 3 client<->gateway veth pairs + gateway<->peer core veth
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
        net.ipv6.conf.wan0.router_solicitations=0 \
        net.ipv6.conf.wan1.router_solicitations=0 \
        net.ipv6.conf.wan2.router_solicitations=0 \
        net.ipv6.conf.wan0.accept_ra=0 \
        net.ipv6.conf.wan1.accept_ra=0 \
        net.ipv6.conf.wan2.accept_ra=0 \
        net.ipv6.conf.wan0.mldv1_unsolicited_report_interval=0 \
        net.ipv6.conf.wan1.mldv1_unsolicited_report_interval=0 \
        net.ipv6.conf.wan2.mldv1_unsolicited_report_interval=0 \
        net.ipv6.conf.wan0.mldv2_unsolicited_report_interval=0 \
        net.ipv6.conf.wan1.mldv2_unsolicited_report_interval=0 \
        net.ipv6.conf.wan2.mldv2_unsolicited_report_interval=0 \
        net.ipv4.conf.all.rp_filter=0

    ip addr add 10.201.0.2/24 dev wan0
    ip -6 addr add fd00:201::2/64 dev wan0 nodad
    ip link set wan0 up

    ip addr add 10.202.0.2/24 dev wan1
    ip -6 addr add fd00:202::2/64 dev wan1 nodad
    ip link set wan1 up

    ip addr add 10.203.0.2/24 dev wan2
    ip -6 addr add fd00:203::2/64 dev wan2 nodad
    ip link set wan2 up

    gw_exec ip link set lo up
    gw_exec sysctl -qw \
        net.ipv6.conf.gw0.accept_dad=0 \
        net.ipv6.conf.gw1.accept_dad=0 \
        net.ipv6.conf.gw2.accept_dad=0 \
        net.ipv4.ip_forward=1 \
        net.ipv6.conf.all.forwarding=1 \
        net.ipv4.conf.all.rp_filter=0 \
        net.ipv4.conf.gw0.rp_filter=0 \
        net.ipv4.conf.gw1.rp_filter=0 \
        net.ipv4.conf.gw2.rp_filter=0

    gw_exec ip addr add 10.201.0.1/24 dev gw0
    gw_exec ip -6 addr add fd00:201::1/64 dev gw0 nodad
    gw_exec ip link set gw0 up

    gw_exec ip addr add 10.202.0.1/24 dev gw1
    gw_exec ip -6 addr add fd00:202::1/64 dev gw1 nodad
    gw_exec ip link set gw1 up

    gw_exec ip addr add 10.203.0.1/24 dev gw2
    gw_exec ip -6 addr add fd00:203::1/64 dev gw2 nodad
    gw_exec ip link set gw2 up

    gw_exec ip link add gw_core type veth peer name peer0
    gw_exec ip link set peer0 netns "$PEER_PID"
    gw_exec sysctl -qw net.ipv6.conf.gw_core.accept_dad=0 net.ipv4.conf.gw_core.rp_filter=0
    gw_exec ip addr add 198.51.100.1/24 dev gw_core
    gw_exec ip -6 addr add fd00:9999::1/64 dev gw_core nodad
    gw_exec ip link set gw_core up

    peer_exec ip link set lo up
    peer_exec sysctl -qw \
        net.ipv6.conf.all.accept_dad=0 \
        net.ipv6.conf.peer0.accept_dad=0 \
        net.ipv4.conf.all.rp_filter=0 \
        net.ipv4.conf.peer0.rp_filter=0
    peer_exec ip addr add 198.51.100.10/24 dev peer0
    peer_exec ip addr add 198.51.100.11/24 dev peer0
    peer_exec ip -6 addr add fd00:9999::10/64 dev peer0 nodad
    peer_exec ip -6 addr add fd00:9999::11/64 dev peer0 nodad
    peer_exec ip link set peer0 up
    peer_exec ip route replace default via 198.51.100.1 dev peer0
    peer_exec ip -6 route replace default via fd00:9999::1 dev peer0

    # Main-table default leak trap via wan2
    ip route replace default via 10.203.0.1 dev wan2 metric 10
    ip -6 route replace default via fd00:203::1 dev wan2 metric 10

    # Step 1: Shim symbol hygiene
    log "Step 1: Verifying libjumpup_steer.so exported symbol hygiene"
    if command -v nm >/dev/null 2>&1; then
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
    else
        log "nm not found; skipping dynamic symbol hygiene check"
    fi

    # Step 2: PBR + strict anti-leak setup
    log "Step 2: Configuring wan0 & wan1 PBR and strict anti-leak via jumpup_route_cli"
    "$route_cli" up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 >/dev/null
    "$route_cli" up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1 >/dev/null
    "$route_cli" sync-antileak --uid 0 --allow wan0,wan1 --deny wan2 --strict-unmarked >/dev/null

    local idx0 idx1 m0 m1
    idx0="$(ip -j link show dev wan0 | python3 -c 'import json,sys; print(json.load(sys.stdin)[0]["ifindex"])')"
    idx1="$(ip -j link show dev wan1 | python3 -c 'import json,sys; print(json.load(sys.stdin)[0]["ifindex"])')"
    m0="$(printf '0x%x' "$((0x1000 + idx0))")"
    m1="$(printf '0x%x' "$((0x1000 + idx1))")"

    # Step 3: Dual-WAN TCP libtorrent transfer
    log "Step 3: Verifying dual-WAN TCP libtorrent transfer & per-peer steering"
    local tdir="$work_dir/tcp"
    mkdir -p "$tdir/seed1" "$tdir/seed2" "$tdir/leech"

    peer_exec "$steer_probe" --mode seeder --listen 198.51.100.10:25001 --payload-size 524288 \
        --save-dir "$tdir/seed1" --out-torrent "$tdir/tcp.torrent" \
        --enable-tcp 1 --enable-utp 0 --timeout-sec 30 >/dev/null &
    local s1_pid=$!
    BG_PIDS+=("$s1_pid")

    tries=0
    while [[ ! -f "$tdir/tcp.torrent" ]] && (( tries < 100 )); do
        sleep 0.05
        tries=$((tries + 1))
    done
    [[ -f "$tdir/tcp.torrent" ]] || fail "TCP seeder 1 failed to generate tcp.torrent"

    cp "$tdir/seed1/payload.bin" "$tdir/seed2/payload.bin"
    peer_exec "$steer_probe" --mode seeder --listen 198.51.100.11:25002 --torrent "$tdir/tcp.torrent" \
        --save-dir "$tdir/seed2" --enable-tcp 1 --enable-utp 0 --timeout-sec 30 >/dev/null &
    local s2_pid=$!
    BG_PIDS+=("$s2_pid")

    tries=0
    while { ! peer_exec ss -tln | grep -q ":25001" || ! peer_exec ss -tln | grep -q ":25002"; } && (( tries < 100 )); do
        sleep 0.05
        tries=$((tries + 1))
    done
    peer_exec ss -tln | grep -q ":25001" || fail "TCP seeder 1 socket :25001 not listening"
    peer_exec ss -tln | grep -q ":25002" || fail "TCP seeder 2 socket :25002 not listening"

    local link_before link_after
    link_before="$(link_stats_snapshot)"

    LD_LIBRARY_PATH="$(dirname -- "$steer_shim")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
    LD_PRELOAD="$(basename -- "$steer_shim")" \
    JUMPUP_STEER_LOG="$work_dir/tcp_steer.log" \
    JUMPUP_STEER_POLICY="198.51.100.10:25001=${m0}:wan0;198.51.100.11:25002=${m1}:wan1;10.201.0.2:6881=${m0}:wan0;10.202.0.2:6882=${m1}:wan1" \
    "$steer_probe" --mode leecher --torrent "$tdir/tcp.torrent" --save-dir "$tdir/leech" \
        --listen 10.201.0.2:6881,10.202.0.2:6882 \
        --target 198.51.100.10:25001 --target 198.51.100.11:25002 \
        --enable-tcp 1 --enable-utp 0 --enable-dht 0 --timeout-sec 20 --json >"$work_dir/tcp_leech.json"

    link_after="$(link_stats_snapshot)"

    python3 - "$work_dir/tcp_leech.json" "$tdir/seed1/payload.bin" "$tdir/leech/payload.bin" \
        "$work_dir/tcp_steer.log" "$m0" "$m1" "$link_before" "$link_after" <<'PY'
import hashlib, json, re, sys

leech_j = json.load(open(sys.argv[1], encoding="utf-8"))
src_b = open(sys.argv[2], "rb").read()
dst_b = open(sys.argv[3], "rb").read()
log_txt = open(sys.argv[4], encoding="utf-8").read()
m0, m1 = int(sys.argv[5], 16), int(sys.argv[6], 16)
before = {d["ifname"]: d["stats64"] for d in json.loads(sys.argv[7])}
after = {d["ifname"]: d["stats64"] for d in json.loads(sys.argv[8])}

assert leech_j.get("ok") is True, leech_j
assert leech_j.get("bytes_downloaded", 0) >= 524288, leech_j
peers = set(leech_j.get("connected_peers", []))
peer_connect_msgs = [
    a.get("message", "")
    for a in leech_j.get("alerts", [])
    if a.get("type") == "peer_connect"
]
assert (
    "198.51.100.10:25001" in peers
    or any("198.51.100.10:25001" in m for m in peer_connect_msgs)
), f"Missing seeder 1 in connected_peers/peer_connect alerts: peers={peers}, alerts={peer_connect_msgs}"
assert (
    "198.51.100.11:25002" in peers
    or any("198.51.100.11:25002" in m for m in peer_connect_msgs)
), f"Missing seeder 2 in connected_peers/peer_connect alerts: peers={peers}, alerts={peer_connect_msgs}"
assert hashlib.sha256(src_b).digest() == hashlib.sha256(dst_b).digest(), "TCP payload SHA-256 mismatch"

assert re.search(rf'connect 198\.51\.100\.10:25001 -> mark={hex(m0)}\b.*iface=wan0\b', log_txt), log_txt
assert re.search(rf'connect 198\.51\.100\.11:25002 -> mark={hex(m1)}\b.*iface=wan1\b', log_txt), log_txt

for iface in ("wan0", "wan1"):
    tx_d = after[iface]["tx"]["packets"] - before[iface]["tx"]["packets"]
    rx_d = after[iface]["rx"]["packets"] - before[iface]["rx"]["packets"]
    assert tx_d > 0 and rx_d > 0, f"Expected positive TX/RX packet deltas on {iface}, got tx={tx_d} rx={rx_d}"

w2_tx_d = after["wan2"]["tx"]["packets"] - before["wan2"]["tx"]["packets"]
assert w2_tx_d == 0, f"LEAK on wan2 during TCP transfer: tx_packets_delta={w2_tx_d}"
PY

    # Step 4: outgoing_interfaces conflict detection
    log "Step 4: Verifying outgoing_interfaces vs policy conflict detection"
    mkdir -p "$work_dir/conflict_leech"
    link_before="$(link_stats_snapshot)"

    set +e
    LD_LIBRARY_PATH="$(dirname -- "$steer_shim")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
    LD_PRELOAD="$(basename -- "$steer_shim")" \
    JUMPUP_STEER_LOG="$work_dir/conflict.log" \
    JUMPUP_STEER_POLICY="198.51.100.11:25002=${m1}:wan1;10.201.0.2:16880=${m0}:wan0" \
    "$steer_probe" --mode leecher --torrent "$tdir/tcp.torrent" --save-dir "$work_dir/conflict_leech" \
        --outgoing-interfaces wan0 --listen 10.201.0.2:16880 --target 198.51.100.11:25002 \
        --enable-tcp 1 --enable-utp 0 --enable-dht 0 --timeout-sec 3 --json >"$work_dir/conflict.json" 2>"$work_dir/conflict.stderr"
    set -e

    link_after="$(link_stats_snapshot)"

    python3 - "$work_dir/conflict.json" "$work_dir/conflict.log" "$work_dir/conflict.stderr" \
        "$link_before" "$link_after" <<'PY'
import json, sys

conf_j = json.load(open(sys.argv[1], encoding="utf-8"))
log_txt = open(sys.argv[2], encoding="utf-8").read()
err_txt = open(sys.argv[3], encoding="utf-8").read()
before = {d["ifname"]: d["stats64"] for d in json.loads(sys.argv[4])}
after = {d["ifname"]: d["stats64"] for d in json.loads(sys.argv[5])}

assert conf_j.get("ok") is False, f"Expected conflict run ok=false, got {conf_j}"
assert "198.51.100.11:25002" not in conf_j.get("connected_peers", []), conf_j
combined = log_txt + "\n" + err_txt
assert "conflict on connect(198.51.100.11:25002)" in combined, f"Expected conflict log line, got:\n{combined}"

for iface in ("wan0", "wan2"):
    tx_d = after[iface]["tx"]["packets"] - before[iface]["tx"]["packets"]
    assert tx_d == 0, f"Expected 0 TX packets on {iface} during conflicted connect, got {tx_d}"
PY

    kill "$s1_pid" "$s2_pid" 2>/dev/null || true
    wait "$s1_pid" "$s2_pid" 2>/dev/null || true

    # Step 5: Real uTP bind() steering & utp_stream::set_option no-op
    log "Step 5: Verifying real uTP bind() steering and utp_stream::set_option no-op"
    local udir="$work_dir/utp"
    mkdir -p "$udir/seed" "$udir/leech"

    peer_exec "$steer_probe" --mode seeder --listen 198.51.100.10:25003 --payload-size 524288 \
        --save-dir "$udir/seed" --out-torrent "$udir/utp.torrent" \
        --enable-tcp 0 --enable-utp 1 --timeout-sec 25 >/dev/null &
    local su_pid=$!
    BG_PIDS+=("$su_pid")

    tries=0
    while [[ ! -f "$udir/utp.torrent" ]] && (( tries < 100 )); do
        sleep 0.05
        tries=$((tries + 1))
    done
    [[ -f "$udir/utp.torrent" ]] || fail "uTP seeder failed to generate utp.torrent"

    tries=0
    while ! peer_exec ss -uln | grep -q ":25003" && (( tries < 100 )); do
        sleep 0.05
        tries=$((tries + 1))
    done
    peer_exec ss -uln | grep -q ":25003" || fail "uTP seeder socket :25003 not listening"

    link_before="$(link_stats_snapshot)"

    LD_LIBRARY_PATH="$(dirname -- "$steer_shim")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
    LD_PRELOAD="$(basename -- "$steer_shim")" \
    JUMPUP_STEER_LOG="$work_dir/utp_steer.log" \
    JUMPUP_STEER_POLICY="10.201.0.2:16881=${m0}:wan0;*=${m0}:wan0" \
    "$steer_probe" --mode leecher --torrent "$udir/utp.torrent" --save-dir "$udir/leech" \
        --listen 10.201.0.2:16881 --target 198.51.100.10:25003 \
        --enable-tcp 0 --enable-utp 1 --enable-dht 0 --timeout-sec 20 --json >"$work_dir/utp_leech.json"

    link_after="$(link_stats_snapshot)"

    python3 - "$work_dir/utp_leech.json" "$udir/seed/payload.bin" "$udir/leech/payload.bin" \
        "$work_dir/utp_steer.log" "$m0" "$link_before" "$link_after" <<'PY'
import hashlib, json, re, sys

utp_j = json.load(open(sys.argv[1], encoding="utf-8"))
src_b = open(sys.argv[2], "rb").read()
dst_b = open(sys.argv[3], "rb").read()
log_txt = open(sys.argv[4], encoding="utf-8").read()
m0 = int(sys.argv[5], 16)
before = {d["ifname"]: d["stats64"] for d in json.loads(sys.argv[6])}
after = {d["ifname"]: d["stats64"] for d in json.loads(sys.argv[7])}

assert utp_j.get("ok") is True, utp_j
assert utp_j.get("utp_stream_set_option_noop") is True, utp_j
assert utp_j.get("bytes_downloaded", 0) >= 524288, utp_j
assert hashlib.sha256(src_b).digest() == hashlib.sha256(dst_b).digest(), "uTP payload SHA-256 mismatch"
assert re.search(rf'bind 10\.201\.0\.2:16881 -> mark={hex(m0)}\b.*iface=wan0\b', log_txt), log_txt

w0_tx_d = after["wan0"]["tx"]["packets"] - before["wan0"]["tx"]["packets"]
w0_rx_d = after["wan0"]["rx"]["packets"] - before["wan0"]["rx"]["packets"]
assert w0_tx_d > 0 and w0_rx_d > 0, f"Expected positive uTP traffic on wan0, got tx={w0_tx_d} rx={w0_rx_d}"
w2_tx_d = after["wan2"]["tx"]["packets"] - before["wan2"]["tx"]["packets"]
assert w2_tx_d == 0, f"LEAK on wan2 during uTP transfer: tx_packets_delta={w2_tx_d}"
PY

    kill "$su_pid" 2>/dev/null || true
    wait "$su_pid" 2>/dev/null || true

    # Step 6: Real HTTP tracker anti-leak & teardown verification
    log "Step 6: Verifying HTTP tracker steering, anti-leak, and clean teardown"
    local trk_ip_log="$work_dir/tracker_src_ip.txt"
    local trk_ready="$work_dir/tracker.ready"
    peer_exec python3 - "$trk_ip_log" "$trk_ready" <<'PY' &
import http.server, socketserver, sys

ip_out, ready_file = sys.argv[1], sys.argv[2]

class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        with open(ip_out, "w", encoding="utf-8") as fh:
            fh.write(self.client_address[0] + "\n")
        body = b"d8:intervali60e5:peers0:e"
        self.send_response(200)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)
    def log_message(self, *args):
        pass

class Server(socketserver.TCPServer):
    allow_reuse_address = True

srv = Server(("198.51.100.10", 25080), Handler)
with open(ready_file, "w", encoding="utf-8") as fh:
    fh.write("ready\n")
srv.handle_request()
srv.server_close()
PY
    local trk_pid=$!
    BG_PIDS+=("$trk_pid")

    tries=0
    while [[ ! -f "$trk_ready" ]] && (( tries < 100 )); do
        sleep 0.05
        tries=$((tries + 1))
    done
    [[ -f "$trk_ready" ]] || fail "HTTP tracker failed to become ready"

    link_before="$(link_stats_snapshot)"

    LD_LIBRARY_PATH="$(dirname -- "$steer_shim")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
    LD_PRELOAD="$(basename -- "$steer_shim")" \
    JUMPUP_STEER_LOG="$work_dir/tracker_steer.log" \
    JUMPUP_STEER_POLICY="10.201.0.2:16882=${m0}:wan0;*=${m0}:wan0" \
    "$steer_probe" --mode tracker-dht --listen 10.201.0.2:16882 \
        --tracker-url "http://198.51.100.10:25080/announce" \
        --enable-dht 0 --timeout-sec 5 --json >"$work_dir/tracker.json"

    link_after="$(link_stats_snapshot)"
    wait "$trk_pid" 2>/dev/null || true

    python3 - "$work_dir/tracker.json" "$trk_ip_log" "$link_before" "$link_after" <<'PY'
import json, sys

tj = json.load(open(sys.argv[1], encoding="utf-8"))
seen_ip = open(sys.argv[2], encoding="utf-8").read().strip()
before = {d["ifname"]: d["stats64"] for d in json.loads(sys.argv[3])}
after = {d["ifname"]: d["stats64"] for d in json.loads(sys.argv[4])}

assert tj.get("ok") is True, tj
assert tj.get("tracker_replies", 0) >= 1 and tj.get("tracker_errors", 0) == 0, tj
assert seen_ip == "10.201.0.2", f"Expected tracker client source IP 10.201.0.2, got {seen_ip!r}"
w2_tx_d = after["wan2"]["tx"]["packets"] - before["wan2"]["tx"]["packets"]
assert w2_tx_d == 0, f"LEAK on wan2 during tracker announce: tx_packets_delta={w2_tx_d}"
PY

    local td_json
    td_json="$("$route_cli" teardown --json)"
    if nft list table inet jumpup_antileak >/dev/null 2>&1; then
        fail "table inet jumpup_antileak still exists after teardown"
    fi

    python3 - "$td_json" \
        "$(ip -N -j rule show)" "$(ip -6 -N -j rule show)" \
        "$(ip -N -j route show table all)" "$(ip -6 -N -j route show table all)" <<'PY'
import json, sys

td = json.loads(sys.argv[1])
rv4 = json.loads(sys.argv[2])
rv6 = json.loads(sys.argv[3])
rt4 = json.loads(sys.argv[4])
rt6 = json.loads(sys.argv[5])

assert td.get("status") == "ok" and td.get("teardown") is True, td
assert not any(str(r.get("protocol")) == "208" for r in rv4), rv4
assert not any(str(r.get("protocol")) == "208" for r in rv6), rv6
assert not any(str(r.get("protocol")) == "208" for r in rt4), rt4
assert not any(str(r.get("protocol")) == "208" for r in rt6), rt6
PY

    log "All isolated netns libtorrent steering assertions PASSED"
}

if [[ "${1:-}" == "--inner" ]]; then
    shift
    run_inner_tests "$@"
    exit 0
fi

main() {
    local tool
    for tool in unshare nsenter ip nft ss sysctl python3; do
        command -v "$tool" >/dev/null 2>&1 || fail "Missing required tool: $tool"
    done

    if ! unshare -Urn true 2>/dev/null; then
        fail "unshare -Urn is not permitted in this environment"
    fi

    local base_tmp="${JUMPUP_STEER_TEST_TMP:-${XDG_RUNTIME_DIR:-${TMPDIR:-/tmp}}}"
    TMP_DIR="$(mktemp -d "${base_tmp%/}/jumpup_steer_netns.XXXXXX")"
    chmod 700 "$TMP_DIR"
    trap cleanup_outer EXIT INT TERM

    local discovered route_cli steer_probe steer_shim
    discovered="$(discover_or_build_targets)"
    {
        IFS= read -r route_cli
        IFS= read -r steer_probe
        IFS= read -r steer_shim
    } <<<"$discovered"

    log "Using jumpup_route_cli: $route_cli"
    log "Using jumpup_steer_probe: $steer_probe"
    log "Using libjumpup_steer.so: $steer_shim"

    local host_rules_before host_links_before host_rules_after host_links_after
    host_rules_before="$(ip -N -j rule show)"
    host_links_before="$(ip -o link show)"

    unshare -Urn bash "$0" --inner "$route_cli" "$steer_probe" "$steer_shim" "$TMP_DIR"

    host_rules_after="$(ip -N -j rule show)"
    host_links_after="$(ip -o link show)"

    [[ "$host_rules_before" == "$host_rules_after" ]] || fail "Host ip rules changed!"
    [[ "$host_links_before" == "$host_links_after" ]] || fail "Host ip links changed!"

    log "Host namespace invariance verified (zero state leakage)"
}

main "$@"
