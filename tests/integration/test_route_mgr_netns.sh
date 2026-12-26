#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$SCRIPT_DIR/../.." && pwd)"

TMP_DIR=""
GW_PID=""
declare -a BG_PIDS=()

cleanup_inner() {
    local rc=$?
    local pid
    for pid in "${BG_PIDS[@]:-}"; do
        if [[ -n "$pid" ]] && kill -0 "$pid" 2>/dev/null; then
            kill "$pid" 2>/dev/null || true
        fi
    done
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
    printf '[test_route_mgr_netns] %s\n' "$*"
}

fail() {
    printf '[test_route_mgr_netns:ERROR] %s\n' "$*" >&2
    exit 1
}

find_cli_in_dir() {
    local dir="$1"
    local candidate
    for candidate in \
        "$dir/jumpup_route_cli" \
        "$dir/bin/jumpup_route_cli" \
        "$dir/src/tools/jumpup_route_cli" \
        "$dir/tools/jumpup_route_cli"; do
        if [[ -x "$candidate" && ! -d "$candidate" ]]; then
            printf '%s\n' "$candidate"
            return 0
        fi
    done
    return 1
}

discover_or_build_route_cli() {
    if [[ -n "${JUMPUP_ROUTE_CLI:-}" ]]; then
        if [[ -x "$JUMPUP_ROUTE_CLI" && ! -d "$JUMPUP_ROUTE_CLI" ]]; then
            printf '%s\n' "$JUMPUP_ROUTE_CLI"
            return 0
        fi
        fail "JUMPUP_ROUTE_CLI is set but not executable: $JUMPUP_ROUTE_CLI"
    fi

    local explicit_build="${JUMPUP_BUILD_DIR:-${BUILD_DIR:-}}"
    if [[ -n "$explicit_build" ]]; then
        if [[ ! -d "$explicit_build" ]]; then
            fail "Explicit build directory does not exist: $explicit_build"
        fi
        local found=""
        if found="$(find_cli_in_dir "$explicit_build")"; then
            printf '%s\n' "$found"
            return 0
        fi
        fail "jumpup_route_cli not found under explicit build directory: $explicit_build"
    fi

    local d found=""
    for d in \
        "$REPO_ROOT/build" \
        "$REPO_ROOT"/build/* \
        "$REPO_ROOT"/build-* \
        "$REPO_ROOT"/cmake-build-*; do
        if [[ -d "$d" ]] && found="$(find_cli_in_dir "$d")"; then
            printf '%s\n' "$found"
            return 0
        fi
    done

    if command -v jumpup_route_cli >/dev/null 2>&1; then
        command -v jumpup_route_cli
        return 0
    fi

    # Fallback: build jumpup_route_cli in temporary directory cleaned up on exit
    if command -v make >/dev/null 2>&1; then
        local mk_dir="$TMP_DIR/mk_build"
        log "Building jumpup_route_cli in temporary Make dir: $mk_dir" >&2
        make -C "$REPO_ROOT" -j"$(nproc 2>/dev/null || echo 2)" BUILD_DIR="$mk_dir" "$mk_dir/jumpup_route_cli" >/dev/null
        if [[ -x "$mk_dir/jumpup_route_cli" ]]; then
            printf '%s\n' "$mk_dir/jumpup_route_cli"
            return 0
        fi
    fi

    if command -v cmake >/dev/null 2>&1; then
        local cm_dir="$TMP_DIR/cmake_build"
        local gen_args=()
        if command -v ninja >/dev/null 2>&1; then
            gen_args=(-G Ninja)
        fi
        log "Building jumpup_route_cli in temporary CMake dir: $cm_dir" >&2
        cmake -S "$REPO_ROOT" -B "$cm_dir" "${gen_args[@]}" \
            -DJUMPUP_ENABLE_ENGINE=OFF -DJUMPUP_BUILD_TESTS=OFF >/dev/null
        cmake --build "$cm_dir" --target jumpup_route_cli >/dev/null
        if found="$(find_cli_in_dir "$cm_dir")"; then
            printf '%s\n' "$found"
            return 0
        fi
    fi

    fail "Could not locate or build jumpup_route_cli"
}

gw_exec() {
    nsenter -n -t "$GW_PID" "$@"
}

run_inner_tests() {
    local route_cli="$1"
    local work_dir="$2"
    trap cleanup_inner EXIT INT TERM

    ip link set lo up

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

    # Set up 3 veth pairs: wan0<->gw0, wan1<->gw1, wan2<->gw2
    ip link add wan0 type veth peer name gw0
    ip link add wan1 type veth peer name gw1
    ip link add wan2 type veth peer name gw2

    ip link set gw0 netns "$GW_PID"
    ip link set gw1 netns "$GW_PID"
    ip link set gw2 netns "$GW_PID"

    # Configure client-side interfaces (disable DAD for deterministic IPv6 readiness)
    sysctl -qw \
        net.ipv6.conf.wan0.accept_dad=0 \
        net.ipv6.conf.wan1.accept_dad=0 \
        net.ipv6.conf.wan2.accept_dad=0

    ip addr add 10.201.0.2/24 dev wan0
    ip -6 addr add fd00:201::2/64 dev wan0 nodad
    ip link set wan0 up

    ip addr add 10.202.0.2/24 dev wan1
    ip -6 addr add fd00:202::2/64 dev wan1 nodad
    ip link set wan1 up

    ip addr add 10.203.0.2/24 dev wan2
    ip -6 addr add fd00:203::2/64 dev wan2 nodad
    ip link set wan2 up

    # Configure gateway namespace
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

    gw_exec ip addr add 198.51.100.10/32 dev lo
    gw_exec ip addr add 198.51.100.11/32 dev lo
    gw_exec ip -6 addr add fd00:9999::10/128 dev lo nodad
    gw_exec ip -6 addr add fd00:9999::11/128 dev lo nodad

    # Install main-table default leak route via wan2 (metric 10)
    ip route replace default via 10.203.0.1 dev wan2 metric 10
    ip -6 route replace default via fd00:203::1 dev wan2 metric 10

    # Pre-create unrelated OS static rule (table 100, prio 12000) & unrelated nft table
    ip route replace 10.201.0.0/24 dev wan0 table 100 protocol static
    ip rule add from 10.201.0.2/32 table 100 priority 12000 protocol static
    nft add table inet user_fw
    nft add chain inet user_fw input '{ type filter hook input priority 0; policy accept; }'

    # 1. Test rp_filter=1 conflict warning and recovery
    log "Step 1: Testing rp_filter=1 conflict detection and dual-stack/custom-table up"
    sysctl -qw net.ipv4.conf.all.rp_filter=1 net.ipv4.conf.wan0.rp_filter=0
    local up_warn_json status_warn_json
    up_warn_json="$("$route_cli" up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 --json)"
    status_warn_json="$("$route_cli" status --json)"
    python3 - "$up_warn_json" "$status_warn_json" <<'PY'
import json, sys
up_j = json.loads(sys.argv[1])
st_j = json.loads(sys.argv[2])
assert up_j["status"] == "ok", up_j
assert any("rp_filter" in w for w in up_j["warnings"]), f"Expected rp_filter warning in up: {up_j}"
assert st_j["all_rp_filter"] == 1, st_j
assert st_j["rp_filter_conflict"] is True, st_j
assert any("rp_filter" in w for w in st_j["warnings"]), st_j
PY

    sysctl -qw net.ipv4.conf.all.rp_filter=0 net.ipv4.conf.wan1.rp_filter=1
    local up_w0_json up_w1_json status_ok_json
    up_w0_json="$("$route_cli" up --iface wan0 \
        --cidr 10.201.0.2/24 --gateway 10.201.0.1 \
        --ipv6-cidr fd00:201::2/64 --ipv6-gateway fd00:201::1 --json)"
    up_w1_json="$("$route_cli" up --iface wan1 \
        --cidr 10.202.0.2/24 --gateway 10.202.0.1 \
        --table 70000 --json)"
    status_ok_json="$("$route_cli" status --json)"

    local idx0 idx1 idx2 m0 m1 m2 t0
    idx0="$(ip -j link show dev wan0 | python3 -c 'import json,sys; print(json.load(sys.stdin)[0]["ifindex"])')"
    idx1="$(ip -j link show dev wan1 | python3 -c 'import json,sys; print(json.load(sys.stdin)[0]["ifindex"])')"
    idx2="$(ip -j link show dev wan2 | python3 -c 'import json,sys; print(json.load(sys.stdin)[0]["ifindex"])')"
    m0=$((0x1000 + idx0))
    m1=$((0x1000 + idx1))
    m2=$((0x1000 + idx2))
    t0=$((1000 + idx0))

    [[ "$(sysctl -n net.ipv4.conf.wan0.rp_filter)" == "2" ]] || fail "wan0 rp_filter != 2"
    [[ "$(sysctl -n net.ipv4.conf.wan1.rp_filter)" == "2" ]] || fail "wan1 rp_filter != 2"

    python3 - "$up_w0_json" "$up_w1_json" "$status_ok_json" \
        "$idx0" "$idx1" "$m0" "$m1" "$t0" \
        "$(ip -N -j rule show)" "$(ip -6 -N -j rule show)" \
        "$(ip -N -j route show table "$t0")" "$(ip -6 -N -j route show table "$t0")" \
        "$(ip -N -j route show table 70000)" <<'PY'
import json, sys

up0 = json.loads(sys.argv[1])
up1 = json.loads(sys.argv[2])
st = json.loads(sys.argv[3])
idx0, idx1 = int(sys.argv[4]), int(sys.argv[5])
m0, m1 = int(sys.argv[6]), int(sys.argv[7])
t0 = int(sys.argv[8])
rules_v4 = json.loads(sys.argv[9])
rules_v6 = json.loads(sys.argv[10])
rt0_v4 = json.loads(sys.argv[11])
rt0_v6 = json.loads(sys.argv[12])
rt1_v4 = json.loads(sys.argv[13])

assert up0["ifindex"] == idx0 and up0["table_id"] == t0 and int(up0["fwmark"], 16) == m0, up0
assert up0["rp_filter"] == 2 and up0["warnings"] == [], up0
assert up1["ifindex"] == idx1 and up1["table_id"] == 70000 and int(up1["fwmark"], 16) == m1, up1
assert up1["rp_filter"] == 2 and up1["warnings"] == [], up1
assert st["rp_filter_conflict"] is False and st["all_rp_filter"] == 0, st

def find_rule(rules, **pred):
    out = []
    for r in rules:
        if str(r.get("protocol")) != "208":
            continue
        ok = True
        for k, v in pred.items():
            if k == "fwmark":
                rv = r.get("fwmark")
                if rv is None or int(str(rv), 0) != v:
                    ok = False
                    break
            elif str(r.get(k)) != str(v):
                ok = False
                break
        if ok:
            assert int(r["priority"]) < 32766, f"Rule priority >= 32766: {r}"
            out.append(r)
    return out

assert len(find_rule(rules_v4, fwmark=m0, table=t0)) >= 1, rules_v4
assert len(find_rule(rules_v4, src="10.201.0.2", table=t0)) >= 1, rules_v4
assert len(find_rule(rules_v6, fwmark=m0, table=t0)) >= 1, rules_v6
assert len(find_rule(rules_v6, src="fd00:201::2", table=t0)) >= 1, rules_v6
assert len(find_rule(rules_v4, fwmark=m1, table=70000)) >= 1, rules_v4
assert len(find_rule(rules_v4, src="10.202.0.2", table=70000)) >= 1, rules_v4

assert any(str(rt.get("protocol")) == "208" and rt.get("dst") == "default" and rt.get("gateway") == "10.201.0.1" for rt in rt0_v4), rt0_v4
assert any(str(rt.get("protocol")) == "208" and rt.get("dst") == "default" and rt.get("gateway") == "fd00:201::1" for rt in rt0_v6), rt0_v6
assert any(str(rt.get("protocol")) == "208" and rt.get("dst") == "default" and rt.get("gateway") == "10.202.0.1" for rt in rt1_v4), rt1_v4
PY

    ip -j route get 198.51.100.10 mark "$m0" | python3 -c 'import json,sys; d=json.load(sys.stdin)[0]; assert d["dev"]=="wan0" and d["gateway"]=="10.201.0.1", d'
    ip -j route get 198.51.100.10 mark "$m1" | python3 -c 'import json,sys; d=json.load(sys.stdin)[0]; assert d["dev"]=="wan1" and d["gateway"]=="10.202.0.1", d'
    ip -6 -j route get fd00:9999::10 mark "$m0" | python3 -c 'import json,sys; d=json.load(sys.stdin)[0]; assert d["dev"]=="wan0" and d["gateway"]=="fd00:201::1", d'

    # 2. sync-antileak verification
    log "Step 2: Testing sync-antileak and nftables jumpup_antileak structure"
    local sync_json
    sync_json="$("$route_cli" sync-antileak --uid 0 --allow wan0,wan1 --deny wan2 --strict-unmarked --json)"
    python3 - "$sync_json" "$(nft -j list table inet jumpup_antileak)" "$m0" "$m1" <<'PY'
import json, sys

sj = json.loads(sys.argv[1])
nft_j = json.loads(sys.argv[2])
m0, m1 = int(sys.argv[3]), int(sys.argv[4])

assert sj["status"] == "ok" and sj["strict_unmarked"] is True and sj["uid"] == 0, sj
allowed = {(int(x["fwmark"], 16), x["ifname"]) for x in sj["allowed"]}
assert allowed == {(m0, "wan0"), (m1, "wan1")}, sj
assert sj["denied"] == ["wan2"], sj

items = nft_j["nftables"]
chains = [x["chain"] for x in items if "chain" in x and x["chain"].get("name") == "output"]
assert len(chains) == 1 and chains[0]["hook"] == "output" and chains[0]["type"] == "filter", chains
sets = [x["set"] for x in items if "set" in x and x["set"].get("name") == "allowed_marks"]
assert len(sets) == 1, sets
elems = sets[0].get("elem", [])
parsed_elems = set()
for e in elems:
    pair = e["concat"]
    parsed_elems.add((int(pair[0]), pair[1]))
assert parsed_elems == {(m0, "wan0"), (m1, "wan1")}, elems
PY

    # 3. Real TCP/UDP servers in GW_PID + ping -m + negative leak tests
    log "Step 3: Verifying real packet/socket routing and anti-leak drops"
    local srv_ready="$work_dir/gw_srv.ready"
    gw_exec python3 - "$srv_ready" <<'PY' &
import os, socket, sys, threading

ready_file = sys.argv[1]
stop = threading.Event()

def tcp_srv(af, ip, port):
    s = socket.socket(af, socket.SOCK_STREAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind((ip, port))
    s.listen(16)
    s.settimeout(0.2)
    while not stop.is_set():
        try:
            c, addr = s.accept()
            with c:
                _ = c.recv(1024)
                c.sendall(f"TCP:{addr[0]}".encode())
        except TimeoutError:
            continue
        except OSError:
            break
    s.close()

def udp_srv(af, ip, port):
    s = socket.socket(af, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind((ip, port))
    s.settimeout(0.2)
    while not stop.is_set():
        try:
            _, addr = s.recvfrom(1024)
            s.sendto(f"UDP:{addr[0]}".encode(), addr)
        except TimeoutError:
            continue
        except OSError:
            break
    s.close()

threads = [
    threading.Thread(target=tcp_srv, args=(socket.AF_INET, "198.51.100.10", 19801), daemon=True),
    threading.Thread(target=udp_srv, args=(socket.AF_INET, "198.51.100.10", 19801), daemon=True),
    threading.Thread(target=tcp_srv, args=(socket.AF_INET, "198.51.100.11", 19802), daemon=True),
    threading.Thread(target=udp_srv, args=(socket.AF_INET, "198.51.100.11", 19802), daemon=True),
    threading.Thread(target=tcp_srv, args=(socket.AF_INET6, "fd00:9999::10", 19803), daemon=True),
    threading.Thread(target=udp_srv, args=(socket.AF_INET6, "fd00:9999::10", 19803), daemon=True),
]
for t in threads:
    t.start()

with open(ready_file, "w", encoding="utf-8") as fh:
    fh.write("ready\n")

try:
    while True:
        threading.Event().wait(1.0)
except KeyboardInterrupt:
    pass
finally:
    stop.set()
PY
    BG_PIDS+=("$!")

    local wait_tries=0
    while [[ ! -f "$srv_ready" ]] && (( wait_tries < 100 )); do
        sleep 0.02
        wait_tries=$((wait_tries + 1))
    done
    [[ -f "$srv_ready" ]] || fail "Gateway echo servers did not become ready"

    ping -m "$m0" -c 2 -W 1 198.51.100.10 >/dev/null
    ping -m "$m1" -c 2 -W 1 198.51.100.11 >/dev/null
    ping -6 -m "$m0" -c 2 -W 1 fd00:9999::10 >/dev/null

    python3 - "$m0" "$m1" "$m2" <<'PY'
import errno, socket, sys

SO_MARK = getattr(socket, "SO_MARK", 36)
SO_BINDTODEVICE = getattr(socket, "SO_BINDTODEVICE", 25)
m0, m1, m2 = int(sys.argv[1]), int(sys.argv[2]), int(sys.argv[3])

def check_tcp(af, dst_ip, port, mark, expected_src):
    s = socket.socket(af, socket.SOCK_STREAM)
    s.settimeout(2.0)
    try:
        s.setsockopt(socket.SOL_SOCKET, SO_MARK, mark)
        s.connect((dst_ip, port))
        s.sendall(b"hi")
        resp = s.recv(1024).decode()
        assert resp == f"TCP:{expected_src}", f"Expected TCP:{expected_src}, got {resp}"
    finally:
        s.close()

def check_udp(af, dst_ip, port, mark, expected_src):
    s = socket.socket(af, socket.SOCK_DGRAM)
    s.settimeout(2.0)
    try:
        s.setsockopt(socket.SOL_SOCKET, SO_MARK, mark)
        s.sendto(b"hi", (dst_ip, port))
        resp, _ = s.recvfrom(1024)
        assert resp.decode() == f"UDP:{expected_src}", f"Expected UDP:{expected_src}, got {resp}"
    finally:
        s.close()

def expect_blocked(fn, desc):
    try:
        fn()
    except OSError as exc:
        if exc.errno in (errno.EPERM, errno.EACCES, errno.ENETUNREACH, errno.ETIMEDOUT) or isinstance(exc, TimeoutError):
            return
        raise AssertionError(f"{desc}: unexpected errno {exc.errno} ({exc})") from exc
    raise AssertionError(f"{desc}: traffic succeeded instead of being blocked")

# Positive checks: exact WAN source IP seen inside GW_PID
check_tcp(socket.AF_INET, "198.51.100.10", 19801, m0, "10.201.0.2")
check_udp(socket.AF_INET, "198.51.100.10", 19801, m0, "10.201.0.2")
check_tcp(socket.AF_INET, "198.51.100.11", 19802, m1, "10.202.0.2")
check_udp(socket.AF_INET, "198.51.100.11", 19802, m1, "10.202.0.2")
check_tcp(socket.AF_INET6, "fd00:9999::10", 19803, m0, "fd00:201::2")
check_udp(socket.AF_INET6, "fd00:9999::10", 19803, m0, "fd00:201::2")

# Negative check 1: mismatched mark m0 + SO_BINDTODEVICE wan1
def send_mismatch():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.settimeout(1.0)
    try:
        s.setsockopt(socket.SOL_SOCKET, SO_MARK, m0)
        s.setsockopt(socket.SOL_SOCKET, SO_BINDTODEVICE, b"wan1\0")
        s.sendto(b"leak", ("198.51.100.10", 19801))
        s.recvfrom(64)
    finally:
        s.close()
expect_blocked(send_mismatch, "mismatched mark m0 + SO_BINDTODEVICE wan1")

# Negative check 2: rogue JumpUp-range mark 0x1999
def send_rogue_mark():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.settimeout(1.0)
    try:
        s.setsockopt(socket.SOL_SOCKET, SO_MARK, 0x1999)
        s.sendto(b"rogue", ("198.51.100.10", 19801))
        s.recvfrom(64)
    finally:
        s.close()
expect_blocked(send_rogue_mark, "rogue JumpUp mark 0x1999")

# Negative check 3: wan2 denied traffic (m2 + SO_BINDTODEVICE wan2)
def send_denied_wan2():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.settimeout(1.0)
    try:
        s.setsockopt(socket.SOL_SOCKET, SO_MARK, m2)
        s.setsockopt(socket.SOL_SOCKET, SO_BINDTODEVICE, b"wan2\0")
        s.sendto(b"denied", ("198.51.100.10", 19801))
        s.recvfrom(64)
    finally:
        s.close()
expect_blocked(send_denied_wan2, "denied wan2 traffic")

# Negative check 4: unmarked traffic under --strict-unmarked (TCP & UDP)
def send_unmarked_udp():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.settimeout(1.0)
    try:
        s.sendto(b"unmarked", ("198.51.100.10", 19801))
        s.recvfrom(64)
    finally:
        s.close()
expect_blocked(send_unmarked_udp, "unmarked UDP under --strict-unmarked")

def send_unmarked_tcp():
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.settimeout(1.0)
    try:
        s.connect(("198.51.100.10", 19801))
        s.sendall(b"unmarked")
    finally:
        s.close()
expect_blocked(send_unmarked_tcp, "unmarked TCP under --strict-unmarked")
PY

    # Verify nftables drop counter packets > 0
    python3 - "$(nft -j list table inet jumpup_antileak)" <<'PY'
import json, sys
data = json.loads(sys.argv[1])
drop_packets = 0
for item in data["nftables"]:
    rule = item.get("rule")
    if not rule:
        continue
    exprs = rule.get("expr", [])
    has_drop = any("drop" in e for e in exprs)
    if has_drop:
        for e in exprs:
            if "counter" in e:
                drop_packets += int(e["counter"].get("packets", 0))
assert drop_packets >= 4, f"Expected >= 4 nftables drop packets, got {drop_packets}"
PY

    # 4. disable --iface wan0
    log "Step 4: Testing disable --iface wan0 while wan1 remains operational"
    local disable_json status_after_disable
    disable_json="$("$route_cli" disable --iface wan0 --json)"
    status_after_disable="$("$route_cli" status --json)"
    python3 - "$disable_json" "$status_after_disable" "$t0" \
        "$(ip -N -j rule show)" "$(ip -6 -N -j rule show)" \
        "$(ip -N -j route show table "$t0")" "$(ip -6 -N -j route show table "$t0")" <<'PY'
import json, sys
dj = json.loads(sys.argv[1])
st = json.loads(sys.argv[2])
t0 = int(sys.argv[3])
rv4 = json.loads(sys.argv[4])
rv6 = json.loads(sys.argv[5])
rt4 = json.loads(sys.argv[6])
rt6 = json.loads(sys.argv[7])

assert dj["status"] == "ok" and dj["disabled"] == "wan0", dj
assert "wan0" in st["antileak"]["denied"], st
assert all(b["ifname"] != "wan0" for b in st["antileak"]["allowed"]), st
assert any(b["ifname"] == "wan1" for b in st["antileak"]["allowed"]), st
assert not any(str(r.get("protocol")) == "208" and str(r.get("table")) == str(t0) for r in rv4), rv4
assert not any(str(r.get("protocol")) == "208" and str(r.get("table")) == str(t0) for r in rv6), rv6
assert not any(str(r.get("protocol")) == "208" for r in rt4), rt4
assert not any(str(r.get("protocol")) == "208" for r in rt6), rt6
PY

    python3 - "$m0" "$m1" <<'PY'
import errno, socket, sys

SO_MARK = getattr(socket, "SO_MARK", 36)
m0, m1 = int(sys.argv[1]), int(sys.argv[2])

# m0 must now be blocked
s0 = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s0.settimeout(1.0)
try:
    s0.setsockopt(socket.SOL_SOCKET, SO_MARK, m0)
    try:
        s0.sendto(b"blocked", ("198.51.100.10", 19801))
        s0.recvfrom(64)
        raise AssertionError("m0 succeeded after wan0 disable")
    except OSError as exc:
        assert exc.errno in (errno.EPERM, errno.EACCES, errno.ENETUNREACH) or isinstance(exc, TimeoutError), exc
finally:
    s0.close()

# m1 must still succeed via wan1
s1 = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s1.settimeout(2.0)
try:
    s1.setsockopt(socket.SOL_SOCKET, SO_MARK, m1)
    s1.sendto(b"still-ok", ("198.51.100.11", 19802))
    resp, _ = s1.recvfrom(1024)
    assert resp.decode() == "UDP:10.202.0.2", resp
finally:
    s1.close()
PY

    # 5. teardown twice (idempotency) + coexistence verification
    log "Step 5: Testing idempotent teardown and pre-existing rule/nft coexistence"
    local td1 td2 status_td
    td1="$("$route_cli" teardown --json)"
    td2="$("$route_cli" teardown --json)"
    status_td="$("$route_cli" status --json)"

    if nft list table inet jumpup_antileak >/dev/null 2>&1; then
        fail "table inet jumpup_antileak still exists after teardown"
    fi
    nft list table inet user_fw >/dev/null 2>&1 || fail "Pre-existing nft table inet user_fw was removed"

    python3 - "$td1" "$td2" "$status_td" \
        "$(ip -N -j rule show)" "$(ip -6 -N -j rule show)" \
        "$(ip -N -j route show table all)" "$(ip -6 -N -j route show table all)" <<'PY'
import json, sys

td1 = json.loads(sys.argv[1])
td2 = json.loads(sys.argv[2])
st = json.loads(sys.argv[3])
rv4 = json.loads(sys.argv[4])
rv6 = json.loads(sys.argv[5])
rt4 = json.loads(sys.argv[6])
rt6 = json.loads(sys.argv[7])

assert td1["status"] == "ok" and td1["teardown"] is True, td1
assert td2["status"] == "ok" and td2["teardown"] is True, td2
assert st["antileak"]["active"] is False, st
assert not any(str(r.get("protocol")) == "208" for r in rv4), rv4
assert not any(str(r.get("protocol")) == "208" for r in rv6), rv6
assert not any(str(r.get("protocol")) == "208" for r in rt4), rt4
assert not any(str(r.get("protocol")) == "208" for r in rt6), rt6

# Pre-existing table 100 static rule (priority 12000) must survive teardown
assert any(
    str(r.get("table")) == "100"
    and int(r.get("priority", -1)) == 12000
    and r.get("src") == "10.201.0.2"
    for r in rv4
), f"Pre-existing table 100 rule missing: {rv4}"
PY

    log "All isolated netns RouteManager assertions PASSED"
}

if [[ "${1:-}" == "--inner" ]]; then
    shift
    run_inner_tests "$@"
    exit 0
fi

main() {
    local tool
    for tool in unshare nsenter ip nft sysctl python3 ping; do
        command -v "$tool" >/dev/null 2>&1 || fail "Missing required tool: $tool"
    done

    if ! unshare -Urn true 2>/dev/null; then
        fail "unshare -Urn is not permitted in this environment"
    fi

    local base_tmp="${JUMPUP_ROUTE_TEST_TMP:-${XDG_RUNTIME_DIR:-${TMPDIR:-/tmp}}}"
    TMP_DIR="$(mktemp -d "${base_tmp%/}/jumpup_route_netns.XXXXXX")"
    trap cleanup_outer EXIT INT TERM

    local route_cli
    route_cli="$(discover_or_build_route_cli)"
    log "Using jumpup_route_cli: $route_cli"

    local host_rules_before host_links_before host_rules_after host_links_after
    host_rules_before="$(ip -N -j rule show)"
    host_links_before="$(ip -o link show)"

    unshare -Urn bash "$0" --inner "$route_cli" "$TMP_DIR"

    host_rules_after="$(ip -N -j rule show)"
    host_links_after="$(ip -o link show)"

    [[ "$host_rules_before" == "$host_rules_after" ]] || fail "Host ip rules changed!"
    [[ "$host_links_before" == "$host_links_after" ]] || fail "Host ip links changed!"

    log "Host namespace invariance verified (zero state leakage)"
}

main "$@"
