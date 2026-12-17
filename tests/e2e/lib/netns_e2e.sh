#!/usr/bin/env bash
# Shared opaque-box E2E harness library for JumpUp (Phase 0 & Phase 1).
# Provides target discovery, prerequisite verification, dual-namespace
# unshare -Urn + child unshare -n 3-WAN veth topology, AF_PACKET capture,
# and kernel/socket/nftables/documentation assertions.

if [[ -n "${_JUMPUP_NETNS_E2E_SH_LOADED:-}" ]]; then
    return 0
fi
_JUMPUP_NETNS_E2E_SH_LOADED=1

readonly E2E_EXIT_OK=0
readonly E2E_EXIT_FAIL=1
readonly E2E_EXIT_USAGE=2
readonly E2E_EXIT_MISSING_TARGETS=3
readonly E2E_EXIT_MISSING_PREREQS=4

E2E_LIB_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
E2E_DIR="$(cd -- "$E2E_LIB_DIR/.." && pwd)"
REPO_ROOT="$(cd -- "$E2E_DIR/../.." && pwd)"
E2E_LIB_PATH="$E2E_LIB_DIR/netns_e2e.sh"

export E2E_LIB_DIR E2E_DIR REPO_ROOT E2E_LIB_PATH

E2E_VERBOSE="${E2E_VERBOSE:-0}"
E2E_KEEP_TMP="${E2E_KEEP_TMP:-0}"
E2E_BUILD_DIR="${E2E_BUILD_DIR:-${JUMPUP_BUILD_DIR:-}}"
E2E_TMP="${E2E_TMP:-}"
E2E_PROBE_BIN="${E2E_PROBE_BIN:-}"

# Discovered JumpUp opaque-box targets
JUMPUP_ROUTE_CLI="${JUMPUP_ROUTE_CLI:-}"
JUMPUP_STEER_PROBE="${JUMPUP_STEER_PROBE:-}"
JUMPUP_STEER_SHIM="${JUMPUP_STEER_SHIM:-}"
JUMPUP_UNIT_TEST_BIN="${JUMPUP_UNIT_TEST_BIN:-}"
JUMPUP_DISCOVERED_BUILD_DIR="${JUMPUP_DISCOVERED_BUILD_DIR:-}"

# Per-namespace runtime state (populated inside unshare -Urn)
E2E_GW_PID=""
E2E_PEER_PID=""
declare -a E2E_NS_BG_PIDS=()

e2e_log() {
    printf '[e2e] %s\n' "$*"
}

e2e_vlog() {
    if [[ "${E2E_VERBOSE:-0}" == "1" ]]; then
        printf '[e2e:verbose] %s\n' "$*" >&2
    fi
}

e2e_err() {
    printf '[e2e:error] %s\n' "$*" >&2
}

e2e_init_tmp() {
    if [[ -n "$E2E_TMP" && -d "$E2E_TMP" ]]; then
        return 0
    fi
    local base_dir=""
    if [[ -n "${JUMPUP_E2E_TMP:-}" ]]; then
        base_dir="$JUMPUP_E2E_TMP"
        mkdir -p "$base_dir"
    elif [[ -n "${XDG_RUNTIME_DIR:-}" && -d "${XDG_RUNTIME_DIR}" && -w "${XDG_RUNTIME_DIR}" ]]; then
        base_dir="${XDG_RUNTIME_DIR}"
    else
        base_dir="${TMPDIR:-/tmp}"
    fi
    E2E_TMP="$(mktemp -d "${base_dir%/}/jumpup_e2e.XXXXXX")"
    export E2E_TMP
    trap e2e_outer_cleanup EXIT INT TERM
}

e2e_outer_cleanup() {
    local rc=$?
    if [[ -n "${E2E_TMP:-}" && -d "${E2E_TMP}" ]]; then
        if [[ "${E2E_KEEP_TMP:-0}" == "1" ]]; then
            e2e_log "Preserved temp dir (--keep-tmp): $E2E_TMP"
        else
            rm -rf -- "$E2E_TMP"
        fi
    fi
    return "$rc"
}

e2e_cleanup_tmp_subdir() {
    local dir="$1"
    if [[ "${E2E_KEEP_TMP:-0}" != "1" && -n "$dir" && -d "$dir" ]]; then
        rm -rf -- "$dir"
    fi
}

e2e_ns_register_pid() {
    local pid="$1"
    if [[ -n "$pid" ]]; then
        E2E_NS_BG_PIDS+=("$pid")
    fi
}

e2e_ns_cleanup() {
    local rc=$?
    local pid
    for pid in "${E2E_NS_BG_PIDS[@]:-}"; do
        if [[ -n "$pid" ]] && kill -0 "$pid" 2>/dev/null; then
            kill "$pid" 2>/dev/null || true
        fi
    done
    if [[ -n "${E2E_PEER_PID:-}" ]] && kill -0 "$E2E_PEER_PID" 2>/dev/null; then
        kill "$E2E_PEER_PID" 2>/dev/null || true
    fi
    if [[ -n "${E2E_GW_PID:-}" ]] && kill -0 "$E2E_GW_PID" 2>/dev/null; then
        kill "$E2E_GW_PID" 2>/dev/null || true
    fi
    sleep 0.05
    for pid in "${E2E_NS_BG_PIDS[@]:-}"; do
        if [[ -n "$pid" ]] && kill -0 "$pid" 2>/dev/null; then
            kill -9 "$pid" 2>/dev/null || true
        fi
        wait "$pid" 2>/dev/null || true
    done
    if [[ -n "${E2E_PEER_PID:-}" ]]; then
        if kill -0 "$E2E_PEER_PID" 2>/dev/null; then
            kill -9 "$E2E_PEER_PID" 2>/dev/null || true
        fi
        wait "$E2E_PEER_PID" 2>/dev/null || true
    fi
    if [[ -n "${E2E_GW_PID:-}" ]]; then
        if kill -0 "$E2E_GW_PID" 2>/dev/null; then
            kill -9 "$E2E_GW_PID" 2>/dev/null || true
        fi
        wait "$E2E_GW_PID" 2>/dev/null || true
    fi
    E2E_NS_BG_PIDS=()
    E2E_PEER_PID=""
    E2E_GW_PID=""
    return "$rc"
}

e2e_ns_init() {
    E2E_GW_PID=""
    E2E_PEER_PID=""
    E2E_NS_BG_PIDS=()
    trap e2e_ns_cleanup EXIT INT TERM
}

e2e_in_netns() {
    unshare -Urn bash -c '
        set -euo pipefail
        lib="$1"; shift
        # shellcheck source=/dev/null
        source "$lib"
        for _tf in tier1_features.sh tier2_boundaries.sh tier3_combinations.sh tier4_scenarios.sh; do
            if [[ -f "$E2E_DIR/$_tf" ]]; then
                # shellcheck source=/dev/null
                source "$E2E_DIR/$_tf"
            fi
        done
        e2e_ns_init
        "$@"
    ' _ "$E2E_LIB_PATH" "$@"
}

# Build candidate build directories for target discovery.
_e2e_candidate_dirs() {
    local -a dirs=()
    if [[ -n "${E2E_BUILD_DIR:-}" ]]; then
        if [[ "$E2E_BUILD_DIR" = /* ]]; then
            dirs+=("$E2E_BUILD_DIR")
        else
            dirs+=("$REPO_ROOT/$E2E_BUILD_DIR" "$PWD/$E2E_BUILD_DIR")
        fi
    fi
    local d
    for d in \
        "$REPO_ROOT/build" \
        "$REPO_ROOT/build/release" \
        "$REPO_ROOT/build/debug" \
        "$REPO_ROOT/out/build" \
        "$REPO_ROOT/bin" \
        "$REPO_ROOT/lib" \
        "$REPO_ROOT"; do
        dirs+=("$d")
    done
    local glob_d
    shopt -s nullglob
    for glob_d in "$REPO_ROOT"/build* "$REPO_ROOT"/cmake-build-*; do
        if [[ -d "$glob_d" ]]; then
            dirs+=("$glob_d")
        fi
    done
    shopt -u nullglob
    printf '%s\n' "${dirs[@]}"
}

_e2e_find_exec_in_dirs() {
    local name="$1"
    local base sub cand
    while IFS= read -r base; do
        [[ -d "$base" ]] || continue
        for sub in "" "/bin" "/src" "/src/tools" "/tools" "/tests" "/tests/unit"; do
            cand="${base%/}${sub}/${name}"
            if [[ -f "$cand" && -x "$cand" ]]; then
                printf '%s\n' "$cand"
                return 0
            fi
        done
    done < <(_e2e_candidate_dirs)
    return 1
}

_e2e_find_lib_in_dirs() {
    local name="$1"
    local base sub cand
    while IFS= read -r base; do
        [[ -d "$base" ]] || continue
        for sub in "" "/lib" "/src" "/src/steer" "/steer"; do
            cand="${base%/}${sub}/${name}"
            if [[ -f "$cand" && -r "$cand" ]]; then
                printf '%s\n' "$cand"
                return 0
            fi
        done
    done < <(_e2e_candidate_dirs)
    return 1
}

e2e_discover_targets() {
    if [[ -n "${E2E_BUILD_DIR:-}" ]]; then
        if [[ -d "$E2E_BUILD_DIR" ]]; then
            E2E_BUILD_DIR="$(cd -- "$E2E_BUILD_DIR" && pwd)"
            export E2E_BUILD_DIR
        elif [[ -d "$REPO_ROOT/$E2E_BUILD_DIR" ]]; then
            E2E_BUILD_DIR="$(cd -- "$REPO_ROOT/$E2E_BUILD_DIR" && pwd)"
            export E2E_BUILD_DIR
        fi
    fi

    if [[ -z "$JUMPUP_ROUTE_CLI" ]]; then
        if ! JUMPUP_ROUTE_CLI="$(_e2e_find_exec_in_dirs "jumpup_route_cli" 2>/dev/null)"; then
            JUMPUP_ROUTE_CLI="$(command -v jumpup_route_cli 2>/dev/null || true)"
        fi
    fi
    if [[ -z "$JUMPUP_STEER_PROBE" ]]; then
        if ! JUMPUP_STEER_PROBE="$(_e2e_find_exec_in_dirs "jumpup_steer_probe" 2>/dev/null)"; then
            JUMPUP_STEER_PROBE="$(command -v jumpup_steer_probe 2>/dev/null || true)"
        fi
    fi
    if [[ -z "$JUMPUP_STEER_SHIM" ]]; then
        JUMPUP_STEER_SHIM="$(_e2e_find_lib_in_dirs "libjumpup_steer.so" 2>/dev/null || true)"
    fi

    if [[ -n "$E2E_BUILD_DIR" && -d "$E2E_BUILD_DIR" ]]; then
        JUMPUP_DISCOVERED_BUILD_DIR="$E2E_BUILD_DIR"
    elif [[ -n "$JUMPUP_ROUTE_CLI" ]]; then
        JUMPUP_DISCOVERED_BUILD_DIR="$(dirname -- "$JUMPUP_ROUTE_CLI")"
    elif [[ -d "$REPO_ROOT/build" ]]; then
        JUMPUP_DISCOVERED_BUILD_DIR="$REPO_ROOT/build"
    fi

    # Optional unit test binary discovery
    local ut
    for ut in jumpup_unit_tests unit_tests test_jumpup; do
        if [[ -z "$JUMPUP_UNIT_TEST_BIN" ]]; then
            JUMPUP_UNIT_TEST_BIN="$(_e2e_find_exec_in_dirs "$ut" 2>/dev/null || true)"
        fi
    done

    export JUMPUP_ROUTE_CLI JUMPUP_STEER_PROBE JUMPUP_STEER_SHIM JUMPUP_UNIT_TEST_BIN JUMPUP_DISCOVERED_BUILD_DIR
}

e2e_require_targets() {
    e2e_discover_targets
    local -a missing=()
    if [[ -z "$JUMPUP_ROUTE_CLI" || ! -x "$JUMPUP_ROUTE_CLI" ]]; then
        missing+=("jumpup_route_cli")
    fi
    if [[ -z "$JUMPUP_STEER_PROBE" || ! -x "$JUMPUP_STEER_PROBE" ]]; then
        missing+=("jumpup_steer_probe")
    fi
    if [[ -z "$JUMPUP_STEER_SHIM" || ! -f "$JUMPUP_STEER_SHIM" ]]; then
        missing+=("libjumpup_steer.so")
    fi
    if (( ${#missing[@]} > 0 )); then
        e2e_err "Missing required JumpUp target(s): ${missing[*]}"
        e2e_err "Searched --build-dir (${E2E_BUILD_DIR:-unset}), repo build dirs under '$REPO_ROOT', and PATH."
        e2e_err "Build JumpUp first or specify --build-dir / JUMPUP_ROUTE_CLI / JUMPUP_STEER_PROBE / JUMPUP_STEER_SHIM."
        return "$E2E_EXIT_MISSING_TARGETS"
    fi
    return 0
}

e2e_check_prereqs() {
    local self_test_only="${1:-0}"
    local missing_sys=0
    local missing_targets=0

    e2e_discover_targets

    printf '=== JumpUp E2E Prerequisite Check (%s) ===\n' \
        "$([[ "$self_test_only" == "1" ]] && echo 'self-test mode' || echo 'full Phase 0+1 mode')"

    printf '\n[Harness Runtime Tools]\n'
    local tool
    for tool in g++ unshare nsenter ip ss nft sysctl python3; do
        if command -v "$tool" >/dev/null 2>&1; then
            printf '  %-24s OK (%s)\n' "$tool" "$(command -v "$tool")"
        else
            printf '  %-24s MISSING\n' "$tool"
            missing_sys=1
        fi
    done

    if [[ -f "$E2E_DIR/tools/e2e_af_packet_probe.cpp" ]]; then
        printf '  %-24s OK (%s)\n' "e2e_af_packet_probe.cpp" "$E2E_DIR/tools/e2e_af_packet_probe.cpp"
    else
        printf '  %-24s MISSING\n' "e2e_af_packet_probe.cpp"
        missing_sys=1
    fi

    if command -v unshare >/dev/null 2>&1 && unshare -Urn true >/dev/null 2>&1; then
        printf '  %-24s OK\n' "unshare -Urn"
    else
        printf '  %-24s MISSING (userns/netns unshare failed)\n' "unshare -Urn"
        missing_sys=1
    fi

    printf '\n[Packet Capture]\n'
    if command -v tcpdump >/dev/null 2>&1; then
        printf '  %-24s OK (%s)\n' "tcpdump" "$(command -v tcpdump)"
    else
        printf '  %-24s MISSING (using e2e_af_packet_probe fallback)\n' "tcpdump"
    fi

    if [[ "$self_test_only" == "0" ]]; then
        printf '\n[Build & Upstream Dependencies (Phase 0+1)]\n'
        if command -v cmake >/dev/null 2>&1; then
            printf '  %-24s OK (%s)\n' "cmake" "$(command -v cmake)"
        else
            printf '  %-24s MISSING\n' "cmake"
            missing_sys=1
        fi
        if command -v ninja >/dev/null 2>&1; then
            printf '  %-24s OK (%s)\n' "ninja" "$(command -v ninja)"
        elif command -v make >/dev/null 2>&1; then
            printf '  %-24s OK (make fallback: %s)\n' "ninja/make" "$(command -v make)"
        else
            printf '  %-24s MISSING\n' "ninja/make"
            missing_sys=1
        fi
        if [[ -f /usr/include/boost/config.hpp ]]; then
            printf '  %-24s OK (/usr/include/boost/config.hpp)\n' "boost headers"
        else
            printf '  %-24s MISSING (/usr/include/boost/config.hpp not found)\n' "boost headers"
            missing_sys=1
        fi
        local pkg
        for pkg in libtorrent-rasterbar libmnl libnftables gtest; do
            if command -v pkg-config >/dev/null 2>&1 && pkg-config --exists "$pkg" 2>/dev/null; then
                printf '  %-24s OK (%s)\n' "$pkg" "$(pkg-config --modversion "$pkg" 2>/dev/null)"
            else
                printf '  %-24s MISSING\n' "$pkg"
                missing_sys=1
            fi
        done

        printf '\n[JumpUp Targets]\n'
        if [[ -n "$JUMPUP_ROUTE_CLI" && -x "$JUMPUP_ROUTE_CLI" ]]; then
            printf '  %-24s OK (%s)\n' "jumpup_route_cli" "$JUMPUP_ROUTE_CLI"
        else
            printf '  %-24s MISSING\n' "jumpup_route_cli"
            missing_targets=1
        fi
        if [[ -n "$JUMPUP_STEER_PROBE" && -x "$JUMPUP_STEER_PROBE" ]]; then
            printf '  %-24s OK (%s)\n' "jumpup_steer_probe" "$JUMPUP_STEER_PROBE"
        else
            printf '  %-24s MISSING\n' "jumpup_steer_probe"
            missing_targets=1
        fi
        if [[ -n "$JUMPUP_STEER_SHIM" && -f "$JUMPUP_STEER_SHIM" ]]; then
            printf '  %-24s OK (%s)\n' "libjumpup_steer.so" "$JUMPUP_STEER_SHIM"
        else
            printf '  %-24s MISSING\n' "libjumpup_steer.so"
            missing_targets=1
        fi
    fi

    printf '\n'
    if (( missing_sys != 0 )); then
        return "$E2E_EXIT_MISSING_PREREQS"
    fi
    if [[ "$self_test_only" == "0" ]] && (( missing_targets != 0 )); then
        return "$E2E_EXIT_MISSING_TARGETS"
    fi
    return 0
}

e2e_require_harness_prereqs() {
    local tool
    for tool in g++ unshare nsenter ip ss nft sysctl python3; do
        if ! command -v "$tool" >/dev/null 2>&1; then
            e2e_err "Missing required system tool: $tool"
            return "$E2E_EXIT_MISSING_PREREQS"
        fi
    done
    if ! unshare -Urn true >/dev/null 2>&1; then
        e2e_err "unshare -Urn is not permitted on this host."
        return "$E2E_EXIT_MISSING_PREREQS"
    fi
    return 0
}

e2e_compile_probe() {
    e2e_init_tmp
    if [[ -n "${E2E_PROBE_BIN:-}" && -x "${E2E_PROBE_BIN}" ]]; then
        return 0
    fi
    local src="$E2E_DIR/tools/e2e_af_packet_probe.cpp"
    local bin="$E2E_TMP/e2e_af_packet_probe"
    if [[ ! -f "$src" ]]; then
        e2e_err "Missing probe source: $src"
        return "$E2E_EXIT_MISSING_PREREQS"
    fi
    e2e_vlog "Compiling $src -> $bin"
    g++ -std=c++20 -O2 -Wall -Wextra -Werror "$src" -o "$bin"
    E2E_PROBE_BIN="$bin"
    export E2E_PROBE_BIN
    return 0
}

# Sets up a dual-namespace 3-WAN veth topology inside the current unshare -Urn:
#   Client namespace (current):
#     wan0: 10.201.0.2/24, fd00:201::2/64
#     wan1: 10.202.0.2/24, fd00:202::2/64
#     wan2: 10.203.0.2/24, fd00:203::2/64
#   Gateway namespace ($E2E_GW_PID, administered via nsenter -n -t "$E2E_GW_PID"):
#     gw0: 10.201.0.1/24, fd00:201::1/64
#     gw1: 10.202.0.1/24, fd00:202::1/64
#     gw2: 10.203.0.1/24, fd00:203::1/64
#     lo : 198.51.100.10/32, 198.51.100.11/32, fd00:9999::10/128, fd00:9999::11/128
e2e_setup_3wan_topology() {
    ip link set lo up

    local my_ns gw_ns
    my_ns="$(readlink /proc/self/ns/net)"
    unshare -n sleep 3600 &
    E2E_GW_PID=$!
    e2e_ns_register_pid "$E2E_GW_PID"

    local tries=0
    while (( tries < 100 )); do
        if [[ -r "/proc/$E2E_GW_PID/ns/net" ]]; then
            gw_ns="$(readlink "/proc/$E2E_GW_PID/ns/net" 2>/dev/null || true)"
            if [[ -n "$gw_ns" && "$gw_ns" != "$my_ns" ]]; then
                break
            fi
        fi
        sleep 0.02
        tries=$((tries + 1))
    done
    if [[ -z "${gw_ns:-}" || "$gw_ns" == "$my_ns" ]]; then
        e2e_err "Failed to spawn separate child network namespace"
        return 1
    fi

    nsenter -n -t "$E2E_GW_PID" ip link set lo up
    nsenter -n -t "$E2E_GW_PID" ip addr add 198.51.100.10/32 dev lo
    nsenter -n -t "$E2E_GW_PID" ip addr add 198.51.100.11/32 dev lo
    nsenter -n -t "$E2E_GW_PID" ip -6 addr add fd00:9999::10/128 dev lo nodad
    nsenter -n -t "$E2E_GW_PID" ip -6 addr add fd00:9999::11/128 dev lo nodad

    local idx wan gw v4_c v4_g v6_c v6_g
    for idx in 0 1 2; do
        wan="wan${idx}"
        gw="gw${idx}"
        v4_c="10.20$((idx + 1)).0.2/24"
        v4_g="10.20$((idx + 1)).0.1/24"
        v6_c="fd00:20$((idx + 1))::2/64"
        v6_g="fd00:20$((idx + 1))::1/64"

        ip link add "$wan" type veth peer name "$gw"
        ip link set "$gw" netns "$E2E_GW_PID"

        ip link set "$wan" up
        ip addr add "$v4_c" dev "$wan"
        ip -6 addr add "$v6_c" dev "$wan" nodad

        nsenter -n -t "$E2E_GW_PID" ip link set "$gw" up
        nsenter -n -t "$E2E_GW_PID" ip addr add "$v4_g" dev "$gw"
        nsenter -n -t "$E2E_GW_PID" ip -6 addr add "$v6_g" dev "$gw" nodad
    done

    nsenter -n -t "$E2E_GW_PID" sysctl -qw net.ipv4.ip_forward=1 net.ipv6.conf.all.forwarding=1 2>/dev/null || true
    export E2E_GW_PID
    return 0
}

e2e_gw_exec() {
    nsenter -n -t "$E2E_GW_PID" "$@"
}

# Spawns an optional 3rd child network namespace ($E2E_PEER_PID) behind $E2E_GW_PID
# via gw_core (198.51.100.1/24, fd00:9999::1/64) <-> peer0 (198.51.100.10/24,
# 198.51.100.11/24, fd00:9999::10/64, fd00:9999::11/64), moving the peer IPs off
# GW_PID lo so libtorrent SO_BINDTODEVICE("peer0") accepts multi-WAN forwarded packets.
e2e_setup_peer_ns() {
    if [[ -z "${E2E_GW_PID:-}" ]]; then
        e2e_err "e2e_setup_peer_ns requires e2e_setup_3wan_topology first"
        return 1
    fi

    e2e_gw_exec ip addr del 198.51.100.10/32 dev lo 2>/dev/null || true
    e2e_gw_exec ip addr del 198.51.100.11/32 dev lo 2>/dev/null || true
    e2e_gw_exec ip -6 addr del fd00:9999::10/128 dev lo 2>/dev/null || true
    e2e_gw_exec ip -6 addr del fd00:9999::11/128 dev lo 2>/dev/null || true

    local gw_ns peer_ns
    gw_ns="$(e2e_gw_exec readlink /proc/self/ns/net)"
    unshare -n sleep 3600 &
    E2E_PEER_PID=$!
    e2e_ns_register_pid "$E2E_PEER_PID"

    local tries=0
    while (( tries < 100 )); do
        if [[ -r "/proc/$E2E_PEER_PID/ns/net" ]]; then
            peer_ns="$(readlink "/proc/$E2E_PEER_PID/ns/net" 2>/dev/null || true)"
            if [[ -n "$peer_ns" && "$peer_ns" != "$gw_ns" ]]; then
                break
            fi
        fi
        sleep 0.02
        tries=$((tries + 1))
    done
    if [[ -z "${peer_ns:-}" || "$peer_ns" == "$gw_ns" ]]; then
        e2e_err "Failed to spawn separate peer network namespace"
        return 1
    fi

    nsenter -n -t "$E2E_PEER_PID" sysctl -qw net.ipv6.conf.all.accept_dad=0 net.ipv6.conf.default.accept_dad=0 2>/dev/null || true
    e2e_gw_exec ip link add gw_core type veth peer name peer0
    e2e_gw_exec ip link set peer0 netns "$E2E_PEER_PID"
    e2e_gw_exec sysctl -qw net.ipv6.conf.gw_core.accept_dad=0 2>/dev/null || true
    e2e_gw_exec ip link set gw_core up
    e2e_gw_exec ip addr add 198.51.100.1/24 dev gw_core
    e2e_gw_exec ip -6 addr add fd00:9999::1/64 dev gw_core nodad

    nsenter -n -t "$E2E_PEER_PID" sysctl -qw net.ipv6.conf.peer0.accept_dad=0 2>/dev/null || true
    nsenter -n -t "$E2E_PEER_PID" ip link set lo up
    nsenter -n -t "$E2E_PEER_PID" ip link set peer0 up
    nsenter -n -t "$E2E_PEER_PID" ip addr add 198.51.100.10/24 dev peer0
    nsenter -n -t "$E2E_PEER_PID" ip addr add 198.51.100.11/24 dev peer0
    nsenter -n -t "$E2E_PEER_PID" ip -6 addr add fd00:9999::10/64 dev peer0 nodad
    nsenter -n -t "$E2E_PEER_PID" ip -6 addr add fd00:9999::11/64 dev peer0 nodad
    nsenter -n -t "$E2E_PEER_PID" ip route replace default via 198.51.100.1 dev peer0
    nsenter -n -t "$E2E_PEER_PID" ip -6 route replace default via fd00:9999::1 dev peer0

    export E2E_PEER_PID
    return 0
}

e2e_peer_exec() {
    nsenter -n -t "$E2E_PEER_PID" "$@"
}

e2e_setup_3wan_peer_topology() {
    e2e_setup_3wan_topology
    e2e_setup_peer_ns
}

e2e_add_main_leak_default() {
    ip route replace default via 10.203.0.1 dev wan2 metric 10
    ip -6 route replace default via fd00:203::1 dev wan2 metric 10
}

e2e_get_ifindex() {
    local iface="$1"
    python3 -c 'import socket, sys; print(socket.if_nametoindex(sys.argv[1]))' "$iface"
}

e2e_mark_for_iface() {
    local iface="$1"
    local ifindex
    ifindex="$(e2e_get_ifindex "$iface")"
    printf '0x%x\n' "$((0x1000 + ifindex))"
}

e2e_start_probe() {
    local out_var="$1"
    local iface="$2"
    local out_file="$3"
    local ready_file="$4"
    local stop_file="$5"
    shift 5
    rm -f -- "$out_file" "$ready_file" "$stop_file"
    "$E2E_PROBE_BIN" --iface "$iface" --outgoing-only --ready-file "$ready_file" --stop-file "$stop_file" "$@" >"$out_file" &
    local pid=$!
    e2e_ns_register_pid "$pid"
    local tries=0
    while [[ ! -f "$ready_file" ]] && (( tries < 150 )); do
        if ! kill -0 "$pid" 2>/dev/null; then
            e2e_err "e2e_af_packet_probe exited prematurely for $iface"
            return 1
        fi
        sleep 0.02
        tries=$((tries + 1))
    done
    if [[ ! -f "$ready_file" ]]; then
        e2e_err "e2e_af_packet_probe ready-file timeout for $iface"
        return 1
    fi
    printf -v "$out_var" '%s' "$pid"
}

e2e_stop_probes() {
    local stop_file="$1"
    shift
    touch "$stop_file"
    local pid
    for pid in "$@"; do
        wait "$pid" || true
    done
}

e2e_probe_get_field() {
    local out_file="$1"
    local field="$2"
    python3 - "$out_file" "$field" <<'PY'
import sys
path, field = sys.argv[1], sys.argv[2]
with open(path, "r", encoding="utf-8") as fh:
    text = fh.read().strip()
for line in text.splitlines():
    if line.startswith("SUMMARY "):
        for tok in line.split()[1:]:
            k, _, v = tok.partition("=")
            if k == field:
                print(v)
                sys.exit(0)
sys.exit(1)
PY
}

e2e_assert_probe_positive() {
    local out_file="$1"
    local field="${2:-total}"
    local val
    val="$(e2e_probe_get_field "$out_file" "$field")" || {
        e2e_err "Missing SUMMARY field '$field' in $out_file"
        return 1
    }
    if (( val <= 0 )); then
        e2e_err "Expected $field > 0 in $out_file, got $val ($(cat "$out_file"))"
        return 1
    fi
    e2e_vlog "Probe check OK ($out_file): $field=$val > 0"
    return 0
}

e2e_assert_probe_zero() {
    local out_file="$1"
    local field="${2:-total}"
    local val
    val="$(e2e_probe_get_field "$out_file" "$field")" || {
        e2e_err "Missing SUMMARY field '$field' in $out_file"
        return 1
    }
    if (( val != 0 )); then
        e2e_err "LEAK DETECTED: Expected $field == 0 in $out_file, got $val ($(cat "$out_file"))"
        return 1
    fi
    e2e_vlog "Probe zero-leak OK ($out_file): $field=$val == 0"
    return 0
}

e2e_assert_ss_fwmark() {
    local expected_mark_hex="$1"
    local ss_out
    ss_out="$(ss -atunemp 2>&1)"
    e2e_vlog "ss -atunemp:\n$ss_out"
    python3 - "$expected_mark_hex" "$ss_out" <<'PY'
import re, sys
exp = int(sys.argv[1], 0)
txt = sys.argv[2]
marks = [int(m.group(1), 0) for m in re.finditer(r'fwmark:(0x[0-9a-fA-F]+|\d+)', txt)]
if exp not in marks:
    sys.stderr.write(f"Expected fwmark {hex(exp)} not found in ss -atunemp marks={list(map(hex, marks))}\n")
    sys.exit(1)
PY
}

e2e_assert_pbr_rules() {
    local iface="$1"
    local src_ip="$2"
    local table_id="$3"
    local expected_mark="$4"
    local rules_json routes_json
    rules_json="$(ip -N -j rule show)"
    routes_json="$(ip -N -j route show table "$table_id")"
    python3 - "$iface" "$src_ip" "$table_id" "$expected_mark" "$rules_json" "$routes_json" <<'PY'
import json, sys
iface, src_ip, table_id, exp_mark_s, rules_s, routes_s = sys.argv[1:7]
exp_table = str(int(table_id, 0))
exp_mark = int(exp_mark_s, 0)
rules = json.loads(rules_s)
routes = json.loads(routes_s)

has_fwmark = False
has_from = False
for r in rules:
    prio = int(r.get("priority", 99999))
    tbl = str(r.get("table", ""))
    if prio >= 32766 or tbl != exp_table:
        continue
    if "fwmark" in r and int(str(r["fwmark"]), 0) == exp_mark:
        has_fwmark = True
    if r.get("src") == src_ip:
        has_from = True

if not has_fwmark:
    sys.stderr.write(f"Missing fwmark {hex(exp_mark)} -> table {exp_table} rule (prio < 32766)\n")
    sys.exit(1)
if not has_from:
    sys.stderr.write(f"Missing from {src_ip} -> table {exp_table} rule (prio < 32766)\n")
    sys.exit(1)

has_iface_route = any(rt.get("dev") == iface for rt in routes)
if not has_iface_route:
    sys.stderr.write(f"No route for dev {iface} in table {exp_table}: {routes}\n")
    sys.exit(1)
PY
}

e2e_assert_nft_antileak_present() {
    local nft_json
    nft_json="$(nft -j list table inet jumpup_antileak 2>/dev/null)" || {
        e2e_err "nft table inet jumpup_antileak does not exist"
        return 1
    }
    python3 - "$nft_json" <<'PY'
import json, sys
data = json.loads(sys.argv[1])
objs = data.get("nftables", [])
has_table = any(o.get("table", {}).get("name") == "jumpup_antileak" and o.get("table", {}).get("family") == "inet" for o in objs)
has_output_hook = any(o.get("chain", {}).get("hook") == "output" for o in objs)
if not (has_table and has_output_hook):
    sys.stderr.write(f"Invalid inet jumpup_antileak table structure: {objs}\n")
    sys.exit(1)
PY
}

# Opaque-box invocation helper for jumpup_route_cli supporting canonical subcommands.
e2e_route_cli() {
    "$JUMPUP_ROUTE_CLI" "$@"
}

# Built-in self-test inside unshare -Urn + child unshare -n (no JumpUp binaries needed).
e2e_run_self_test() {
    e2e_log "Running E2E harness self-test (unshare -Urn + child unshare -n + e2e_af_packet_probe)..."
    e2e_require_harness_prereqs
    e2e_compile_probe

    e2e_in_netns _e2e_self_test_inner
    e2e_log "Self-test PASSED (including positive capture, zero-leak verification, and negative leak detection)."
}

_e2e_self_test_inner() {
    e2e_setup_3wan_topology
    e2e_add_main_leak_default

    local idx iface mark table gw_ip wan_ip can_sysctl=1
    if ! sysctl -qw net.ipv4.conf.all.rp_filter=0 2>/dev/null; then
        can_sysctl=0
        e2e_vlog "Container /proc/sys is read-only; skipping rp_filter sysctl check"
    fi

    for idx in 0 1; do
        iface="wan${idx}"
        mark="$(e2e_mark_for_iface "$iface")"
        table="$((201 + idx))"
        gw_ip="10.20$((idx + 1)).0.1"
        wan_ip="10.20$((idx + 1)).0.2"

        if [[ "$can_sysctl" == "1" ]] && sysctl -qw "net.ipv4.conf.${iface}.rp_filter=2" 2>/dev/null; then
            local rpf
            rpf="$(sysctl -n "net.ipv4.conf.${iface}.rp_filter")"
            if [[ "$rpf" != "2" ]]; then
                e2e_err "Expected rp_filter=2 on $iface, got $rpf"
                return 1
            fi
        fi

        ip route replace "10.20$((idx + 1)).0.0/24" dev "$iface" scope link table "$table" protocol 200
        ip route replace default via "$gw_ip" dev "$iface" table "$table" protocol 200
        ip -6 route replace "fd00:20$((idx + 1))::/64" dev "$iface" table "$table" protocol 200
        ip -6 route replace default via "fd00:20$((idx + 1))::1" dev "$iface" table "$table" protocol 200

        ip rule add fwmark "$mark" table "$table" priority "$((10001 + idx))" protocol 200
        ip rule add from "${wan_ip}/32" table "$table" priority "$((15001 + idx))" protocol 200
        ip -6 rule add fwmark "$mark" table "$table" priority "$((10001 + idx))" protocol 200
        ip -6 rule add from "fd00:20$((idx + 1))::2/128" table "$table" priority "$((15001 + idx))" protocol 200
    done

    # Verify protocol 200 numeric visibility via ip -N -j
    ip -N -j rule show | python3 -c '
import json, sys
rules = json.load(sys.stdin)
assert any(str(r.get("protocol")) == "200" for r in rules), f"Missing protocol 200 in {rules}"
'

    local m0 m1 m2
    m0="$(e2e_mark_for_iface wan0)"
    m1="$(e2e_mark_for_iface wan1)"
    m2="$(e2e_mark_for_iface wan2)"

    e2e_assert_pbr_rules wan0 10.201.0.2 201 "$m0"
    e2e_assert_pbr_rules wan1 10.202.0.2 202 "$m1"

    # IPv6 blackhole rule test (table 250)
    ip -6 route replace blackhole default table 250 protocol 200
    ip -6 rule add fwmark 0x10ff table 250 priority 10099 protocol 200

    # Configure nftables inet jumpup_antileak
    nft -f - <<EOF
table inet jumpup_antileak {
    set allowed_marks {
        type mark . ifname
        elements = { $m0 . "wan0", $m1 . "wan1" }
    }
    chain output {
        type filter hook output priority filter; policy accept;
        meta mark . meta oifname @allowed_marks counter accept
        meta mark & 0xffff0000 == 0x0 meta mark >= 0x1000 meta mark <= 0xffff counter drop
        oifname "wan2" counter drop
    }
}
EOF
    e2e_assert_nft_antileak_present

    # Spawn real TCP + UDP servers in GW_PID
    local srv_ready="$E2E_TMP/selftest_srv.ready"
    rm -f -- "$srv_ready"
    e2e_gw_exec python3 - "$srv_ready" <<'PY' &
import socket, sys, threading, time

ready_path = sys.argv[1]
sockets = []

def tcp_echo(srv):
    while True:
        try:
            conn, _ = srv.accept()
        except OSError:
            break
        try:
            data = conn.recv(1024)
            if data:
                conn.sendall(b"ACK:" + data)
            time.sleep(0.15)
        finally:
            conn.close()

def udp_echo(srv):
    while True:
        try:
            data, addr = srv.recvfrom(2048)
        except OSError:
            break
        srv.sendto(b"UACK:" + data, addr)

for family, addr, port, is_tcp in [
    (socket.AF_INET, "198.51.100.10", 19001, True),
    (socket.AF_INET, "198.51.100.10", 19002, False),
    (socket.AF_INET6, "fd00:9999::10", 19003, True),
    (socket.AF_INET6, "fd00:9999::10", 19004, False),
    (socket.AF_INET, "198.51.100.11", 19005, True),
]:
    stype = socket.SOCK_STREAM if is_tcp else socket.SOCK_DGRAM
    s = socket.socket(family, stype)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind((addr, port))
    if is_tcp:
        s.listen(8)
        t = threading.Thread(target=tcp_echo, args=(s,), daemon=True)
    else:
        t = threading.Thread(target=udp_echo, args=(s,), daemon=True)
    t.start()
    sockets.append(s)

with open(ready_path, "w", encoding="utf-8") as fh:
    fh.write("ready\n")

time.sleep(30)
PY
    local srv_pid=$!
    e2e_ns_register_pid "$srv_pid"
    local tries=0
    while [[ ! -f "$srv_ready" ]] && (( tries < 100 )); do
        sleep 0.02
        tries=$((tries + 1))
    done
    [[ -f "$srv_ready" ]] || { e2e_err "Self-test GW servers failed to start"; return 1; }

    local stop_f="$E2E_TMP/selftest_probe.stop"
    local p0 p1 p2
    e2e_start_probe p0 wan0 "$E2E_TMP/p_wan0.txt" "$E2E_TMP/p_wan0.ready" "$stop_f"
    e2e_start_probe p1 wan1 "$E2E_TMP/p_wan1.txt" "$E2E_TMP/p_wan1.ready" "$stop_f"
    e2e_start_probe p2 wan2 "$E2E_TMP/p_wan2.txt" "$E2E_TMP/p_wan2.ready" "$stop_f"

    # Client generates steered traffic and verifies ss -atunemp while socket is open.
    local ss_snap="$E2E_TMP/selftest_ss.txt"
    python3 - "$m0" "$m1" "$m2" "$ss_snap" <<'PY'
import errno, socket, subprocess, sys

m0 = int(sys.argv[1], 0)
m1 = int(sys.argv[2], 0)
m2 = int(sys.argv[3], 0)
ss_snap = sys.argv[4]

SO_MARK = 36
SO_BINDTODEVICE = 25

# 1. wan0 IPv4 TCP (keep open briefly to inspect ss -atunemp)
s0 = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
s0.setsockopt(socket.SOL_SOCKET, SO_MARK, m0)
s0.settimeout(3.0)
s0.connect(("198.51.100.10", 19001))
s0.sendall(b"hello-v4-tcp")
assert s0.recv(1024) == b"ACK:hello-v4-tcp"

with open(ss_snap, "w", encoding="utf-8") as fh:
    fh.write(subprocess.check_output(["ss", "-atunemp"], text=True))

s0.close()

# 2. wan0 IPv4 UDP
u0 = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
u0.setsockopt(socket.SOL_SOCKET, SO_MARK, m0)
u0.settimeout(3.0)
u0.sendto(b"hello-v4-udp", ("198.51.100.10", 19002))
data, _ = u0.recvfrom(1024)
assert data == b"UACK:hello-v4-udp"
u0.close()

# 3. wan0 IPv6 TCP
s6 = socket.socket(socket.AF_INET6, socket.SOCK_STREAM)
s6.setsockopt(socket.SOL_SOCKET, SO_MARK, m0)
s6.settimeout(3.0)
s6.connect(("fd00:9999::10", 19003))
s6.sendall(b"hello-v6-tcp")
assert s6.recv(1024) == b"ACK:hello-v6-tcp"
s6.close()

# 4. wan0 IPv6 UDP
u6 = socket.socket(socket.AF_INET6, socket.SOCK_DGRAM)
u6.setsockopt(socket.SOL_SOCKET, SO_MARK, m0)
u6.settimeout(3.0)
u6.sendto(b"hello-v6-udp", ("fd00:9999::10", 19004))
data6, _ = u6.recvfrom(1024)
assert data6 == b"UACK:hello-v6-udp"
u6.close()

# 5. wan1 IPv4 TCP with SO_MARK + SO_BINDTODEVICE
s1 = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
s1.setsockopt(socket.SOL_SOCKET, SO_MARK, m1)
s1.setsockopt(socket.SOL_SOCKET, SO_BINDTODEVICE, b"wan1\0")
s1.settimeout(3.0)
s1.connect(("198.51.100.11", 19005))
s1.sendall(b"hello-wan1")
assert s1.recv(1024) == b"ACK:hello-wan1"
s1.close()

# 6. Disallowed wan2 mark must fail with EPERM from nftables output hook
u2 = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
u2.setsockopt(socket.SOL_SOCKET, SO_MARK, m2)
try:
    u2.sendto(b"blocked-wan2", ("198.51.100.10", 19002))
    raise AssertionError("Expected EPERM when sending marked packet on disallowed wan2")
except PermissionError as exc:
    assert exc.errno == errno.EPERM
finally:
    u2.close()
PY

    # Assert ss -atunemp captured fwmark for m0
    python3 - "$m0" "$ss_snap" <<'PY'
import re, sys
exp = int(sys.argv[1], 0)
txt = open(sys.argv[2], encoding="utf-8").read()
marks = [int(m.group(1), 0) for m in re.finditer(r'fwmark:(0x[0-9a-fA-F]+|\d+)', txt)]
assert exp in marks, f"Expected fwmark {hex(exp)} in ss -atunemp output:\n{txt}"
PY

    e2e_stop_probes "$stop_f" "$p0" "$p1" "$p2"
    e2e_vlog "Self-test probe wan0: $(cat "$E2E_TMP/p_wan0.txt")"
    e2e_vlog "Self-test probe wan1: $(cat "$E2E_TMP/p_wan1.txt")"
    e2e_vlog "Self-test probe wan2: $(cat "$E2E_TMP/p_wan2.txt")"

    e2e_assert_probe_positive "$E2E_TMP/p_wan0.txt" ipv4_tcp
    e2e_assert_probe_positive "$E2E_TMP/p_wan0.txt" ipv4_udp
    e2e_assert_probe_positive "$E2E_TMP/p_wan0.txt" ipv6_tcp
    e2e_assert_probe_positive "$E2E_TMP/p_wan0.txt" ipv6_udp
    e2e_assert_probe_positive "$E2E_TMP/p_wan1.txt" ipv4_tcp
    e2e_assert_probe_zero "$E2E_TMP/p_wan2.txt" total

    # Negative leak-detection self-test: temporarily allow wan2, inject a real packet,
    # and assert e2e_assert_probe_zero FAILS (non-zero return).
    nft flush table inet jumpup_antileak
    local neg_stop="$E2E_TMP/neg_probe.stop"
    local p_neg
    e2e_start_probe p_neg wan2 "$E2E_TMP/p_wan2_neg.txt" "$E2E_TMP/p_wan2_neg.ready" "$neg_stop"
    python3 - <<'PY'
import socket
u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
u.setsockopt(socket.SOL_SOCKET, 25, b"wan2\0")
u.sendto(b"deliberate-leak-test", ("198.51.100.10", 19002))
u.close()
PY
    e2e_stop_probes "$neg_stop" "$p_neg"
    e2e_vlog "Negative leak-test probe wan2: $(cat "$E2E_TMP/p_wan2_neg.txt")"
    if e2e_assert_probe_zero "$E2E_TMP/p_wan2_neg.txt" total 2>/dev/null; then
        e2e_err "Negative self-test FAILED: e2e_assert_probe_zero failed to detect injected packet!"
        return 1
    fi
    e2e_vlog "Negative leak-detection self-test OK: injected packet reliably caught."

    kill "$srv_pid" 2>/dev/null || true
    wait "$srv_pid" 2>/dev/null || true
    return 0
}
