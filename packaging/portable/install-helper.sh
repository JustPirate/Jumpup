#!/bin/sh
set -eu

PREFIX="/usr/local"
ACTION="install"
DRY_RUN=0

print_usage() {
    cat <<'EOF'
Usage: install-helper.sh [OPTIONS]

Install or uninstall JumpUp's privileged network helper (jumpup-nethelper),
Polkit policy, and systemd socket/service units on the host system.

Options:
  --prefix <dir>   Target prefix for jumpup-nethelper binary (default: /usr/local)
  --uninstall      Remove installed helper binary, Polkit policy, and systemd units
  --dry-run        Print planned actions without modifying the system
  -h, --help       Show this help message and exit

Notes:
  - The Polkit policy is always installed under /usr/share/polkit-1/actions/,
    systemd units under /usr/lib/systemd/system/, and sysusers config under
    /usr/lib/sysusers.d/jumpup.conf so Polkit and systemd discover them
    regardless of --prefix.
  - Installs /usr/lib/sysusers.d/jumpup.conf (when bundled) and ensures the
    'jumpup' system group exists.
  - This script never force-enables jumpup-nethelper.socket. When enabled,
    jumpup-nethelper.socket uses SocketGroup=jumpup and SocketMode=0660.
    Out of the box, JumpUp prompts via pkexec/Polkit when needed.
EOF
}

log() {
    printf '%s\n' "$*"
}

err() {
    printf 'install-helper.sh: error: %s\n' "$*" >&2
}

run_cmd() {
    if [ "$DRY_RUN" -eq 1 ]; then
        printf '[dry-run]'
        for _arg in "$@"; do
            printf ' %s' "$_arg"
        done
        printf '\n'
        return 0
    fi
    "$@"
}

while [ "$#" -gt 0 ]; do
    case "$1" in
        --prefix)
            if [ "$#" -lt 2 ] || [ -z "$2" ]; then
                err "--prefix requires a non-empty directory path."
                exit 2
            fi
            PREFIX=$2
            shift 2
            ;;
        --prefix=*)
            PREFIX=${1#--prefix=}
            if [ -z "$PREFIX" ]; then
                err "--prefix= requires a non-empty directory path."
                exit 2
            fi
            shift
            ;;
        --uninstall)
            ACTION="uninstall"
            shift
            ;;
        --dry-run)
            DRY_RUN=1
            shift
            ;;
        -h|--help)
            print_usage
            exit 0
            ;;
        *)
            err "Unknown option: $1"
            print_usage >&2
            exit 2
            ;;
    esac
done

case "$PREFIX" in
    /*)
        ;;
    *)
        err "--prefix must be an absolute path (got: '$PREFIX')."
        exit 2
        ;;
esac

_nl=$(printf '\n_')
_nl=${_nl%_}
_cr=$(printf '\r')
case "$PREFIX" in
    *\"*|*"$_nl"*|*"$_cr"*)
        err "--prefix must not contain double quotes, newlines, or carriage returns."
        exit 2
        ;;
esac

if [ "$PREFIX" != "/" ]; then
    PREFIX=${PREFIX%/}
fi

if [ "$PREFIX" = "/" ]; then
    TARGET_HELPER="/libexec/jumpup/jumpup-nethelper"
else
    TARGET_HELPER="${PREFIX}/libexec/jumpup/jumpup-nethelper"
fi

POLICY_DST="/usr/share/polkit-1/actions/org.jumpup.nethelper.policy"
SYSTEMD_SYSTEM_DIR="/usr/lib/systemd/system"
SERVICE_DST="${SYSTEMD_SYSTEM_DIR}/jumpup-nethelper.service"
SOCKET_DST="${SYSTEMD_SYSTEM_DIR}/jumpup-nethelper.socket"
SYSUSERS_DIR="/usr/lib/sysusers.d"
SYSUSERS_DST="${SYSUSERS_DIR}/jumpup.conf"

if [ "$DRY_RUN" -eq 0 ] && [ "$(id -u)" -ne 0 ]; then
    err "Root privileges are required. Re-run with sudo (or pass --dry-run)."
    exit 1
fi

reload_systemd() {
    if command -v systemctl >/dev/null 2>&1; then
        if [ "$DRY_RUN" -eq 1 ]; then
            log "[dry-run] systemctl daemon-reload"
        elif [ -d /run/systemd/system ]; then
            systemctl daemon-reload >/dev/null 2>&1 || true
        fi
    fi
}

if [ "$ACTION" = "uninstall" ]; then
    log "Uninstalling JumpUp privileged helper..."
    if command -v systemctl >/dev/null 2>&1 && [ -d /run/systemd/system ]; then
        run_cmd systemctl stop jumpup-nethelper.socket jumpup-nethelper.service >/dev/null 2>&1 || true
        run_cmd systemctl disable jumpup-nethelper.socket jumpup-nethelper.service >/dev/null 2>&1 || true
    fi

    for _path in "$SERVICE_DST" "$SOCKET_DST" "$POLICY_DST" "$SYSUSERS_DST" "$TARGET_HELPER"; do
        if [ "$DRY_RUN" -eq 1 ]; then
            log "[dry-run] rm -f $_path"
        elif [ -e "$_path" ] || [ -L "$_path" ]; then
            rm -f "$_path"
            log "Removed $_path"
        fi
    done

    _helper_dir=$(dirname -- "$TARGET_HELPER")
    if [ "$DRY_RUN" -eq 1 ]; then
        log "[dry-run] rmdir $_helper_dir (if empty)"
    elif [ -d "$_helper_dir" ]; then
        rmdir "$_helper_dir" 2>/dev/null || true
    fi

    reload_systemd
    log "Uninstall complete."
    exit 0
fi

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)

find_bundled_file() {
    for _rel in "$@"; do
        if [ -e "${SCRIPT_DIR}/${_rel}" ]; then
            printf '%s\n' "${SCRIPT_DIR}/${_rel}"
            return 0
        fi
    done
    return 1
}

SRC_HELPER=$(find_bundled_file \
    "libexec/jumpup/jumpup-nethelper" \
    "lib/jumpup/jumpup-nethelper" \
    "usr/libexec/jumpup/jumpup-nethelper" \
    "usr/lib/jumpup/jumpup-nethelper" || true)

SRC_POLICY=$(find_bundled_file \
    "share/polkit-1/actions/org.jumpup.nethelper.policy" \
    "usr/share/polkit-1/actions/org.jumpup.nethelper.policy" || true)

SRC_SERVICE=$(find_bundled_file \
    "lib/systemd/system/jumpup-nethelper.service" \
    "usr/lib/systemd/system/jumpup-nethelper.service" \
    "lib64/systemd/system/jumpup-nethelper.service" \
    "usr/lib64/systemd/system/jumpup-nethelper.service" || true)

SRC_SOCKET=$(find_bundled_file \
    "lib/systemd/system/jumpup-nethelper.socket" \
    "usr/lib/systemd/system/jumpup-nethelper.socket" \
    "lib64/systemd/system/jumpup-nethelper.socket" \
    "usr/lib64/systemd/system/jumpup-nethelper.socket" || true)

SRC_SYSUSERS=$(find_bundled_file \
    "lib/sysusers.d/jumpup.conf" \
    "usr/lib/sysusers.d/jumpup.conf" \
    "lib64/sysusers.d/jumpup.conf" \
    "usr/lib64/sysusers.d/jumpup.conf" || true)

if [ -z "$SRC_HELPER" ] || [ ! -f "$SRC_HELPER" ]; then
    err "Could not locate bundled jumpup-nethelper binary under '$SCRIPT_DIR'."
    exit 1
fi
if [ -z "$SRC_POLICY" ] || [ ! -f "$SRC_POLICY" ]; then
    err "Could not locate bundled org.jumpup.nethelper.policy under '$SCRIPT_DIR'."
    exit 1
fi
if [ -z "$SRC_SERVICE" ] || [ ! -f "$SRC_SERVICE" ]; then
    err "Could not locate bundled jumpup-nethelper.service under '$SCRIPT_DIR'."
    exit 1
fi
if [ -z "$SRC_SOCKET" ] || [ ! -f "$SRC_SOCKET" ]; then
    err "Could not locate bundled jumpup-nethelper.socket under '$SCRIPT_DIR'."
    exit 1
fi

log "Installing JumpUp privileged helper:"
log "  Helper binary : $TARGET_HELPER"
log "  Polkit policy : $POLICY_DST"
log "  Systemd units : $SERVICE_DST, $SOCKET_DST"
if [ -n "$SRC_SYSUSERS" ] && [ -f "$SRC_SYSUSERS" ]; then
    log "  Sysusers conf : $SYSUSERS_DST"
fi

TMP_DIR=""
cleanup() {
    if [ -n "$TMP_DIR" ] && [ -d "$TMP_DIR" ]; then
        rm -rf "$TMP_DIR"
    fi
}
trap cleanup EXIT INT TERM

TMP_DIR=$(mktemp -d "${TMPDIR:-/tmp}/jumpup-install-helper.XXXXXX")

JUMPUP_HELPER_DST="$TARGET_HELPER" awk '
    BEGIN {
        dst = ENVIRON["JUMPUP_HELPER_DST"]
        xml_dst = dst
        gsub(/&/, "\\&amp;", xml_dst)
        gsub(/</, "\\&lt;", xml_dst)
        gsub(/>/, "\\&gt;", xml_dst)
    }
    {
        if (index($0, "org.freedesktop.policykit.exec.path") > 0) {
            p1 = index($0, ">")
            p2 = index($0, "</annotate>")
            if (p1 > 0 && p2 > p1) {
                print substr($0, 1, p1) xml_dst substr($0, p2)
                next
            }
        }
        print
    }
' "$SRC_POLICY" > "${TMP_DIR}/org.jumpup.nethelper.policy"

JUMPUP_HELPER_DST="$TARGET_HELPER" awk '
    BEGIN {
        dst = ENVIRON["JUMPUP_HELPER_DST"]
        svc_dst = dst
        gsub(/\\/, "\\\\", svc_dst)
        quoted = "\"" svc_dst "\""
    }
    {
        if ($0 ~ /^ExecStart=/) {
            rest = substr($0, 11)
            if (substr(rest, 1, 1) == "\"") {
                endq = index(substr(rest, 2), "\"")
                if (endq > 0) {
                    tail = substr(rest, endq + 2)
                } else {
                    tail = ""
                }
            } else {
                sp = index(rest, " ")
                if (sp > 0) {
                    tail = substr(rest, sp)
                } else {
                    tail = ""
                }
            }
            print "ExecStart=" quoted tail
        } else {
            print
        }
    }
' "$SRC_SERVICE" > "${TMP_DIR}/jumpup-nethelper.service"

TARGET_HELPER_DIR=$(dirname -- "$TARGET_HELPER")
POLICY_DIR=$(dirname -- "$POLICY_DST")

run_cmd install -d -m 0755 "$TARGET_HELPER_DIR" "$POLICY_DIR" "$SYSTEMD_SYSTEM_DIR"
run_cmd install -m 0755 "$SRC_HELPER" "$TARGET_HELPER"
run_cmd install -m 0644 "${TMP_DIR}/org.jumpup.nethelper.policy" "$POLICY_DST"
run_cmd install -m 0644 "${TMP_DIR}/jumpup-nethelper.service" "$SERVICE_DST"
run_cmd install -m 0644 "$SRC_SOCKET" "$SOCKET_DST"
if [ -n "$SRC_SYSUSERS" ] && [ -f "$SRC_SYSUSERS" ]; then
    run_cmd install -d -m 0755 "$SYSUSERS_DIR"
    run_cmd install -m 0644 "$SRC_SYSUSERS" "$SYSUSERS_DST"
fi

ensure_jumpup_group() {
    if command -v getent >/dev/null 2>&1 && getent group jumpup >/dev/null 2>&1; then
        return 0
    fi
    if command -v systemd-sysusers >/dev/null 2>&1; then
        if [ "$DRY_RUN" -eq 1 ]; then
            if [ -n "$SRC_SYSUSERS" ] && [ -f "$SRC_SYSUSERS" ]; then
                log "[dry-run] systemd-sysusers $SYSUSERS_DST"
                return 0
            fi
        elif [ -f "$SYSUSERS_DST" ]; then
            if systemd-sysusers "$SYSUSERS_DST" >/dev/null 2>&1; then
                if ! command -v getent >/dev/null 2>&1 || getent group jumpup >/dev/null 2>&1; then
                    return 0
                fi
            fi
        fi
    fi
    if command -v groupadd >/dev/null 2>&1; then
        run_cmd groupadd -r jumpup
        return 0
    fi
    if command -v addgroup >/dev/null 2>&1; then
        run_cmd addgroup --system jumpup
        return 0
    fi
    if [ "$DRY_RUN" -eq 1 ]; then
        log "[dry-run] groupadd -r jumpup"
        return 0
    fi
    err "Could not create 'jumpup' system group (systemd-sysusers, groupadd, and addgroup unavailable)."
    return 1
}

ensure_jumpup_group

reload_systemd

cat <<EOF

Installation complete.
- Polkit authentication (pkexec) is now configured for:
    ${TARGET_HELPER}
- System group 'jumpup' is provisioned for socket access.
- Note: jumpup-nethelper.socket is NOT enabled automatically. When enabled, it
  restricts /run/jumpup/nethelper.sock to root and 'jumpup' group members
  (SocketGroup=jumpup, SocketMode=0660).
- To optionally enable zero-prompt systemd socket activation:
    sudo usermod -aG jumpup "\$USER"   # then log out and back in
    sudo systemctl enable --now jumpup-nethelper.socket
EOF
