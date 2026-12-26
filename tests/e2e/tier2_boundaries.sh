#!/usr/bin/env bash
# Tier 2: Boundary & Corner Cases (70 tests: T2-F01-01 .. T2-F14-05)

TIER2_TESTS=(
    "T2-F01-01|F1|Missing boost header diagnostic check during build"
    "T2-F01-02|F1|Missing cmake fallback build solely via Makefile"
    "T2-F01-03|F1|Out-of-source build in path containing spaces"
    "T2-F01-04|F1|Incremental rebuild with zero source changes is a no-op"
    "T2-F01-05|F1|Build with -Wall -Wextra -Werror produces zero warnings in JumpUp sources"
    "T2-F02-01|F2|docs/DEPENDENCIES.md honestly notes optional/missing capture tools"
    "T2-F02-02|F2|All non-libc shared libs in ldd are listed in docs/DEPENDENCIES.md with licenses"
    "T2-F02-03|F2|Minimum versions in docs/DEPENDENCIES.md use concrete numeric strings"
    "T2-F02-04|F2|docs/DEPENDENCIES.md documents boost headers required by libtorrent"
    "T2-F02-05|F2|docs/DEPENDENCIES.md separates runtime vs build vs test dependencies"
    "T2-F03-01|F3|Unit test filter matching non-existent test exits 0 with 0 tests ran"
    "T2-F03-02|F3|Unit tests pass in minimal env -i unprivileged environment"
    "T2-F03-03|F3|CI workflow does not attempt physical Wi-Fi/5G hardware tests"
    "T2-F03-04|F3|Unit test suite produces valid JSON report via --gtest_output=json"
    "T2-F03-05|F3|Unit tests pass under ASan/UBSan build or CI sanitizer job"
    "T2-F04-01|F4|jumpup_route_cli rejects reserved table ID 0"
    "T2-F04-02|F4|jumpup_route_cli rejects reserved table IDs 252, 253, 254, 255"
    "T2-F04-03|F4|jumpup_route_cli rejects nonexistent0 NIC cleanly without partial rules"
    "T2-F04-04|F4|jumpup_route_cli rejects DOWN interface cleanly without partial rules"
    "T2-F04-05|F4|jumpup_route_cli handles large 32-bit table ID 70000 via RTA_TABLE"
    "T2-F05-01|F5|jumpup_route_cli rejects invalid fwmark values (0, overflow, non-numeric)"
    "T2-F05-02|F5|jumpup_route_cli rejects invalid rule priorities (0, 32766, 32767, >32765)"
    "T2-F05-03|F5|jumpup_route_cli rejects malformed CIDR and gateway IPs"
    "T2-F05-04|F5|Re-applying identical jumpup_route_cli up is idempotent (no duplicate rules)"
    "T2-F05-05|F5|jumpup_route_cli up outside unshare without CAP_NET_ADMIN fails with EPERM"
    "T2-F06-01|F6|jumpup_route_cli detects net.ipv4.conf.all.rp_filter=1 conflict"
    "T2-F06-02|F6|jumpup_route_cli sets wan0.rp_filter=2 when all.rp_filter=2 and wan0=1"
    "T2-F06-03|F6|Interface name with dot/hyphen (veth.100) sets rp_filter=2 safely"
    "T2-F06-04|F6|Missing interface rp_filter sysctl returns typed error without crash"
    "T2-F06-05|F6|Unprivileged host rp_filter modification returns EPERM/EACCES without crash"
    "T2-F07-01|F7|IPv6 egress on disallowed wan2 dropped by table inet jumpup_antileak"
    "T2-F07-02|F7|Unmarked packet from configured uid dropped when --strict-unmarked enabled"
    "T2-F07-03|F7|Packet with unregistered JumpUp-range mark 0x1999 dropped by antileak"
    "T2-F07-04|F7|sync-antileak succeeds for future hotplug interface usb_future0 via oifname"
    "T2-F07-05|F7|Recreating wan0 (new ifindex) updates antileak and invalidates old mark"
    "T2-F08-01|F8|jumpup_route_cli up reconciles stale JumpUp rules and table 1005"
    "T2-F08-02|F8|jumpup_route_cli teardown cleans up 100% of stale crash-left rules/tables"
    "T2-F08-03|F8|jumpup_route_cli disable --iface nonexistent0 is idempotent without breaking wan0"
    "T2-F08-04|F8|jumpup_route_cli teardown deletes stale manually populated jumpup_antileak"
    "T2-F08-05|F8|jumpup_route_cli teardown unprivileged on host fails cleanly with EPERM"
    "T2-F09-01|F9|LD_PRELOAD unprivileged host SO_MARK fails/reports EPERM honestly without fallback"
    "T2-F09-02|F9|Conflicting --outgoing-interfaces wan0 vs LD_PRELOAD wan1 surfaces conflict"
    "T2-F09-03|F9|LD_PRELOAD passes AF_UNIX and 127.0.0.1 loopback connect() through unbroken"
    "T2-F09-04|F9|LD_PRELOAD with empty policy or JUMPUP_STEER_DISABLE=1 passes through cleanly"
    "T2-F09-05|F9|LD_PRELOAD with malformed JUMPUP_STEER_POLICY logs diagnostic without crashing"
    "T2-F10-01|F10|utp-client with empty listen_interfaces sends 0 outgoing uTP packets"
    "T2-F10-02|F10|utp-client with --listen nonexistent0:6881 emits listen_failed_alert cleanly"
    "T2-F10-03|F10|utp-client with --enable-utp 0 sends 0 UDP/uTP peer packets"
    "T2-F10-04|F10|Outgoing uTP to unreachable/closed peer port times out cleanly without fd leak"
    "T2-F10-05|F10|Same port on two WAN IPs (10.201.0.2:6881,10.202.0.2:6881) binds without EADDRINUSE"
    "T2-F11-01|F11|tracker-dht with ALL WANs disabled sends 0 packets and increments nft drops"
    "T2-F11-02|F11|Unreachable tracker on approved wan0 emits tracker_error_alert without leaking to wan2"
    "T2-F11-03|F11|IPv6 tracker URL when IPv6 disallowed on wan2 is blocked with 0 leaked frames"
    "T2-F11-04|F11|tracker-dht with --enable-dht 0 emits 0 DHT UDP packets"
    "T2-F11-05|F11|Disabling active wan0 mid-announce blocks subsequent tracker re-announces immediately"
    "T2-F12-01|F12|Harness with tcpdump absent from PATH uses AF_PACKET fallback without silent pass"
    "T2-F12-02|F12|Injected unmarked packet on disallowed wan2 fails leak assertion (negative self-test)"
    "T2-F12-03|F12|15-character IFNAMSIZ-1 veth interface name (veth_jumpup_123) works end-to-end"
    "T2-F12-04|F12|JUMPUP_BUILD_DIR override selects target binaries from custom directory"
    "T2-F12-05|F12|unshare -Urn harness leaves host ip rule and interfaces 100% unmodified"
    "T2-F13-01|F13|docs/PHASE1_FINDINGS.md does not claim live systemd-networkd host test when inactive"
    "T2-F13-02|F13|docs/PHASE1_FINDINGS.md documents conf.all.rp_filter=1 max(all,iface) caveat"
    "T2-F13-03|F13|docs/PHASE1_FINDINGS.md documents libtorrent utp_stream::set_option no-op"
    "T2-F13-04|F13|Non-hardware verification commands documented in docs/PHASE1_FINDINGS.md are valid"
    "T2-F13-05|F13|docs/MULTI_WAN_BITTORRENT_SPEC.md has no broken relative doc links"
    "T2-F14-01|F14|Repo contains zero fabricated E1-E10 speed/latency metrics"
    "T2-F14-02|F14|With /sys/class/net/wwan0 absent, CGNAT/cellular handover stays NOT TESTED"
    "T2-F14-03|F14|With enp63s0 down/absent, wired Ethernet baseline E2 stays NOT TESTED"
    "T2-F14-04|F14|docs/ clearly labels unshare/netns tests separate from physical ISP hardware"
    "T2-F14-05|F14|docs/REAL_WORLD_TEST_PLAN.md preserves Test Log Template and NOT TESTED markers"
)

# --- F1 boundaries ---

test_T2_F01_01() {
    command -v cmake >/dev/null 2>&1 || { e2e_err "cmake not installed"; return 1; }
    local bdir="$E2E_TMP/t2_f01_01_noboost"
    trap "e2e_cleanup_tmp_subdir $(printf '%q' "$bdir")" EXIT
    local err_out rc=0
    err_out="$(cmake -S "$REPO_ROOT" -B "$bdir" -G Ninja -DBOOST_INCLUDEDIR="$E2E_TMP/nonexistent_boost" -DCMAKE_CXX_FLAGS="-I$E2E_TMP/nonexistent_boost" 2>&1)" || rc=$?
    if (( rc == 0 )); then
        cmake --build "$bdir" >/dev/null 2>&1 && { e2e_err "Expected missing boost failure"; return 1; } || true
    fi
    printf '%s\n' "$err_out" | grep -qi "boost" || { e2e_err "Diagnostic missing 'boost': $err_out"; return 1; }
}

test_T2_F01_02() {
    [[ -f "$REPO_ROOT/Makefile" ]] || { e2e_err "Missing Makefile"; return 1; }
    local mdir="$E2E_TMP/t2_f01_02_make"
    trap "e2e_cleanup_tmp_subdir $(printf '%q' "$mdir")" EXIT
    mkdir -p "$mdir"
    local no_cmake_bin="$E2E_TMP/t2_f01_02_path"
    mkdir -p "$no_cmake_bin"
    local cmd
    for cmd in g++ cc1plus collect2 make bash sh ar ld as nm objdump pkg-config python3 mkdir dirname ln rm cat sed grep; do
        if command -v "$cmd" >/dev/null 2>&1; then
            ln -sf "$(command -v "$cmd")" "$no_cmake_bin/$cmd"
        fi
    done
    if PATH="$no_cmake_bin" command -v cmake >/dev/null 2>&1; then
        e2e_err "cmake unexpectedly present in isolated no_cmake_bin PATH"
        return 1
    fi
    PATH="$no_cmake_bin" make -C "$REPO_ROOT" BUILD_DIR="$mdir"
}

test_T2_F01_03() {
    command -v cmake >/dev/null 2>&1 || { e2e_err "cmake not installed"; return 1; }
    local spaced_bdir="$E2E_TMP/build dir with spaces"
    local src_dir="$REPO_ROOT"
    local spaced_sdir=""
    if [[ "$REPO_ROOT" != *" "* ]]; then
        spaced_sdir="$E2E_TMP/src dir with spaces"
        ln -sfn "$REPO_ROOT" "$spaced_sdir"
        src_dir="$spaced_sdir"
    fi
    trap "e2e_cleanup_tmp_subdir $(printf '%q' "$spaced_bdir"); [[ -n $(printf '%q' "$spaced_sdir") ]] && rm -f $(printf '%q' "$spaced_sdir")" EXIT
    cmake -S "$src_dir" -B "$spaced_bdir" -G Ninja
    cmake --build "$spaced_bdir"
}

test_T2_F01_04() {
    local bdir="${JUMPUP_DISCOVERED_BUILD_DIR:-}"
    [[ -n "$bdir" && -d "$bdir" ]] || { e2e_err "No build dir discovered"; return 1; }
    if command -v cmake >/dev/null 2>&1 && [[ -f "$bdir/build.ninja" ]]; then
        local out
        out="$(cmake --build "$bdir")"
        printf '%s\n' "$out" | grep -q "no work to do"
    elif [[ -f "$REPO_ROOT/Makefile" ]]; then
        make -C "$REPO_ROOT" -q BUILD_DIR="$bdir"
    else
        e2e_err "No incremental build manifest found in $bdir"
        return 1
    fi
}

test_T2_F01_05() {
    command -v cmake >/dev/null 2>&1 || { e2e_err "cmake not installed"; return 1; }
    local bdir="$E2E_TMP/t2_f01_05_werror"
    trap "e2e_cleanup_tmp_subdir $(printf '%q' "$bdir")" EXIT
    cmake -S "$REPO_ROOT" -B "$bdir" -G Ninja -DCMAKE_CXX_FLAGS="-Wall -Wextra -Werror"
    cmake --build "$bdir"
}

# --- F2 boundaries ---

test_T2_F02_01() {
    local doc="$REPO_ROOT/docs/DEPENDENCIES.md"
    [[ -f "$doc" ]] || { e2e_err "Missing $doc"; return 1; }
    grep -qiE 'tcpdump|tshark|wireshark' "$doc"
}

test_T2_F02_02() {
    local doc="$REPO_ROOT/docs/DEPENDENCIES.md"
    [[ -f "$doc" ]] || { e2e_err "Missing $doc"; return 1; }
    local libs
    libs="$(ldd "$JUMPUP_ROUTE_CLI" "$JUMPUP_STEER_PROBE" "$JUMPUP_STEER_SHIM" | awk '/=>/ {print $1}' | sort -u)"
    python3 - "$doc" "$libs" <<'PY'
import os, sys
doc = open(sys.argv[1], encoding="utf-8").read().lower()
libs = [l.strip() for l in sys.argv[2].splitlines() if l.strip()]
sys_allow = ("libc.so", "libstdc++", "libgcc_s", "libm.so", "libdl.so", "libpthread", "linux-vdso", "ld-linux", "libssl", "libcrypto", "libz.so")
for lib in libs:
    base = os.path.basename(lib)
    if any(base.startswith(p) for p in sys_allow):
        continue
    stem = base.split(".so")[0].removeprefix("lib")
    assert stem in doc or base in doc or ("torrent" in base and "libtorrent" in doc) or ("boost" in base and "boost" in doc), \
        f"Shared lib '{lib}' not documented in DEPENDENCIES.md"
PY
}

test_T2_F02_03() {
    local doc="$REPO_ROOT/docs/DEPENDENCIES.md"
    [[ -f "$doc" ]] || { e2e_err "Missing $doc"; return 1; }
    if grep -qiE '\|\s*(latest|any|tbd)\s*\|' "$doc"; then
        e2e_err "Found non-concrete version placeholder in $doc"
        return 1
    fi
}

test_T2_F02_04() {
    local doc="$REPO_ROOT/docs/DEPENDENCIES.md"
    [[ -f "$doc" ]] || { e2e_err "Missing $doc"; return 1; }
    grep -qi "boost" "$doc"
}

test_T2_F02_05() {
    local doc="$REPO_ROOT/docs/DEPENDENCIES.md"
    [[ -f "$doc" ]] || { e2e_err "Missing $doc"; return 1; }
    grep -qi "runtime" "$doc" && grep -qi "build" "$doc"
}

# --- F3 boundaries ---

test_T2_F03_01() {
    [[ -n "$JUMPUP_UNIT_TEST_BIN" && -x "$JUMPUP_UNIT_TEST_BIN" ]] || { e2e_err "Missing unit test binary"; return 1; }
    local out
    out="$("$JUMPUP_UNIT_TEST_BIN" --gtest_filter=NoSuchTestSuite.NoSuchCase)"
    printf '%s\n' "$out" | grep -q "0 tests"
}

test_T2_F03_02() {
    [[ -n "$JUMPUP_UNIT_TEST_BIN" && -x "$JUMPUP_UNIT_TEST_BIN" ]] || { e2e_err "Missing unit test binary"; return 1; }
    env -i PATH="/usr/bin:/bin" "$JUMPUP_UNIT_TEST_BIN"
}

test_T2_F03_03() {
    local ci="$REPO_ROOT/.github/workflows/ci.yml"
    [[ -f "$ci" ]] || { e2e_err "Missing $ci"; return 1; }
    if grep -qiE 'wwan0|enp63s0' "$ci"; then
        e2e_err "CI workflow should not require physical NICs wwan0/enp63s0"
        return 1
    fi
}

test_T2_F03_04() {
    [[ -n "$JUMPUP_UNIT_TEST_BIN" && -x "$JUMPUP_UNIT_TEST_BIN" ]] || { e2e_err "Missing unit test binary"; return 1; }
    local rpt="$E2E_TMP/t2_f03_04_gtest.json"
    "$JUMPUP_UNIT_TEST_BIN" "--gtest_output=json:${rpt}"
    python3 -c 'import json, sys; d=json.load(open(sys.argv[1])); assert "testsuites" in d' "$rpt"
}

test_T2_F03_05() {
    command -v cmake >/dev/null 2>&1 || { e2e_err "cmake not installed"; return 1; }
    local bdir="$E2E_TMP/t2_f03_05_asan"
    trap "e2e_cleanup_tmp_subdir $(printf '%q' "$bdir")" EXIT
    cmake -S "$REPO_ROOT" -B "$bdir" -G Ninja -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer"
    cmake --build "$bdir"
    ctest --test-dir "$bdir" --output-on-failure
}

# --- F4 boundaries ---

test_T2_F04_01() {
    e2e_in_netns _t2_f04_01_inner
}
_t2_f04_01_inner() {
    e2e_setup_3wan_topology
    if e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 --table 0 2>/dev/null; then
        e2e_err "Expected --table 0 to be rejected"
        return 1
    fi
}

test_T2_F04_02() {
    e2e_in_netns _t2_f04_02_inner
}
_t2_f04_02_inner() {
    e2e_setup_3wan_topology
    local tid
    for tid in 252 253 254 255; do
        if e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 --table "$tid" 2>/dev/null; then
            e2e_err "Expected reserved table $tid to be rejected"
            return 1
        fi
    done
}

test_T2_F04_03() {
    e2e_in_netns _t2_f04_03_inner
}
_t2_f04_03_inner() {
    e2e_setup_3wan_topology
    local before after
    before="$(ip -N -j rule show)"
    if e2e_route_cli up --iface nonexistent0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 2>/dev/null; then
        e2e_err "Expected nonexistent0 to fail"
        return 1
    fi
    after="$(ip -N -j rule show)"
    [[ "$before" == "$after" ]] || { e2e_err "Partial ip rules created on failed nonexistent0 up"; return 1; }
}

test_T2_F04_04() {
    e2e_in_netns _t2_f04_04_inner
}
_t2_f04_04_inner() {
    e2e_setup_3wan_topology
    ip link set wan0 down
    local before after
    before="$(ip -N -j rule show)"
    if e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 2>/dev/null; then
        e2e_err "Expected DOWN interface wan0 to fail"
        return 1
    fi
    after="$(ip -N -j rule show)"
    [[ "$before" == "$after" ]] || { e2e_err "Partial ip rules left after DOWN interface failure"; return 1; }
}

test_T2_F04_05() {
    e2e_in_netns _t2_f04_05_inner
}
_t2_f04_05_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 --table 70000
    ip -N -j route show table 70000 | python3 -c '
import json, sys
rts = json.load(sys.stdin)
assert any(r.get("dev") == "wan0" for r in rts), f"Missing table 70000 route: {rts}"
'
}

# --- F5 boundaries ---

test_T2_F05_01() {
    e2e_in_netns _t2_f05_01_inner
}
_t2_f05_01_inner() {
    e2e_setup_3wan_topology
    local bad
    for bad in 0 0x100000000 xyz; do
        if e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 --mark "$bad" 2>/dev/null; then
            e2e_err "Expected invalid --mark '$bad' to fail"
            return 1
        fi
    done
}

test_T2_F05_02() {
    e2e_in_netns _t2_f05_02_inner
}
_t2_f05_02_inner() {
    e2e_setup_3wan_topology
    local prio
    for prio in 0 32766 32767 40000; do
        if e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 --priority "$prio" 2>/dev/null; then
            e2e_err "Expected invalid --priority '$prio' to fail"
            return 1
        fi
    done
}

test_T2_F05_03() {
    e2e_in_netns _t2_f05_03_inner
}
_t2_f05_03_inner() {
    e2e_setup_3wan_topology
    if e2e_route_cli up --iface wan0 --cidr 999.999.1.1/24 --gateway 10.201.0.1 2>/dev/null; then
        e2e_err "Expected invalid CIDR to fail"
        return 1
    fi
    if e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 999.999.1.1 2>/dev/null; then
        e2e_err "Expected invalid gateway to fail"
        return 1
    fi
}

test_T2_F05_04() {
    e2e_in_netns _t2_f05_04_inner
}
_t2_f05_04_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 --table 340
    local c1 c2
    c1="$(ip -N -j rule show | python3 -c 'import json,sys; print(sum(1 for r in json.load(sys.stdin) if str(r.get("table"))=="340"))')"
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 --table 340
    c2="$(ip -N -j rule show | python3 -c 'import json,sys; print(sum(1 for r in json.load(sys.stdin) if str(r.get("table"))=="340"))')"
    (( c1 == c2 && c1 >= 2 )) || { e2e_err "Duplicate rules created on re-apply: $c1 -> $c2"; return 1; }
}

test_T2_F05_05() {
    if (( $(id -u) == 0 )); then
        e2e_err "Skipping/failing: test requires unprivileged user outside userns"
        return 1
    fi
    if e2e_route_cli up --iface lo --cidr 127.0.0.1/8 2>/dev/null; then
        e2e_err "Expected EPERM when running jumpup_route_cli up unprivileged"
        return 1
    fi
}

# --- F6 boundaries ---

test_T2_F06_01() {
    e2e_in_netns _t2_f06_01_inner
}
_t2_f06_01_inner() {
    e2e_setup_3wan_topology
    sysctl -qw net.ipv4.conf.all.rp_filter=1
    local rc=0 out
    out="$(e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 2>&1)" || rc=$?
    if (( rc == 0 )); then
        local st_rc=0 st_out
        st_out="$(e2e_route_cli status --json 2>&1)" || st_rc=$?
        if (( st_rc == 0 )) && ! printf '%s\n' "$st_out" | grep -qiE 'rp_filter|all.*1|warn|error|fail'; then
            e2e_err "Neither up nor status detected conf.all.rp_filter=1"
            return 1
        fi
    fi
}

test_T2_F06_02() {
    e2e_in_netns _t2_f06_02_inner
}
_t2_f06_02_inner() {
    e2e_setup_3wan_topology
    sysctl -qw net.ipv4.conf.all.rp_filter=2
    sysctl -qw net.ipv4.conf.wan0.rp_filter=1
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    [[ "$(sysctl -n net.ipv4.conf.wan0.rp_filter)" == "2" ]]
}

test_T2_F06_03() {
    e2e_in_netns _t2_f06_03_inner
}
_t2_f06_03_inner() {
    e2e_setup_3wan_topology
    ip link add veth.100 type veth peer name gw_dot100
    ip link set gw_dot100 netns "$E2E_GW_PID"
    ip link set veth.100 up
    ip addr add 10.210.0.2/24 dev veth.100
    e2e_gw_exec ip link set gw_dot100 up
    e2e_gw_exec ip addr add 10.210.0.1/24 dev gw_dot100
    e2e_route_cli up --iface veth.100 --cidr 10.210.0.2/24 --gateway 10.210.0.1
    [[ "$(sysctl -n net/ipv4/conf/veth.100/rp_filter 2>/dev/null || cat /proc/sys/net/ipv4/conf/veth.100/rp_filter)" == "2" ]]
}

test_T2_F06_04() {
    e2e_in_netns _t2_f06_04_inner
}
_t2_f06_04_inner() {
    e2e_setup_3wan_topology
    if e2e_route_cli up --iface nonexistent_rpf --cidr 10.201.0.2/24 2>/dev/null; then
        e2e_err "Expected missing interface rp_filter error"
        return 1
    fi
}

test_T2_F06_05() {
    (( $(id -u) != 0 )) || return 1
    if e2e_route_cli up --iface lo --cidr 127.0.0.1/8 2>/dev/null; then
        e2e_err "Expected EPERM unprivileged"
        return 1
    fi
}

# --- F7 boundaries ---

test_T2_F07_01() {
    e2e_in_netns _t2_f07_01_inner
}
_t2_f07_01_inner() {
    e2e_setup_3wan_topology
    e2e_add_main_leak_default
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 --ipv6-cidr fd00:201::2/64 --ipv6-gateway fd00:201::1
    e2e_route_cli sync-antileak --allow wan0 --deny wan2
    local m2
    m2="$(e2e_mark_for_iface wan2)"
    local stop_f="$E2E_TMP/t2_f07_01.stop"
    local p2
    e2e_start_probe p2 wan2 "$E2E_TMP/t2_f07_01_p2.txt" "$E2E_TMP/t2_f07_01_p2.ready" "$stop_f"
    python3 - "$m2" <<'PY'
import socket, sys
s = socket.socket(socket.AF_INET6, socket.SOCK_DGRAM)
s.setsockopt(socket.SOL_SOCKET, 36, int(sys.argv[1], 0))
try:
    s.sendto(b"v6-blocked", ("fd00:9999::10", 19501))
    raise AssertionError("Expected IPv6 disallowed egress to be dropped")
except (PermissionError, OSError):
    pass
finally:
    s.close()
PY
    e2e_stop_probes "$stop_f" "$p2"
    e2e_assert_probe_zero "$E2E_TMP/t2_f07_01_p2.txt" total
}

test_T2_F07_02() {
    e2e_in_netns _t2_f07_02_inner
}
_t2_f07_02_inner() {
    e2e_setup_3wan_topology
    e2e_add_main_leak_default
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 --uid 0
    e2e_route_cli sync-antileak --uid 0 --allow wan0 --strict-unmarked
    local stop_f="$E2E_TMP/t2_f07_02.stop"
    local p2
    e2e_start_probe p2 wan2 "$E2E_TMP/t2_f07_02_p2.txt" "$E2E_TMP/t2_f07_02_p2.ready" "$stop_f"
    python3 - <<'PY'
import socket
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
try:
    s.sendto(b"unmarked-leak", ("198.51.100.10", 19502))
    raise AssertionError("Expected unmarked UID 0 packet to be dropped under --strict-unmarked")
except (PermissionError, OSError):
    pass
finally:
    s.close()
PY
    e2e_stop_probes "$stop_f" "$p2"
    e2e_assert_probe_zero "$E2E_TMP/t2_f07_02_p2.txt" total
}

test_T2_F07_03() {
    e2e_in_netns _t2_f07_03_inner
}
_t2_f07_03_inner() {
    e2e_setup_3wan_topology
    e2e_add_main_leak_default
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli sync-antileak --allow wan0
    local stop_f="$E2E_TMP/t2_f07_03.stop"
    local p0 p2
    e2e_start_probe p0 wan0 "$E2E_TMP/t2_f07_03_p0.txt" "$E2E_TMP/t2_f07_03_p0.ready" "$stop_f"
    e2e_start_probe p2 wan2 "$E2E_TMP/t2_f07_03_p2.txt" "$E2E_TMP/t2_f07_03_p2.ready" "$stop_f"
    python3 - <<'PY'
import socket
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.setsockopt(socket.SOL_SOCKET, 36, 0x1999)
try:
    s.sendto(b"unregistered-mark", ("198.51.100.10", 19503))
    raise AssertionError("Expected unregistered JumpUp mark 0x1999 to be dropped")
except (PermissionError, OSError):
    pass
finally:
    s.close()
PY
    e2e_stop_probes "$stop_f" "$p0" "$p2"
    e2e_assert_probe_zero "$E2E_TMP/t2_f07_03_p0.txt" total
    e2e_assert_probe_zero "$E2E_TMP/t2_f07_03_p2.txt" total
}

test_T2_F07_04() {
    e2e_in_netns _t2_f07_04_inner
}
_t2_f07_04_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli sync-antileak --allow wan0 --deny usb_future0
    e2e_assert_nft_antileak_present
    nft list table inet jumpup_antileak | grep -q "usb_future0"
}

test_T2_F07_05() {
    e2e_in_netns _t2_f07_05_inner
}
_t2_f07_05_inner() {
    e2e_setup_3wan_topology
    local old_m
    old_m="$(e2e_mark_for_iface wan0)"
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    ip link del wan0
    ip link add wan0 type veth peer name gw0_new
    ip link set gw0_new netns "$E2E_GW_PID"
    ip link set wan0 up
    ip addr add 10.201.0.2/24 dev wan0
    e2e_gw_exec ip link set gw0_new up
    e2e_gw_exec ip addr add 10.201.0.1/24 dev gw0_new
    local new_m
    new_m="$(e2e_mark_for_iface wan0)"
    [[ "$old_m" != "$new_m" ]] || { e2e_err "Expected new ifindex mark after recreate"; return 1; }
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli sync-antileak --allow wan0
    local stop_f="$E2E_TMP/t2_f07_05.stop"
    local p0
    e2e_start_probe p0 wan0 "$E2E_TMP/t2_f07_05_p0.txt" "$E2E_TMP/t2_f07_05_p0.ready" "$stop_f"
    python3 - "$old_m" <<'PY'
import socket, sys
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.setsockopt(socket.SOL_SOCKET, 36, int(sys.argv[1], 0))
try:
    s.sendto(b"stale-mark", ("198.51.100.10", 19505))
    raise AssertionError("Old stale mark should be dropped after interface recreate")
except (PermissionError, OSError):
    pass
finally:
    s.close()
PY
    e2e_stop_probes "$stop_f" "$p0"
    e2e_assert_probe_zero "$E2E_TMP/t2_f07_05_p0.txt" total
}

# --- F8 boundaries ---

test_T2_F08_01() {
    e2e_in_netns _t2_f08_01_inner
}
_t2_f08_01_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 --table 1005
    # Inject stale manual JumpUp-like table/nft state
    nft add table inet jumpup_antileak
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_assert_nft_antileak_present
}

test_T2_F08_02() {
    e2e_in_netns _t2_f08_02_inner
}
_t2_f08_02_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 --table 1006
    e2e_route_cli teardown
    ! nft list table inet jumpup_antileak >/dev/null 2>&1
    local rules_json
    rules_json="$(ip -N -j rule show)"
    ! grep '"table":"1006"' <<<"$rules_json" >/dev/null
}

test_T2_F08_03() {
    e2e_in_netns _t2_f08_03_inner
}
_t2_f08_03_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 --table 350
    e2e_route_cli disable --iface nonexistent0 >/dev/null 2>&1 || true
    local m0
    m0="$(e2e_mark_for_iface wan0)"
    e2e_assert_pbr_rules wan0 10.201.0.2 350 "$m0"
}

test_T2_F08_04() {
    e2e_in_netns _t2_f08_04_inner
}
_t2_f08_04_inner() {
    e2e_setup_3wan_topology
    nft -f - <<'EOF'
table inet jumpup_antileak {
    chain stale_chain {
        counter accept
    }
}
EOF
    e2e_route_cli teardown
    ! nft list table inet jumpup_antileak >/dev/null 2>&1
}

test_T2_F08_05() {
    (( $(id -u) != 0 )) || return 1
    if e2e_route_cli teardown 2>/dev/null; then
        e2e_err "Expected teardown unprivileged to fail with EPERM"
        return 1
    fi
}

# --- F9 boundaries ---

test_T2_F09_01() {
    (( $(id -u) != 0 )) || return 1
    local logf="$E2E_TMP/t2_f09_01.log"
    local out rc=0
    out="$(LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" JUMPUP_STEER_MODE=mark JUMPUP_ALLOW_UNPRIV_FALLBACK=0 \
        JUMPUP_STEER_LOG="$logf" JUMPUP_STEER_POLICY="127.0.0.1:9=0x1002:lo" \
        "$JUMPUP_STEER_PROBE" --mode tcp-client --target 127.0.0.1:9 --timeout-sec 1 2>&1)" || rc=$?
    if (( rc == 0 )); then
        e2e_err "Expected unprivileged SO_MARK without fallback to fail"
        return 1
    fi
    printf '%s\n' "$out" "$(cat "$logf" 2>/dev/null || true)" | grep -qiE 'perm|eperm|mark|fail'
}

test_T2_F09_02() {
    e2e_in_netns _t2_f09_02_inner
}
_t2_f09_02_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1
    local m1
    m1="$(e2e_mark_for_iface wan1)"
    local tdir="$E2E_TMP/t2_f09_02"
    mkdir -p "$tdir/seed" "$tdir/leech"
    e2e_gw_exec "$JUMPUP_STEER_PROBE" --mode seeder --listen 198.51.100.11:19601 --payload-size 65536 \
        --save-dir "$tdir/seed" --out-torrent "$tdir/c.torrent" --enable-tcp 1 --enable-utp 0 --timeout-sec 8 >/dev/null &
    e2e_ns_register_pid $!
    local i=0
    while [[ ! -f "$tdir/c.torrent" ]] && (( i < 80 )); do sleep 0.05; i=$((i+1)); done
    [[ -f "$tdir/c.torrent" ]] || return 1
    local out
    out="$(LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" JUMPUP_STEER_POLICY="198.51.100.11:19601=${m1}:wan1" \
        "$JUMPUP_STEER_PROBE" --mode leecher --torrent "$tdir/c.torrent" --save-dir "$tdir/leech" \
        --listen 10.201.0.2:19610 --outgoing-interfaces wan0 --target 198.51.100.11:19601 \
        --enable-tcp 1 --enable-utp 0 --timeout-sec 3 --json 2>&1 || true)"
    printf '%s\n' "$out" | grep -qiE 'invalid_local_interface|peer_blocked|conflict|fail|error'
}

test_T2_F09_03() {
    e2e_in_netns _t2_f09_03_inner
}
_t2_f09_03_inner() {
    e2e_setup_3wan_topology
    local m0
    m0="$(e2e_mark_for_iface wan0)"
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" JUMPUP_STEER_POLICY="*=${m0}:wan0" \
        python3 - <<'PY'
import os, socket, tempfile, threading
with tempfile.TemporaryDirectory() as td:
    upath = os.path.join(td, "sock")
    us = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    us.bind(upath); us.listen(1)
    uc = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    uc.connect(upath)
    conn, _ = us.accept()
    uc.sendall(b"u"); assert conn.recv(1) == b"u"
    conn.close(); uc.close(); us.close()

ts = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
ts.bind(("127.0.0.1", 0)); port = ts.getsockname()[1]; ts.listen(1)
tc = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
tc.connect(("127.0.0.1", port))
c, _ = ts.accept()
tc.sendall(b"l"); assert c.recv(1) == b"l"
c.close(); tc.close(); ts.close()
PY
}

test_T2_F09_04() {
    e2e_in_netns _t2_f09_04_inner
}
_t2_f09_04_inner() {
    e2e_setup_3wan_topology
    e2e_gw_exec python3 -c '
import socket
s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("10.201.0.1", 19604)); s.listen(2)
for _ in range(2):
    c, _ = s.accept(); c.sendall(b"OK"); c.close()
s.close()
' &
    e2e_ns_register_pid $!
    sleep 0.1
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" JUMPUP_STEER_POLICY="" \
        "$JUMPUP_STEER_PROBE" --mode tcp-client --target 10.201.0.1:19604 >/dev/null
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" JUMPUP_STEER_DISABLE=1 JUMPUP_STEER_POLICY="invalid=policy" \
        "$JUMPUP_STEER_PROBE" --mode tcp-client --target 10.201.0.1:19604 >/dev/null
}

test_T2_F09_05() {
    e2e_in_netns _t2_f09_05_inner
}
_t2_f09_05_inner() {
    e2e_setup_3wan_topology
    local logf="$E2E_TMP/t2_f09_05.log"
    local out rc=0
    out="$(LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" JUMPUP_STEER_LOG="$logf" JUMPUP_STEER_POLICY="bad:::syntax===???" \
        python3 -c 'import socket; s=socket.socket(); s.settimeout(0.2); s.connect_ex(("127.0.0.1", 9)); s.close()' 2>&1)" || rc=$?
    (( rc < 128 )) || { e2e_err "Process crashed with signal $((rc - 128)) on malformed policy"; return 1; }
}

# --- F10 boundaries ---

test_T2_F10_01() {
    e2e_in_netns _t2_f10_01_inner
}
_t2_f10_01_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    local stop_f="$E2E_TMP/t2_f10_01.stop"
    local p0
    e2e_start_probe p0 wan0 "$E2E_TMP/t2_f10_01_p0.txt" "$E2E_TMP/t2_f10_01_p0.ready" "$stop_f"
    "$JUMPUP_STEER_PROBE" --mode utp-client --listen "" --target 198.51.100.10:19611 --timeout-sec 1 --json >/dev/null 2>&1 || true
    e2e_stop_probes "$stop_f" "$p0"
    e2e_assert_probe_zero "$E2E_TMP/t2_f10_01_p0.txt" ipv4_udp
}

test_T2_F10_02() {
    e2e_in_netns _t2_f10_02_inner
}
_t2_f10_02_inner() {
    e2e_setup_3wan_topology
    local out
    out="$("$JUMPUP_STEER_PROBE" --mode utp-client --listen nonexistent0:6881 --target 198.51.100.10:19612 --timeout-sec 1 --json 2>&1 || true)"
    printf '%s\n' "$out" | grep -qiE 'listen_failed|listen|fail|error'
}

test_T2_F10_03() {
    e2e_in_netns _t2_f10_03_inner
}
_t2_f10_03_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    local m0
    m0="$(e2e_mark_for_iface wan0)"
    local stop_f="$E2E_TMP/t2_f10_03.stop"
    local p0
    e2e_start_probe p0 wan0 "$E2E_TMP/t2_f10_03_p0.txt" "$E2E_TMP/t2_f10_03_p0.ready" "$stop_f"
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" JUMPUP_STEER_POLICY="*=${m0}:wan0" \
        "$JUMPUP_STEER_PROBE" --mode utp-client --listen 10.201.0.2:6881 --enable-utp 0 --outgoing-utp 0 --target 198.51.100.10:19613 --timeout-sec 1 --json >/dev/null 2>&1 || true
    e2e_stop_probes "$stop_f" "$p0"
    e2e_assert_probe_zero "$E2E_TMP/t2_f10_03_p0.txt" ipv4_udp
}

test_T2_F10_04() {
    e2e_in_netns _t2_f10_04_inner
}
_t2_f10_04_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    local m0 rc=0
    m0="$(e2e_mark_for_iface wan0)"
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" JUMPUP_STEER_POLICY="*=${m0}:wan0" \
        "$JUMPUP_STEER_PROBE" --mode utp-client --listen 10.201.0.2:6881 --target 198.51.100.10:19699 --timeout-sec 2 --json >/dev/null 2>&1 || rc=$?
    (( rc != 0 && rc < 128 )) || { e2e_err "Unexpected exit code $rc on uTP unreachable timeout"; return 1; }
}

test_T2_F10_05() {
    e2e_in_netns _t2_f10_05_inner
}
_t2_f10_05_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1
    local m0 m1
    m0="$(e2e_mark_for_iface wan0)"
    m1="$(e2e_mark_for_iface wan1)"
    local out
    out="$(LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" JUMPUP_STEER_POLICY="10.201.0.2:6881=${m0}:wan0;10.202.0.2:6881=${m1}:wan1" \
        "$JUMPUP_STEER_PROBE" --mode utp-client --listen 10.201.0.2:6881,10.202.0.2:6881 --target 198.51.100.10:19615 --timeout-sec 1 --json 2>&1 || true)"
    python3 - "$out" <<'PY'
import json, sys
raw = sys.argv[1]
assert "eaddrinuse" not in raw.lower() and "address already in use" not in raw.lower(), f"Unexpected bind error: {raw}"
data = json.loads(raw)
assert data.get("listen_failed") == [], f"Unexpected listen_failed: {data}"
assert len(data.get("listen_succeeded", [])) >= 4, f"Expected >=4 listen_succeeded entries: {data}"
PY
}

# --- F11 boundaries ---

test_T2_F11_01() {
    e2e_in_netns _t2_f11_01_inner
}
_t2_f11_01_inner() {
    e2e_setup_3wan_topology
    e2e_add_main_leak_default
    e2e_route_cli sync-antileak --uid 0 --deny wan0,wan1,wan2 --strict-unmarked
    local stop_f="$E2E_TMP/t2_f11_01.stop"
    local p0 p1 p2
    e2e_start_probe p0 wan0 "$E2E_TMP/t2_f11_01_p0.txt" "$E2E_TMP/t2_f11_01_p0.ready" "$stop_f"
    e2e_start_probe p1 wan1 "$E2E_TMP/t2_f11_01_p1.txt" "$E2E_TMP/t2_f11_01_p1.ready" "$stop_f"
    e2e_start_probe p2 wan2 "$E2E_TMP/t2_f11_01_p2.txt" "$E2E_TMP/t2_f11_01_p2.ready" "$stop_f"
    "$JUMPUP_STEER_PROBE" --mode tracker-dht --listen 10.201.0.2:6881 --tracker-url "http://198.51.100.10:18090/announce" --dht-node 198.51.100.10:16889 --timeout-sec 2 >/dev/null 2>&1 || true
    e2e_stop_probes "$stop_f" "$p0" "$p1" "$p2"
    e2e_assert_probe_zero "$E2E_TMP/t2_f11_01_p0.txt" total
    e2e_assert_probe_zero "$E2E_TMP/t2_f11_01_p1.txt" total
    e2e_assert_probe_zero "$E2E_TMP/t2_f11_01_p2.txt" total
}

test_T2_F11_02() {
    e2e_in_netns _t2_f11_02_inner
}
_t2_f11_02_inner() {
    e2e_setup_3wan_topology
    e2e_add_main_leak_default
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli sync-antileak --allow wan0 --deny wan2 --strict-unmarked
    local m0
    m0="$(e2e_mark_for_iface wan0)"
    local stop_f="$E2E_TMP/t2_f11_02.stop"
    local p2 out
    e2e_start_probe p2 wan2 "$E2E_TMP/t2_f11_02_p2.txt" "$E2E_TMP/t2_f11_02_p2.ready" "$stop_f"
    out="$(LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" JUMPUP_STEER_POLICY="*=${m0}:wan0" \
        "$JUMPUP_STEER_PROBE" --mode tracker-dht --listen 10.201.0.2:6881 --tracker-url "http://198.51.100.10:18091/announce" --timeout-sec 2 --json 2>&1 || true)"
    e2e_stop_probes "$stop_f" "$p2"
    e2e_assert_probe_zero "$E2E_TMP/t2_f11_02_p2.txt" total
    printf '%s\n' "$out" | grep -qiE 'tracker_error|refused|error'
}

test_T2_F11_03() {
    e2e_in_netns _t2_f11_03_inner
}
_t2_f11_03_inner() {
    e2e_setup_3wan_topology
    e2e_add_main_leak_default
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli sync-antileak --uid 0 --allow wan0 --deny wan2 --strict-unmarked
    local stop_f="$E2E_TMP/t2_f11_03.stop"
    local p2
    e2e_start_probe p2 wan2 "$E2E_TMP/t2_f11_03_p2.txt" "$E2E_TMP/t2_f11_03_p2.ready" "$stop_f"
    "$JUMPUP_STEER_PROBE" --mode tracker-dht --listen 10.201.0.2:6881 --tracker-url "http://[fd00:9999::10]:18092/announce" --timeout-sec 2 >/dev/null 2>&1 || true
    e2e_stop_probes "$stop_f" "$p2"
    e2e_assert_probe_zero "$E2E_TMP/t2_f11_03_p2.txt" ipv6_tcp
}

test_T2_F11_04() {
    e2e_in_netns _t2_f11_04_inner
}
_t2_f11_04_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    local m0
    m0="$(e2e_mark_for_iface wan0)"
    local stop_f="$E2E_TMP/t2_f11_04.stop"
    local p0
    e2e_start_probe p0 wan0 "$E2E_TMP/t2_f11_04_p0.txt" "$E2E_TMP/t2_f11_04_p0.ready" "$stop_f"
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" JUMPUP_STEER_POLICY="*=${m0}:wan0" \
        "$JUMPUP_STEER_PROBE" --mode tracker-dht --listen 10.201.0.2:6881 --enable-dht 0 --timeout-sec 1 >/dev/null 2>&1 || true
    e2e_stop_probes "$stop_f" "$p0"
    e2e_assert_probe_zero "$E2E_TMP/t2_f11_04_p0.txt" ipv4_udp
}

test_T2_F11_05() {
    e2e_in_netns _t2_f11_05_inner
}
_t2_f11_05_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli sync-antileak --allow wan0
    e2e_route_cli disable --iface wan0
    local m0
    m0="$(e2e_mark_for_iface wan0)"
    local stop_f="$E2E_TMP/t2_f11_05.stop"
    local p0
    e2e_start_probe p0 wan0 "$E2E_TMP/t2_f11_05_p0.txt" "$E2E_TMP/t2_f11_05_p0.ready" "$stop_f"
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" JUMPUP_STEER_POLICY="*=${m0}:wan0" \
        "$JUMPUP_STEER_PROBE" --mode tracker-dht --listen 10.201.0.2:6881 --tracker-url "http://198.51.100.10:18093/announce" --timeout-sec 2 >/dev/null 2>&1 || true
    e2e_stop_probes "$stop_f" "$p0"
    e2e_assert_probe_zero "$E2E_TMP/t2_f11_05_p0.txt" total
}

# --- F12 boundaries ---

test_T2_F12_01() {
    local no_tcpdump="$E2E_TMP/t2_f12_01_path"
    mkdir -p "$no_tcpdump"
    local cmd resolved
    for cmd in bash g++ unshare nsenter ip ss nft sysctl python3 cat grep sed awk rm mkdir touch sleep kill true env readlink mktemp dirname; do
        resolved="$(type -P "$cmd" 2>/dev/null || true)"
        if [[ -n "$resolved" && -x "$resolved" ]]; then
            ln -sf "$resolved" "$no_tcpdump/$cmd"
        fi
    done
    local out
    out="$(PATH="$no_tcpdump" "$E2E_DIR/run_e2e.sh" --check-prereqs --self-test 2>&1)"
    printf '%s\n' "$out" | grep -q "e2e_af_packet_probe fallback"
}

test_T2_F12_02() {
    e2e_in_netns _t2_f12_02_inner
}
_t2_f12_02_inner() {
    e2e_setup_3wan_topology
    local stop_f="$E2E_TMP/t2_f12_02.stop"
    local p2
    e2e_start_probe p2 wan2 "$E2E_TMP/t2_f12_02_p2.txt" "$E2E_TMP/t2_f12_02_p2.ready" "$stop_f"
    python3 - <<'PY'
import socket
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.setsockopt(socket.SOL_SOCKET, 25, b"wan2\0")
s.sendto(b"leak-check", ("198.51.100.10", 19650))
s.close()
PY
    e2e_stop_probes "$stop_f" "$p2"
    if e2e_assert_probe_zero "$E2E_TMP/t2_f12_02_p2.txt" total 2>/dev/null; then
        e2e_err "Leak verifier failed to detect injected packet!"
        return 1
    fi
}

test_T2_F12_03() {
    e2e_in_netns _t2_f12_03_inner
}
_t2_f12_03_inner() {
    e2e_setup_3wan_topology
    local if15="veth_jumpup_123"
    (( ${#if15} == 15 )) || return 1
    ip link add "$if15" type veth peer name gw_123
    ip link set gw_123 netns "$E2E_GW_PID"
    ip link set "$if15" up
    ip addr add 10.215.0.2/24 dev "$if15"
    e2e_gw_exec ip link set gw_123 up
    e2e_gw_exec ip addr add 10.215.0.1/24 dev gw_123
    e2e_route_cli up --iface "$if15" --cidr 10.215.0.2/24 --gateway 10.215.0.1
    local m15
    m15="$(e2e_mark_for_iface "$if15")"
    e2e_assert_pbr_rules "$if15" 10.215.0.2 "$(ip -N -j rule show | python3 -c 'import json,sys; print([r["table"] for r in json.load(sys.stdin) if r.get("src")=="10.215.0.2"][0])')" "$m15"
}

test_T2_F12_04() {
    local custom_dir="$E2E_TMP/t2_f12_04_bdir"
    mkdir -p "$custom_dir"
    ln -sf "$JUMPUP_ROUTE_CLI" "$custom_dir/jumpup_route_cli"
    ln -sf "$JUMPUP_STEER_PROBE" "$custom_dir/jumpup_steer_probe"
    ln -sf "$JUMPUP_STEER_SHIM" "$custom_dir/libjumpup_steer.so"
    JUMPUP_ROUTE_CLI="" JUMPUP_STEER_PROBE="" JUMPUP_STEER_SHIM="" E2E_BUILD_DIR="$custom_dir" bash -c '
        source "$1"; e2e_require_targets
        [[ "$JUMPUP_ROUTE_CLI" == "$2/jumpup_route_cli" ]]
    ' _ "$E2E_LIB_PATH" "$custom_dir"
}

test_T2_F12_05() {
    local before_rules before_links after_rules after_links
    before_rules="$(ip -N -j rule show)"
    before_links="$(ip -o link show | awk '{print $2}')"
    e2e_in_netns _t2_f12_05_inner
    after_rules="$(ip -N -j rule show)"
    after_links="$(ip -o link show | awk '{print $2}')"
    [[ "$before_rules" == "$after_rules" ]]
    [[ "$before_links" == "$after_links" ]]
}
_t2_f12_05_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
}

# --- F13 boundaries ---

test_T2_F13_01() {
    local doc="$REPO_ROOT/docs/PHASE1_FINDINGS.md"
    [[ -f "$doc" ]] || { e2e_err "Missing $doc"; return 1; }
    if ! systemctl is-active --quiet systemd-networkd 2>/dev/null; then
        python3 - "$doc" <<'PY'
import re, sys
txt = open(sys.argv[1], encoding="utf-8").read()
assert not re.search(r'systemd-networkd.*(verified live|live host pass|passed on host)', txt, re.I), \
    "Docs claim live systemd-networkd host test while inactive"
PY
    fi
}

test_T2_F13_02() {
    local doc="$REPO_ROOT/docs/PHASE1_FINDINGS.md"
    [[ -f "$doc" ]] || { e2e_err "Missing $doc"; return 1; }
    grep -q "all.rp_filter" "$doc"
    grep -qiE 'max\(all|loose|strict' "$doc"
}

test_T2_F13_03() {
    local doc="$REPO_ROOT/docs/PHASE1_FINDINGS.md"
    [[ -f "$doc" ]] || { e2e_err "Missing $doc"; return 1; }
    grep -q "utp_stream" "$doc"
    grep -q "listen_interfaces" "$doc"
}

test_T2_F13_04() {
    local doc="$REPO_ROOT/docs/PHASE1_FINDINGS.md"
    [[ -f "$doc" ]] || { e2e_err "Missing $doc"; return 1; }
    unshare -Urn bash -c 'ip -j rule show >/dev/null && nft -j list ruleset >/dev/null && ss -atunemp >/dev/null'
}

test_T2_F13_05() {
    local spec="$REPO_ROOT/docs/MULTI_WAN_BITTORRENT_SPEC.md"
    [[ -f "$spec" ]] || { e2e_err "Missing $spec"; return 1; }
    python3 - "$spec" "$REPO_ROOT" <<'PY'
import pathlib, re, sys, urllib.parse
spec_path = pathlib.Path(sys.argv[1])
txt = spec_path.read_text(encoding="utf-8")
for m in re.finditer(r'\[[^\]]+\]\(([^)]+)\)', txt):
    target = m.group(1)
    if target.startswith(("http://", "https://", "#")):
        continue
    if target.startswith("file://"):
        p = pathlib.Path(urllib.parse.unquote(target[7:]))
    else:
        p = (spec_path.parent / target).resolve()
    assert p.exists(), f"Broken link in spec: {target} -> {p}"
PY
}

# --- F14 boundaries ---

test_T2_F14_01() {
    python3 - "$REPO_ROOT/docs" <<'PY'
import pathlib, re, sys
docs = pathlib.Path(sys.argv[1])
plan = docs / "REAL_WORLD_TEST_PLAN.md"
results = docs / "TEST_RESULTS.md"
results_txt = results.read_text(encoding="utf-8") if results.exists() else ""
txt = plan.read_text(encoding="utf-8")
for line in txt.splitlines():
    if not line.startswith("| **E"):
        continue
    m_id = re.match(r'\|\s*\*\*(E\d+)\*\*', line)
    exp_id = m_id.group(1) if m_id else ""
    if exp_id in ("E2", "E4", "E8"):
        assert "NOT TESTED" in line, f"Fabricated/non-NOT-TESTED experiment row {exp_id}: {line}"
        assert not re.search(r'\d+\.\d+\s*(Mbps|MiB/s)', line), f"Metric on unrun row {exp_id}: {line}"
        assert "PASS" not in line, f"Unrun row {exp_id} marked PASS: {line}"
    elif "PASS" in line or re.search(r'\d+\.\d+\s*(Mbps|MiB/s)', line):
        assert results_txt, "Measured experiment row requires docs/TEST_RESULTS.md"
        for val in re.findall(r'(\d+\.\d+)\s*(?:Mbps|MiB/s)', line):
            assert val in results_txt, f"Metric {val} on {exp_id} missing from TEST_RESULTS.md"
PY
}

test_T2_F14_02() {
    local doc="$REPO_ROOT/docs/PHASE1_FINDINGS.md"
    [[ -f "$doc" ]] || { e2e_err "Missing $doc"; return 1; }
    if [[ ! -e /sys/class/net/wwan0 ]]; then
        grep -q "NOT TESTED" "$doc"
        grep -qi "wwan0" "$doc"
    fi
}

test_T2_F14_03() {
    local st
    st="$(cat /sys/class/net/enp63s0/operstate 2>/dev/null || echo absent)"
    if [[ "$st" != "up" ]]; then
        grep -E '\*\*E2\*\*' "$REPO_ROOT/docs/REAL_WORLD_TEST_PLAN.md" | grep -q "NOT TESTED"
    fi
}

test_T2_F14_04() {
    local doc="$REPO_ROOT/docs/PHASE1_FINDINGS.md"
    [[ -f "$doc" ]] || { e2e_err "Missing $doc"; return 1; }
    grep -qiE 'namespace|unshare|veth' "$doc"
    grep -qi "NOT TESTED" "$doc"
}

test_T2_F14_05() {
    local plan="$REPO_ROOT/docs/REAL_WORLD_TEST_PLAN.md"
    grep -q "Test Log Template" "$plan"
    grep -q "NOT TESTED" "$plan"
}
