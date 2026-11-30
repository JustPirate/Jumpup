#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$SCRIPT_DIR/../.." && pwd)"

TMP_DIR=""
GW_PID=""
PROBE_PID=""
declare -a BG_PIDS=()

cleanup_inner() {
    local rc=$?
    local pid
    if [[ -n "${PROBE_PID:-}" ]] && kill -0 "$PROBE_PID" 2>/dev/null; then
        kill -TERM "$PROBE_PID" 2>/dev/null || true
        wait "$PROBE_PID" 2>/dev/null || true
    fi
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
    printf '[test_phase2_netns] %s\n' "$*"
}

fail() {
    printf '[test_phase2_netns:ERROR] %s\n' "$*" >&2
    exit 1
}

find_probe_in_dir() {
    local dir="$1"
    local candidate
    for candidate in \
        "$dir/jumpup_phase2_probe" \
        "$dir/bin/jumpup_phase2_probe" \
        "$dir/src/tools/jumpup_phase2_probe" \
        "$dir/tools/jumpup_phase2_probe"; do
        if [[ -x "$candidate" && ! -d "$candidate" ]]; then
            printf '%s\n' "$candidate"
            return 0
        fi
    done
    return 1
}

discover_or_build_probe() {
    if [[ -n "${JUMPUP_PHASE2_PROBE:-}" ]]; then
        if [[ -x "$JUMPUP_PHASE2_PROBE" && ! -d "$JUMPUP_PHASE2_PROBE" ]]; then
            printf '%s\n' "$JUMPUP_PHASE2_PROBE"
            return 0
        fi
        fail "JUMPUP_PHASE2_PROBE is set but not executable: $JUMPUP_PHASE2_PROBE"
    fi

    local explicit_build="${JUMPUP_BUILD_DIR:-${BUILD_DIR:-}}"
    if [[ -n "$explicit_build" ]]; then
        if [[ ! -d "$explicit_build" ]]; then
            fail "Explicit build directory does not exist: $explicit_build"
        fi
        local found=""
        if found="$(find_probe_in_dir "$explicit_build")"; then
            printf '%s\n' "$found"
            return 0
        fi
        fail "jumpup_phase2_probe not found under explicit build directory: $explicit_build"
    fi

    local d found=""
    for d in \
        "$REPO_ROOT/build" \
        "$REPO_ROOT"/build/* \
        "$REPO_ROOT"/build-* \
        "$REPO_ROOT"/cmake-build-*; do
        if [[ -d "$d" ]] && found="$(find_probe_in_dir "$d")"; then
            printf '%s\n' "$found"
            return 0
        fi
    done

    if command -v cmake >/dev/null 2>&1; then
        local cm_dir="$TMP_DIR/cmake_build"
        mkdir -p "$cm_dir"
        chmod 700 "$cm_dir"
        local gen_args=()
        if command -v ninja >/dev/null 2>&1; then
            gen_args=(-G Ninja)
        fi
        log "Building jumpup_phase2_probe in temporary CMake dir: $cm_dir" >&2
        cmake -S "$REPO_ROOT" -B "$cm_dir" "${gen_args[@]}" \
            -DJUMPUP_ENABLE_ENGINE=OFF -DJUMPUP_BUILD_TESTS=OFF >/dev/null
        cmake --build "$cm_dir" --target jumpup_phase2_probe >/dev/null
        if found="$(find_probe_in_dir "$cm_dir")"; then
            printf '%s\n' "$found"
            return 0
        fi
    fi

    fail "Could not locate or build jumpup_phase2_probe"
}

verify_zero_gpl_boost_linkage() {
    local bin="$1"
    local ldd_out nm_out
    ldd_out="$(ldd "$bin" 2>&1 || true)"
    if printf '%s\n' "$ldd_out" | grep -qiE 'libnftables|libtorrent|libboost'; then
        fail "Forbidden linkage in $bin:\n$ldd_out"
    fi
    if command -v nm >/dev/null 2>&1; then
        nm_out="$(nm -u "$bin" 2>/dev/null || true)"
        if printf '%s\n' "$nm_out" | grep -qE 'nft_ctx_|nft_run_'; then
            fail "Forbidden nft_* undefined symbol in $bin"
        fi
    fi
}

gw_exec() {
    nsenter -n -t "$GW_PID" "$@"
}

wait_for_json_condition() {
    local status_file="$1"
    local timeout_sec="$2"
    local py_expr="$3"
    local deadline
    deadline=$(( $(date +%s) + timeout_sec ))
    while true; do
        if [[ -s "$status_file" ]]; then
            if python3 - "$status_file" "$py_expr" <<'PY' 2>/dev/null
import json, sys
with open(sys.argv[1], "r", encoding="utf-8") as fh:
    data = json.load(fh)
ok = eval(sys.argv[2], {"data": data, "__builtins__": __builtins__})
sys.exit(0 if ok else 1)
PY
            then
                return 0
            fi
        fi
        if (( $(date +%s) >= deadline )); then
            log "Last status snapshot on timeout:"
            cat "$status_file" >&2 || true
            fail "Timed out after ${timeout_sec}s waiting for condition: $py_expr"
        fi
        sleep 0.1
    done
}

run_inner_tests() {
    local probe_bin="$1"
    local work_dir="$2"
    trap cleanup_inner EXIT INT TERM

    mount -t sysfs sysfs /sys 2>/dev/null || true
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

    # 3 veth pairs: wan0<->gw0, wan1<->gw1, wan2<->gw2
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
        net.ipv4.conf.all.rp_filter=2 \
        net.ipv4.conf.wan0.rp_filter=2 \
        net.ipv4.conf.wan1.rp_filter=2 \
        net.ipv4.conf.wan2.rp_filter=2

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

    gw_exec ip addr add 198.51.100.10/32 dev lo
    gw_exec ip addr add 198.51.100.11/32 dev lo

    # Install PBR tables & fwmark rules for wan0 and wan1, plus wan2 main-table trap
    local idx0 idx1 m0 m1 t0 t1
    idx0="$(ip -j link show dev wan0 | python3 -c 'import json,sys; print(json.load(sys.stdin)[0]["ifindex"])')"
    idx1="$(ip -j link show dev wan1 | python3 -c 'import json,sys; print(json.load(sys.stdin)[0]["ifindex"])')"
    m0=$((0x1000 + idx0))
    m1=$((0x1000 + idx1))
    t0=$((1000 + idx0))
    t1=$((1000 + idx1))

    ip route replace 10.201.0.0/24 dev wan0 scope link table "$t0"
    ip route replace default via 10.201.0.1 dev wan0 table "$t0"
    ip rule add fwmark "$m0" table "$t0" priority 10000
    ip rule add from 10.201.0.2/32 table "$t0" priority 15000

    ip route replace 10.202.0.0/24 dev wan1 scope link table "$t1"
    ip route replace default via 10.202.0.1 dev wan1 table "$t1"
    ip rule add fwmark "$m1" table "$t1" priority 10001
    ip rule add from 10.202.0.2/32 table "$t1" priority 15001

    ip route replace default via 10.203.0.1 dev wan2 metric 10

    # Step 1: net_discover standalone & DBUS fallback check
    log "Step 1: Testing net_discover enumeration & invalid DBUS fallback"
    local disc_json disc_bad_dbus
    disc_json="$("$probe_bin" discover --json)"
    disc_bad_dbus="$(DBUS_SYSTEM_BUS_ADDRESS="unix:path=/nonexistent/dbus.sock" "$probe_bin" discover --json)"

    python3 - "$disc_json" "$disc_bad_dbus" "$idx0" "$idx1" <<'PY'
import json, sys
d1 = json.loads(sys.argv[1])
d2 = json.loads(sys.argv[2])
idx0, idx1 = int(sys.argv[3]), int(sys.argv[4])
for d in (d1, d2):
    by_name = {x["name"]: x for x in d["interfaces"]}
    assert "lo" not in by_name, by_name
    for w in ("wan0", "wan1", "wan2"):
        assert w in by_name, by_name
        assert by_name[w]["type"] in ("Ethernet", "Virtual"), by_name[w]
        assert by_name[w]["admin_up"] is True and by_name[w]["carrier_up"] is True, by_name[w]
        assert by_name[w]["mac_addr"] != "", by_name[w]
        assert by_name[w]["mtu"] >= 1500, by_name[w]
        assert by_name[w]["manager_info"]["managed_by_nm"] is False, by_name[w]
    assert by_name["wan0"]["ifindex"] == idx0, by_name["wan0"]
    assert by_name["wan1"]["ifindex"] == idx1, by_name["wan1"]
    assert by_name["wan0"]["ipv4_addrs"][0]["address"] == "10.201.0.2", by_name["wan0"]
    assert by_name["wan0"]["ipv6_addrs"][0]["address"] == "fd00:201::2", by_name["wan0"]
    assert by_name["wan2"]["gateway_v4"] == "10.203.0.1", by_name["wan2"]
PY

    # Step 2: Start gateway HTTP probe + bulk server in GW_PID
    log "Step 2: Starting gateway HTTP probe & bulk servers in GW_PID"
    local gw_ctrl="$work_dir/gw_ctrl.json"
    local gw_log="$work_dir/gw_hits.log"
    local gw_ready="$work_dir/gw_http.ready"
    cat >"$gw_ctrl" <<'JSON'
{
  "10.201.0.2": {"delay_ms": 0, "drop": false},
  "10.202.0.2": {"delay_ms": 0, "drop": false},
  "10.203.0.2": {"delay_ms": 0, "drop": false}
}
JSON
    : >"$gw_log"

    gw_exec python3 - "$gw_ctrl" "$gw_log" "$gw_ready" <<'PY' &
import http.server, json, socketserver, sys, threading, time

ctrl_path, log_path, ready_path = sys.argv[1], sys.argv[2], sys.argv[3]
log_lock = threading.Lock()
BULK_PAYLOAD = b"J" * (2 * 1024 * 1024)

def get_rule(client_ip):
    try:
        with open(ctrl_path, "r", encoding="utf-8") as fh:
            data = json.load(fh)
        return data.get(client_ip, {"delay_ms": 0, "drop": False})
    except Exception:
        return {"delay_ms": 0, "drop": False}

class ProbeHandler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(self, format, *args):
        pass
    def do_GET(self):
        cip = self.client_address[0]
        with log_lock:
            with open(log_path, "a", encoding="utf-8") as fh:
                fh.write(f"probe:{cip}:{self.server.server_port}\n")
        rule = get_rule(cip)
        if rule.get("drop", False):
            # Hold briefly then return 503 to simulate failure deterministically
            time.sleep(0.03)
            body = b"down\n"
            self.send_response(503)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(body)
            return
        delay_ms = int(rule.get("delay_ms", 0))
        if delay_ms > 0:
            time.sleep(delay_ms / 1000.0)
        body = b'{"ok":true}\n'
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(body)

class BulkHandler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(self, format, *args):
        pass
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Content-Length", str(len(BULK_PAYLOAD)))
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(BULK_PAYLOAD)

class ReusableHTTPServer(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True

s1 = ReusableHTTPServer(("198.51.100.10", 19010), ProbeHandler)
s2 = ReusableHTTPServer(("198.51.100.11", 19010), ProbeHandler)
sb = ReusableHTTPServer(("198.51.100.10", 19020), BulkHandler)

for s in (s1, s2, sb):
    t = threading.Thread(target=s.serve_forever, daemon=True)
    t.start()

with open(ready_path, "w", encoding="utf-8") as fh:
    fh.write("ready\n")

while True:
    time.sleep(1.0)
PY
    BG_PIDS+=("$!")

    local w=0
    while [[ ! -f "$gw_ready" ]] && (( w < 100 )); do
        sleep 0.02
        w=$((w + 1))
    done
    [[ -f "$gw_ready" ]] || fail "Gateway HTTP servers failed to start"

    # Step 3: Start jumpup_phase2_probe run
    local cfg_file="$work_dir/jumpup.toml"
    local status_file="$work_dir/status.json"
    local ready_file="$work_dir/probe.ready"

    cat >"$cfg_file" <<TOML
[general]
save_dir = "$work_dir/downloads"
log_level = "info"

[health]
probe_targets = ["198.51.100.10:19010", "198.51.100.11:19010"]
probe_interval_ms = 200
probe_timeout_ms = 1000
degraded_rtt_ms = 100
degraded_loss = 0.15
down_failures = 3
recovery_successes = 2

[scheduler]
tick_interval_ms = 500
warmup_duration_sec = 2
ewma_alpha = 0.3
initial_capacity_mbps = 10.0

[interfaces.wan0]
enabled = true

[interfaces.wan1]
enabled = true

[interfaces.wan2]
enabled = false
TOML

    log "Step 3: Launching jumpup_phase2_probe run and verifying UP_HEALTHY & DISABLED_BY_USER"
    DBUS_SYSTEM_BUS_ADDRESS="unix:path=/nonexistent/dbus.sock" \
        "$probe_bin" run \
        --config "$cfg_file" \
        --status-file "$status_file" \
        --ready-file "$ready_file" \
        --interval-ms 150 \
        --bw-interval-ms 200 \
        --discover-poll-ms 300 \
        >"$work_dir/probe.stdout" 2>"$work_dir/probe.stderr" &
    PROBE_PID=$!

    w=0
    while [[ ! -f "$ready_file" ]] && (( w < 100 )); do
        sleep 0.05
        w=$((w + 1))
    done
    [[ -f "$ready_file" ]] || fail "jumpup_phase2_probe did not become ready"

    wait_for_json_condition "$status_file" 10 \
        '{h["ifname"]: h for h in data["health"]}.get("wan0", {}).get("state") == "UP_HEALTHY" and {h["ifname"]: h for h in data["health"]}.get("wan1", {}).get("state") == "UP_HEALTHY" and {h["ifname"]: h for h in data["health"]}.get("wan2", {}).get("state") == "DISABLED_BY_USER"'

    # Confirm 0 probe hits from wan2 (10.203.0.2)
    if grep -q "10.203.0.2" "$gw_log"; then
        fail "Disabled interface wan2 (10.203.0.2) emitted probe packets!"
    fi
    python3 - "$status_file" <<'PY'
import json, sys
with open(sys.argv[1], "r", encoding="utf-8") as fh:
    data = json.load(fh)
by_h = {h["ifname"]: h for h in data["health"]}
assert by_h["wan0"]["ewma_rtt_ms"] > 0.0, by_h["wan0"]
assert by_h["wan1"]["ewma_rtt_ms"] > 0.0, by_h["wan1"]
assert by_h["wan2"]["total_probes"] == 0, by_h["wan2"]
PY

    # Step 4: Hotplug veth_dyn0 add/del, IP change, and carrier drop/up
    log "Step 4: Testing dynamic hotplug, IP change, and carrier transitions"
    ip link add veth_dyn0 type veth peer name veth_dyn0_p
    ip addr add 10.204.0.2/24 dev veth_dyn0
    ip link set veth_dyn0 up
    ip link set veth_dyn0_p up

    wait_for_json_condition "$status_file" 6 \
        'any(i["name"] == "veth_dyn0" and i["type"] == "Virtual" and i["carrier_up"] for i in data["interfaces"])'

    ip link del veth_dyn0
    wait_for_json_condition "$status_file" 6 \
        'all(i["name"] != "veth_dyn0" for i in data["interfaces"])'

    # IP address addition on wan1
    ip addr add 10.202.0.55/24 dev wan1
    wait_for_json_condition "$status_file" 6 \
        'any(a["address"] == "10.202.0.55" for i in data["interfaces"] if i["name"] == "wan1" for a in i["ipv4_addrs"])'
    ip addr del 10.202.0.55/24 dev wan1

    # Carrier drop & restore on wan1 via gw1 down/up
    gw_exec ip link set gw1 down
    wait_for_json_condition "$status_file" 6 \
        '{i["name"]: i for i in data["interfaces"]}.get("wan1", {}).get("carrier_up") is False and {h["ifname"]: h for h in data["health"]}.get("wan1", {}).get("state") == "DOWN"'
    gw_exec ip link set gw1 up
    wait_for_json_condition "$status_file" 10 \
        '{h["ifname"]: h for h in data["health"]}.get("wan1", {}).get("state") == "UP_HEALTHY"'

    # Step 5: DEGRADED -> UP_HEALTHY and DOWN -> WARMUP -> UP_HEALTHY
    log "Step 5: Testing health_mon DEGRADED and DOWN -> WARMUP -> UP_HEALTHY"
    cat >"$gw_ctrl" <<'JSON'
{
  "10.201.0.2": {"delay_ms": 180, "drop": false},
  "10.202.0.2": {"delay_ms": 0, "drop": false},
  "10.203.0.2": {"delay_ms": 0, "drop": false}
}
JSON
    wait_for_json_condition "$status_file" 10 \
        '{h["ifname"]: h for h in data["health"]}.get("wan0", {}).get("state") == "DEGRADED"'

    cat >"$gw_ctrl" <<'JSON'
{
  "10.201.0.2": {"delay_ms": 0, "drop": false},
  "10.202.0.2": {"delay_ms": 0, "drop": false},
  "10.203.0.2": {"delay_ms": 0, "drop": false}
}
JSON
    wait_for_json_condition "$status_file" 10 \
        '{h["ifname"]: h for h in data["health"]}.get("wan0", {}).get("state") == "UP_HEALTHY"'

    # Outage -> DOWN -> WARMUP -> UP_HEALTHY
    cat >"$gw_ctrl" <<'JSON'
{
  "10.201.0.2": {"delay_ms": 0, "drop": true},
  "10.202.0.2": {"delay_ms": 0, "drop": false},
  "10.203.0.2": {"delay_ms": 0, "drop": false}
}
JSON
    wait_for_json_condition "$status_file" 8 \
        '{h["ifname"]: h for h in data["health"]}.get("wan0", {}).get("state") == "DOWN"'

    cat >"$gw_ctrl" <<'JSON'
{
  "10.201.0.2": {"delay_ms": 0, "drop": false},
  "10.202.0.2": {"delay_ms": 0, "drop": false},
  "10.203.0.2": {"delay_ms": 0, "drop": false}
}
JSON
    wait_for_json_condition "$status_file" 6 \
        '{h["ifname"]: h for h in data["health"]}.get("wan0", {}).get("state") in ("WARMUP", "UP_HEALTHY")'
    wait_for_json_condition "$status_file" 8 \
        '{h["ifname"]: h for h in data["health"]}.get("wan0", {}).get("state") == "UP_HEALTHY"'

    python3 - "$status_file" <<'PY'
import json, sys
with open(sys.argv[1], "r", encoding="utf-8") as fh:
    data = json.load(fh)
by_h = {h["ifname"]: h for h in data["health"]}
assert by_h["wan0"]["stability_score"] < 1.0, by_h["wan0"]
assert by_h["wan0"]["flap_count"] >= 2, by_h["wan0"]
PY

    # Step 6: bw_meter passive counter sampling, background traffic separation, and counter reset
    log "Step 6: Testing bw_meter kernel byte counters & ip link del/add counter reset"
    curl -sS --interface 10.201.0.2 "http://198.51.100.10:19020/bulk" -o /dev/null

    local kernel_rx
    kernel_rx="$(ip -s -j link show dev wan0 | python3 -c 'import json,sys; print(json.load(sys.stdin)[0]["stats64"]["rx"]["bytes"])')"

    wait_for_json_condition "$status_file" 6 \
        '{b["ifname"]: b for b in data["bandwidth"]}.get("wan0", {}).get("total_rx_bytes", 0) >= 2000000'

    python3 - "$status_file" "$kernel_rx" <<'PY'
import json, sys
with open(sys.argv[1], "r", encoding="utf-8") as fh:
    data = json.load(fh)
kernel_rx = int(sys.argv[2])
by_b = {b["ifname"]: b for b in data["bandwidth"]}
w0 = by_b["wan0"]
assert w0["total_rx_bytes"] >= 2000000, w0
assert w0["total_rx_bytes"] >= kernel_rx, (w0, kernel_rx)
assert w0["torrent_rx_bytes"] == 0, w0
assert 0.0 <= w0["rx_bps"] < 1e12, w0
assert w0["ewma_dl_capacity_mbps"] > 0.0, w0
PY

    # Delete and recreate wan0 -> new ifindex + counter reset without underflow
    ip link del wan0
    ip link add wan0 type veth peer name gw0
    ip link set gw0 netns "$GW_PID"
    sysctl -qw net.ipv6.conf.wan0.accept_dad=0 net.ipv4.conf.wan0.rp_filter=2
    ip addr add 10.201.0.2/24 dev wan0
    ip link set wan0 up
    gw_exec sysctl -qw net.ipv6.conf.gw0.accept_dad=0 net.ipv4.conf.gw0.rp_filter=0
    gw_exec ip addr add 10.201.0.1/24 dev gw0
    gw_exec ip link set gw0 up

    local new_idx0
    new_idx0="$(ip -j link show dev wan0 | python3 -c 'import json,sys; print(json.load(sys.stdin)[0]["ifindex"])')"
    [[ "$new_idx0" != "$idx0" ]] || fail "Expected new ifindex after wan0 recreate"

    wait_for_json_condition "$status_file" 8 \
        "{b['ifname']: b for b in data['bandwidth']}.get('wan0', {}).get('ifindex') == $new_idx0"

    python3 - "$status_file" "$new_idx0" <<'PY'
import json, sys
with open(sys.argv[1], "r", encoding="utf-8") as fh:
    data = json.load(fh)
new_idx0 = int(sys.argv[2])
by_b = {b["ifname"]: b for b in data["bandwidth"]}
w0 = by_b["wan0"]
assert w0["ifindex"] == new_idx0, w0
assert 0.0 <= w0["rx_bps"] < 1e12, w0
assert 0.0 <= w0["tx_bps"] < 1e12, w0
assert w0["total_rx_bytes"] < 500000, f"Expected reset counter after recreate, got {w0}"
PY

    if grep -q "10.203.0.2" "$gw_log"; then
        fail "Disabled interface wan2 (10.203.0.2) emitted probe packets during test!"
    fi

    kill -TERM "$PROBE_PID" 2>/dev/null || true
    wait "$PROBE_PID" 2>/dev/null || true
    PROBE_PID=""

    log "All isolated netns Phase 2 assertions PASSED"
}

if [[ "${1:-}" == "--inner" ]]; then
    shift
    run_inner_tests "$@"
    exit 0
fi

main() {
    local tool
    for tool in unshare nsenter ip sysctl python3 curl; do
        command -v "$tool" >/dev/null 2>&1 || fail "Missing required tool: $tool"
    done

    if ! unshare -Urmn true 2>/dev/null; then
        fail "unshare -Urmn is not permitted in this environment"
    fi

    local base_tmp="${JUMPUP_PHASE2_TEST_TMP:-${XDG_RUNTIME_DIR:-${TMPDIR:-/tmp}}}"
    TMP_DIR="$(mktemp -d "${base_tmp%/}/jumpup_phase2_netns.XXXXXX")"
    chmod 700 "$TMP_DIR"
    trap cleanup_outer EXIT INT TERM

    local probe_bin
    probe_bin="$(discover_or_build_probe)"
    log "Using jumpup_phase2_probe: $probe_bin"

    verify_zero_gpl_boost_linkage "$probe_bin"

    local host_rules_before host_links_before host_rules_after host_links_after
    host_rules_before="$(ip -N -j rule show)"
    host_links_before="$(ip -o link show)"

    unshare -Urmn bash "$0" --inner "$probe_bin" "$TMP_DIR"

    host_rules_after="$(ip -N -j rule show)"
    host_links_after="$(ip -o link show)"

    [[ "$host_rules_before" == "$host_rules_after" ]] || fail "Host ip rules changed!"
    [[ "$host_links_before" == "$host_links_after" ]] || fail "Host ip links changed!"

    log "Host namespace invariance verified (zero state leakage)"
}

main "$@"
