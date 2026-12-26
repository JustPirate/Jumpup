#!/usr/bin/env bash
# Tier 1: Feature Coverage (70 isolated tests: T1-F01-01 .. T1-F14-05)

TIER1_TESTS=(
    "T1-F01-01|F1|Clean CMake+Ninja configure & build"
    "T1-F01-02|F1|Clean make fallback build via Makefile"
    "T1-F01-03|F1|Inspect ELF dynamic deps of built binaries via ldd"
    "T1-F01-04|F1|Verify libjumpup_steer.so exported dynamic symbols via nm -D"
    "T1-F01-05|F1|Build with clang++ under C++20"
    "T1-F02-01|F2|Parse docs/DEPENDENCIES.md for all core packages and versions"
    "T1-F02-02|F2|Verify license and rationale columns in docs/DEPENDENCIES.md"
    "T1-F02-03|F2|Verify libtorrent-rasterbar version in docs/DEPENDENCIES.md matches host pkg-config"
    "T1-F02-04|F2|Verify build and packet-capture tools documented in docs/DEPENDENCIES.md"
    "T1-F02-05|F2|Cross-check CMakeLists.txt external dependencies against docs/DEPENDENCIES.md"
    "T1-F03-01|F3|Run ctest unit test suite cleanly"
    "T1-F03-02|F3|Run unit test binary with --gtest_list_tests"
    "T1-F03-03|F3|Validate .github/workflows/ci.yml YAML syntax and build/test steps"
    "T1-F03-04|F3|Verify CI workflow invokes both unit tests and unshare -Urn integration checks"
    "T1-F03-05|F3|Run unit tests with --gtest_repeat=3 --gtest_shuffle"
    "T1-F04-01|F4|jumpup_route_cli up creates table >= 200 with link and default route"
    "T1-F04-02|F4|Create routing tables for 2 WANs (wan0, wan1) with distinct IDs >= 200"
    "T1-F04-03|F4|Create routing table with explicit --table 305 (> 255) via 32-bit RTA_TABLE"
    "T1-F04-04|F4|Inspect rtm_protocol tag on JumpUp routes via ip -N -j"
    "T1-F04-05|F4|Re-run jumpup_route_cli up with updated gateway without duplicate defaults"
    "T1-F05-01|F5|jumpup_route_cli up adds fwmark rule (0x1000+ifindex) at priority < 32766"
    "T1-F05-02|F5|jumpup_route_cli up adds from <ip>/32 source rule at priority < 32766"
    "T1-F05-03|F5|Multi-WAN setup assigns distinct unique priorities < 32766 for wan0 and wan1"
    "T1-F05-04|F5|ip route get with mark resolves via assigned WAN table"
    "T1-F05-05|F5|ip route get with from <wan1_ip> resolves via wan1 table"
    "T1-F06-01|F6|jumpup_route_cli up raises wan0.rp_filter from 0 to 2"
    "T1-F06-02|F6|jumpup_route_cli up sets wan0.rp_filter from 1 to 2"
    "T1-F06-03|F6|Configure 2 WANs and verify both have rp_filter == 2"
    "T1-F06-04|F6|jumpup_route_cli status --json reports rp_filter=2 healthy when all.rp_filter=0"
    "T1-F06-05|F6|Asymmetric marked reply traffic succeeds across wan0/wan1 with rp_filter=2"
    "T1-F07-01|F7|jumpup_route_cli up/sync-antileak creates table inet jumpup_antileak output hook"
    "T1-F07-02|F7|Allowed marked TCP packet traverses wan0 with 0 drops"
    "T1-F07-03|F7|Mismatched mark+device (mark_wan0 forced out wan1) dropped by jumpup_antileak"
    "T1-F07-04|F7|jumpup_route_cli disable --iface wan0 blocks subsequent egress on wan0"
    "T1-F07-05|F7|Unrelated table inet user_fw preserved untouched by jumpup_route_cli"
    "T1-F08-01|F8|jumpup_route_cli teardown removes jumpup_antileak and all JumpUp rules/tables"
    "T1-F08-02|F8|Repeated jumpup_route_cli teardown exits 0 idempotently"
    "T1-F08-03|F8|Pre-existing static ip rule and table 100 preserved after teardown"
    "T1-F08-04|F8|disable --iface wan0 leaves wan1 operational until full teardown"
    "T1-F08-05|F8|Unrelated nftables table and main-table connectivity remain intact after teardown"
    "T1-F09-01|F9|LD_PRELOAD=libjumpup_steer.so steers Peer A -> wan0 and Peer B -> wan1"
    "T1-F09-02|F9|ss -atunemp shows expected fwmark on active steered TCP connection"
    "T1-F09-03|F9|JUMPUP_STEER_MODE=mark steers outbound TCP via SO_MARK + PBR"
    "T1-F09-04|F9|JUMPUP_STEER_MODE=bind steers outbound TCP via SO_BINDTODEVICE + PBR"
    "T1-F09-05|F9|libtorrent leecher downloads from 2 seeders across wan0 and wan1 via LD_PRELOAD"
    "T1-F10-01|F10|utp-client with per-WAN listen_interfaces binds two distinct marked UDP sockets"
    "T1-F10-02|F10|Outgoing uTP transfer completes over UDP/uTP on wan0"
    "T1-F10-03|F10|Outgoing uTP probe with 2 listen_interfaces records empirical UDP socket selection"
    "T1-F10-04|F10|SO_MARK persists on UDP listen_interfaces sockets across multiple datagrams"
    "T1-F10-05|F10|Probe telemetry documents UDP bind() marking / utp_stream::set_option behavior"
    "T1-F11-01|F11|HTTP tracker announce exits only via approved wan0 (0 packets on wan1)"
    "T1-F11-02|F11|UDP tracker (BEP 15) packets exit only via approved wan0 (0 on wan1)"
    "T1-F11-03|F11|DHT ping/find_node packets exit only via approved wan0 (0 on wan1)"
    "T1-F11-04|F11|Tracker/DHT traffic never leaks onto disallowed wan2 despite main default route"
    "T1-F11-05|F11|Local tracker endpoint observes only approved wan0 source IP 10.201.0.2"
    "T1-F12-01|F12|Repository tests/integration/test_route_mgr_netns.sh passes in unshare -Urn"
    "T1-F12-02|F12|Repository tests/integration/test_libtorrent_steering.sh passes in unshare -Urn"
    "T1-F12-03|F12|Integration harness cleans up background processes with zero orphans"
    "T1-F12-04|F12|Packet-capture leak probe observes >0 frames on active WAN and 0 on disabled WAN"
    "T1-F12-05|F12|Netns harness executes unprivileged (host uid != 0) without sudo"
    "T1-F13-01|F13|docs/PHASE1_FINDINGS.md exists with exact kernel and libtorrent versions"
    "T1-F13-02|F13|docs/PHASE1_FINDINGS.md records empirical findings for Spec Section 8.1-8.3"
    "T1-F13-03|F13|docs/PHASE1_FINDINGS.md accurately reflects NetworkManager vs systemd-networkd state"
    "T1-F13-04|F13|docs/MULTI_WAN_BITTORRENT_SPEC.md synchronized with libtorrent findings"
    "T1-F13-05|F13|Reproducible rp_filter=2 + SO_MARK check matches docs/PHASE1_FINDINGS.md"
    "T1-F14-01|F14|docs/PHASE1_FINDINGS.md marks Spec 8.4 CGNAT & cellular handover NOT TESTED"
    "T1-F14-02|F14|docs/PHASE1_FINDINGS.md marks unavailable physical enp63s0 NOT TESTED"
    "T1-F14-03|F14|docs/REAL_WORLD_TEST_PLAN.md preserves NOT TESTED status on unrun E1-E10"
    "T1-F14-04|F14|docs/ contains zero fabricated hardware throughput/RTT claims (RULES.md 1.1-1.4)"
    "T1-F14-05|F14|Optional MPTCP VPS experiment E8 remains marked NOT TESTED"
)

# --- F1: C++20 Build & Toolchain ---

test_T1_F01_01() {
    command -v cmake >/dev/null 2>&1 || { e2e_err "cmake not installed"; return 1; }
    command -v ninja >/dev/null 2>&1 || { e2e_err "ninja not installed"; return 1; }
    [[ -f "$REPO_ROOT/CMakeLists.txt" ]] || { e2e_err "Missing CMakeLists.txt"; return 1; }
    local bdir="$E2E_TMP/t1_f01_01_build"
    trap "e2e_cleanup_tmp_subdir $(printf '%q' "$bdir")" EXIT
    cmake -S "$REPO_ROOT" -B "$bdir" -G Ninja
    cmake --build "$bdir"
    local saved_bdir="$E2E_BUILD_DIR"
    E2E_BUILD_DIR="$bdir"
    JUMPUP_ROUTE_CLI=""; JUMPUP_STEER_PROBE=""; JUMPUP_STEER_SHIM=""
    e2e_require_targets
    file "$JUMPUP_ROUTE_CLI" "$JUMPUP_STEER_PROBE" "$JUMPUP_STEER_SHIM" | grep -q "ELF"
    E2E_BUILD_DIR="$saved_bdir"
}

test_T1_F01_02() {
    [[ -f "$REPO_ROOT/Makefile" ]] || { e2e_err "Missing Makefile fallback"; return 1; }
    local mdir="$E2E_TMP/t1_f01_02_make"
    trap "e2e_cleanup_tmp_subdir $(printf '%q' "$mdir")" EXIT
    mkdir -p "$mdir"
    make -C "$REPO_ROOT" BUILD_DIR="$mdir"
    local found_rc
    found_rc="$(find "$mdir" -name jumpup_route_cli -type f -executable | head -n1)"
    [[ -n "$found_rc" ]] || { e2e_err "Makefile build did not produce jumpup_route_cli in $mdir"; return 1; }
}

test_T1_F01_03() {
    local ldd_rc ldd_sp
    ldd_rc="$(ldd "$JUMPUP_ROUTE_CLI")"
    ldd_sp="$(ldd "$JUMPUP_STEER_PROBE")"
    grep "libmnl" <<<"$ldd_rc" >/dev/null
    grep "libnftables" <<<"$ldd_rc" >/dev/null
    grep "libtorrent-rasterbar" <<<"$ldd_sp" >/dev/null
    if grep "not found" <<<"$ldd_rc" >/dev/null || grep "not found" <<<"$ldd_sp" >/dev/null; then
        e2e_err "Unresolved shared library in ldd output"
        return 1
    fi
}

test_T1_F01_04() {
    local syms sym
    syms="$(nm -D --defined-only "$JUMPUP_STEER_SHIM" | awk '$2 == "T" { print $3 }')"
    for sym in connect bind setsockopt; do
        grep -Fx -- "$sym" <<<"$syms" >/dev/null || {
            e2e_err "Missing exported symbol '$sym' in $JUMPUP_STEER_SHIM"
            return 1
        }
    done
}

test_T1_F01_05() {
    command -v clang++ >/dev/null 2>&1 || { e2e_err "clang++ not installed"; return 1; }
    command -v cmake >/dev/null 2>&1 || { e2e_err "cmake not installed"; return 1; }
    local bdir="$E2E_TMP/t1_f01_05_clang"
    trap "e2e_cleanup_tmp_subdir $(printf '%q' "$bdir")" EXIT
    CXX=clang++ cmake -S "$REPO_ROOT" -B "$bdir" -G Ninja
    cmake --build "$bdir"
}

# --- F2: Dependency & Version Manifest ---

test_T1_F02_01() {
    local doc="$REPO_ROOT/docs/DEPENDENCIES.md"
    [[ -f "$doc" ]] || { e2e_err "Missing $doc"; return 1; }
    python3 - "$doc" <<'PY'
import re, sys
txt = open(sys.argv[1], encoding="utf-8").read()
required = ["libtorrent-rasterbar", "iproute2", "nftables", "libmnl", "libnftnl", "boost", "gtest"]
for pkg in required:
    assert re.search(rf'\b{re.escape(pkg)}\b', txt), f"Missing package {pkg} in DEPENDENCIES.md"
    assert re.search(rf'{re.escape(pkg)}.*?\d+\.\d+', txt, re.S), f"Missing version for {pkg}"
PY
}

test_T1_F02_02() {
    local doc="$REPO_ROOT/docs/DEPENDENCIES.md"
    [[ -f "$doc" ]] || { e2e_err "Missing $doc"; return 1; }
    python3 - "$doc" <<'PY'
import sys
txt = open(sys.argv[1], encoding="utf-8").read()
low = txt.lower()
assert "license" in low, "Missing license column/field in DEPENDENCIES.md"
assert "rationale" in low or "purpose" in low, "Missing rationale column/field in DEPENDENCIES.md"
assert any(tok in txt for tok in ("BSD", "GPL", "MIT", "LGPL", "BSL", "Boost")), "No SPDX/license identifiers found"
PY
}

test_T1_F02_03() {
    local doc="$REPO_ROOT/docs/DEPENDENCIES.md"
    [[ -f "$doc" ]] || { e2e_err "Missing $doc"; return 1; }
    local ver
    ver="$(pkg-config --modversion libtorrent-rasterbar 2>/dev/null || true)"
    if [[ -n "$ver" ]]; then
        grep -qF "$ver" "$doc" || {
            e2e_err "docs/DEPENDENCIES.md does not document libtorrent-rasterbar $ver"
            return 1
        }
    else
        grep -qE '2\.1\.[23]' "$doc" || {
            e2e_err "docs/DEPENDENCIES.md does not document libtorrent-rasterbar 2.1.[23]"
            return 1
        }
    fi
}

test_T1_F02_04() {
    local doc="$REPO_ROOT/docs/DEPENDENCIES.md"
    [[ -f "$doc" ]] || { e2e_err "Missing $doc"; return 1; }
    local tool
    for tool in cmake gcc tcpdump; do
        grep -qi "$tool" "$doc" || { e2e_err "Tool '$tool' missing from $doc"; return 1; }
    done
}

test_T1_F02_05() {
    local doc="$REPO_ROOT/docs/DEPENDENCIES.md"
    local cm="$REPO_ROOT/CMakeLists.txt"
    [[ -f "$doc" && -f "$cm" ]] || { e2e_err "Missing DEPENDENCIES.md or CMakeLists.txt"; return 1; }
    python3 - "$cm" "$doc" <<'PY'
import re, sys
cm = open(sys.argv[1], encoding="utf-8").read()
dep = open(sys.argv[2], encoding="utf-8").read().lower()
pkgs = set(re.findall(r'find_package\(\s*([A-Za-z0-9_+-]+)', cm))
pkgs |= set(re.findall(r'pkg_check_modules\([^)]*\s+([A-Za-z0-9_+-]+)', cm))
mapping = {
    "LibtorrentRasterbar": "libtorrent-rasterbar",
    "GTest": "gtest",
    "Boost": "boost",
    "Threads": "gcc",
    "PkgConfig": "pkgconf",
}
for p in pkgs:
    key = mapping.get(p, p).lower()
    if key in ("threads", "pkgconfig"):
        continue
    assert key in dep or p.lower() in dep, f"CMake dependency '{p}' missing from DEPENDENCIES.md"
PY
}

# --- F3: Automated Unit Test Suite & CI ---

test_T1_F03_01() {
    local bdir="${JUMPUP_DISCOVERED_BUILD_DIR:-$REPO_ROOT/build}"
    if [[ -f "$bdir/CTestTestfile.cmake" ]]; then
        ctest --test-dir "$bdir" --output-on-failure
    elif [[ -n "$JUMPUP_UNIT_TEST_BIN" && -x "$JUMPUP_UNIT_TEST_BIN" ]]; then
        "$JUMPUP_UNIT_TEST_BIN"
    else
        e2e_err "No CTestTestfile.cmake or unit test executable found"
        return 1
    fi
}

test_T1_F03_02() {
    [[ -n "$JUMPUP_UNIT_TEST_BIN" && -x "$JUMPUP_UNIT_TEST_BIN" ]] || {
        e2e_err "Unit test executable not discovered"
        return 1
    }
    local list_out
    list_out="$("$JUMPUP_UNIT_TEST_BIN" --gtest_list_tests)"
    [[ -n "$list_out" ]] || { e2e_err "--gtest_list_tests returned empty output"; return 1; }
    printf '%s\n' "$list_out" | grep -qiE 'common|route|steer'
}

test_T1_F03_03() {
    local ci="$REPO_ROOT/.github/workflows/ci.yml"
    [[ -f "$ci" ]] || { e2e_err "Missing $ci"; return 1; }
    python3 - "$ci" <<'PY'
import sys
txt = open(sys.argv[1], encoding="utf-8").read()
for k in ("on:", "jobs:", "steps:", "ctest"):
    assert k in txt, f"Missing '{k}' in ci.yml"
assert ("push" in txt and "pull_request" in txt), "Missing push/pull_request triggers in ci.yml"
PY
}

test_T1_F03_04() {
    local ci="$REPO_ROOT/.github/workflows/ci.yml"
    [[ -f "$ci" ]] || { e2e_err "Missing $ci"; return 1; }
    grep -q "ctest" "$ci"
    grep -qE "unshare|integration|netns" "$ci"
}

test_T1_F03_05() {
    [[ -n "$JUMPUP_UNIT_TEST_BIN" && -x "$JUMPUP_UNIT_TEST_BIN" ]] || {
        e2e_err "Unit test executable not discovered"
        return 1
    }
    "$JUMPUP_UNIT_TEST_BIN" --gtest_repeat=3 --gtest_shuffle
}

# --- F4: Per-Interface Routing Tables (200+) ---

test_T1_F04_01() {
    e2e_in_netns _t1_f04_01_inner
}
_t1_f04_01_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    local table_id
    table_id="$(ip -N -j rule show | python3 -c '
import json, sys
for r in json.load(sys.stdin):
    if r.get("src") == "10.201.0.2" and int(r.get("priority", 99999)) < 32766:
        print(r["table"]); sys.exit(0)
sys.exit(1)
')"
    (( table_id >= 200 )) || { e2e_err "Expected table >= 200, got $table_id"; return 1; }
    case "$table_id" in 252|253|254|255) e2e_err "Reserved table ID used: $table_id"; return 1 ;; esac
    ip -N -j route show table "$table_id" | python3 -c '
import json, sys
rts = json.load(sys.stdin)
assert any(r.get("dst") == "default" and r.get("gateway") == "10.201.0.1" and r.get("dev") == "wan0" for r in rts), rts
assert any(r.get("dst") == "10.201.0.0/24" and r.get("dev") == "wan0" for r in rts), rts
'
}

test_T1_F04_02() {
    e2e_in_netns _t1_f04_02_inner
}
_t1_f04_02_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1
    ip -N -j rule show | python3 -c '
import json, sys
rules = json.load(sys.stdin)
t0 = [r["table"] for r in rules if r.get("src") == "10.201.0.2" and int(r.get("priority", 99999)) < 32766]
t1 = [r["table"] for r in rules if r.get("src") == "10.202.0.2" and int(r.get("priority", 99999)) < 32766]
assert t0 and t1 and t0[0] != t1[0], (t0, t1)
assert int(t0[0]) >= 200 and int(t1[0]) >= 200
'
}

test_T1_F04_03() {
    e2e_in_netns _t1_f04_03_inner
}
_t1_f04_03_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 --table 305
    ip -N -j route show table 305 | python3 -c '
import json, sys
rts = json.load(sys.stdin)
assert any(r.get("dev") == "wan0" and r.get("dst") == "default" for r in rts), f"Missing table 305 route: {rts}"
'
}

test_T1_F04_04() {
    e2e_in_netns _t1_f04_04_inner
}
_t1_f04_04_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 --table 306
    ip -N -j route show table 306 | python3 -c '
import json, sys
rts = json.load(sys.stdin)
assert rts, "No routes in table 306"
for r in rts:
    proto = str(r.get("protocol", ""))
    assert proto not in ("", "kernel", "boot", "0", "2", "3"), f"Unexpected kernel/boot protocol: {proto}"
'
}

test_T1_F04_05() {
    e2e_in_netns _t1_f04_05_inner
}
_t1_f04_05_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 --table 307
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.254 --table 307
    ip -N -j route show table 307 | python3 -c '
import json, sys
rts = [r for r in json.load(sys.stdin) if r.get("dst") == "default"]
assert len(rts) == 1 and rts[0].get("gateway") == "10.201.0.254", rts
'
}

# --- F5: Policy Routing Rules (ip rule) ---

test_T1_F05_01() {
    e2e_in_netns _t1_f05_01_inner
}
_t1_f05_01_inner() {
    e2e_setup_3wan_topology
    local m0 rules_json
    m0="$(e2e_mark_for_iface wan0)"
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 --table 308
    rules_json="$(ip -N -j rule show)"
    python3 - "$m0" "$rules_json" <<'PY'
import json, sys
exp = int(sys.argv[1], 0)
rules = json.loads(sys.argv[2])
assert any("fwmark" in r and int(str(r["fwmark"]), 0) == exp and str(r.get("table", "")) == "308" and int(r["priority"]) < 32766 for r in rules), rules
PY
}

test_T1_F05_02() {
    e2e_in_netns _t1_f05_02_inner
}
_t1_f05_02_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 --table 309
    local m0
    m0="$(e2e_mark_for_iface wan0)"
    e2e_assert_pbr_rules wan0 10.201.0.2 309 "$m0"
}

test_T1_F05_03() {
    e2e_in_netns _t1_f05_03_inner
}
_t1_f05_03_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 --table 310
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1 --table 311
    ip -N -j rule show | python3 -c '
import json, sys
rules = [r for r in json.load(sys.stdin) if str(r.get("table")) in ("310", "311")]
prios = [int(r["priority"]) for r in rules]
assert len(prios) >= 4 and len(set(prios)) == len(prios), f"Duplicate priorities: {rules}"
assert all(p < 32766 for p in prios), prios
'
}

test_T1_F05_04() {
    e2e_in_netns _t1_f05_04_inner
}
_t1_f05_04_inner() {
    e2e_setup_3wan_topology
    e2e_add_main_leak_default
    local m1
    m1="$(e2e_mark_for_iface wan1)"
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 --table 312
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1 --table 313
    ip -j route get 198.51.100.10 mark "$m1" | python3 -c '
import json, sys
res = json.load(sys.stdin)
assert res and res[0].get("dev") == "wan1" and res[0].get("gateway") == "10.202.0.1", res
'
}

test_T1_F05_05() {
    e2e_in_netns _t1_f05_05_inner
}
_t1_f05_05_inner() {
    e2e_setup_3wan_topology
    e2e_add_main_leak_default
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1 --table 314
    ip -j route get 198.51.100.10 from 10.202.0.2 | python3 -c '
import json, sys
res = json.load(sys.stdin)
assert res and res[0].get("dev") == "wan1", res
'
}

# --- F6: rp_filter=2 Loose RPF Enforcement ---

test_T1_F06_01() {
    e2e_in_netns _t1_f06_01_inner
}
_t1_f06_01_inner() {
    e2e_setup_3wan_topology
    sysctl -qw net.ipv4.conf.all.rp_filter=0
    sysctl -qw net.ipv4.conf.wan0.rp_filter=0
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    [[ "$(sysctl -n net.ipv4.conf.wan0.rp_filter)" == "2" ]]
}

test_T1_F06_02() {
    e2e_in_netns _t1_f06_02_inner
}
_t1_f06_02_inner() {
    e2e_setup_3wan_topology
    sysctl -qw net.ipv4.conf.all.rp_filter=0
    sysctl -qw net.ipv4.conf.wan0.rp_filter=1
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    [[ "$(sysctl -n net.ipv4.conf.wan0.rp_filter)" == "2" ]]
}

test_T1_F06_03() {
    e2e_in_netns _t1_f06_03_inner
}
_t1_f06_03_inner() {
    e2e_setup_3wan_topology
    sysctl -qw net.ipv4.conf.all.rp_filter=0
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1
    [[ "$(sysctl -n net.ipv4.conf.wan0.rp_filter)" == "2" ]]
    [[ "$(sysctl -n net.ipv4.conf.wan1.rp_filter)" == "2" ]]
}

test_T1_F06_04() {
    e2e_in_netns _t1_f06_04_inner
}
_t1_f06_04_inner() {
    e2e_setup_3wan_topology
    sysctl -qw net.ipv4.conf.all.rp_filter=0
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    local st
    st="$(e2e_route_cli status --json)"
    python3 - "$st" <<'PY'
import json, sys
data = json.loads(sys.argv[1])
assert data.get("all_rp_filter") == 0, f"Expected all_rp_filter == 0: {data}"
assert data.get("rp_filter_conflict") is False, f"Unexpected rp_filter_conflict: {data}"
ifaces = data.get("interfaces", [])
assert any(i.get("ifname") == "wan0" and i.get("rp_filter") == 2 for i in ifaces), f"Expected wan0 rp_filter == 2: {data}"
PY
}

test_T1_F06_05() {
    e2e_in_netns _t1_f06_05_inner
}
_t1_f06_05_inner() {
    e2e_setup_3wan_topology
    sysctl -qw net.ipv4.conf.all.rp_filter=0
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1
    local m0 m1
    m0="$(e2e_mark_for_iface wan0)"
    m1="$(e2e_mark_for_iface wan1)"
    ping -m "$((m0))" -c 2 -W 1 198.51.100.10 >/dev/null
    ping -m "$((m1))" -c 2 -W 1 198.51.100.11 >/dev/null
}

# --- F7: nftables Anti-Leak Output Hook ---

test_T1_F07_01() {
    e2e_in_netns _t1_f07_01_inner
}
_t1_f07_01_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli sync-antileak --allow wan0
    e2e_assert_nft_antileak_present
}

test_T1_F07_02() {
    e2e_in_netns _t1_f07_02_inner
}
_t1_f07_02_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli sync-antileak --allow wan0
    local m0
    m0="$(e2e_mark_for_iface wan0)"
    e2e_gw_exec python3 -c '
import socket
s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("198.51.100.10", 19102)); s.listen(2)
c, _ = s.accept(); c.sendall(b"ok"); c.close(); s.close()
' &
    e2e_ns_register_pid $!
    sleep 0.1
    local stop_f="$E2E_TMP/t1_f07_02.stop"
    local p0
    e2e_start_probe p0 wan0 "$E2E_TMP/t1_f07_02_p0.txt" "$E2E_TMP/t1_f07_02_p0.ready" "$stop_f"
    python3 - "$m0" <<'PY'
import socket, sys
s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, 36, int(sys.argv[1], 0))
s.settimeout(3.0); s.connect(("198.51.100.10", 19102))
assert s.recv(16) == b"ok"; s.close()
PY
    e2e_stop_probes "$stop_f" "$p0"
    e2e_assert_probe_positive "$E2E_TMP/t1_f07_02_p0.txt" ipv4_tcp
}

test_T1_F07_03() {
    e2e_in_netns _t1_f07_03_inner
}
_t1_f07_03_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1
    e2e_route_cli sync-antileak --allow wan0,wan1
    local m0
    m0="$(e2e_mark_for_iface wan0)"
    local stop_f="$E2E_TMP/t1_f07_03.stop"
    local p1
    e2e_start_probe p1 wan1 "$E2E_TMP/t1_f07_03_p1.txt" "$E2E_TMP/t1_f07_03_p1.ready" "$stop_f"
    python3 - "$m0" <<'PY'
import socket, sys
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.setsockopt(socket.SOL_SOCKET, 36, int(sys.argv[1], 0))
s.setsockopt(socket.SOL_SOCKET, 25, b"wan1\0")
try:
    s.sendto(b"mismatch", ("198.51.100.10", 19103))
    raise AssertionError("Expected mismatched mark+oifname to be blocked by nftables")
except PermissionError:
    pass
finally:
    s.close()
PY
    e2e_stop_probes "$stop_f" "$p1"
    e2e_assert_probe_zero "$E2E_TMP/t1_f07_03_p1.txt" total
}

test_T1_F07_04() {
    e2e_in_netns _t1_f07_04_inner
}
_t1_f07_04_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    local m0
    m0="$(e2e_mark_for_iface wan0)"
    e2e_route_cli disable --iface wan0
    local stop_f="$E2E_TMP/t1_f07_04.stop"
    local p0
    e2e_start_probe p0 wan0 "$E2E_TMP/t1_f07_04_p0.txt" "$E2E_TMP/t1_f07_04_p0.ready" "$stop_f"
    python3 - "$m0" <<'PY'
import socket, sys
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.setsockopt(socket.SOL_SOCKET, 36, int(sys.argv[1], 0))
s.setsockopt(socket.SOL_SOCKET, 25, b"wan0\0")
try:
    s.sendto(b"after-disable", ("198.51.100.10", 19104))
    raise AssertionError("Expected disabled wan0 egress to be blocked")
except (PermissionError, OSError):
    pass
finally:
    s.close()
PY
    e2e_stop_probes "$stop_f" "$p0"
    e2e_assert_probe_zero "$E2E_TMP/t1_f07_04_p0.txt" total
}

test_T1_F07_05() {
    e2e_in_netns _t1_f07_05_inner
}
_t1_f07_05_inner() {
    e2e_setup_3wan_topology
    nft -f - <<'EOF'
table inet user_fw {
    chain input {
        type filter hook input priority filter; policy accept;
        counter accept
    }
}
EOF
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli sync-antileak --allow wan0
    nft -j list table inet user_fw >/dev/null
}

# --- F8: Idempotent Teardown & Crash Cleanup ---

test_T1_F08_01() {
    e2e_in_netns _t1_f08_01_inner
}
_t1_f08_01_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 --table 320
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1 --table 321
    e2e_route_cli teardown
    if nft list table inet jumpup_antileak >/dev/null 2>&1; then
        e2e_err "table inet jumpup_antileak still present after teardown"
        return 1
    fi
    ip -N -j rule show | python3 -c '
import json, sys
for r in json.load(sys.stdin):
    assert str(r.get("table")) not in ("320", "321"), f"Residual rule: {r}"
'
}

test_T1_F08_02() {
    e2e_in_netns _t1_f08_02_inner
}
_t1_f08_02_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli teardown
    e2e_route_cli teardown
}

test_T1_F08_03() {
    e2e_in_netns _t1_f08_03_inner
}
_t1_f08_03_inner() {
    e2e_setup_3wan_topology
    ip route replace 10.201.0.0/24 dev wan0 table 100 protocol static
    ip rule add from 10.201.0.2/32 table 100 priority 12000 protocol static
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 --table 322
    e2e_route_cli teardown
    ip -N -j rule show | python3 -c '
import json, sys
rules = json.load(sys.stdin)
assert any(int(r.get("priority", 0)) == 12000 and str(r.get("table")) == "100" for r in rules), rules
'
    ip -N -j route show table 100 | grep -q "wan0"
}

test_T1_F08_04() {
    e2e_in_netns _t1_f08_04_inner
}
_t1_f08_04_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1 --table 323
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1 --table 324
    e2e_route_cli disable --iface wan0
    local m1
    m1="$(e2e_mark_for_iface wan1)"
    e2e_assert_pbr_rules wan1 10.202.0.2 324 "$m1"
    e2e_route_cli teardown
    ! nft list table inet jumpup_antileak >/dev/null 2>&1
}

test_T1_F08_05() {
    e2e_in_netns _t1_f08_05_inner
}
_t1_f08_05_inner() {
    e2e_setup_3wan_topology
    nft add table inet other_fw
    ip route replace default via 10.201.0.1 dev wan0
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli teardown
    nft list table inet other_fw >/dev/null
    ping -c 1 -W 1 198.51.100.10 >/dev/null
}

# --- F9: Outbound TCP Per-Peer Steering ---

test_T1_F09_01() {
    e2e_in_netns _t1_f09_01_inner
}
_t1_f09_01_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1
    local m0 m1
    m0="$(e2e_mark_for_iface wan0)"
    m1="$(e2e_mark_for_iface wan1)"
    e2e_gw_exec python3 -c '
import socket, threading
def srv(ip, port):
    s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind((ip, port)); s.listen(4)
    c, _ = s.accept(); c.recv(64); c.sendall(b"PONG"); c.close(); s.close()
t1 = threading.Thread(target=srv, args=("198.51.100.10", 19201))
t2 = threading.Thread(target=srv, args=("198.51.100.11", 19202))
t1.start(); t2.start(); t1.join(); t2.join()
' &
    e2e_ns_register_pid $!
    sleep 0.1
    local stop_f="$E2E_TMP/t1_f09_01.stop"
    local p0 p1 p2
    e2e_start_probe p0 wan0 "$E2E_TMP/t1_f09_01_p0.txt" "$E2E_TMP/t1_f09_01_p0.ready" "$stop_f"
    e2e_start_probe p1 wan1 "$E2E_TMP/t1_f09_01_p1.txt" "$E2E_TMP/t1_f09_01_p1.ready" "$stop_f"
    e2e_start_probe p2 wan2 "$E2E_TMP/t1_f09_01_p2.txt" "$E2E_TMP/t1_f09_01_p2.ready" "$stop_f"

    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" \
    JUMPUP_STEER_POLICY="198.51.100.10:19201=${m0}:wan0;198.51.100.11:19202=${m1}:wan1" \
    "$JUMPUP_STEER_PROBE" --mode tcp-client --target 198.51.100.10:19201 --target 198.51.100.11:19202 --json >"$E2E_TMP/t1_f09_01_probe.json"

    e2e_stop_probes "$stop_f" "$p0" "$p1" "$p2"
    e2e_assert_probe_positive "$E2E_TMP/t1_f09_01_p0.txt" ipv4_tcp
    e2e_assert_probe_positive "$E2E_TMP/t1_f09_01_p1.txt" ipv4_tcp
    e2e_assert_probe_zero "$E2E_TMP/t1_f09_01_p2.txt" total
}

test_T1_F09_02() {
    e2e_in_netns _t1_f09_02_inner
}
_t1_f09_02_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    local m0
    m0="$(e2e_mark_for_iface wan0)"
    e2e_gw_exec python3 -c '
import socket, time
s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("198.51.100.10", 19203)); s.listen(2)
c, _ = s.accept(); time.sleep(1.5); c.close(); s.close()
' &
    e2e_ns_register_pid $!
    sleep 0.1
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" \
    JUMPUP_STEER_POLICY="198.51.100.10:19203=${m0}:wan0" \
    "$JUMPUP_STEER_PROBE" --mode tcp-client --target 198.51.100.10:19203 --timeout-sec 3 >/dev/null &
    local cpid=$!
    e2e_ns_register_pid "$cpid"
    local found=0 i
    for i in $(seq 1 40); do
        if ss -atunemp | grep -q "198.51.100.10:19203"; then
            e2e_assert_ss_fwmark "$m0"
            found=1
            break
        fi
        sleep 0.05
    done
    wait "$cpid" || true
    (( found == 1 )) || { e2e_err "Active steered socket to 198.51.100.10:19203 not observed in ss -atunemp"; return 1; }
}

test_T1_F09_03() {
    e2e_in_netns _t1_f09_03_inner
}
_t1_f09_03_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1
    local m1
    m1="$(e2e_mark_for_iface wan1)"
    e2e_gw_exec python3 -c '
import socket
s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("198.51.100.11", 19204)); s.listen(2)
c, _ = s.accept(); c.sendall(b"MARK"); c.close(); s.close()
' &
    e2e_ns_register_pid $!
    sleep 0.1
    local stop_f="$E2E_TMP/t1_f09_03.stop"
    local p1 p0
    e2e_start_probe p0 wan0 "$E2E_TMP/t1_f09_03_p0.txt" "$E2E_TMP/t1_f09_03_p0.ready" "$stop_f"
    e2e_start_probe p1 wan1 "$E2E_TMP/t1_f09_03_p1.txt" "$E2E_TMP/t1_f09_03_p1.ready" "$stop_f"
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" \
    JUMPUP_STEER_MODE="mark" \
    JUMPUP_STEER_POLICY="198.51.100.11:19204=${m1}:wan1" \
    "$JUMPUP_STEER_PROBE" --mode tcp-client --target 198.51.100.11:19204 >/dev/null
    e2e_stop_probes "$stop_f" "$p0" "$p1"
    e2e_assert_probe_positive "$E2E_TMP/t1_f09_03_p1.txt" ipv4_tcp
    e2e_assert_probe_zero "$E2E_TMP/t1_f09_03_p0.txt" total
}

test_T1_F09_04() {
    e2e_in_netns _t1_f09_04_inner
}
_t1_f09_04_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1
    local m1
    m1="$(e2e_mark_for_iface wan1)"
    e2e_gw_exec python3 -c '
import socket
s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("198.51.100.11", 19205)); s.listen(2)
c, _ = s.accept(); c.sendall(b"BIND"); c.close(); s.close()
' &
    e2e_ns_register_pid $!
    sleep 0.1
    local stop_f="$E2E_TMP/t1_f09_04.stop"
    local p1 p0
    e2e_start_probe p0 wan0 "$E2E_TMP/t1_f09_04_p0.txt" "$E2E_TMP/t1_f09_04_p0.ready" "$stop_f"
    e2e_start_probe p1 wan1 "$E2E_TMP/t1_f09_04_p1.txt" "$E2E_TMP/t1_f09_04_p1.ready" "$stop_f"
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" \
    JUMPUP_STEER_MODE="bind" \
    JUMPUP_STEER_POLICY="198.51.100.11:19205=${m1}:wan1" \
    "$JUMPUP_STEER_PROBE" --mode tcp-client --target 198.51.100.11:19205 >/dev/null
    e2e_stop_probes "$stop_f" "$p0" "$p1"
    e2e_assert_probe_positive "$E2E_TMP/t1_f09_04_p1.txt" ipv4_tcp
    e2e_assert_probe_zero "$E2E_TMP/t1_f09_04_p0.txt" total
}

test_T1_F09_05() {
    e2e_in_netns _t1_f09_05_inner
}
_t1_f09_05_inner() {
    e2e_setup_3wan_peer_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1
    local m0 m1
    m0="$(e2e_mark_for_iface wan0)"
    m1="$(e2e_mark_for_iface wan1)"
    local tdir="$E2E_TMP/t1_f09_05_lt"
    mkdir -p "$tdir/seed1" "$tdir/seed2" "$tdir/leech"
    e2e_peer_exec "$JUMPUP_STEER_PROBE" --mode seeder --listen 198.51.100.10:16881 --payload-size 524288 \
        --save-dir "$tdir/seed1" --out-torrent "$tdir/test.torrent" --enable-tcp 1 --enable-utp 0 --timeout-sec 20 >/dev/null &
    e2e_ns_register_pid $!
    local i=0
    while [[ ! -f "$tdir/test.torrent" ]] && (( i < 100 )); do sleep 0.05; i=$((i+1)); done
    [[ -f "$tdir/test.torrent" ]] || { e2e_err "Seeder 1 failed to generate torrent"; return 1; }
    cp "$tdir/seed1/"* "$tdir/seed2/" 2>/dev/null || true
    e2e_peer_exec "$JUMPUP_STEER_PROBE" --mode seeder --listen 198.51.100.11:16882 --torrent "$tdir/test.torrent" \
        --save-dir "$tdir/seed2" --enable-tcp 1 --enable-utp 0 --timeout-sec 20 >/dev/null &
    e2e_ns_register_pid $!
    i=0
    while ! e2e_peer_exec ss -tln | grep -q ":16882" && (( i < 50 )); do sleep 0.05; i=$((i+1)); done
    local stop_f="$E2E_TMP/t1_f09_05.stop"
    local p0 p1 p2
    e2e_start_probe p0 wan0 "$E2E_TMP/t1_f09_05_p0.txt" "$E2E_TMP/t1_f09_05_p0.ready" "$stop_f"
    e2e_start_probe p1 wan1 "$E2E_TMP/t1_f09_05_p1.txt" "$E2E_TMP/t1_f09_05_p1.ready" "$stop_f"
    e2e_start_probe p2 wan2 "$E2E_TMP/t1_f09_05_p2.txt" "$E2E_TMP/t1_f09_05_p2.ready" "$stop_f"

    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" \
    JUMPUP_STEER_POLICY="198.51.100.10:16881=${m0}:wan0;198.51.100.11:16882=${m1}:wan1" \
    "$JUMPUP_STEER_PROBE" --mode leecher --torrent "$tdir/test.torrent" --save-dir "$tdir/leech" \
        --listen 10.201.0.2:16890,10.202.0.2:16891 --enable-tcp 1 --enable-utp 0 --enable-dht 0 \
        --target 198.51.100.10:16881 --target 198.51.100.11:16882 --timeout-sec 15 --json >"$tdir/leech.json"

    e2e_stop_probes "$stop_f" "$p0" "$p1" "$p2"
    e2e_assert_probe_positive "$E2E_TMP/t1_f09_05_p0.txt" ipv4_tcp
    e2e_assert_probe_positive "$E2E_TMP/t1_f09_05_p1.txt" ipv4_tcp
    e2e_assert_probe_zero "$E2E_TMP/t1_f09_05_p2.txt" total
}

# --- F10: uTP Per-WAN UDP Multiplexing Evaluation ---

test_T1_F10_01() {
    e2e_in_netns _t1_f10_01_inner
}
_t1_f10_01_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1
    local m0 m1
    m0="$(e2e_mark_for_iface wan0)"
    m1="$(e2e_mark_for_iface wan1)"
    local logf="$E2E_TMP/t1_f10_01_steer.log"
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" \
    JUMPUP_STEER_LOG="$logf" \
    JUMPUP_STEER_POLICY="10.201.0.2:6881=${m0}:wan0;10.202.0.2:6882=${m1}:wan1" \
    "$JUMPUP_STEER_PROBE" --mode utp-client --listen 10.201.0.2:6881,10.202.0.2:6882 --target 198.51.100.10:19301 --timeout-sec 2 --json >"$E2E_TMP/t1_f10_01.json" || true
    [[ -s "$logf" ]] && grep -q "6881" "$logf" && grep -q "6882" "$logf"
}

test_T1_F10_02() {
    e2e_in_netns _t1_f10_02_inner
}
_t1_f10_02_inner() {
    e2e_setup_3wan_peer_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    local m0
    m0="$(e2e_mark_for_iface wan0)"
    local tdir="$E2E_TMP/t1_f10_02"
    mkdir -p "$tdir/seed" "$tdir/leech"
    e2e_peer_exec "$JUMPUP_STEER_PROBE" --mode seeder --listen 198.51.100.10:17881 --payload-size 262144 \
        --save-dir "$tdir/seed" --out-torrent "$tdir/utp.torrent" --enable-tcp 0 --enable-utp 1 --timeout-sec 20 >/dev/null &
    e2e_ns_register_pid $!
    local i=0
    while [[ ! -f "$tdir/utp.torrent" ]] && (( i < 100 )); do sleep 0.05; i=$((i+1)); done
    [[ -f "$tdir/utp.torrent" ]] || { e2e_err "uTP seeder failed"; return 1; }
    i=0
    while ! e2e_peer_exec ss -uln | grep -q ":17881" && (( i < 50 )); do sleep 0.05; i=$((i+1)); done
    local stop_f="$E2E_TMP/t1_f10_02.stop"
    local p0
    e2e_start_probe p0 wan0 "$E2E_TMP/t1_f10_02_p0.txt" "$E2E_TMP/t1_f10_02_p0.ready" "$stop_f"
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" \
    JUMPUP_STEER_POLICY="10.201.0.2:17890=${m0}:wan0;*=${m0}:wan0" \
    "$JUMPUP_STEER_PROBE" --mode leecher --torrent "$tdir/utp.torrent" --save-dir "$tdir/leech" \
        --listen 10.201.0.2:17890 --enable-tcp 0 --enable-utp 1 --enable-dht 0 \
        --target 198.51.100.10:17881 --timeout-sec 15 --json >"$tdir/utp_out.json"
    e2e_stop_probes "$stop_f" "$p0"
    e2e_assert_probe_positive "$E2E_TMP/t1_f10_02_p0.txt" ipv4_udp
}

test_T1_F10_03() {
    e2e_in_netns _t1_f10_03_inner
}
_t1_f10_03_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli up --iface wan1 --cidr 10.202.0.2/24 --gateway 10.202.0.1
    local m0 m1
    m0="$(e2e_mark_for_iface wan0)"
    m1="$(e2e_mark_for_iface wan1)"
    local stop_f="$E2E_TMP/t1_f10_03.stop"
    local p0 p1
    e2e_start_probe p0 wan0 "$E2E_TMP/t1_f10_03_p0.txt" "$E2E_TMP/t1_f10_03_p0.ready" "$stop_f"
    e2e_start_probe p1 wan1 "$E2E_TMP/t1_f10_03_p1.txt" "$E2E_TMP/t1_f10_03_p1.ready" "$stop_f"
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" \
    JUMPUP_STEER_POLICY="10.201.0.2:6881=${m0}:wan0;10.202.0.2:6882=${m1}:wan1" \
    "$JUMPUP_STEER_PROBE" --mode utp-client --listen 10.201.0.2:6881,10.202.0.2:6882 \
        --target 198.51.100.10:19302 --target 198.51.100.11:19303 --timeout-sec 2 --json >"$E2E_TMP/t1_f10_03.json" || true
    e2e_stop_probes "$stop_f" "$p0" "$p1"
    python3 - "$E2E_TMP/t1_f10_03.json" <<'PY'
import json, sys
data = json.load(open(sys.argv[1], encoding="utf-8"))
assert "utp" in str(data).lower() or "listen" in str(data).lower(), data
PY
}

test_T1_F10_04() {
    e2e_in_netns _t1_f10_04_inner
}
_t1_f10_04_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli sync-antileak --allow wan0
    local m0
    m0="$(e2e_mark_for_iface wan0)"
    e2e_gw_exec python3 -c '
import socket
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind(("198.51.100.10", 19304))
for _ in range(5):
    d, a = s.recvfrom(1024); s.sendto(d, a)
s.close()
' &
    e2e_ns_register_pid $!
    sleep 0.1
    local stop_f="$E2E_TMP/t1_f10_04.stop"
    local p0
    e2e_start_probe p0 wan0 "$E2E_TMP/t1_f10_04_p0.txt" "$E2E_TMP/t1_f10_04_p0.ready" "$stop_f"
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" \
    JUMPUP_STEER_POLICY="10.201.0.2:19314=${m0}:wan0" \
    python3 -c '
import socket
u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
u.bind(("10.201.0.2", 19314))
u.settimeout(2.0)
for i in range(5):
    u.sendto(f"dgram-{i}".encode(), ("198.51.100.10", 19304))
    assert u.recvfrom(1024)[0] == f"dgram-{i}".encode()
u.close()
'
    e2e_stop_probes "$stop_f" "$p0"
    local cnt
    cnt="$(e2e_probe_get_field "$E2E_TMP/t1_f10_04_p0.txt" ipv4_udp)"
    (( cnt >= 5 )) || { e2e_err "Expected >=5 UDP packets on wan0, got $cnt"; return 1; }
}

test_T1_F10_05() {
    e2e_in_netns _t1_f10_05_inner
}
_t1_f10_05_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    local m0
    m0="$(e2e_mark_for_iface wan0)"
    local out
    out="$(LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" JUMPUP_STEER_POLICY="10.201.0.2:6881=${m0}:wan0" \
        "$JUMPUP_STEER_PROBE" --mode utp-client --listen 10.201.0.2:6881 --target 198.51.100.10:19305 --timeout-sec 1 --json 2>&1 || true)"
    printf '%s\n' "$out" | grep -qiE 'utp|listen_interfaces|udp|bind'
}

# --- F11: Tracker & DHT Leak Prevention ---

test_T1_F11_01() {
    e2e_in_netns _t1_f11_01_inner
}
_t1_f11_01_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli sync-antileak --allow wan0 --deny wan1,wan2
    local m0
    m0="$(e2e_mark_for_iface wan0)"
    e2e_gw_exec python3 -c '
import http.server, socketserver
class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200); self.end_headers(); self.wfile.write(b"d8:intervali60e5:peers0:e")
    def log_message(self, *a): pass
socketserver.TCPServer(("198.51.100.10", 18080), H).handle_request()
' &
    e2e_ns_register_pid $!
    sleep 0.1
    local stop_f="$E2E_TMP/t1_f11_01.stop"
    local p0 p1
    e2e_start_probe p0 wan0 "$E2E_TMP/t1_f11_01_p0.txt" "$E2E_TMP/t1_f11_01_p0.ready" "$stop_f"
    e2e_start_probe p1 wan1 "$E2E_TMP/t1_f11_01_p1.txt" "$E2E_TMP/t1_f11_01_p1.ready" "$stop_f"
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" JUMPUP_STEER_POLICY="*=${m0}:wan0" \
        "$JUMPUP_STEER_PROBE" --mode tracker-dht --listen 10.201.0.2:6881 --tracker-url "http://198.51.100.10:18080/announce" --timeout-sec 3 --json >/dev/null || true
    e2e_stop_probes "$stop_f" "$p0" "$p1"
    e2e_assert_probe_positive "$E2E_TMP/t1_f11_01_p0.txt" ipv4_tcp
    e2e_assert_probe_zero "$E2E_TMP/t1_f11_01_p1.txt" total
}

test_T1_F11_02() {
    e2e_in_netns _t1_f11_02_inner
}
_t1_f11_02_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli sync-antileak --allow wan0 --deny wan1,wan2
    local m0
    m0="$(e2e_mark_for_iface wan0)"
    e2e_gw_exec python3 -c '
import socket
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind(("198.51.100.10", 18081)); s.settimeout(3.0)
try: s.recvfrom(2048)
except TimeoutError: pass
s.close()
' &
    e2e_ns_register_pid $!
    sleep 0.1
    local stop_f="$E2E_TMP/t1_f11_02.stop"
    local p0 p1
    e2e_start_probe p0 wan0 "$E2E_TMP/t1_f11_02_p0.txt" "$E2E_TMP/t1_f11_02_p0.ready" "$stop_f"
    e2e_start_probe p1 wan1 "$E2E_TMP/t1_f11_02_p1.txt" "$E2E_TMP/t1_f11_02_p1.ready" "$stop_f"
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" JUMPUP_STEER_POLICY="10.201.0.2:6881=${m0}:wan0;*=${m0}:wan0" \
        "$JUMPUP_STEER_PROBE" --mode tracker-dht --listen 10.201.0.2:6881 --tracker-url "udp://198.51.100.10:18081/announce" --timeout-sec 2 --json >/dev/null || true
    e2e_stop_probes "$stop_f" "$p0" "$p1"
    e2e_assert_probe_positive "$E2E_TMP/t1_f11_02_p0.txt" ipv4_udp
    e2e_assert_probe_zero "$E2E_TMP/t1_f11_02_p1.txt" total
}

test_T1_F11_03() {
    e2e_in_netns _t1_f11_03_inner
}
_t1_f11_03_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli sync-antileak --allow wan0 --deny wan1,wan2
    local m0
    m0="$(e2e_mark_for_iface wan0)"
    e2e_gw_exec python3 -c '
import socket
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind(("198.51.100.10", 16889)); s.settimeout(3.0)
try: s.recvfrom(2048)
except TimeoutError: pass
s.close()
' &
    e2e_ns_register_pid $!
    sleep 0.1
    local stop_f="$E2E_TMP/t1_f11_03.stop"
    local p0 p1
    e2e_start_probe p0 wan0 "$E2E_TMP/t1_f11_03_p0.txt" "$E2E_TMP/t1_f11_03_p0.ready" "$stop_f"
    e2e_start_probe p1 wan1 "$E2E_TMP/t1_f11_03_p1.txt" "$E2E_TMP/t1_f11_03_p1.ready" "$stop_f"
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" JUMPUP_STEER_POLICY="10.201.0.2:6881=${m0}:wan0;*=${m0}:wan0" \
        "$JUMPUP_STEER_PROBE" --mode tracker-dht --listen 10.201.0.2:6881 --dht-node 198.51.100.10:16889 --enable-dht 1 --timeout-sec 2 --json >/dev/null || true
    e2e_stop_probes "$stop_f" "$p0" "$p1"
    e2e_assert_probe_positive "$E2E_TMP/t1_f11_03_p0.txt" ipv4_udp
    e2e_assert_probe_zero "$E2E_TMP/t1_f11_03_p1.txt" total
}

test_T1_F11_04() {
    e2e_in_netns _t1_f11_04_inner
}
_t1_f11_04_inner() {
    e2e_setup_3wan_topology
    e2e_add_main_leak_default
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli sync-antileak --allow wan0 --deny wan2 --strict-unmarked
    local m0
    m0="$(e2e_mark_for_iface wan0)"
    local stop_f="$E2E_TMP/t1_f11_04.stop"
    local p2
    e2e_start_probe p2 wan2 "$E2E_TMP/t1_f11_04_p2.txt" "$E2E_TMP/t1_f11_04_p2.ready" "$stop_f"
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" JUMPUP_STEER_POLICY="10.201.0.2:6881=${m0}:wan0;*=${m0}:wan0" \
        "$JUMPUP_STEER_PROBE" --mode tracker-dht --listen 10.201.0.2:6881 --tracker-url "http://198.51.100.10:18082/announce" \
        --dht-node 198.51.100.10:16889 --enable-dht 1 --timeout-sec 2 --json >/dev/null || true
    e2e_stop_probes "$stop_f" "$p2"
    e2e_assert_probe_zero "$E2E_TMP/t1_f11_04_p2.txt" total
}

test_T1_F11_05() {
    e2e_in_netns _t1_f11_05_inner
}
_t1_f11_05_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli sync-antileak --allow wan0
    local m0
    m0="$(e2e_mark_for_iface wan0)"
    local peer_ip_log="$E2E_TMP/t1_f11_05_ip.txt"
    e2e_gw_exec python3 - "$peer_ip_log" <<'PY' &
import http.server, socketserver, sys
out = sys.argv[1]
class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        with open(out, "w", encoding="utf-8") as fh:
            fh.write(self.client_address[0] + "\n")
        self.send_response(200); self.end_headers(); self.wfile.write(b"d8:intervali60e5:peers0:e")
    def log_message(self, *a): pass
socketserver.TCPServer(("198.51.100.10", 18083), H).handle_request()
PY
    e2e_ns_register_pid $!
    sleep 0.1
    LD_LIBRARY_PATH="$(dirname -- "$JUMPUP_STEER_SHIM")${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" LD_PRELOAD="$(basename -- "$JUMPUP_STEER_SHIM")" JUMPUP_STEER_POLICY="*=${m0}:wan0" \
        "$JUMPUP_STEER_PROBE" --mode tracker-dht --listen 10.201.0.2:6881 --tracker-url "http://198.51.100.10:18083/announce" --timeout-sec 3 >/dev/null || true
    [[ -f "$peer_ip_log" ]] && grep -qx "10.201.0.2" "$peer_ip_log"
}

# --- F12: Isolated unshare -Urn Netns Harness ---

test_T1_F12_01() {
    local s="$REPO_ROOT/tests/integration/test_route_mgr_netns.sh"
    [[ -x "$s" ]] || { e2e_err "Missing executable $s"; return 1; }
    JUMPUP_BUILD_DIR="${JUMPUP_DISCOVERED_BUILD_DIR:-}" bash "$s"
}

test_T1_F12_02() {
    local s="$REPO_ROOT/tests/integration/test_libtorrent_steering.sh"
    [[ -x "$s" ]] || { e2e_err "Missing executable $s"; return 1; }
    JUMPUP_BUILD_DIR="${JUMPUP_DISCOVERED_BUILD_DIR:-}" bash "$s"
}

test_T1_F12_03() {
    local before after
    before="$(pgrep -u "$(id -u)" -f "e2e_af_packet_probe|jumpup_steer_probe" || true)"
    e2e_in_netns _t1_f12_03_inner
    sleep 0.1
    after="$(pgrep -u "$(id -u)" -f "e2e_af_packet_probe|jumpup_steer_probe" || true)"
    [[ "$before" == "$after" ]] || { e2e_err "Orphaned processes left behind: $after"; return 1; }
}
_t1_f12_03_inner() {
    e2e_setup_3wan_topology
    local stop_f="$E2E_TMP/t1_f12_03.stop"
    local p0
    e2e_start_probe p0 wan0 "$E2E_TMP/t1_f12_03_p0.txt" "$E2E_TMP/t1_f12_03_p0.ready" "$stop_f"
    e2e_stop_probes "$stop_f" "$p0"
}

test_T1_F12_04() {
    e2e_in_netns _t1_f12_04_inner
}
_t1_f12_04_inner() {
    e2e_setup_3wan_topology
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    e2e_route_cli sync-antileak --allow wan0 --deny wan2
    local m0
    m0="$(e2e_mark_for_iface wan0)"
    e2e_gw_exec python3 -c '
import socket
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind(("198.51.100.10", 19401)); s.recvfrom(1024); s.close()
' &
    e2e_ns_register_pid $!
    sleep 0.1
    local stop_f="$E2E_TMP/t1_f12_04.stop"
    local p0 p2
    e2e_start_probe p0 wan0 "$E2E_TMP/t1_f12_04_p0.txt" "$E2E_TMP/t1_f12_04_p0.ready" "$stop_f"
    e2e_start_probe p2 wan2 "$E2E_TMP/t1_f12_04_p2.txt" "$E2E_TMP/t1_f12_04_p2.ready" "$stop_f"
    python3 - "$m0" <<'PY'
import socket, sys
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.setsockopt(socket.SOL_SOCKET, 36, int(sys.argv[1], 0))
s.sendto(b"probe", ("198.51.100.10", 19401)); s.close()
PY
    e2e_stop_probes "$stop_f" "$p0" "$p2"
    e2e_assert_probe_positive "$E2E_TMP/t1_f12_04_p0.txt" ipv4_udp
    e2e_assert_probe_zero "$E2E_TMP/t1_f12_04_p2.txt" total
}

test_T1_F12_05() {
    (( $(id -u) != 0 )) || { e2e_err "Expected unprivileged execution (uid != 0)"; return 1; }
    unshare -Urn id -u | grep -qx "0"
}

# --- F13: rp_filter=2 + SO_MARK Empirical Verification & Docs Sync ---

test_T1_F13_01() {
    local doc="$REPO_ROOT/docs/PHASE1_FINDINGS.md"
    [[ -f "$doc" ]] || { e2e_err "Missing $doc"; return 1; }
    local kver lt_ver
    kver="$(uname -r)"
    grep -q "$kver" "$doc" || grep -qE '7\.2\.' "$doc"
    lt_ver="$(pkg-config --modversion libtorrent-rasterbar 2>/dev/null || true)"
    if [[ -n "$lt_ver" ]]; then
        grep -qF "$lt_ver" "$doc"
    else
        grep -qE '2\.1\.[23]' "$doc"
    fi
}

test_T1_F13_02() {
    local doc="$REPO_ROOT/docs/PHASE1_FINDINGS.md"
    [[ -f "$doc" ]] || { e2e_err "Missing $doc"; return 1; }
    grep -qiE '8\.1|TCP' "$doc"
    grep -qiE '8\.2|uTP' "$doc"
    grep -qiE '8\.3|rp_filter' "$doc"
    grep -qi "SO_MARK" "$doc"
}

test_T1_F13_03() {
    local doc="$REPO_ROOT/docs/PHASE1_FINDINGS.md"
    [[ -f "$doc" ]] || { e2e_err "Missing $doc"; return 1; }
    grep -qi "NetworkManager" "$doc"
    grep -qi "systemd-networkd" "$doc"
    if ! systemctl is-active --quiet systemd-networkd 2>/dev/null; then
        ! grep -qiE 'systemd-networkd.*(live host pass|verified on live host)' "$doc"
    fi
}

test_T1_F13_04() {
    local spec="$REPO_ROOT/docs/MULTI_WAN_BITTORRENT_SPEC.md"
    [[ -f "$spec" ]] || { e2e_err "Missing $spec"; return 1; }
    local lt_ver
    lt_ver="$(pkg-config --modversion libtorrent-rasterbar 2>/dev/null || true)"
    if [[ -n "$lt_ver" ]]; then
        grep -qF "$lt_ver" "$spec"
    else
        grep -qE '2\.1\.[23]' "$spec"
    fi
    grep -q "PHASE1_FINDINGS" "$spec"
}

test_T1_F13_05() {
    e2e_in_netns _t1_f13_05_inner
}
_t1_f13_05_inner() {
    e2e_setup_3wan_topology
    sysctl -qw net.ipv4.conf.all.rp_filter=0
    e2e_route_cli up --iface wan0 --cidr 10.201.0.2/24 --gateway 10.201.0.1
    local m0
    m0="$(e2e_mark_for_iface wan0)"
    ping -m "$((m0))" -c 2 -W 1 198.51.100.10 >/dev/null
}

# --- F14: Spec 8.4 CGNAT & Cellular Handover (NOT TESTED) ---

test_T1_F14_01() {
    local doc="$REPO_ROOT/docs/PHASE1_FINDINGS.md"
    [[ -f "$doc" ]] || { e2e_err "Missing $doc"; return 1; }
    python3 - "$doc" <<'PY'
import re, sys
txt = open(sys.argv[1], encoding="utf-8").read()
assert re.search(r'(CGNAT|cellular|wwan0|8\.4).*NOT TESTED', txt, re.I | re.S), "Spec 8.4 / CGNAT not marked NOT TESTED"
PY
}

test_T1_F14_02() {
    local doc="$REPO_ROOT/docs/PHASE1_FINDINGS.md"
    [[ -f "$doc" ]] || { e2e_err "Missing $doc"; return 1; }
    if [[ ! -d /sys/class/net/enp63s0 ]] || [[ "$(cat /sys/class/net/enp63s0/operstate 2>/dev/null || echo down)" != "up" ]]; then
        grep -qi "enp63s0" "$doc"
        grep -q "NOT TESTED" "$doc"
    fi
}

test_T1_F14_03() {
    local plan="$REPO_ROOT/docs/REAL_WORLD_TEST_PLAN.md"
    [[ -f "$plan" ]] || { e2e_err "Missing $plan"; return 1; }
    local cnt
    cnt="$(grep -c "NOT TESTED" "$plan")"
    (( cnt >= 10 )) || { e2e_err "Expected >=10 NOT TESTED markers in REAL_WORLD_TEST_PLAN.md, got $cnt"; return 1; }
}

test_T1_F14_04() {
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
        assert "NOT TESTED" in line, f"Unrun experiment {exp_id} missing NOT TESTED: {line}"
        assert not re.search(r'\d+\.\d+\s*(Mbps|MiB/s)', line), f"Metric on unrun row {exp_id}: {line}"
    elif re.search(r'\d+\.\d+\s*(Mbps|MiB/s)', line):
        assert results_txt, "REAL_WORLD_TEST_PLAN.md records metrics without docs/TEST_RESULTS.md"
        for val in re.findall(r'(\d+\.\d+)\s*(?:Mbps|MiB/s)', line):
            assert val in results_txt, f"Metric {val} on {exp_id} missing from TEST_RESULTS.md"
PY
}

test_T1_F14_05() {
    local plan="$REPO_ROOT/docs/REAL_WORLD_TEST_PLAN.md"
    grep -E '\*\*E8\*\*' "$plan" | grep -q "NOT TESTED"
}
