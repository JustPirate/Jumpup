#!/usr/bin/env bash
# Main CLI entrypoint for JumpUp Phase 2-4 Opaque-Box Linux Netns E2E Suite.
set -euo pipefail
export PYTHONDONTWRITEBYTECODE=1

E2E_FULL_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=tests/e2e_full/lib/netns_e2e_full.sh
source "$E2E_FULL_ROOT/lib/netns_e2e_full.sh"

usage() {
    cat <<'EOF'
Usage: run_e2e_full.sh [OPTIONS]

Modes (mutually exclusive unless noted):
  --tier <1|2|3|4|all>   Execute Phase 2-4 E2E test tier(s) (default: all).
                         Requires built JumpUp targets; exits 3 if missing.
  --self-test            Run isolated unshare -Urn + child unshare -n Phase 2-4
                         infrastructure self-test (zero JumpUp binaries needed).
  --check-prereqs        Audit system, Python, kernel qdisc/MPTCP, and JumpUp
                         targets. Combine with --self-test for harness-only audit.
  --list                 Print all defined test cases across Tiers 1-4 and exit 0.
  -h, --help             Show this help text and exit 0.

Options:
  --build-dir <dir>      Override build directory for JumpUp target discovery.
  --filter <regex>       Run only test IDs matching <regex> within selected tier.
  --verbose              Print detailed command, probe, and socket diagnostics.
  --keep-tmp             Preserve per-run temporary directory after exit.

Strict Exit Codes:
  0  All executed tests/checks passed
  1  One or more test assertions failed
  2  Invalid CLI arguments / usage error
  3  Missing required JumpUp target(s) (never silent pass)
  4  Missing system or build prerequisite(s)
EOF
}

MODE=""
TIER="all"
SELF_TEST=0
CHECK_PREREQS=0
FILTER_REGEX=""

while (( $# > 0 )); do
    case "$1" in
        --tier)
            [[ $# -ge 2 ]] || { e2e_err "--tier requires an argument"; usage >&2; exit "$E2E_EXIT_USAGE"; }
            case "$2" in
                1|2|3|4|all) TIER="$2" ;;
                *) e2e_err "Invalid --tier value '$2' (expected 1|2|3|4|all)"; usage >&2; exit "$E2E_EXIT_USAGE" ;;
            esac
            MODE="tier"
            shift 2
            ;;
        --self-test)
            SELF_TEST=1
            shift
            ;;
        --check-prereqs)
            CHECK_PREREQS=1
            shift
            ;;
        --list)
            MODE="list"
            shift
            ;;
        --build-dir)
            [[ $# -ge 2 ]] || { e2e_err "--build-dir requires an argument"; usage >&2; exit "$E2E_EXIT_USAGE"; }
            E2E_BUILD_DIR="$2"
            export E2E_BUILD_DIR
            shift 2
            ;;
        --filter)
            [[ $# -ge 2 ]] || { e2e_err "--filter requires an argument"; usage >&2; exit "$E2E_EXIT_USAGE"; }
            FILTER_REGEX="$2"
            shift 2
            ;;
        --verbose)
            E2E_VERBOSE=1
            export E2E_VERBOSE
            shift
            ;;
        --keep-tmp)
            E2E_KEEP_TMP=1
            export E2E_KEEP_TMP
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            e2e_err "Unknown argument: $1"
            usage >&2
            exit "$E2E_EXIT_USAGE"
            ;;
    esac
done

if [[ -n "${E2E_BUILD_DIR:-}" && "${E2E_BUILD_DIR}" != /* ]]; then
    if [[ -d "${E2E_BUILD_DIR}" ]]; then
        E2E_BUILD_DIR="$(cd -- "${E2E_BUILD_DIR}" && pwd)"
    elif [[ -d "${REPO_ROOT}/${E2E_BUILD_DIR}" ]]; then
        E2E_BUILD_DIR="$(cd -- "${REPO_ROOT}/${E2E_BUILD_DIR}" && pwd)"
    fi
    export E2E_BUILD_DIR
fi

if [[ -n "$FILTER_REGEX" ]]; then
    _filter_rc=0
    [[ "" =~ $FILTER_REGEX ]] 2>/dev/null || _filter_rc=$?
    if (( _filter_rc == 2 )); then
        e2e_err "Invalid --filter regex: '$FILTER_REGEX'"
        exit "$E2E_EXIT_USAGE"
    fi
fi

if (( CHECK_PREREQS == 1 )) && [[ "$MODE" == "tier" || "$MODE" == "list" ]]; then
    e2e_err "--check-prereqs cannot be combined with --tier or --list"
    exit "$E2E_EXIT_USAGE"
fi
if (( SELF_TEST == 1 )) && [[ "$MODE" == "tier" || "$MODE" == "list" ]]; then
    e2e_err "--self-test cannot be combined with --tier or --list"
    exit "$E2E_EXIT_USAGE"
fi

# Load tier files (safe to source; they only define arrays and functions).
# shellcheck source=tests/e2e_full/tier1_features.sh
source "$E2E_FULL_ROOT/tier1_features.sh"
# shellcheck source=tests/e2e_full/tier2_boundaries.sh
source "$E2E_FULL_ROOT/tier2_boundaries.sh"
# shellcheck source=tests/e2e_full/tier3_combinations.sh
source "$E2E_FULL_ROOT/tier3_combinations.sh"
# shellcheck source=tests/e2e_full/tier4_scenarios.sh
source "$E2E_FULL_ROOT/tier4_scenarios.sh"

_print_tier_list() {
    local tier_label="$1"
    local -n arr_ref="$2"
    local entry id feat desc
    printf '\n[%s: %d cases]\n' "$tier_label" "${#arr_ref[@]}"
    for entry in "${arr_ref[@]}"; do
        IFS='|' read -r id feat desc <<<"$entry"
        printf '  %-10s | %-22s | %s\n' "$id" "$feat" "$desc"
        TOTAL_LISTED=$((TOTAL_LISTED + 1))
    done
}

list_all_cases() {
    TOTAL_LISTED=0
    printf '=== JumpUp Phase 2-4 E2E Test Catalog ===\n'
    _print_tier_list "Tier 1 (Features)" TIER1_TESTS
    _print_tier_list "Tier 2 (Boundaries)" TIER2_TESTS
    _print_tier_list "Tier 3 (Combinations)" TIER3_TESTS
    _print_tier_list "Tier 4 (Scenarios)" TIER4_TESTS
    printf '\nTotal: %d cases\n' "$TOTAL_LISTED"
}

if [[ "$MODE" == "list" ]]; then
    list_all_cases
    exit 0
fi

if (( CHECK_PREREQS == 1 )); then
    e2e_full_check_prereqs "$SELF_TEST"
    exit $?
fi

if (( SELF_TEST == 1 )); then
    e2e_init_tmp
    e2e_full_self_test
    exit $?
fi

# Default or --tier execution:
e2e_full_require_harness_prereqs
e2e_full_require_targets
e2e_init_tmp
e2e_compile_probe

run_tier_array() {
    local tier_name="$1"
    local arr_name="$2"
    local -n tests_ref="$arr_name"
    local entry id feat desc fn rc
    local pass=0 fail=0 ran=0

    e2e_log "=== Starting $tier_name (${#tests_ref[@]} defined cases) ==="
    for entry in "${tests_ref[@]}"; do
        IFS='|' read -r id feat desc <<<"$entry"
        if [[ -n "$FILTER_REGEX" ]] && [[ ! "$id" =~ $FILTER_REGEX ]]; then
            continue
        fi
        fn="test_${id//-/_}"
        if ! declare -F "$fn" >/dev/null 2>&1; then
            e2e_err "Missing test function '$fn' for $id"
            fail=$((fail + 1))
            ran=$((ran + 1))
            continue
        fi

        ran=$((ran + 1))
        local log_file="$E2E_TMP/${id}.log"
        rc=0
        set +e
        (
            set -euo pipefail
            export E2E_CURRENT_TEST_ID="$id"
            "$fn"
        ) >"$log_file" 2>&1
        rc=$?
        set -e

        if (( rc == 0 )); then
            pass=$((pass + 1))
            printf '[PASS] %-10s (%s) — %s\n' "$id" "$feat" "$desc"
            if [[ "$E2E_VERBOSE" == "1" && -s "$log_file" ]]; then
                sed 's/^/       /' "$log_file"
            fi
        else
            fail=$((fail + 1))
            printf '[FAIL] %-10s (%s) — %s (exit=%d)\n' "$id" "$feat" "$desc" "$rc"
            if [[ -s "$log_file" ]]; then
                sed 's/^/       /' "$log_file"
            fi
        fi
    done

    TOTAL_PASS=$((TOTAL_PASS + pass))
    TOTAL_FAIL=$((TOTAL_FAIL + fail))
    TOTAL_RAN=$((TOTAL_RAN + ran))
    e2e_log "=== Finished $tier_name: $pass/$ran passed, $fail failed ==="
}

TOTAL_PASS=0
TOTAL_FAIL=0
TOTAL_RAN=0

case "$TIER" in
    1) run_tier_array "Tier 1 (Features)" TIER1_TESTS ;;
    2) run_tier_array "Tier 2 (Boundaries)" TIER2_TESTS ;;
    3) run_tier_array "Tier 3 (Combinations)" TIER3_TESTS ;;
    4) run_tier_array "Tier 4 (Scenarios)" TIER4_TESTS ;;
    all)
        run_tier_array "Tier 1 (Features)" TIER1_TESTS
        run_tier_array "Tier 2 (Boundaries)" TIER2_TESTS
        run_tier_array "Tier 3 (Combinations)" TIER3_TESTS
        run_tier_array "Tier 4 (Scenarios)" TIER4_TESTS
        ;;
esac

printf '\n=== Phase 2-4 E2E Summary: %d passed, %d failed, %d executed ===\n' \
    "$TOTAL_PASS" "$TOTAL_FAIL" "$TOTAL_RAN"

if (( TOTAL_RAN == 0 )); then
    e2e_err "No tests matched filter '$FILTER_REGEX'"
    exit "$E2E_EXIT_FAIL"
fi

if (( TOTAL_FAIL > 0 )); then
    exit "$E2E_EXIT_FAIL"
fi

exit "$E2E_EXIT_OK"
