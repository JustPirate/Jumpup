#!/usr/bin/env bash
# Shared opaque-box E2E harness library for JumpUp Phase 2-4 (tests/e2e_full/).
# Safely sources tests/e2e/lib/netns_e2e.sh without modifying tests/e2e/.

export PYTHONDONTWRITEBYTECODE=1

if [[ -n "${_JUMPUP_NETNS_E2E_FULL_SH_LOADED:-}" ]]; then
    return 0
fi
_JUMPUP_NETNS_E2E_FULL_SH_LOADED=1

E2E_FULL_LIB_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
E2E_FULL_DIR="$(cd -- "$E2E_FULL_LIB_DIR/.." && pwd)"
E2E_FULL_LIB_PATH="$E2E_FULL_LIB_DIR/netns_e2e_full.sh"
E2E_FULL_GW_SVC="$E2E_FULL_LIB_DIR/gw_services.py"
E2E_FULL_SPA_CHECK="$E2E_FULL_LIB_DIR/spa_e2e_check.mjs"
E2E_FULL_MPTCP_MARK="${E2E_FULL_MPTCP_MARK:-0x2000}"

# Source Phase 0-1 harness library (read-only; preserves E2E_DIR=tests/e2e).
# shellcheck source=tests/e2e/lib/netns_e2e.sh
source "$E2E_FULL_DIR/../e2e/lib/netns_e2e.sh"

export E2E_FULL_LIB_DIR E2E_FULL_DIR E2E_FULL_LIB_PATH E2E_FULL_GW_SVC E2E_FULL_SPA_CHECK E2E_FULL_MPTCP_MARK

# Additional Phase 2-4 targets (Web Dashboard SPA is embedded inside the jumpup binary)
JUMPUP_DAEMON="${JUMPUP_DAEMON:-}"

# Runtime kernel capability flags (probed inside unshare -Urn)
E2E_FULL_HAS_TBF="${E2E_FULL_HAS_TBF:-0}"
E2E_FULL_HAS_NETEM="${E2E_FULL_HAS_NETEM:-0}"
E2E_FULL_HAS_FQ="${E2E_FULL_HAS_FQ:-0}"
E2E_FULL_HAS_MPTCP="${E2E_FULL_HAS_MPTCP:-0}"
E2E_FULL_PEER_PID="${E2E_FULL_PEER_PID:-}"

e2e_full_ns_cleanup() {
    local rc=$?
    local track_file="${E2E_TMP:-/tmp}/.jumpup_short_sock_dirs.$$"
    if [[ -f "$track_file" ]]; then
        local sdir
        while IFS= read -r sdir; do
            if [[ -n "$sdir" && -d "$sdir" ]]; then
                rm -rf -- "$sdir" 2>/dev/null || true
            fi
        done < "$track_file"
        rm -f -- "$track_file" 2>/dev/null || true
    fi
    e2e_ns_cleanup || true
    return "$rc"
}

e2e_full_ns_init() {
    e2e_ns_init
    trap e2e_full_ns_cleanup EXIT INT TERM
}

e2e_full_ctrl_sock_path() {
    local work_dir="$1"
    local cand="${work_dir%/}/gw_ctrl.sock"
    local byte_len
    byte_len="$(LC_ALL=C printf '%s' "$cand" | wc -c)"
    if (( byte_len < 104 )); then
        printf '%s\n' "$cand"
        return 0
    fi
    local short_base="/tmp"
    local uid_num="${UID:-$(id -u)}"
    local uid_dir="/run/user/${uid_num}"
    if [[ -d "$uid_dir" && -w "$uid_dir" && ${#uid_dir} -lt 60 ]]; then
        short_base="$uid_dir"
    fi
    local short_dir
    short_dir="$(mktemp -d "${short_base}/jup_XXXXXX")"
    local track_file="${E2E_TMP:-/tmp}/.jumpup_short_sock_dirs.$$"
    printf '%s\n' "$short_dir" >> "$track_file"
    printf '%s\n' "${short_dir}/gw_ctrl.sock"
}

e2e_full_pick_unused_port() {
    local bind_ip="${1:-127.0.0.1}"
    python3 - "$bind_ip" <<'PY'
import socket, sys
ip = sys.argv[1]
fam = socket.AF_INET6 if ":" in ip else socket.AF_INET
s = socket.socket(fam, socket.SOCK_STREAM)
s.bind((ip, 0))
print(s.getsockname()[1])
s.close()
PY
}

e2e_full_run_spa_check() {
    local require_node=0
    local -a args=()
    while (( $# > 0 )); do
        if [[ "$1" == "--require-node" ]]; then
            require_node=1
            shift
        else
            args+=("$1")
            shift
        fi
    done
    if ! command -v node >/dev/null 2>&1; then
        if (( require_node == 1 )); then
            e2e_err "node is required for SPA E2E check but is not installed"
            return 1
        fi
        e2e_log "node not found; skipping headless SPA JS/DOM check (fallback to HTTP/WS checks)"
        return 0
    fi
    if [[ ! -f "$E2E_FULL_SPA_CHECK" ]]; then
        e2e_err "Missing SPA E2E check script: $E2E_FULL_SPA_CHECK"
        return 1
    fi
    node "$E2E_FULL_SPA_CHECK" "${args[@]}"
}

e2e_full_in_netns() {
    unshare -Urmn bash -c '
        set -euo pipefail
        export PYTHONDONTWRITEBYTECODE=1
        lib="$1"; shift
        mount -t sysfs sysfs /sys 2>/dev/null || true
        # shellcheck source=/dev/null
        source "$lib"
        for _tier_f in tier1_features.sh tier2_boundaries.sh tier3_combinations.sh tier4_scenarios.sh; do
            if [[ -f "$E2E_FULL_DIR/$_tier_f" ]]; then
                # shellcheck source=/dev/null
                source "$E2E_FULL_DIR/$_tier_f"
            fi
        done
        e2e_full_ns_init
        "$@"
    ' _ "$E2E_FULL_LIB_PATH" "$@"
}

e2e_full_discover_targets() {
    e2e_discover_targets
    if [[ -z "$JUMPUP_DAEMON" ]]; then
        local base sub cand
        while IFS= read -r base; do
            [[ -d "$base" ]] || continue
            for sub in "" "/bin" "/src" "/src/app" "/app"; do
                cand="${base%/}${sub}/jumpup"
                if [[ -f "$cand" && -x "$cand" ]]; then
                    JUMPUP_DAEMON="$cand"
                    break 2
                fi
            done
        done < <(_e2e_candidate_dirs)
        if [[ -z "$JUMPUP_DAEMON" ]]; then
            JUMPUP_DAEMON="$(command -v jumpup 2>/dev/null || true)"
        fi
    fi
    export JUMPUP_DAEMON
}

e2e_full_require_targets() {
    e2e_full_discover_targets
    local -a missing=()
    if [[ -z "$JUMPUP_DAEMON" || ! -x "$JUMPUP_DAEMON" ]]; then
        missing+=("jumpup")
    fi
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
        e2e_err "Build JumpUp Phases 1-4 first or pass --build-dir / JUMPUP_DAEMON."
        return "$E2E_EXIT_MISSING_TARGETS"
    fi
    return 0
}

e2e_full_require_harness_prereqs() {
    local tool
    for tool in g++ unshare nsenter ip ss nft sysctl tc nstat python3 curl jq; do
        if ! command -v "$tool" >/dev/null 2>&1; then
            e2e_err "Missing required system tool: $tool"
            return "$E2E_EXIT_MISSING_PREREQS"
        fi
    done
    if [[ ! -f "$E2E_DIR/tools/e2e_af_packet_probe.cpp" ]]; then
        e2e_err "Missing $E2E_DIR/tools/e2e_af_packet_probe.cpp"
        return "$E2E_EXIT_MISSING_PREREQS"
    fi
    if [[ ! -f "$E2E_FULL_GW_SVC" ]]; then
        e2e_err "Missing $E2E_FULL_GW_SVC"
        return "$E2E_EXIT_MISSING_PREREQS"
    fi
    if ! unshare -Urn true >/dev/null 2>&1; then
        e2e_err "unshare -Urn is not permitted on this host."
        return "$E2E_EXIT_MISSING_PREREQS"
    fi
    if ! python3 -c 'import libtorrent, requests, yaml' >/dev/null 2>&1; then
        e2e_err "Missing required Python modules (libtorrent, requests, and/or PyYAML)."
        return "$E2E_EXIT_MISSING_PREREQS"
    fi
    return 0
}

# Probes unshare -Urn kernel capabilities for sch_tbf, sch_netem, sch_fq, and IPPROTO_MPTCP (262).
# Outputs KEY=VAL lines on stdout.
e2e_full_probe_caps_raw() {
    unshare -Urn bash -c '
        set -euo pipefail
        ip link set lo up
        ip link add cap_v0 type veth peer name cap_v1
        ip link set cap_v0 up

        has_tbf=0; has_netem=0; has_fq=0; has_mptcp=0
        if tc qdisc replace dev cap_v0 root tbf rate 10mbit burst 32kbit latency 50ms >/dev/null 2>&1; then
            has_tbf=1
        fi
        if tc qdisc replace dev cap_v0 root netem delay 10ms 2ms loss 1% >/dev/null 2>&1; then
            has_netem=1
        fi
        if tc qdisc replace dev cap_v0 root fq maxrate 10mbit >/dev/null 2>&1; then
            has_fq=1
        fi
        if python3 -c "import socket; s=socket.socket(socket.AF_INET, socket.SOCK_STREAM, 262); s.close()" >/dev/null 2>&1; then
            has_mptcp=1
        fi
        echo "E2E_FULL_HAS_TBF=$has_tbf"
        echo "E2E_FULL_HAS_NETEM=$has_netem"
        echo "E2E_FULL_HAS_FQ=$has_fq"
        echo "E2E_FULL_HAS_MPTCP=$has_mptcp"
    '
}

e2e_full_probe_caps() {
    local kv
    while IFS= read -r kv; do
        case "$kv" in
            E2E_FULL_HAS_TBF=*)   E2E_FULL_HAS_TBF="${kv#*=}" ;;
            E2E_FULL_HAS_NETEM=*) E2E_FULL_HAS_NETEM="${kv#*=}" ;;
            E2E_FULL_HAS_FQ=*)    E2E_FULL_HAS_FQ="${kv#*=}" ;;
            E2E_FULL_HAS_MPTCP=*) E2E_FULL_HAS_MPTCP="${kv#*=}" ;;
        esac
    done < <(e2e_full_probe_caps_raw)
    export E2E_FULL_HAS_TBF E2E_FULL_HAS_NETEM E2E_FULL_HAS_FQ E2E_FULL_HAS_MPTCP
}

# Probes qdisc capabilities inside the already-entered netns against an existing iface.
e2e_full_probe_caps_in_ns() {
    local dev="${1:-wan0}"
    E2E_FULL_HAS_TBF=0
    E2E_FULL_HAS_NETEM=0
    E2E_FULL_HAS_FQ=0
    E2E_FULL_HAS_MPTCP=0
    if tc qdisc replace dev "$dev" root tbf rate 10mbit burst 32kbit latency 50ms >/dev/null 2>&1; then
        E2E_FULL_HAS_TBF=1
        tc qdisc del dev "$dev" root >/dev/null 2>&1 || true
    fi
    if tc qdisc replace dev "$dev" root netem delay 10ms 2ms loss 1% >/dev/null 2>&1; then
        E2E_FULL_HAS_NETEM=1
        tc qdisc del dev "$dev" root >/dev/null 2>&1 || true
    fi
    if tc qdisc replace dev "$dev" root fq maxrate 10mbit >/dev/null 2>&1; then
        E2E_FULL_HAS_FQ=1
        tc qdisc del dev "$dev" root >/dev/null 2>&1 || true
    fi
    if python3 -c "import socket; s=socket.socket(socket.AF_INET, socket.SOCK_STREAM, 262); s.close()" >/dev/null 2>&1; then
        E2E_FULL_HAS_MPTCP=1
    fi
    export E2E_FULL_HAS_TBF E2E_FULL_HAS_NETEM E2E_FULL_HAS_FQ E2E_FULL_HAS_MPTCP
}

e2e_full_check_prereqs() {
    local self_test_only="${1:-0}"
    local missing_sys=0
    local missing_targets=0

    e2e_full_discover_targets

    printf '=== JumpUp Phase 2-4 E2E Prerequisite Check (%s) ===\n' \
        "$([[ "$self_test_only" == "1" ]] && echo 'self-test mode' || echo 'full Phase 2-4 mode')"

    printf '\n[Harness Runtime Tools]\n'
    local tool
    for tool in g++ unshare nsenter ip ss nft sysctl tc nstat python3 curl jq; do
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

    if [[ -f "$E2E_FULL_GW_SVC" ]]; then
        printf '  %-24s OK (%s)\n' "gw_services.py" "$E2E_FULL_GW_SVC"
    else
        printf '  %-24s MISSING\n' "gw_services.py"
        missing_sys=1
    fi

    if python3 -c 'import libtorrent' >/dev/null 2>&1; then
        printf '  %-24s OK (%s)\n' "python3-libtorrent" "$(python3 -c 'import libtorrent as lt; print(lt.__version__)')"
    else
        printf '  %-24s MISSING\n' "python3-libtorrent"
        missing_sys=1
    fi

    if python3 -c 'import requests' >/dev/null 2>&1; then
        printf '  %-24s OK (%s)\n' "python3-requests" "$(python3 -c 'import requests; print(requests.__version__)')"
    else
        printf '  %-24s MISSING\n' "python3-requests"
        missing_sys=1
    fi

    if python3 -c 'import yaml' >/dev/null 2>&1; then
        printf '  %-24s OK (%s)\n' "python3-yaml" "$(python3 -c 'import yaml; print(getattr(yaml, "__version__", "present"))')"
    else
        printf '  %-24s MISSING\n' "python3-yaml"
        missing_sys=1
    fi

    if command -v unshare >/dev/null 2>&1 && unshare -Urn true >/dev/null 2>&1; then
        printf '  %-24s OK\n' "unshare -Urn"
        e2e_full_probe_caps
    else
        printf '  %-24s MISSING (userns/netns unshare failed)\n' "unshare -Urn"
        missing_sys=1
    fi

    printf '\n[Optional Capture & JS Tooling]\n'
    if command -v tcpdump >/dev/null 2>&1; then
        printf '  %-24s OK (%s)\n' "tcpdump" "$(command -v tcpdump)"
    else
        printf '  %-24s MISSING (using e2e_af_packet_probe fallback)\n' "tcpdump"
    fi
    if command -v node >/dev/null 2>&1; then
        printf '  %-24s OK (%s)\n' "node" "$(node --version 2>/dev/null || echo present)"
    else
        printf '  %-24s OPTIONAL/MISSING (using python3 RFC6455 WS client)\n' "node"
    fi
    if [[ -f "$E2E_FULL_SPA_CHECK" ]]; then
        printf '  %-24s OK (%s)\n' "spa_e2e_check.mjs" "$E2E_FULL_SPA_CHECK"
    else
        printf '  %-24s MISSING\n' "spa_e2e_check.mjs"
        missing_sys=1
    fi

    printf '\n[unshare -Urn Kernel Capability Probe]\n'
    printf '  %-24s %s\n' "sch_tbf" "$([[ "$E2E_FULL_HAS_TBF" == "1" ]] && echo 'AVAILABLE' || echo 'UNLOADED (fallback: fq maxrate + seeder pacing)')"
    printf '  %-24s %s\n' "sch_netem" "$([[ "$E2E_FULL_HAS_NETEM" == "1" ]] && echo 'AVAILABLE' || echo 'UNLOADED (fallback: gw_services.py RTT/drop API)')"
    printf '  %-24s %s\n' "sch_fq" "$([[ "$E2E_FULL_HAS_FQ" == "1" ]] && echo 'AVAILABLE (fq maxrate works)' || echo 'UNLOADED (fallback: gw_services.py rate limit)')"
    printf '  %-24s %s\n' "IPPROTO_MPTCP (262)" "$([[ "$E2E_FULL_HAS_MPTCP" == "1" ]] && echo 'AVAILABLE' || echo 'UNAVAILABLE')"

    if [[ "$self_test_only" == "0" ]]; then
        printf '\n[Build & Upstream Dependencies (Phase 2-4)]\n'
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
        if [[ -f /usr/include/boost/beast/version.hpp && -f /usr/include/boost/json.hpp ]]; then
            printf '  %-24s OK (Beast + JSON headers)\n' "boost headers"
        else
            printf '  %-24s MISSING (Boost.Beast / Boost.JSON headers)\n' "boost headers"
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
        if command -v pkg-config >/dev/null 2>&1 && pkg-config --exists tomlplusplus 2>/dev/null; then
            printf '  %-24s OK (%s)\n' "tomlplusplus" "$(pkg-config --modversion tomlplusplus 2>/dev/null)"
        elif [[ -f /usr/include/toml++/toml.hpp || -f /usr/include/toml.hpp ]]; then
            printf '  %-24s OK (header present)\n' "tomlplusplus"
        else
            printf '  %-24s MISSING\n' "tomlplusplus"
            missing_sys=1
        fi

        printf '\n[JumpUp Targets]\n'
        if [[ -n "$JUMPUP_DAEMON" && -x "$JUMPUP_DAEMON" ]]; then
            printf '  %-24s OK (%s)\n' "jumpup" "$JUMPUP_DAEMON"
        else
            printf '  %-24s MISSING\n' "jumpup"
            missing_targets=1
        fi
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

# Adaptive bandwidth cap helper:
#   e2e_full_set_bw_cap <client|gw> <dev> <rate_mbit>
e2e_full_set_bw_cap() {
    local ns_side="$1"
    local dev="$2"
    local rate_mbit="$3"

    local -a prefix=()
    if [[ "$ns_side" == "gw" ]]; then
        prefix=(e2e_gw_exec)
    fi

    if [[ "${E2E_FULL_HAS_TBF:-0}" == "1" ]]; then
        "${prefix[@]}" tc qdisc replace dev "$dev" root tbf rate "${rate_mbit}mbit" burst 64kbit latency 50ms
        e2e_vlog "Applied tc tbf ${rate_mbit}mbit on ${ns_side}:${dev}"
        return 0
    elif [[ "${E2E_FULL_HAS_FQ:-0}" == "1" ]]; then
        "${prefix[@]}" tc qdisc replace dev "$dev" root fq maxrate "${rate_mbit}mbit"
        e2e_vlog "Applied tc fq maxrate ${rate_mbit}mbit on ${ns_side}:${dev} (tbf unloaded fallback)"
        return 0
    fi
    e2e_vlog "No kernel tbf/fq qdisc available for ${ns_side}:${dev}; rely on gw_services.py rate_limit"
    return 0
}

e2e_full_clear_bw_cap() {
    local ns_side="$1"
    local dev="$2"
    if [[ "$ns_side" == "gw" ]]; then
        e2e_gw_exec tc qdisc del dev "$dev" root >/dev/null 2>&1 || true
    else
        tc qdisc del dev "$dev" root >/dev/null 2>&1 || true
    fi
}

# Adaptive RTT / jitter / packet-loss impairment helper:
#   e2e_full_set_link_impairment <gw_dev> <delay_ms> <jitter_ms> <loss_pct> [ctrl_sock] [rule_key]
e2e_full_set_link_impairment() {
    local gw_dev="$1"
    local delay_ms="$2"
    local jitter_ms="$3"
    local loss_pct="$4"
    local ctrl_sock="${5:-}"
    local rule_key="${6:-*}"

    if [[ "${E2E_FULL_HAS_NETEM:-0}" == "1" ]]; then
        e2e_gw_exec tc qdisc replace dev "$gw_dev" root netem delay "${delay_ms}ms" "${jitter_ms}ms" loss "${loss_pct}%"
        e2e_vlog "Applied tc netem delay=${delay_ms}ms jitter=${jitter_ms}ms loss=${loss_pct}% on gw:${gw_dev}"
        return 0
    fi
    if [[ -n "$ctrl_sock" && -S "$ctrl_sock" ]]; then
        python3 "$E2E_FULL_GW_SVC" ctl --sock "$ctrl_sock" set_impairment \
            --key "$rule_key" --delay-ms "$delay_ms" --jitter-ms "$jitter_ms" --drop-pct "$loss_pct" >/dev/null
        e2e_vlog "Applied gw_services impairment key=$rule_key delay=${delay_ms}ms jitter=${jitter_ms}ms drop=${loss_pct}%"
        return 0
    fi
    e2e_err "e2e_full_set_link_impairment: neither sch_netem nor ctrl_sock ($ctrl_sock) is available"
    return 1
}

e2e_full_clear_link_impairment() {
    local gw_dev="$1"
    local ctrl_sock="${2:-}"
    local rule_key="${3:-*}"
    if [[ "${E2E_FULL_HAS_NETEM:-0}" == "1" ]]; then
        e2e_gw_exec tc qdisc del dev "$gw_dev" root >/dev/null 2>&1 || true
    fi
    if [[ -n "$ctrl_sock" && -S "$ctrl_sock" ]]; then
        python3 "$E2E_FULL_GW_SVC" ctl --sock "$ctrl_sock" clear_impairment --key "$rule_key" >/dev/null || true
    fi
}

# Changes primary IP cleanly (ip addr replace leaves the old primary IP attached)
# while preserving default routes on that interface/address family.
e2e_full_change_wan_ip() {
    local iface="$1"
    local old_cidr="$2"
    local new_cidr="$3"
    local -a saved_defaults=()
    if [[ "$new_cidr" == *:* ]]; then
        while IFS= read -r rt; do
            [[ -n "$rt" ]] && saved_defaults+=("$rt")
        done < <(ip -6 -j route show dev "$iface" | python3 -c '
import json, sys
for r in json.load(sys.stdin):
    gw = r.get("gateway")
    met = r.get("metric")
    if r.get("dst") == "default" and gw:
        m = f" metric {met}" if met is not None else ""
        print(f"default via {gw}{m}")
')
        ip -6 addr del "$old_cidr" dev "$iface"
        ip -6 addr add "$new_cidr" dev "$iface" nodad
        local rt
        for rt in "${saved_defaults[@]:-}"; do
            [[ -n "$rt" ]] && ip -6 route replace $rt dev "$iface" 2>/dev/null || true
        done
    else
        while IFS= read -r rt; do
            [[ -n "$rt" ]] && saved_defaults+=("$rt")
        done < <(ip -4 -j route show dev "$iface" | python3 -c '
import json, sys
for r in json.load(sys.stdin):
    gw = r.get("gateway")
    met = r.get("metric")
    if r.get("dst") == "default" and gw:
        m = f" metric {met}" if met is not None else ""
        print(f"default via {gw}{m}")
')
        ip addr del "$old_cidr" dev "$iface"
        ip addr add "$new_cidr" dev "$iface"
        local rt
        for rt in "${saved_defaults[@]:-}"; do
            [[ -n "$rt" ]] && ip route replace $rt dev "$iface" 2>/dev/null || true
        done
    fi
}

e2e_full_hotplug_add_wan() {
    local idx="${1:-3}"
    local wan="wan${idx}"
    local gw="gw${idx}"
    local oct="$((201 + idx))"
    local metric="$((150 + idx - 3))"
    local v4_c="10.${oct}.0.2/24"
    local v4_g="10.${oct}.0.1/24"
    local v6_c="fd00:${oct}::2/64"
    local v6_g="fd00:${oct}::1/64"

    ip link add "$wan" type veth peer name "$gw"
    ip link set "$gw" netns "$E2E_GW_PID"
    ip link set "$wan" up
    ip addr add "$v4_c" dev "$wan"
    ip -6 addr add "$v6_c" dev "$wan" nodad
    ip route replace default via "${v4_g%/*}" dev "$wan" metric "$metric"
    ip -6 route replace default via "${v6_g%/*}" dev "$wan" metric "$metric"
    e2e_gw_exec ip link set "$gw" up
    e2e_gw_exec ip addr add "$v4_g" dev "$gw"
    e2e_gw_exec ip -6 addr add "$v6_g" dev "$gw" nodad
}

e2e_full_hotplug_del_wan() {
    local idx="${1:-3}"
    ip link del "wan${idx}" >/dev/null 2>&1 || true
}

e2e_full_sysfs_rx_bytes() {
    local p="/sys/class/net/$1/statistics/rx_bytes"
    if [[ -r "$p" ]]; then
        cat "$p"
    else
        ip -s -j link show dev "$1" | python3 -c 'import json,sys; print(json.load(sys.stdin)[0]["stats64"]["rx"]["bytes"])'
    fi
}

e2e_full_sysfs_tx_bytes() {
    local p="/sys/class/net/$1/statistics/tx_bytes"
    if [[ -r "$p" ]]; then
        cat "$p"
    else
        ip -s -j link show dev "$1" | python3 -c 'import json,sys; print(json.load(sys.stdin)[0]["stats64"]["tx"]["bytes"])'
    fi
}

# Sets up Client <-> GW_PID (ISP routers gw0..gw2) <-> PEER_PID (peer0 198.51.100.10/11, fd00:9999::10/11)
# so libtorrent's SO_BINDTODEVICE on listen_interfaces matches incoming packets from all WANs.
e2e_full_setup_3wan_topology() {
    sysctl -qw net.ipv6.conf.all.accept_dad=0 net.ipv6.conf.default.accept_dad=0 2>/dev/null || true
    e2e_setup_3wan_topology

    e2e_gw_exec sysctl -qw net.ipv6.conf.all.accept_dad=0 net.ipv6.conf.default.accept_dad=0 2>/dev/null || true
    # Clear any link-local DAD tentative state on gw0..gw2 created inside e2e_setup_3wan_topology.
    local idx gw_if ll_addr
    for idx in 0 1 2; do
        gw_if="gw${idx}"
        e2e_gw_exec sysctl -qw "net.ipv6.conf.${gw_if}.accept_dad=0" 2>/dev/null || true
        ll_addr="$(e2e_gw_exec ip -6 -j addr show dev "$gw_if" scope link tentative 2>/dev/null | python3 -c '
import json, sys
data = json.load(sys.stdin)
for iface in data:
    for a in iface.get("addr_info", []):
        loc, plen = a.get("local"), a.get("prefixlen")
        if loc and plen is not None:
            print(f"{loc}/{plen}")
' 2>/dev/null || true)"
        if [[ -n "$ll_addr" ]]; then
            e2e_gw_exec ip -6 addr replace "$ll_addr" dev "$gw_if" scope link nodad 2>/dev/null || true
        fi
    done

    e2e_gw_exec ip addr del 198.51.100.10/32 dev lo 2>/dev/null || true
    e2e_gw_exec ip addr del 198.51.100.11/32 dev lo 2>/dev/null || true
    e2e_gw_exec ip -6 addr del fd00:9999::10/128 dev lo 2>/dev/null || true
    e2e_gw_exec ip -6 addr del fd00:9999::11/128 dev lo 2>/dev/null || true

    local gw_ns peer_ns
    gw_ns="$(e2e_gw_exec readlink /proc/self/ns/net)"
    unshare -n sleep 3600 &
    E2E_FULL_PEER_PID=$!
    e2e_ns_register_pid "$E2E_FULL_PEER_PID"

    local tries=0
    while (( tries < 100 )); do
        if [[ -r "/proc/$E2E_FULL_PEER_PID/ns/net" ]]; then
            peer_ns="$(readlink "/proc/$E2E_FULL_PEER_PID/ns/net" 2>/dev/null || true)"
            if [[ -n "$peer_ns" && "$peer_ns" != "$gw_ns" ]]; then
                break
            fi
        fi
        sleep 0.02
        tries=$((tries + 1))
    done
    if [[ -z "${peer_ns:-}" || "$peer_ns" == "$gw_ns" ]]; then
        e2e_err "Failed to spawn PEER_PID network namespace"
        return 1
    fi

    nsenter -n -t "$E2E_FULL_PEER_PID" sysctl -qw net.ipv6.conf.all.accept_dad=0 net.ipv6.conf.default.accept_dad=0 2>/dev/null || true
    e2e_gw_exec ip link add gw_core type veth peer name peer0
    e2e_gw_exec ip link set peer0 netns "$E2E_FULL_PEER_PID"
    e2e_gw_exec sysctl -qw net.ipv6.conf.gw_core.accept_dad=0 2>/dev/null || true
    e2e_gw_exec ip link set gw_core up
    e2e_gw_exec ip addr add 198.51.100.1/24 dev gw_core
    e2e_gw_exec ip -6 addr add fd00:9999::1/64 dev gw_core nodad

    nsenter -n -t "$E2E_FULL_PEER_PID" sysctl -qw net.ipv6.conf.peer0.accept_dad=0 2>/dev/null || true
    nsenter -n -t "$E2E_FULL_PEER_PID" ip link set lo up
    nsenter -n -t "$E2E_FULL_PEER_PID" ip link set peer0 up
    nsenter -n -t "$E2E_FULL_PEER_PID" ip addr add 198.51.100.10/24 dev peer0
    nsenter -n -t "$E2E_FULL_PEER_PID" ip addr add 198.51.100.11/24 dev peer0
    nsenter -n -t "$E2E_FULL_PEER_PID" ip -6 addr add fd00:9999::10/64 dev peer0 nodad
    nsenter -n -t "$E2E_FULL_PEER_PID" ip -6 addr add fd00:9999::11/64 dev peer0 nodad
    nsenter -n -t "$E2E_FULL_PEER_PID" ip route replace default via 198.51.100.1 dev peer0
    nsenter -n -t "$E2E_FULL_PEER_PID" ip -6 route replace default via fd00:9999::1 dev peer0
    nsenter -n -t "$E2E_FULL_PEER_PID" sysctl -qw net.mptcp.enabled=1 2>/dev/null || true
    nsenter -n -t "$E2E_FULL_PEER_PID" ip mptcp limits set subflow 2 add_addr_accepted 2 2>/dev/null || true

    # Expose discoverable higher-metric default routes in main for wan0/wan1
    # while keeping wan2 at lowest metric 10 (via e2e_add_main_leak_default) as the anti-leak trap.
    ip route replace default via 10.201.0.1 dev wan0 metric 100
    ip route replace default via 10.202.0.1 dev wan1 metric 200
    ip -6 route replace default via fd00:201::1 dev wan0 metric 100
    ip -6 route replace default via fd00:202::1 dev wan1 metric 200

    export E2E_FULL_PEER_PID
    return 0
}

e2e_full_peer_exec() {
    nsenter -n -t "$E2E_FULL_PEER_PID" "$@"
}

# Starts gw_services.py serve inside PEER_PID (or GW_PID if standalone) and waits for ready_file.
e2e_full_start_gw_services() {
    local out_var="$1"
    local ctrl_sock="$2"
    local ready_file="$3"
    shift 3
    rm -f -- "$ctrl_sock" "$ready_file"
    if [[ -n "${E2E_FULL_PEER_PID:-}" ]]; then
        e2e_full_peer_exec python3 "$E2E_FULL_GW_SVC" serve --ctrl-sock "$ctrl_sock" --ready-file "$ready_file" "$@" &
    else
        e2e_gw_exec python3 "$E2E_FULL_GW_SVC" serve --ctrl-sock "$ctrl_sock" --ready-file "$ready_file" "$@" &
    fi
    local pid=$!
    e2e_ns_register_pid "$pid"
    local tries=0
    while [[ ! -f "$ready_file" ]] && (( tries < 150 )); do
        if ! kill -0 "$pid" 2>/dev/null; then
            e2e_err "gw_services.py exited prematurely"
            return 1
        fi
        sleep 0.02
        tries=$((tries + 1))
    done
    [[ -f "$ready_file" ]] || { e2e_err "gw_services.py ready-file timeout"; return 1; }
    printf -v "$out_var" '%s' "$pid"
}

e2e_full_write_config() {
    local out_toml="$1"
    local save_dir="$2"
    local ui_port="${3:-18080}"
    local extra_toml="${4:-}"
    mkdir -p "$save_dir"
    local base_toml
    base_toml="$(cat <<EOF
[general]
save_dir = "$save_dir"
log_level = "debug"
enable_tcp = true
enable_utp = true

[ui]
bind = "127.0.0.1"
port = $ui_port

[health]
probe_targets = ["198.51.100.10:19010", "198.51.100.11:19010"]
probe_interval_ms = 300
degraded_rtt_ms = 100
degraded_loss = 0.15
down_failures = 3

[scheduler]
tick_interval_ms = 2000
warmup_duration_sec = 10
ewma_alpha = 0.3

[interfaces.wan0]
enabled = true
metered = false
cost_weight = 1.0
max_peers = 32
target_peers = 16
metered_cap_mb = 0
outbound_only = false
fwmark = 0
table_id = 0

[interfaces.wan1]
enabled = true
metered = false
cost_weight = 1.0
max_peers = 32
target_peers = 16
metered_cap_mb = 0
outbound_only = false
fwmark = 0
table_id = 0

[interfaces.wan2]
enabled = false
metered = false
cost_weight = 10.0
max_peers = 0
target_peers = 0
metered_cap_mb = 0
outbound_only = false
fwmark = 0
table_id = 0

[mptcp]
enabled = false
EOF
)"
    python3 - "$base_toml" "$extra_toml" "$out_toml" <<'PY'
import datetime, json, re, sys, tomllib

base_toml, extra_toml, out_path = sys.argv[1], sys.argv[2], sys.argv[3]
doc = tomllib.loads(base_toml)
if extra_toml.strip():
    extra = tomllib.loads(extra_toml)
    def deep_merge(dst, src):
        for k, v in src.items():
            if isinstance(v, dict) and isinstance(dst.get(k), dict):
                deep_merge(dst[k], v)
            else:
                dst[k] = v
    deep_merge(doc, extra)

def fmt_key(k: str) -> str:
    return k if re.fullmatch(r"[A-Za-z0-9_-]+", k) else json.dumps(k)

def fmt_val(v) -> str:
    if isinstance(v, bool):
        return "true" if v else "false"
    if isinstance(v, int):
        return str(v)
    if isinstance(v, float):
        return repr(v)
    if isinstance(v, str):
        return json.dumps(v)
    if isinstance(v, (datetime.datetime, datetime.date, datetime.time)):
        return v.isoformat()
    if isinstance(v, list):
        return "[" + ", ".join(fmt_val(x) for x in v) + "]"
    if isinstance(v, dict):
        return "{ " + ", ".join(f"{fmt_key(dk)} = {fmt_val(dv)}" for dk, dv in v.items()) + " }"
    raise TypeError(f"Unsupported TOML value type: {type(v)}")

def is_aot(v) -> bool:
    return isinstance(v, list) and len(v) > 0 and all(isinstance(x, dict) for x in v)

lines = []
def emit_table(tbl: dict, prefix: list[str], header_emitted: bool = False):
    scalars = [(k, v) for k, v in tbl.items() if not isinstance(v, dict) and not is_aot(v)]
    subtables = [(k, v) for k, v in tbl.items() if isinstance(v, dict)]
    aots = [(k, v) for k, v in tbl.items() if is_aot(v)]
    if prefix and not header_emitted and (scalars or (not subtables and not aots)):
        lines.append(f"[{'.'.join(fmt_key(p) for p in prefix)}]")
    for k, v in scalars:
        lines.append(f"{fmt_key(k)} = {fmt_val(v)}")
    if (prefix and (scalars or (not subtables and not aots))) or (not prefix and scalars):
        lines.append("")
    for k, v in subtables:
        emit_table(v, prefix + [k])
    for k, arr in aots:
        hdr = ".".join(fmt_key(p) for p in (prefix + [k]))
        for elem in arr:
            lines.append(f"[[{hdr}]]")
            emit_table(elem, prefix + [k], header_emitted=True)

emit_table(doc, [])
rendered = "\n".join(lines).rstrip() + "\n"
tomllib.loads(rendered)
with open(out_path, "w", encoding="utf-8") as fh:
    fh.write(rendered)
PY
}

e2e_full_start_daemon() {
    local out_var="$1"
    local config_path="$2"
    local ui_bind="$3"
    local ui_port="$4"
    local log_file="$5"
    shift 5

    local xdg_root
    xdg_root="$(dirname -- "$log_file")/xdg_env"
    mkdir -p "$xdg_root/home" "$xdg_root/data" "$xdg_root/config" "$xdg_root/state" "$xdg_root/runtime"
    chmod 0700 "$xdg_root/runtime"

    HOME="$xdg_root/home" \
    XDG_DATA_HOME="$xdg_root/data" \
    XDG_CONFIG_HOME="$xdg_root/config" \
    XDG_STATE_HOME="$xdg_root/state" \
    XDG_RUNTIME_DIR="$xdg_root/runtime" \
    "$JUMPUP_DAEMON" --config "$config_path" --ui-bind "$ui_bind" --ui-port "$ui_port" "$@" >"$log_file" 2>&1 &
    local pid=$!
    e2e_ns_register_pid "$pid"
    local base_url="http://${ui_bind}:${ui_port}"
    local tries=0
    while (( tries < 150 )); do
        if ! kill -0 "$pid" 2>/dev/null; then
            e2e_err "jumpup daemon exited prematurely. Log:"
            cat "$log_file" >&2 || true
            return 1
        fi
        if curl -fsS --max-time 1 "${base_url}/api/v1/status" >/dev/null 2>&1; then
            printf -v "$out_var" '%s' "$pid"
            return 0
        fi
        sleep 0.05
        tries=$((tries + 1))
    done
    e2e_err "Timed out waiting for jumpup HTTP UI at $base_url. Log:"
    cat "$log_file" >&2 || true
    return 1
}

e2e_full_stop_daemon() {
    local pid="$1"
    local timeout_s="${2:-5}"
    if [[ -z "$pid" ]] || ! kill -0 "$pid" 2>/dev/null; then
        return 0
    fi
    kill -TERM "$pid" 2>/dev/null || true
    local tries=0
    local max_tries=$((timeout_s * 20))
    while kill -0 "$pid" 2>/dev/null && (( tries < max_tries )); do
        sleep 0.05
        tries=$((tries + 1))
    done
    if kill -0 "$pid" 2>/dev/null; then
        kill -9 "$pid" 2>/dev/null || true
    fi
    wait "$pid" 2>/dev/null || true
}

e2e_full_api_get() {
    local base_url="$1"
    local path="$2"
    curl -fsS --max-time 5 "${base_url}${path}"
}

e2e_full_api_post() {
    local base_url="$1"
    local path="$2"
    local body="${3-}"
    if [[ -z "$body" ]]; then
        body='{}'
    fi
    curl -fsS --max-time 5 -X POST -H "Content-Type: application/json" -d "$body" "${base_url}${path}"
}

e2e_full_api_status_code() {
    local method="$1"
    local base_url="$2"
    local path="$3"
    local body="${4:-}"
    if [[ -n "$body" ]]; then
        curl -s -o /dev/null -w '%{http_code}' --max-time 5 -X "$method" -H "Content-Type: application/json" -d "$body" "${base_url}${path}"
    else
        curl -s -o /dev/null -w '%{http_code}' --max-time 5 -X "$method" "${base_url}${path}"
    fi
}

e2e_full_ws_collect() {
    local ws_url="$1"
    local count="$2"
    local timeout_s="$3"
    local out_jsonl="$4"
    python3 "$E2E_FULL_GW_SVC" ws-client --url "$ws_url" --count "$count" --timeout "$timeout_s" --out "$out_jsonl"
}

e2e_full_wait_torrent() {
    local base_url="$1"
    local torrent_id="$2"
    local timeout_s="${3:-25}"
    local deadline=$((SECONDS + timeout_s))
    while (( SECONDS < deadline )); do
        local json
        if json="$(e2e_full_api_get "$base_url" "/api/v1/torrents" 2>/dev/null)"; then
            if python3 - "$torrent_id" "$json" <<'PY'
import json, sys
tid = sys.argv[1].lower()
data = json.loads(sys.argv[2])
items = data if isinstance(data, list) else data.get("torrents", [])
for it in items:
    cur_id = str(it.get("id", it.get("infohash", ""))).lower()
    if tid and cur_id != tid:
        continue
    prog = float(it.get("progress", 0.0))
    tot = int(it.get("total_bytes", 0))
    ver = int(it.get("verified_bytes", 0))
    st = str(it.get("state", "")).lower()
    if prog >= 0.9999 or (tot > 0 and ver >= tot) or st in ("seeding", "finished", "completed"):
        sys.exit(0)
sys.exit(1)
PY
            then
                return 0
            fi
        fi
        sleep 0.25
    done
    e2e_err "Timed out waiting for torrent '$torrent_id' completion"
    return 1
}

e2e_full_wait_wan_state() {
    local base_url="$1"
    local iface="$2"
    local expected_regex="$3"
    local timeout_s="${4:-15}"
    local deadline=$((SECONDS + timeout_s))
    while (( SECONDS < deadline )); do
        local json
        if json="$(e2e_full_api_get "$base_url" "/api/v1/interfaces" 2>/dev/null)"; then
            if python3 - "$iface" "$expected_regex" "$json" <<'PY'
import json, re, sys
iface, pat, raw = sys.argv[1], sys.argv[2], sys.argv[3]
data = json.loads(raw)
items = data if isinstance(data, list) else data.get("interfaces", [])
for it in items:
    if it.get("ifname", it.get("name")) == iface:
        st = str(it.get("state", ""))
        if re.search(pat, st, re.IGNORECASE):
            sys.exit(0)
sys.exit(1)
PY
            then
                return 0
            fi
        fi
        sleep 0.2
    done
    e2e_err "Timed out waiting for $iface state matching /$expected_regex/"
    return 1
}

e2e_full_iface_json() {
    local base_url="$1"
    local iface="$2"
    local raw
    raw="$(e2e_full_api_get "$base_url" "/api/v1/interfaces")"
    python3 - "$iface" "$raw" <<'PY'
import json, sys
iface, raw = sys.argv[1], sys.argv[2]
data = json.loads(raw)
items = data if isinstance(data, list) else data.get("interfaces", [])
for it in items:
    if it.get("ifname", it.get("name")) == iface:
        print(json.dumps(it))
        sys.exit(0)
sys.exit(1)
PY
}

e2e_full_wait_pbr_iface() {
    local iface="$1"
    local timeout_s="${2:-10}"
    local mark
    mark="$(e2e_mark_for_iface "$iface")"
    local deadline=$((SECONDS + timeout_s))
    while (( SECONDS < deadline )); do
        if ip -N -j rule show | python3 -c '
import json, sys
m = int(sys.argv[1], 0)
rules = json.load(sys.stdin)
sys.exit(0 if any("fwmark" in r and int(str(r["fwmark"]), 0) == m and int(r.get("priority", 99999)) < 32766 for r in rules) else 1)
' "$mark" 2>/dev/null; then
            return 0
        fi
        sleep 0.15
    done
    e2e_err "Timed out waiting for PBR fwmark rule for $iface ($mark)"
    return 1
}

e2e_full_post_torrent_b64() {
    local base_url="$1"
    local torrent_path="$2"
    local save_dir="${3:-}"
    local payload
    payload="$(python3 - "$torrent_path" "$save_dir" <<'PY'
import base64, json, sys
with open(sys.argv[1], "rb") as fh:
    b64 = base64.b64encode(fh.read()).decode("ascii")
obj = {"torrent_base64": b64}
if sys.argv[2]:
    obj["save_dir"] = sys.argv[2]
print(json.dumps(obj))
PY
)"
    e2e_full_api_post "$base_url" "/api/v1/torrents" "$payload"
}

# Verifies IPPROTO_MPTCP multi-subflow establishment via ss -tin (since ss -Min is
# empty without mptcp_diag) and nstat -az MPTcp*.
e2e_full_assert_mptcp_subflows() {
    local ss_txt="$1"
    local nstat_txt="$2"
    local expected_ips_csv="$3"
    python3 - "$ss_txt" "$nstat_txt" "$expected_ips_csv" <<'PY'
import re, sys
ss_txt, nstat_txt, ips_csv = sys.argv[1], sys.argv[2], sys.argv[3]
if "tcp-ulp-mptcp" not in ss_txt:
    sys.stderr.write(f"No tcp-ulp-mptcp sockets observed in ss -tin:\n{ss_txt}\n")
    sys.exit(1)
for ip in [x.strip() for x in ips_csv.split(",") if x.strip()]:
    if ip not in ss_txt:
        sys.stderr.write(f"Expected MPTCP subflow source IP {ip} missing in ss -tin:\n{ss_txt}\n")
        sys.exit(1)
m_cap = re.search(r'MPTcpExtMPCapableSYNTX\s+(\d+)', nstat_txt)
m_join = re.search(r'MPTcpExtMPJoinSynTx\s+(\d+)', nstat_txt)
cap_val = int(m_cap.group(1)) if m_cap else 0
join_val = int(m_join.group(1)) if m_join else 0
if cap_val < 1:
    sys.stderr.write(f"Expected MPTcpExtMPCapableSYNTX >= 1, got:\n{nstat_txt}\n")
    sys.exit(1)
if "," in ips_csv and join_val < 1:
    sys.stderr.write(f"Expected MPTcpExtMPJoinSynTx >= 1 for multi-WAN subflows, got:\n{nstat_txt}\n")
    sys.exit(1)
m_join_ack = re.search(r'MPTcpExtMPJoinSynAckRx\s+(\d+)', nstat_txt)
if "," in ips_csv and (not m_join_ack or int(m_join_ack.group(1)) < 1):
    sys.stderr.write(f"Expected MPTcpExtMPJoinSynAckRx >= 1 for established 2nd subflow, got:\n{nstat_txt}\n")
    sys.exit(1)
PY
}

# Polls ss -tin until tcp-ulp-mptcp and all expected subflow source IPs appear (or timeout expires).
e2e_full_wait_mptcp_subflows() {
    local out_var="$1"
    local expected_ips_csv="$2"
    local timeout_s="${3:-10}"
    local deadline=$((SECONDS + timeout_s))
    local _e2e_ss_txt=""
    while (( SECONDS < deadline )); do
        _e2e_ss_txt="$(ss -tin 2>/dev/null || true)"
        if python3 - "$_e2e_ss_txt" "$expected_ips_csv" <<'PY'
import sys
ss_txt, ips_csv = sys.argv[1], sys.argv[2]
if "tcp-ulp-mptcp" not in ss_txt:
    sys.exit(1)
for ip in [x.strip() for x in ips_csv.split(",") if x.strip()]:
    if ip not in ss_txt:
        sys.exit(1)
sys.exit(0)
PY
        then
            printf -v "$out_var" '%s' "$_e2e_ss_txt"
            return 0
        fi
        sleep 0.15
    done
    printf -v "$out_var" '%s' "$_e2e_ss_txt"
    return 0
}

e2e_full_assert_cross_os_not_tested_docs() {
    python3 - "$REPO_ROOT" <<'PY'
import os, re, sys
root = sys.argv[1]
spec_path = os.path.join(root, "docs", "MULTI_WAN_BITTORRENT_SPEC.md")
deps_path = os.path.join(root, "docs", "DEPENDENCIES.md")
plan_path = os.path.join(root, "docs", "REAL_WORLD_TEST_PLAN.md")
res_path = os.path.join(root, "docs", "TEST_RESULTS.md")

spec_txt = open(spec_path, encoding="utf-8").read().lower()
assert "windows" in spec_txt, "Windows not documented in docs/MULTI_WAN_BITTORRENT_SPEC.md"
assert "macos" in spec_txt, "macOS not documented in docs/MULTI_WAN_BITTORRENT_SPEC.md"

assert os.path.isfile(deps_path), "docs/DEPENDENCIES.md missing"
deps_txt = open(deps_path, encoding="utf-8").read().lower()
assert "windows" in deps_txt, "Windows dependencies/limits not documented in docs/DEPENDENCIES.md"
assert "macos" in deps_txt, "macOS dependencies/limits not documented in docs/DEPENDENCIES.md"

if os.path.isfile(res_path):
    lines = open(res_path, encoding="utf-8").read().splitlines()
    for os_name in ("windows", "macos"):
        idxs = [i for i, ln in enumerate(lines) if os_name in ln.lower()]
        assert idxs, f"{os_name} entry/section missing in docs/TEST_RESULTS.md"
        marked = any(
            "NOT TESTED" in lines[j]
            for i in idxs
            for j in range(max(0, i - 5), min(len(lines), i + 6))
        )
        assert marked, f"{os_name} runtime is not explicitly marked NOT TESTED in docs/TEST_RESULTS.md"

    # Verify E1-E10 and VPS are accounted for and VPS / unavailable rows are marked NOT TESTED
    for eid in [f"E{n}" for n in range(1, 11)]:
        e_idxs = [i for i, ln in enumerate(lines) if re.search(rf'\b{eid}\b', ln)]
        assert e_idxs, f"{eid} missing from docs/TEST_RESULTS.md"
        for i in e_idxs:
            window = "\n".join(lines[max(0, i - 2):min(len(lines), i + 3)]).lower()
            if any(k in window for k in ("unavailable", "no hardware", "no vps", "skipped", "untested")):
                assert "not tested" in window, f"{eid} unavailable entry is not marked NOT TESTED in docs/TEST_RESULTS.md"

    vps_idxs = [i for i, ln in enumerate(lines) if re.search(r'\b(VPS|E8)\b', ln)]
    assert vps_idxs, "VPS / E8 section missing in docs/TEST_RESULTS.md"
    vps_marked = any(
        "NOT TESTED" in lines[j]
        for i in vps_idxs
        for j in range(max(0, i - 5), min(len(lines), i + 6))
    )
    assert vps_marked, "VPS / E8 is not explicitly marked NOT TESTED in docs/TEST_RESULTS.md"
else:
    plan_lines = open(plan_path, encoding="utf-8").read().splitlines()
    for eid in [f"E{n}" for n in range(1, 11)]:
        rows = [ln for ln in plan_lines if re.search(rf'\b{eid}\b', ln) and "|" in ln]
        assert rows and all("NOT TESTED" in r for r in rows), f"{eid} not marked NOT TESTED in REAL_WORLD_TEST_PLAN.md"
PY
}

# ==============================================================================
# Comprehensive Self-Test (requires ZERO JumpUp binaries)
# ==============================================================================
e2e_full_self_test() {
    e2e_log "Running Phase 2-4 E2E infrastructure self-test (unshare -Urn + child unshare -n)..."
    e2e_full_require_harness_prereqs
    e2e_compile_probe
    e2e_full_in_netns _e2e_full_self_test_inner
    e2e_log "All 5 Phase 2-4 E2E infrastructure self-tests PASSED."
}

_e2e_full_self_test_inner() {
    e2e_full_setup_3wan_topology
    e2e_add_main_leak_default
    e2e_full_probe_caps_in_ns wan0
    e2e_vlog "Netns caps: tbf=$E2E_FULL_HAS_TBF netem=$E2E_FULL_HAS_NETEM fq=$E2E_FULL_HAS_FQ mptcp=$E2E_FULL_HAS_MPTCP"

    sysctl -qw net.ipv4.conf.all.rp_filter=0
    local idx iface mark table gw_ip wan_ip
    for idx in 0 1; do
        iface="wan${idx}"
        mark="$(e2e_mark_for_iface "$iface")"
        table="$((201 + idx))"
        gw_ip="10.20$((idx + 1)).0.1"
        wan_ip="10.20$((idx + 1)).0.2"
        sysctl -qw "net.ipv4.conf.${iface}.rp_filter=2"

        ip route replace "10.20$((idx + 1)).0.0/24" dev "$iface" scope link table "$table" protocol 208
        ip route replace default via "$gw_ip" dev "$iface" table "$table" protocol 208
        ip -6 route replace "fd00:20$((idx + 1))::/64" dev "$iface" table "$table" protocol 208
        ip -6 route replace default via "fd00:20$((idx + 1))::1" dev "$iface" table "$table" protocol 208

        ip rule add fwmark "$mark" table "$table" priority "$((10001 + idx))" protocol 208
        ip rule add from "${wan_ip}/32" table "$table" priority "$((15001 + idx))" protocol 208
        ip -6 rule add fwmark "$mark" table "$table" priority "$((10001 + idx))" protocol 208
        ip -6 rule add from "fd00:20$((idx + 1))::2/128" table "$table" priority "$((15001 + idx))" protocol 208
    done

    local m0 m1 m2 mptcp_mark
    m0="$(e2e_mark_for_iface wan0)"
    m1="$(e2e_mark_for_iface wan1)"
    m2="$(e2e_mark_for_iface wan2)"
    mptcp_mark="${E2E_FULL_MPTCP_MARK:-0x2000}"

    # Multi-WAN MPTCP mark rule placed after per-IP from-rules (15000+) so primary
    # unbound MPTCP sockets exit wan0 (table 201) while MP_JOIN subflows bound to
    # wan1's IP (10.202.0.2) still match table 202 despite inheriting sk_mark.
    ip rule add fwmark "$mptcp_mark" table 201 priority 20000 protocol 208
    ip -6 rule add fwmark "$mptcp_mark" table 201 priority 20000 protocol 208

    e2e_assert_pbr_rules wan0 10.201.0.2 201 "$m0"
    e2e_assert_pbr_rules wan1 10.202.0.2 202 "$m1"

    nft -f - <<EOF
table inet jumpup_antileak {
    set allowed_marks {
        type mark . ifname
        elements = { $m0 . "wan0", $m1 . "wan1", $mptcp_mark . "wan0", $mptcp_mark . "wan1" }
    }
    chain output {
        type filter hook output priority filter; policy accept;
        oifname "lo" accept
        oifname "wan2" counter drop
        meta mark . meta oifname @allowed_marks counter accept
        meta mark & 0xffff0000 == 0x0 meta mark >= 0x1000 meta mark <= 0xffff counter drop
    }
}
EOF
    e2e_assert_nft_antileak_present

    # Build a 1 MiB torrent first so gw_services.py can serve everything in GW_PID
    local tdir="$E2E_TMP/selftest_torrent"
    mkdir -p "$tdir/seed" "$tdir/leech"
    local tmeta
    tmeta="$(python3 "$E2E_FULL_GW_SVC" make-torrent \
        --out-dir "$tdir/seed" --out-torrent "$tdir/test.torrent" \
        --name "selftest.bin" --size-bytes 1048576 --piece-size 65536 \
        --tracker "http://198.51.100.10:19030/announce")"
    e2e_vlog "Generated selftest torrent: $tmeta"

    local ctrl_sock
    ctrl_sock="$(e2e_full_ctrl_sock_path "$E2E_TMP")"
    local gw_ready="$E2E_TMP/gw.ready"
    local gw_pid
    e2e_full_start_gw_services gw_pid "$ctrl_sock" "$gw_ready" \
        --probe-http 198.51.100.10:19010 \
        --probe-tcp 198.51.100.10:19011 \
        --probe-udp 198.51.100.10:19012 \
        --http-bulk 198.51.100.10:19020 \
        --tracker-http 198.51.100.10:19030 \
        --dht-udp 198.51.100.10:19068 \
        --mptcp-echo 198.51.100.10:19040 \
        --tcp-echo 198.51.100.10:19041 \
        --mptcp-socks5 198.51.100.10:19046 \
        --seed "198.51.100.10:19050|${tdir}/test.torrent|${tdir}/seed|0"

    # --- Self-Test 1: Dual-ns 3-WAN + PBR + antileak + AF_PACKET positive/zero + negative leak ---
    e2e_log "[Self-Test 1/5] Dual-ns 3-WAN PBR + nft antileak + positive/negative AF_PACKET probe"
    local stop1="$E2E_TMP/st1.stop" p0 p1 p2
    e2e_start_probe p0 wan0 "$E2E_TMP/st1_w0.txt" "$E2E_TMP/st1_w0.ready" "$stop1"
    e2e_start_probe p1 wan1 "$E2E_TMP/st1_w1.txt" "$E2E_TMP/st1_w1.ready" "$stop1"
    e2e_start_probe p2 wan2 "$E2E_TMP/st1_w2.txt" "$E2E_TMP/st1_w2.ready" "$stop1"

    python3 - "$m0" "$m1" "$m2" <<'PY'
import errno, socket, sys
m0, m1, m2 = int(sys.argv[1], 0), int(sys.argv[2], 0), int(sys.argv[3], 0)
SO_MARK = 36
for mark in (m0, m1):
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.setsockopt(socket.SOL_SOCKET, SO_MARK, mark)
    s.settimeout(3.0)
    s.connect(("198.51.100.10", 19011))
    s.sendall(b"ping")
    assert s.recv(1024) == b"ACK:ping"
    s.close()

u2 = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
u2.setsockopt(socket.SOL_SOCKET, SO_MARK, m2)
try:
    u2.sendto(b"leak", ("198.51.100.10", 19012))
    raise AssertionError("Expected EPERM on blocked wan2")
except PermissionError as exc:
    assert exc.errno == errno.EPERM
finally:
    u2.close()
PY
    e2e_stop_probes "$stop1" "$p0" "$p1" "$p2"
    e2e_assert_probe_positive "$E2E_TMP/st1_w0.txt" ipv4_tcp
    e2e_assert_probe_positive "$E2E_TMP/st1_w1.txt" ipv4_tcp
    e2e_assert_probe_zero "$E2E_TMP/st1_w2.txt" total

    # Negative leak detection test
    nft delete rule inet jumpup_antileak output handle "$(nft -a list chain inet jumpup_antileak output | awk '/oifname "wan2"/ {print $NF; exit}')"
    local neg_stop="$E2E_TMP/st1_neg.stop" p_neg
    e2e_start_probe p_neg wan2 "$E2E_TMP/st1_neg.txt" "$E2E_TMP/st1_neg.ready" "$neg_stop"
    python3 - <<'PY'
import socket
u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
u.setsockopt(socket.SOL_SOCKET, 25, b"wan2\0")
u.sendto(b"deliberate-leak", ("198.51.100.10", 19012))
u.close()
PY
    e2e_stop_probes "$neg_stop" "$p_neg"
    if e2e_assert_probe_zero "$E2E_TMP/st1_neg.txt" total 2>/dev/null; then
        e2e_err "Negative leak check failed: injected wan2 packet not detected"
        return 1
    fi
    # Restore wan2 drop rule
    nft add rule inet jumpup_antileak output oifname '"wan2"' counter drop

    # --- Self-Test 2: tc shaping + /sys/class/net rx_bytes >= 1 MiB + gw_services RTT/drop ---
    e2e_log "[Self-Test 2/5] tc shaping + sysfs rx_bytes >= 1 MiB + gw_services RTT/drop control"
    e2e_full_set_bw_cap gw gw0 20
    local rx0_before rx2_before rx0_after rx2_after
    local stop2="$E2E_TMP/st2.stop" p2_st2
    e2e_start_probe p2_st2 wan2 "$E2E_TMP/st2_w2.txt" "$E2E_TMP/st2_w2.ready" "$stop2"
    rx0_before="$(e2e_full_sysfs_rx_bytes wan0)"
    rx2_before="$(e2e_full_sysfs_rx_bytes wan2)"
    curl -fsS --interface 10.201.0.2 --max-time 10 "http://198.51.100.10:19020/bulk/1048576" -o "$E2E_TMP/bulk.bin"
    [[ "$(wc -c <"$E2E_TMP/bulk.bin")" -eq 1048576 ]]
    rx0_after="$(e2e_full_sysfs_rx_bytes wan0)"
    rx2_after="$(e2e_full_sysfs_rx_bytes wan2)"
    e2e_stop_probes "$stop2" "$p2_st2"
    if (( rx0_after - rx0_before < 1048576 )); then
        e2e_err "Expected wan0 rx_bytes delta >= 1048576, got $((rx0_after - rx0_before))"
        return 1
    fi
    e2e_assert_probe_zero "$E2E_TMP/st2_w2.txt" total
    if (( rx2_after - rx2_before >= 4096 )); then
        e2e_err "Expected wan2 rx_bytes delta < 4096 (no payload traffic), got $((rx2_after - rx2_before))"
        return 1
    fi
    e2e_full_clear_bw_cap gw gw0

    # Verify gw_services.py health responder RTT + drop injection
    e2e_full_set_link_impairment gw0 60 0 0 "$ctrl_sock" "http:198.51.100.10:19010|10.201.0.2"
    local rtt_ms
    rtt_ms="$(python3 - <<'PY'
import http.client, time
t0 = time.monotonic()
c = http.client.HTTPConnection("198.51.100.10", 19010, timeout=3, source_address=("10.201.0.2", 0))
c.request("GET", "/health")
r = c.getresponse()
assert r.status == 200
r.read()
c.close()
print(int((time.monotonic() - t0) * 1000))
PY
)"
    if (( rtt_ms < 50 )); then
        e2e_err "Expected impaired HTTP health probe RTT >= 50ms, got ${rtt_ms}ms"
        return 1
    fi
    e2e_full_set_link_impairment gw0 0 0 100 "$ctrl_sock" "http:198.51.100.10:19010|10.201.0.2"
    if curl -fsS --interface 10.201.0.2 --max-time 2 "http://198.51.100.10:19010/health" >/dev/null 2>&1; then
        e2e_err "Expected 100% drop rule to fail health probe"
        return 1
    fi
    e2e_full_clear_link_impairment gw0 "$ctrl_sock" "http:198.51.100.10:19010|10.201.0.2"

    # --- Self-Test 3: Dynamic hotplug wan3 + clean IP change (del + add) ---
    e2e_log "[Self-Test 3/5] Dynamic wan3 hotplug + e2e_full_change_wan_ip (old IP removed)"
    e2e_full_hotplug_add_wan 3
    e2e_full_change_wan_ip wan3 "10.204.0.2/24" "10.204.0.99/24"
    ip -4 -j addr show dev wan3 | python3 -c '
import json, sys
data = json.load(sys.stdin)
addrs = [a["local"] for iface in data for a in iface.get("addr_info", [])]
assert addrs == ["10.204.0.99"], f"Unexpected wan3 IPv4 addrs: {addrs}"
'
    e2e_full_hotplug_del_wan 3
    if ip link show dev wan3 >/dev/null 2>&1; then
        e2e_err "wan3 still exists after hotplug delete"
        return 1
    fi

    # --- Self-Test 4: Unprivileged IPPROTO_MPTCP (262) dual-subflow handshake ---
    e2e_log "[Self-Test 4/5] Unprivileged IPPROTO_MPTCP (262) dual-subflow handshake (ss -tin + nstat)"
    if [[ "$E2E_FULL_HAS_MPTCP" != "1" ]]; then
        e2e_err "IPPROTO_MPTCP (262) not available in unshare -Urn"
        return 1
    fi
    sysctl -qw net.mptcp.enabled=1
    ip mptcp limits set subflow 2 add_addr_accepted 2
    ip mptcp endpoint flush
    ip mptcp endpoint add 10.201.0.2 dev wan0 subflow
    ip mptcp endpoint add 10.202.0.2 dev wan1 subflow

    # Reset nstat baseline in netns
    nstat -az MPTcp* >/dev/null 2>&1 || true

    local mptcp_ready="$E2E_TMP/st4_mptcp.ready"
    local mptcp_out="$E2E_TMP/st4_mptcp.out"
    local stop4="$E2E_TMP/st4.stop" p2_st4
    rm -f -- "$mptcp_ready" "$mptcp_out"
    e2e_start_probe p2_st4 wan2 "$E2E_TMP/st4_w2.txt" "$E2E_TMP/st4_w2.ready" "$stop4"
    python3 "$E2E_FULL_GW_SVC" mptcp-client \
        --target 198.51.100.10:19040 --mark "$mptcp_mark" --hold-sec 1.0 \
        --ready-file "$mptcp_ready" >"$mptcp_out" &
    local mc_pid=$!
    e2e_ns_register_pid "$mc_pid"
    local tries=0
    while [[ ! -f "$mptcp_ready" ]] && (( tries < 100 )); do sleep 0.02; tries=$((tries + 1)); done
    [[ -f "$mptcp_ready" ]] || { e2e_err "MPTCP client failed to connect"; return 1; }
    local ss_mptcp nstat_mptcp
    e2e_full_wait_mptcp_subflows ss_mptcp "10.201.0.2,10.202.0.2" 5
    wait "$mc_pid"

    # Negative check: MPTCP mark targeting blocked wan2 must still be dropped (EPERM + 0 frames)
    python3 - "$mptcp_mark" <<'PY'
import errno, socket, sys
mark = int(sys.argv[1], 0)
u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
u.setsockopt(socket.SOL_SOCKET, 36, mark)
u.setsockopt(socket.SOL_SOCKET, 25, b"wan2\0")
try:
    u.sendto(b"mptcp-wan2-leak", ("198.51.100.10", 19012))
    raise AssertionError("Expected EPERM for MPTCP mark on blocked wan2")
except PermissionError as exc:
    assert exc.errno == errno.EPERM
finally:
    u.close()
PY
    e2e_stop_probes "$stop4" "$p2_st4"
    e2e_assert_probe_zero "$E2E_TMP/st4_w2.txt" total

    nstat_mptcp="$(nstat -az MPTcp*)"
    e2e_vlog "ss -tin:\n$ss_mptcp"
    e2e_vlog "nstat -az MPTcp*:\n$nstat_mptcp"
    grep -q "MPTCP:hello-mptcp-subflows" "$mptcp_out"
    e2e_full_assert_mptcp_subflows "$ss_mptcp" "$nstat_mptcp" "10.201.0.2,10.202.0.2"

    # Also verify SOCKS5-over-MPTCP relay handshake and stats tracking
    local s5_out
    s5_out="$(python3 "$E2E_FULL_GW_SVC" mptcp-client \
        --target 198.51.100.10:19046 --socks5-target 198.51.100.10:19041 \
        --mark "$mptcp_mark" --payload "hello-socks5-mptcp")"
    [[ "$s5_out" == "TCP:hello-socks5-mptcp" ]] || { e2e_err "SOCKS5-over-MPTCP check failed: $s5_out"; return 1; }
    local gw_stats
    gw_stats="$(python3 "$E2E_FULL_GW_SVC" ctl --sock "$ctrl_sock" get_stats)"
    python3 - "$gw_stats" <<'PY'
import json, sys
st = json.loads(sys.argv[1])
rs = st.get("mptcp_relay_stats", {})
assert rs.get("socks5_connections", 0) >= 1, f"Expected socks5_connections >= 1 in {st}"
assert rs.get("bytes_up", 0) > 0 and rs.get("bytes_down", 0) > 0, f"Expected relay byte counts > 0 in {st}"
PY

    # --- Self-Test 5: Local libtorrent seeder + leecher over wan0 + RFC6455 WS handshake ---
    e2e_log "[Self-Test 5/5] Mock-free libtorrent seeder/leecher over wan0 + RFC6455 WS handshake"
    python3 "$E2E_FULL_GW_SVC" lt-selftest \
        --torrent "$tdir/test.torrent" \
        --save-dir "$tdir/leech" \
        --listen "10.201.0.2:16881" \
        --outgoing-interfaces "wan0" \
        --peer "198.51.100.10:19050" \
        --timeout 15 >/dev/null
    local seed_sha leech_sha
    seed_sha="$(sha256sum "$tdir/seed/selftest.bin" | awk '{print $1}')"
    leech_sha="$(sha256sum "$tdir/leech/selftest.bin" | awk '{print $1}')"
    if [[ "$seed_sha" != "$leech_sha" ]]; then
        e2e_err "Self-test torrent SHA-256 mismatch: $seed_sha vs $leech_sha"
        return 1
    fi

    local ws_out
    ws_out="$(python3 "$E2E_FULL_GW_SVC" ws-selftest)"
    [[ "$ws_out" == "WS_SELFTEST_OK" ]] || { e2e_err "WS self-test failed: $ws_out"; return 1; }

    # Verify BEP 5 UDP DHT responder (ping + get_peers) and gateway DHT event logging
    python3 - "$m0" <<'PY'
import hashlib, os, socket, sys
sys.path.insert(0, os.path.dirname(os.environ["E2E_FULL_GW_SVC"]))
import gw_services as gs

m0 = int(sys.argv[1], 0)
nid = hashlib.sha1(b"selftest-dht-client").digest()
ih = hashlib.sha1(b"selftest-infohash").digest()
u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
u.setsockopt(socket.SOL_SOCKET, 36, m0)
u.bind(("10.201.0.2", 0))
u.settimeout(3.0)

u.sendto(gs.bencode({b"t": b"p1", b"y": b"q", b"q": b"ping", b"a": {b"id": nid}}), ("198.51.100.10", 19068))
r1 = gs.bdecode(u.recvfrom(4096)[0])
assert r1[b"t"] == b"p1" and r1[b"y"] == b"r" and len(r1[b"r"][b"id"]) == 20, f"Bad DHT ping reply: {r1}"

u.sendto(gs.bencode({b"t": b"g1", b"y": b"q", b"q": b"get_peers", b"a": {b"id": nid, b"info_hash": ih}}), ("198.51.100.10", 19068))
r2 = gs.bdecode(u.recvfrom(4096)[0])
assert r2[b"t"] == b"g1" and r2[b"y"] == b"r" and b"token" in r2[b"r"], f"Bad DHT get_peers reply: {r2}"
u.close()
PY
    local dht_log
    dht_log="$(python3 "$E2E_FULL_GW_SVC" ctl --sock "$ctrl_sock" get_dht_log)"
    python3 - "$dht_log" <<'PY'
import json, sys
entries = json.loads(sys.argv[1]).get("entries", [])
queries = {e.get("query") for e in entries if e.get("client_ip") == "10.201.0.2"}
assert "ping" in queries and "get_peers" in queries, f"Expected ping + get_peers from 10.201.0.2 in {entries}"
PY

    python3 "$E2E_FULL_GW_SVC" ctl --sock "$ctrl_sock" stop >/dev/null 2>&1 || true
    kill "$gw_pid" 2>/dev/null || true
    wait "$gw_pid" 2>/dev/null || true
    return 0
}
