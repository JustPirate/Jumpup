#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "${SCRIPT_DIR}/../.." && pwd)"

PRESET="macos-clang-engine"
SKIP_BUILD=0
SKIP_PACK=0
RUN_PICKER=0
RUN_ELEVATED=0
RUN_MULTIWAN=0
TORRENT_PATH=""
MAGNET_URI=""
MULTIWAN_DURATION=45
KEEP_TEMP=0

usage() {
    cat <<'EOF'
Usage: verify_macos.sh [OPTIONS]

JumpUp macOS Production Consumer Verification Kit.

Options:
  --preset <name>       CMake preset (default: macos-clang-engine; alt: macos-clang)
  --skip-build          Reuse existing build/<preset> directory without rebuilding
  --skip-pack           Skip CPack DragNDrop (.dmg) / TGZ & JumpUp.app bundle checks
  --run-picker          Exercise POST /api/v1/fs/pick-dir (interactive macOS folder dialog)
  --run-elevated        Exercise sudo pfctl anchor com.apple/jumpup_antileak (--pf-uid)
  --run-multiwan        Exercise 2-WAN IP_BOUND_IF traffic distribution on real hardware
  --torrent <path>      Official .torrent path for --run-multiwan
  --magnet <uri>        Magnet URI for --run-multiwan
  --duration <sec>      Observation duration for --run-multiwan (default: 45)
  --keep-temp           Preserve temporary logs and extracted bundle directory
  -h, --help            Show this help message and exit
EOF
}

while [ "$#" -gt 0 ]; do
    case "$1" in
        --preset)
            [ "$#" -ge 2 ] || { echo "Missing value for $1" >&2; usage; exit 1; }
            PRESET="$2"
            shift 2
            ;;
        --skip-build)
            SKIP_BUILD=1
            shift
            ;;
        --skip-pack)
            SKIP_PACK=1
            shift
            ;;
        --run-picker)
            RUN_PICKER=1
            shift
            ;;
        --run-elevated)
            RUN_ELEVATED=1
            shift
            ;;
        --run-multiwan)
            RUN_MULTIWAN=1
            shift
            ;;
        --torrent)
            [ "$#" -ge 2 ] || { echo "Missing value for $1" >&2; usage; exit 1; }
            TORRENT_PATH="$2"
            shift 2
            ;;
        --magnet)
            [ "$#" -ge 2 ] || { echo "Missing value for $1" >&2; usage; exit 1; }
            MAGNET_URI="$2"
            shift 2
            ;;
        --duration)
            [ "$#" -ge 2 ] || { echo "Missing value for $1" >&2; usage; exit 1; }
            MULTIWAN_DURATION="$2"
            shift 2
            ;;
        --keep-temp)
            KEEP_TEMP=1
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            printf 'Unknown option: %s\n' "$1" >&2
            usage >&2
            exit 2
            ;;
    esac
done

RESULT_NAMES=()
RESULT_STATUSES=()
RESULT_DETAILS=()
FAIL_COUNT=0

record_result() {
    local check="$1"
    local status="$2"
    local detail="$3"
    RESULT_NAMES+=("$check")
    RESULT_STATUSES+=("$status")
    RESULT_DETAILS+=("$detail")
    if [ "$status" = "FAIL" ]; then
        FAIL_COUNT=$((FAIL_COUNT + 1))
    fi
    printf '[%s] %s: %s\n' "$status" "$check" "$detail"
}

log_section() {
    printf '\n=== %s ===\n' "$1"
}

WORK_ROOT="$(mktemp -d "${TMPDIR:-/tmp}/jumpup-mac-verify.XXXXXX")"
DMG_MOUNT_POINT=""
ACTIVE_DAEMON_PID=""

cleanup() {
    if [ -n "$ACTIVE_DAEMON_PID" ] && kill -0 "$ACTIVE_DAEMON_PID" 2>/dev/null; then
        kill -TERM "$ACTIVE_DAEMON_PID" 2>/dev/null || true
        wait "$ACTIVE_DAEMON_PID" 2>/dev/null || true
    fi
    if [ -n "$DMG_MOUNT_POINT" ] && [ -d "$DMG_MOUNT_POINT" ]; then
        hdiutil detach "$DMG_MOUNT_POINT" -quiet 2>/dev/null || true
    fi
    if [ "$KEEP_TEMP" -eq 0 ] && [ -d "$WORK_ROOT" ]; then
        rm -rf "$WORK_ROOT"
    elif [ "$KEEP_TEMP" -eq 1 ]; then
        printf '\nPreserved temporary directory: %s\n' "$WORK_ROOT"
    fi
}
trap cleanup EXIT INT TERM

pick_free_port() {
    python3 - <<'PY'
import socket
s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
s.bind(("127.0.0.1", 0))
print(s.getsockname()[1])
s.close()
PY
}

find_binary_in_build() {
    local build_dir="$1"
    local name="$2"
    find "$build_dir" -maxdepth 3 -name "$name" -type f -perm +111 \
        ! -path '*/_CPack_Packages/*' ! -path '*/CMakeFiles/*' -print -quit 2>/dev/null || true
}

start_daemon_and_wait() {
    local bin_path="$1"
    local cfg_path="$2"
    local port="$3"
    local home_dir="$4"
    local log_file="$5"

    HOME="$home_dir" \
    XDG_CONFIG_HOME="${home_dir}/.config" \
    XDG_RUNTIME_DIR="" \
    "$bin_path" --non-interactive --config "$cfg_path" --ui-bind 127.0.0.1 --ui-port "$port" \
        >"$log_file" 2>&1 &
    ACTIVE_DAEMON_PID=$!

    local i=0
    while [ "$i" -lt 150 ]; do
        if ! kill -0 "$ACTIVE_DAEMON_PID" 2>/dev/null; then
            return 1
        fi
        if curl -fsS --max-time 1 "http://127.0.0.1:${port}/api/v1/auth/status" >/dev/null 2>&1; then
            return 0
        fi
        sleep 0.1
        i=$((i + 1))
    done
    return 1
}

stop_daemon_cleanly() {
    local port="$1"
    local token="$2"
    local use_sudo="${3:-0}"

    if [ -n "$ACTIVE_DAEMON_PID" ]; then
        if curl -fsS --max-time 2 -X POST \
            -H "Content-Type: application/json" \
            ${token:+-H "X-JumpUp-Local-Token: ${token}"} \
            -d '{}' \
            "http://127.0.0.1:${port}/api/v1/system/shutdown" >/dev/null 2>&1; then
            local waited=0
            while [ "$waited" -lt 100 ]; do
                if ! kill -0 "$ACTIVE_DAEMON_PID" 2>/dev/null; then
                    break
                fi
                sleep 0.1
                waited=$((waited + 1))
            done
        fi
        if kill -0 "$ACTIVE_DAEMON_PID" 2>/dev/null; then
            if [ "$use_sudo" -eq 1 ]; then
                sudo kill -TERM "$ACTIVE_DAEMON_PID" 2>/dev/null || true
            else
                kill -TERM "$ACTIVE_DAEMON_PID" 2>/dev/null || true
            fi
        fi
        wait "$ACTIVE_DAEMON_PID" 2>/dev/null
        local rc=$?
        ACTIVE_DAEMON_PID=""
        return "$rc"
    fi
    return 0
}

BUILD_DIR="${REPO_ROOT}/build/${PRESET}"

# =============================================================================
# 1. Toolchain & Homebrew Check
# =============================================================================
log_section "1. Toolchain & Homebrew Dependency Check"

if [ "$(uname -s)" != "Darwin" ]; then
    record_result "Platform Host Check" "FAIL" "verify_macos.sh must run on macOS (Darwin), found $(uname -s)"
else
    record_result "Platform Host Check" "PASS" "$(sw_vers -productName 2>/dev/null || echo macOS) $(sw_vers -productVersion 2>/dev/null || uname -r) ($(uname -m))"
fi

if xcode-select -p >/dev/null 2>&1; then
    record_result "Toolchain: Xcode CLT" "PASS" "$(xcode-select -p)"
else
    record_result "Toolchain: Xcode CLT" "FAIL" "xcode-select -p failed; run xcode-select --install"
fi

for tool in cmake ninja curl python3; do
    if command -v "$tool" >/dev/null 2>&1; then
        record_result "Toolchain: ${tool}" "PASS" "$(command -v "$tool")"
    else
        record_result "Toolchain: ${tool}" "FAIL" "${tool} not found in PATH"
    fi
done

if command -v brew >/dev/null 2>&1; then
    BREW_PFX="$(brew --prefix)"
    export HOMEBREW_PREFIX="$BREW_PFX"
    record_result "Package Manager: Homebrew" "PASS" "HOMEBREW_PREFIX=${BREW_PFX}"

    if [ "$PRESET" = "macos-clang-engine" ]; then
        REQ_FORMULAS=(libtorrent-rasterbar boost openssl@3 tomlplusplus googletest)
    else
        REQ_FORMULAS=(tomlplusplus googletest)
    fi
    MISSING_FORMULAS=()
    for f in "${REQ_FORMULAS[@]}"; do
        if ! brew list --formula "$f" >/dev/null 2>&1; then
            MISSING_FORMULAS+=("$f")
        fi
    done
    if [ "${#MISSING_FORMULAS[@]}" -eq 0 ]; then
        record_result "Homebrew Formulas (${PRESET})" "PASS" "${REQ_FORMULAS[*]}"
    else
        record_result "Homebrew Formulas (${PRESET})" "FAIL" "Missing: ${MISSING_FORMULAS[*]} (run: brew install ${MISSING_FORMULAS[*]})"
    fi
else
    record_result "Package Manager: Homebrew" "FAIL" "brew not found in PATH"
fi

# =============================================================================
# 2. Configure, Build & CTest
# =============================================================================
log_section "2. Configure, Build & CTest (${PRESET})"

if [ "$SKIP_BUILD" -eq 0 ]; then
    if [ "$FAIL_COUNT" -gt 0 ]; then
        record_result "Configure/Build (${PRESET})" "FAIL" "Aborted due to missing prerequisites"
    else
        if (cd "$REPO_ROOT" && cmake --preset "$PRESET"); then
            record_result "CMake Configure (${PRESET})" "PASS" "Configured ${BUILD_DIR}"
        else
            record_result "CMake Configure (${PRESET})" "FAIL" "cmake --preset ${PRESET} failed"
        fi

        if [ "$FAIL_COUNT" -eq 0 ]; then
            if (cd "$REPO_ROOT" && cmake --build --preset "$PRESET"); then
                record_result "CMake Build (${PRESET})" "PASS" "Built ${PRESET}"
            else
                record_result "CMake Build (${PRESET})" "FAIL" "cmake --build --preset ${PRESET} failed"
            fi
        fi

        if [ "$FAIL_COUNT" -eq 0 ]; then
            if ctest --test-dir "$BUILD_DIR" --output-on-failure; then
                record_result "CTest Suite (${PRESET})" "PASS" "All CTest targets passed"
            else
                record_result "CTest Suite (${PRESET})" "FAIL" "ctest --test-dir ${BUILD_DIR} failed"
            fi
        fi
    fi
else
    record_result "Build/CTest (${PRESET})" "NOT TESTED" "Skipped via --skip-build"
fi

JUMPUP_BIN="$(find_binary_in_build "$BUILD_DIR" "jumpup")"
JUMPUP_LAUNCH_BIN="$(find_binary_in_build "$BUILD_DIR" "jumpup-launch")"

if [ -n "$JUMPUP_BIN" ] && [ -x "$JUMPUP_BIN" ]; then
    VER_STR="$("$JUMPUP_BIN" --version 2>&1 || true)"
    if printf '%s' "$VER_STR" | grep -q "jumpup"; then
        record_result "Binary CLI: jumpup --version" "PASS" "${VER_STR} (${JUMPUP_BIN})"
    else
        record_result "Binary CLI: jumpup --version" "FAIL" "Unexpected output: ${VER_STR}"
    fi
    if "$JUMPUP_BIN" --help >/dev/null 2>&1; then
        record_result "Binary CLI: jumpup --help" "PASS" "Exit code 0"
    else
        record_result "Binary CLI: jumpup --help" "FAIL" "jumpup --help exited non-zero"
    fi
else
    record_result "Binary Discovery: jumpup" "FAIL" "jumpup binary not found under ${BUILD_DIR}"
fi

if [ -n "$JUMPUP_LAUNCH_BIN" ] && [ -x "$JUMPUP_LAUNCH_BIN" ]; then
    record_result "Binary Discovery: jumpup-launch" "PASS" "$JUMPUP_LAUNCH_BIN"
else
    record_result "Binary Discovery: jumpup-launch" "FAIL" "jumpup-launch binary not found under ${BUILD_DIR}"
fi

# =============================================================================
# 3. JumpUp.app Bundle & CPack DragNDrop / TGZ Check
# =============================================================================
log_section "3. JumpUp.app Bundle & CPack Check"

if [ "$SKIP_PACK" -eq 0 ] && [ -f "${BUILD_DIR}/CPackConfig.cmake" ]; then
    DIST_DIR="${WORK_ROOT}/dist"
    mkdir -p "$DIST_DIR"
    if cpack --config "${BUILD_DIR}/CPackConfig.cmake" -G "DragNDrop;TGZ" -B "$DIST_DIR"; then
        DMG_FILE="$(find "$DIST_DIR" -maxdepth 1 -name '*.dmg' -print -quit)"
        TGZ_FILE="$(find "$DIST_DIR" -maxdepth 1 -name '*.tar.gz' -print -quit)"

        if [ -n "$DMG_FILE" ] && [ -s "$DMG_FILE" ]; then
            record_result "CPack DragNDrop (.dmg)" "PASS" "$(basename "$DMG_FILE")"
        else
            record_result "CPack DragNDrop (.dmg)" "FAIL" "No .dmg generated in ${DIST_DIR}"
        fi

        if [ -n "$TGZ_FILE" ] && [ -s "$TGZ_FILE" ]; then
            TGZ_EXTRACT="${WORK_ROOT}/tgz-extract"
            mkdir -p "$TGZ_EXTRACT"
            tar -xzf "$TGZ_FILE" -C "$TGZ_EXTRACT"
            APP_DIR="$(find "$TGZ_EXTRACT" -maxdepth 3 -name 'JumpUp.app' -type d -print -quit)"
            if [ -n "$APP_DIR" ]; then
                MISSING_BUNDLE=()
                for rel in \
                    "Contents/MacOS/jumpup-launch" \
                    "Contents/MacOS/jumpup" \
                    "Contents/Info.plist" \
                    "Contents/Resources/jumpup.icns" \
                    "Contents/Resources/org.jumpup.daemon.plist" \
                    "Contents/Resources/LICENSE"
                do
                    if [ ! -e "${APP_DIR}/${rel}" ]; then
                        MISSING_BUNDLE+=("$rel")
                    fi
                done

                if [ "${#MISSING_BUNDLE[@]}" -eq 0 ]; then
                    record_result "JumpUp.app Bundle Layout" "PASS" "${APP_DIR}"
                else
                    record_result "JumpUp.app Bundle Layout" "FAIL" "Missing: ${MISSING_BUNDLE[*]}"
                fi

                # Check Frameworks & otool -L rewrite for non-system Homebrew dylibs
                FRAMEWORKS_DIR="${APP_DIR}/Contents/Frameworks"
                DYLIB_COUNT=0
                if [ -d "$FRAMEWORKS_DIR" ]; then
                    DYLIB_COUNT="$(find "$FRAMEWORKS_DIR" -name '*.dylib' -type f | wc -l | tr -d ' ')"
                fi
                LEAKED_DEPS=""
                for exe in "${APP_DIR}/Contents/MacOS/jumpup" "${APP_DIR}/Contents/MacOS/jumpup-launch"; do
                    if [ -x "$exe" ]; then
                        bad_lines="$(otool -L "$exe" | tail -n +2 | awk '{print $1}' | grep -E '^(/opt/homebrew/|/usr/local/)' || true)"
                        if [ -n "$bad_lines" ]; then
                            LEAKED_DEPS="${LEAKED_DEPS} $(basename "$exe"):[${bad_lines//$'\n'/, }]"
                        fi
                    fi
                done
                if [ -n "$LEAKED_DEPS" ]; then
                    record_result "App Bundle Dylib Rewrite (otool -L)" "FAIL" "Unrewritten Homebrew paths:${LEAKED_DEPS}"
                elif [ "$PRESET" = "macos-clang-engine" ] && [ "$DYLIB_COUNT" -eq 0 ]; then
                    record_result "App Bundle Dylib Bundling" "FAIL" "Expected bundled .dylib files in Contents/Frameworks for Engine=ON, found 0"
                else
                    record_result "App Bundle Dylib Bundling (otool -L)" "PASS" "${DYLIB_COUNT} bundled .dylib(s); zero leaked /opt/homebrew or /usr/local paths"
                fi

                if codesign --verify --deep --strict "$APP_DIR" >/dev/null 2>&1; then
                    record_result "Code Signature (codesign --verify)" "PASS" "codesign --verify --deep --strict succeeded"
                else
                    record_result "Code Signature (codesign --verify)" "FAIL" "codesign verification failed on ${APP_DIR}"
                fi

                BUNDLE_VER="$("${APP_DIR}/Contents/MacOS/jumpup" --version 2>&1 || true)"
                if printf '%s' "$BUNDLE_VER" | grep -q "jumpup"; then
                    record_result "Bundled JumpUp Execution" "PASS" "$BUNDLE_VER"
                else
                    record_result "Bundled JumpUp Execution" "FAIL" "Bundled jumpup --version failed: ${BUNDLE_VER}"
                fi
            else
                record_result "JumpUp.app Bundle Layout" "FAIL" "JumpUp.app not found inside ${TGZ_FILE}"
            fi
        else
            record_result "CPack TGZ Archive" "FAIL" "No .tar.gz generated in ${DIST_DIR}"
        fi

        if [ -n "$DMG_FILE" ] && [ -s "$DMG_FILE" ]; then
            DMG_MOUNT_POINT="${WORK_ROOT}/dmg-mnt"
            mkdir -p "$DMG_MOUNT_POINT"
            if hdiutil attach "$DMG_FILE" -mountpoint "$DMG_MOUNT_POINT" -nobrowse -readonly -quiet; then
                if [ -d "${DMG_MOUNT_POINT}/JumpUp.app" ] && [ -L "${DMG_MOUNT_POINT}/Applications" ]; then
                    record_result "DMG Mount & Applications Symlink" "PASS" "Verified JumpUp.app + Applications symlink in mounted .dmg"
                else
                    record_result "DMG Mount & Applications Symlink" "FAIL" "Mounted .dmg missing JumpUp.app or Applications symlink"
                fi
                hdiutil detach "$DMG_MOUNT_POINT" -quiet || true
                DMG_MOUNT_POINT=""
            else
                record_result "DMG Mount & Applications Symlink" "FAIL" "hdiutil attach failed on ${DMG_FILE}"
            fi
        fi
    else
        record_result "CPack DragNDrop/TGZ Packaging" "FAIL" "cpack failed"
    fi
else
    record_result "CPack DragNDrop/TGZ Packaging" "NOT TESTED" "Skipped via --skip-pack or CPackConfig.cmake missing"
fi

# =============================================================================
# 4. Live Local Daemon + Web UI Smoke Test
# =============================================================================
log_section "4. Live Local Daemon + Web UI Smoke Test"

if [ -n "$JUMPUP_BIN" ] && [ -x "$JUMPUP_BIN" ]; then
    SMOKE_DIR="${WORK_ROOT}/smoke"
    SMOKE_HOME="${SMOKE_DIR}/home"
    SMOKE_DL="${SMOKE_DIR}/downloads"
    mkdir -p "$SMOKE_HOME" "$SMOKE_DL"
    SMOKE_CFG="${SMOKE_DIR}/config.toml"
    cat >"$SMOKE_CFG" <<EOF
[general]
save_dir = "${SMOKE_DL}"
onboarding_completed = true
log_level = "info"

[ui]
bind = "127.0.0.1"
port = 8080
enable_tray = false
EOF

    PORT="$(pick_free_port)"
    SMOKE_LOG="${SMOKE_DIR}/daemon.log"
    if start_daemon_and_wait "$JUMPUP_BIN" "$SMOKE_CFG" "$PORT" "$SMOKE_HOME" "$SMOKE_LOG"; then
        record_result "Live Daemon Startup" "PASS" "Listening on http://127.0.0.1:${PORT}"

        LOCAL_TOKEN=""
        if [ -f "${SMOKE_DIR}/local.token" ]; then
            LOCAL_TOKEN="$(tr -d '\r\n' < "${SMOKE_DIR}/local.token")"
        fi
        if [ "${#LOCAL_TOKEN}" -ge 16 ]; then
            record_result "Token File: local.token" "PASS" "${SMOKE_DIR}/local.token (${#LOCAL_TOKEN} chars)"
        else
            record_result "Token File: local.token" "FAIL" "Missing or short local.token in ${SMOKE_DIR}"
        fi

        # Host: jumpup.localhost:<port> check
        if HOST_JSON="$(curl -fsS --max-time 3 -H "Host: jumpup.localhost:${PORT}" "http://127.0.0.1:${PORT}/api/v1/auth/status")" && \
           python3 -c 'import json,sys; d=json.loads(sys.argv[1]); assert "auth_required" in d' "$HOST_JSON"; then
            record_result "Web UI Host Validation (jumpup.localhost)" "PASS" "HTTP 200 for Host: jumpup.localhost:${PORT}"
        else
            record_result "Web UI Host Validation (jumpup.localhost)" "FAIL" "Auth status check failed with Host: jumpup.localhost:${PORT}"
        fi

        # /api/v1/status
        if STATUS_JSON="$(curl -fsS --max-time 3 "http://127.0.0.1:${PORT}/api/v1/status")" && \
           STATUS_DESC="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); c=d["capabilities"]; assert d["platform"]=="macos" and c["socket_bind_supported"] is True and c["pbr_supported"] is False; print(f"platform={d[\"platform\"]}, socket_bind={c[\"socket_bind_supported\"]}, pbr={c[\"pbr_supported\"]}, elevated={c[\"has_elevation\"]}")' "$STATUS_JSON")"; then
            record_result "Platform Capabilities (/api/v1/status)" "PASS" "$STATUS_DESC"
        else
            record_result "Platform Capabilities (/api/v1/status)" "FAIL" "Unexpected /api/v1/status payload"
        fi

        # /api/v1/interfaces
        if IF_JSON="$(curl -fsS --max-time 3 "http://127.0.0.1:${PORT}/api/v1/interfaces")" && \
           IF_DESC="$(python3 -c 'import json,sys; arr=json.loads(sys.argv[1])["interfaces"]; assert len(arr)>0; print(", ".join(f"{x[\"ifname\"]}({x[\"native_id\"]})[{x[\"state\"]}]" for x in arr[:6]))' "$IF_JSON")"; then
            record_result "Interface Discovery (/api/v1/interfaces)" "PASS" "$IF_DESC"
        else
            record_result "Interface Discovery (/api/v1/interfaces)" "FAIL" "Empty or invalid /api/v1/interfaces payload"
        fi

        # /api/v1/fs/browse
        if BR_JSON="$(curl -fsS --max-time 3 "http://127.0.0.1:${PORT}/api/v1/fs/browse")" && \
           BR_DESC="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); assert "current_path" in d and isinstance(d["native_picker_available"], bool); print(f"current_path={d[\"current_path\"]}, native_picker_available={d[\"native_picker_available\"]}")' "$BR_JSON")"; then
            record_result "Folder Browser (/api/v1/fs/browse)" "PASS" "$BR_DESC"
        else
            record_result "Folder Browser (/api/v1/fs/browse)" "FAIL" "Invalid /api/v1/fs/browse payload"
        fi

        # Optional /api/v1/fs/pick-dir
        if [ "$RUN_PICKER" -eq 1 ]; then
            printf 'Waiting for macOS folder picker dialog (select a folder or Cancel)...\n'
            if PICK_JSON="$(curl -fsS --max-time 120 -X POST \
                -H "Content-Type: application/json" \
                ${LOCAL_TOKEN:+-H "X-JumpUp-Local-Token: ${LOCAL_TOKEN}"} \
                -d '{}' \
                "http://127.0.0.1:${PORT}/api/v1/fs/pick-dir")" && \
               PICK_DESC="$(python3 -c 'import json,sys; d=json.loads(sys.argv[1]); assert d.get("ok") is True; print("cancelled" if d.get("cancelled") else f"selected={d.get(\"path\")}")' "$PICK_JSON")"; then
                record_result "Native macOS Folder Picker (/api/v1/fs/pick-dir)" "PASS" "$PICK_DESC"
            else
                record_result "Native macOS Folder Picker (/api/v1/fs/pick-dir)" "FAIL" "POST /api/v1/fs/pick-dir failed (requires active macOS GUI Aqua session)"
            fi
        else
            record_result "Native macOS Folder Picker (/api/v1/fs/pick-dir)" "NOT TESTED" "Pass --run-picker from a macOS GUI session"
        fi

        if stop_daemon_cleanly "$PORT" "$LOCAL_TOKEN" 0; then
            if [ -e "${SMOKE_DIR}/local.token" ]; then
                record_result "Clean Shutdown & Token Cleanup" "FAIL" "local.token still exists after exit"
            else
                record_result "Clean Shutdown & Token Cleanup" "PASS" "Exited cleanly (code 0) and removed local.token"
            fi
        else
            record_result "Clean Shutdown & Token Cleanup" "FAIL" "Daemon exited non-zero"
        fi
    else
        record_result "Live Daemon Startup" "FAIL" "Daemon did not become ready on port ${PORT} (see ${SMOKE_LOG})"
        stop_daemon_cleanly "$PORT" "" 0 || true
    fi
else
    record_result "Live Daemon + Web UI Smoke Test" "NOT TESTED" "jumpup binary unavailable"
fi

# =============================================================================
# 5. Optional Elevated pf Anchor & Live Multi-WAN Hardware Checks
# =============================================================================
log_section "5. Optional Elevated pf & Multi-WAN Hardware Checks"

if [ "$RUN_ELEVATED" -eq 1 ]; then
    if [ -z "$JUMPUP_BIN" ] || [ ! -x "$JUMPUP_BIN" ]; then
        record_result "Elevated pf Anchor (com.apple/jumpup_antileak)" "FAIL" "jumpup binary unavailable"
    else
        ELEV_DIR="${WORK_ROOT}/elevated"
        ELEV_HOME="${ELEV_DIR}/home"
        ELEV_DL="${ELEV_DIR}/downloads"
        mkdir -p "$ELEV_HOME" "$ELEV_DL"
        ELEV_CFG="${ELEV_DIR}/config.toml"
        cat >"$ELEV_CFG" <<EOF
[general]
save_dir = "${ELEV_DL}"
onboarding_completed = true
log_level = "info"

[ui]
bind = "127.0.0.1"
port = 8080
enable_tray = false
EOF
        TARGET_UID="$(id -u)"
        if [ "$TARGET_UID" -eq 0 ] && [ -n "${SUDO_UID:-}" ] && [ "${SUDO_UID}" -gt 0 ]; then
            TARGET_UID="$SUDO_UID"
        fi
        if [ "$TARGET_UID" -eq 0 ]; then
            record_result "Elevated pf Anchor (com.apple/jumpup_antileak)" "FAIL" "Run verify_macos.sh as a regular non-root user so --pf-uid $(id -u) is non-zero"
        else
            ELEV_PORT="$(pick_free_port)"
            ELEV_LOG="${ELEV_DIR}/daemon_elev.log"
            sudo env HOME="$ELEV_HOME" XDG_CONFIG_HOME="${ELEV_HOME}/.config" XDG_RUNTIME_DIR="" \
                "$JUMPUP_BIN" --non-interactive --pf-uid "$TARGET_UID" --config "$ELEV_CFG" \
                --ui-bind 127.0.0.1 --ui-port "$ELEV_PORT" >"$ELEV_LOG" 2>&1 &
            ACTIVE_DAEMON_PID=$!

            elev_ready=0
            i=0
            while [ "$i" -lt 150 ]; do
                if curl -fsS --max-time 1 "http://127.0.0.1:${ELEV_PORT}/api/v1/auth/status" >/dev/null 2>&1; then
                    elev_ready=1
                    break
                fi
                sleep 0.1
                i=$((i + 1))
            done

            if [ "$elev_ready" -eq 1 ]; then
                ELEV_TOKEN=""
                if [ -f "${ELEV_DIR}/local.token" ]; then
                    ELEV_TOKEN="$(sudo cat "${ELEV_DIR}/local.token" | tr -d '\r\n')"
                fi
                PF_RULES="$(sudo pfctl -a com.apple/jumpup_antileak -sr 2>/dev/null || true)"
                if [ -n "$PF_RULES" ] && \
                   printf '%s\n' "$PF_RULES" | grep -q "user ${TARGET_UID}" && \
                   ! printf '%s\n' "$PF_RULES" | grep -E 'route-to \(' | grep -vq 'from '; then
                    record_result "Elevated pf Anchor Rules (com.apple/jumpup_antileak)" "PASS" "Scoped with user ${TARGET_UID} and source-matched route-to rules"
                else
                    record_result "Elevated pf Anchor Rules (com.apple/jumpup_antileak)" "FAIL" "Unexpected or unscoped pf rules: ${PF_RULES:-<empty>}"
                fi
                stop_daemon_cleanly "$ELEV_PORT" "$ELEV_TOKEN" 1 || true
                PF_AFTER="$(sudo pfctl -a com.apple/jumpup_antileak -sr 2>/dev/null || true)"
                if [ -z "$PF_AFTER" ]; then
                    record_result "Elevated pf Anchor Cleanup on Exit" "PASS" "com.apple/jumpup_antileak flushed cleanly on exit"
                else
                    record_result "Elevated pf Anchor Cleanup on Exit" "FAIL" "Rules remained after exit: ${PF_AFTER}"
                fi
            else
                record_result "Elevated pf Anchor (com.apple/jumpup_antileak)" "FAIL" "Elevated daemon failed to start (see ${ELEV_LOG})"
                stop_daemon_cleanly "$ELEV_PORT" "" 1 || true
            fi
        fi
    fi
else
    record_result "Elevated pf Anchor (com.apple/jumpup_antileak)" "NOT TESTED" "Pass --run-elevated to verify sudo + --pf-uid pf rules"
fi

if [ "$RUN_MULTIWAN" -eq 1 ]; then
    if [ -z "$JUMPUP_BIN" ] || [ ! -x "$JUMPUP_BIN" ]; then
        record_result "Multi-WAN Live IP_BOUND_IF Steering" "FAIL" "jumpup binary unavailable"
    else
        ACTIVE_ENS=()
        while IFS= read -r dev; do
            [ -n "$dev" ] && ACTIVE_ENS+=("$dev")
        done < <(netstat -rn -f inet 2>/dev/null | awk '$1 == "default" && $NF ~ /^en[0-9]+$/ {print $NF}' | sort -u)

        if [ "${#ACTIVE_ENS[@]}" -lt 2 ]; then
            record_result "Multi-WAN Live IP_BOUND_IF Steering" "NOT TESTED" "Detected ${#ACTIVE_ENS[@]} default-route en* interface(s) [${ACTIVE_ENS[*]:-none}]; >= 2 active WANs required"
        elif [ -z "$TORRENT_PATH" ] && [ -z "$MAGNET_URI" ]; then
            record_result "Multi-WAN Live IP_BOUND_IF Steering" "NOT TESTED" "2+ WANs detected [${ACTIVE_ENS[*]}], but no --torrent or --magnet supplied"
        else
            MW_DIR="${WORK_ROOT}/multiwan"
            MW_HOME="${MW_DIR}/home"
            MW_DL="${MW_DIR}/downloads"
            mkdir -p "$MW_HOME" "$MW_DL"
            MW_CFG="${MW_DIR}/config.toml"
            cat >"$MW_CFG" <<EOF
[general]
save_dir = "${MW_DL}"
onboarding_completed = true
log_level = "info"

[ui]
bind = "127.0.0.1"
port = 8080
enable_tray = false
EOF
            MW_PORT="$(pick_free_port)"
            MW_LOG="${MW_DIR}/daemon_mw.log"
            if start_daemon_and_wait "$JUMPUP_BIN" "$MW_CFG" "$MW_PORT" "$MW_HOME" "$MW_LOG"; then
                MW_TOKEN=""
                if [ -f "${MW_DIR}/local.token" ]; then
                    MW_TOKEN="$(tr -d '\r\n' < "${MW_DIR}/local.token")"
                fi
                ELIGIBLE_COUNT="$(curl -fsS --max-time 3 "http://127.0.0.1:${MW_PORT}/api/v1/interfaces" | python3 -c 'import json,sys; arr=json.load(sys.stdin)["interfaces"]; print(sum(1 for x in arr if x.get("is_eligible_wan") and x.get("enabled")))')"
                if [ "$ELIGIBLE_COUNT" -lt 2 ]; then
                    record_result "Multi-WAN Live IP_BOUND_IF Steering" "NOT TESTED" "JumpUp reported ${ELIGIBLE_COUNT} eligible WAN(s); >= 2 required"
                else
                    BEFORE_IBYTES="$(netstat -ibn | awk 'NR>1 && $3 ~ /^<Link#/ && $4 ~ /:/ {print $1 ":" $7}')"
                    BODY_JSON="$(python3 - "$TORRENT_PATH" "$MAGNET_URI" <<'PY'
import base64, json, sys
tpath, mag = sys.argv[1], sys.argv[2]
if tpath:
    with open(tpath, "rb") as f:
        print(json.dumps({"torrent_base64": base64.b64encode(f.read()).decode("ascii")}))
else:
    print(json.dumps({"magnet_uri": mag}))
PY
)"
                    if curl -fsS --max-time 15 -X POST \
                        -H "Content-Type: application/json" \
                        ${MW_TOKEN:+-H "X-JumpUp-Local-Token: ${MW_TOKEN}"} \
                        -d "$BODY_JSON" \
                        "http://127.0.0.1:${MW_PORT}/api/v1/torrents" >/dev/null; then
                        LOCAL_IPS_FILE="${MW_DIR}/local_ips.txt"
                        : >"$LOCAL_IPS_FILE"
                        end_ts=$(( $(date +%s) + MULTIWAN_DURATION ))
                        while [ "$(date +%s)" -lt "$end_ts" ]; do
                            lsof -nP -i4TCP -a -p "$ACTIVE_DAEMON_PID" 2>/dev/null | \
                                awk 'NR>1 && $9 ~ /->/ {split($9, a, "->"); split(a[1], b, ":"); print b[1]}' >>"$LOCAL_IPS_FILE" || true
                            sleep 2
                        done
                        DISTINCT_IPS="$(sort -u "$LOCAL_IPS_FILE" | grep -vE '^(127\.0\.0\.1|\*)$' || true)"
                        IP_COUNT="$(printf '%s\n' "$DISTINCT_IPS" | grep -c . || true)"

                        AFTER_IBYTES="$(netstat -ibn | awk 'NR>1 && $3 ~ /^<Link#/ && $4 ~ /:/ {print $1 ":" $7}')"
                        RX_SUMMARY="$(python3 - "$BEFORE_IBYTES" "$AFTER_IBYTES" "${ACTIVE_ENS[@]}" <<'PY'
import sys
def parse(text):
    m = {}
    for line in text.splitlines():
        if ":" in line:
            k, v = line.split(":", 1)
            m[k] = int(v)
    return m
b = parse(sys.argv[1])
a = parse(sys.argv[2])
ens = sys.argv[3:]
active = []
for e in ens:
    d = a.get(e, 0) - b.get(e, 0)
    if d > 0:
        active.append(f"{e}(+{d/1024:.1f}KiB)")
print(len(active), ", ".join(active))
PY
)"
                        ACTIVE_RX_COUNT="${RX_SUMMARY%% *}"
                        ACTIVE_RX_DESC="${RX_SUMMARY#* }"
                        if [ "$IP_COUNT" -ge 2 ] && [ "$ACTIVE_RX_COUNT" -ge 2 ]; then
                            record_result "Multi-WAN Live IP_BOUND_IF Steering" "PASS" "Distinct local WAN IPs=${IP_COUNT} [$(printf '%s' "$DISTINCT_IPS" | tr '\n' ' ')]; Rx=[${ACTIVE_RX_DESC}]"
                        else
                            record_result "Multi-WAN Live IP_BOUND_IF Steering" "FAIL" "Expected >=2 WANs carrying traffic; local IPs=${IP_COUNT}, Rx=[${ACTIVE_RX_DESC}]"
                        fi
                    else
                        record_result "Multi-WAN Live IP_BOUND_IF Steering" "FAIL" "POST /api/v1/torrents failed"
                    fi
                fi
                stop_daemon_cleanly "$MW_PORT" "$MW_TOKEN" 0 || true
            else
                record_result "Multi-WAN Live IP_BOUND_IF Steering" "FAIL" "Daemon failed to start (see ${MW_LOG})"
                stop_daemon_cleanly "$MW_PORT" "" 0 || true
            fi
        fi
    fi
else
    record_result "Multi-WAN Live IP_BOUND_IF Steering" "NOT TESTED" "Pass --run-multiwan --torrent <iso.torrent> with 2+ active en* WANs"
fi

# =============================================================================
# Summary
# =============================================================================
log_section "Verification Summary"
PASS_COUNT=0
NOT_TESTED_COUNT=0
for i in "${!RESULT_NAMES[@]}"; do
    printf '%-12s | %-46s | %s\n' "${RESULT_STATUSES[$i]}" "${RESULT_NAMES[$i]}" "${RESULT_DETAILS[$i]}"
    if [ "${RESULT_STATUSES[$i]}" = "PASS" ]; then
        PASS_COUNT=$((PASS_COUNT + 1))
    elif [ "${RESULT_STATUSES[$i]}" = "NOT TESTED" ]; then
        NOT_TESTED_COUNT=$((NOT_TESTED_COUNT + 1))
    fi
done
printf '\nTotals: %d PASS, %d FAIL, %d NOT TESTED\n' "$PASS_COUNT" "$FAIL_COUNT" "$NOT_TESTED_COUNT"

if [ "$FAIL_COUNT" -gt 0 ]; then
    exit 1
fi
exit 0
