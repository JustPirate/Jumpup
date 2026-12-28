#!/bin/sh
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
DEFAULT_SOURCE_DIR=$(CDPATH= cd -- "${SCRIPT_DIR}/../.." && pwd)

SOURCE_DIR="$DEFAULT_SOURCE_DIR"
BUILD_DIR=""
OUT_DIR=""
VERSION="1.0.0"
SKIP_BUILD=0

print_usage() {
    cat <<'EOF'
Usage: build_portable.sh [OPTIONS]

Build and package JumpUp into a relocatable Linux portable .tar.xz archive.

Options:
  --source-dir <dir>   Path to JumpUp source repository (default: repo root)
  --build-dir <dir>    CMake build directory (default: <source-dir>/build-portable)
  --out-dir <dir>      Output directory for .tar.xz (default: <source-dir>/dist)
  --version <ver>      Archive version label (default: 1.0.0)
  --skip-build         Skip CMake configure/build and install from existing --build-dir
  -h, --help           Show this help message and exit
EOF
}

err() {
    printf 'build_portable.sh: error: %s\n' "$*" >&2
}

while [ "$#" -gt 0 ]; do
    case "$1" in
        --source-dir)
            [ "$#" -ge 2 ] || { err "--source-dir requires a value."; exit 2; }
            SOURCE_DIR=$2
            shift 2
            ;;
        --source-dir=*)
            SOURCE_DIR=${1#--source-dir=}
            shift
            ;;
        --build-dir)
            [ "$#" -ge 2 ] || { err "--build-dir requires a value."; exit 2; }
            BUILD_DIR=$2
            shift 2
            ;;
        --build-dir=*)
            BUILD_DIR=${1#--build-dir=}
            shift
            ;;
        --out-dir)
            [ "$#" -ge 2 ] || { err "--out-dir requires a value."; exit 2; }
            OUT_DIR=$2
            shift 2
            ;;
        --out-dir=*)
            OUT_DIR=${1#--out-dir=}
            shift
            ;;
        --version)
            [ "$#" -ge 2 ] || { err "--version requires a value."; exit 2; }
            VERSION=$2
            shift 2
            ;;
        --version=*)
            VERSION=${1#--version=}
            shift
            ;;
        --skip-build)
            SKIP_BUILD=1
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

case "$VERSION" in
    ""|*/*|*[[:space:]]*)
        err "Invalid --version '$VERSION'."
        exit 2
        ;;
esac

if [ ! -f "${SOURCE_DIR}/CMakeLists.txt" ]; then
    err "CMakeLists.txt not found in --source-dir '$SOURCE_DIR'."
    exit 1
fi

if [ -z "$BUILD_DIR" ]; then
    BUILD_DIR="${SOURCE_DIR}/build-portable"
fi
if [ -z "$OUT_DIR" ]; then
    OUT_DIR="${SOURCE_DIR}/dist"
fi

ARCH=$(uname -m)
PKG_NAME="jumpup-${VERSION}-linux-${ARCH}"
OUT_ARCHIVE="${OUT_DIR}/${PKG_NAME}.tar.xz"

if [ "$SKIP_BUILD" -eq 0 ]; then
    CMAKE_GEN_ARGS=""
    if command -v ninja >/dev/null 2>&1; then
        cmake -S "$SOURCE_DIR" -B "$BUILD_DIR" -G Ninja \
            -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_INSTALL_PREFIX=/usr \
            -DCMAKE_INSTALL_LIBDIR=lib \
            -DCMAKE_INSTALL_LIBEXECDIR=libexec \
            -DJUMPUP_ENABLE_ENGINE=ON \
            -DJUMPUP_BUILD_TESTS=OFF
    else
        cmake -S "$SOURCE_DIR" -B "$BUILD_DIR" \
            -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_INSTALL_PREFIX=/usr \
            -DCMAKE_INSTALL_LIBDIR=lib \
            -DCMAKE_INSTALL_LIBEXECDIR=libexec \
            -DJUMPUP_ENABLE_ENGINE=ON \
            -DJUMPUP_BUILD_TESTS=OFF
    fi
    cmake --build "$BUILD_DIR" --parallel
else
    if [ ! -f "${BUILD_DIR}/CMakeCache.txt" ]; then
        err "--skip-build specified, but '${BUILD_DIR}/CMakeCache.txt' does not exist."
        exit 1
    fi
fi

STAGE_ROOT=""
cleanup() {
    if [ -n "$STAGE_ROOT" ] && [ -d "$STAGE_ROOT" ]; then
        rm -rf "$STAGE_ROOT"
    fi
}
trap cleanup EXIT INT TERM

STAGE_ROOT=$(mktemp -d "${TMPDIR:-/tmp}/jumpup-portable-stage.XXXXXX")
INSTALL_ROOT="${STAGE_ROOT}/install"
PKG_DIR="${STAGE_ROOT}/${PKG_NAME}"

mkdir -p "$INSTALL_ROOT" "$OUT_DIR"

DESTDIR="$INSTALL_ROOT" cmake --install "$BUILD_DIR" --strip

if [ ! -d "${INSTALL_ROOT}/usr" ]; then
    err "Expected '${INSTALL_ROOT}/usr' after cmake --install with CMAKE_INSTALL_PREFIX=/usr."
    exit 1
fi

mv "${INSTALL_ROOT}/usr" "$PKG_DIR"
rmdir "$INSTALL_ROOT" 2>/dev/null || rm -rf "$INSTALL_ROOT"

# Verify expected relocatable layout.
for _req in \
    "bin/jumpup" \
    "bin/jumpup-launch" \
    "lib/libjumpup_steer.so" \
    "libexec/jumpup/jumpup-nethelper" \
    "lib/systemd/system/jumpup-nethelper.service" \
    "lib/systemd/system/jumpup-nethelper.socket" \
    "lib/systemd/user/jumpup.service" \
    "lib/sysusers.d/jumpup.conf" \
    "share/polkit-1/actions/org.jumpup.nethelper.policy" \
    "share/applications/jumpup.desktop" \
    "share/icons/hicolor/scalable/apps/jumpup.svg"
do
    if [ ! -e "${PKG_DIR}/${_req}" ]; then
        err "Missing staged portable artifact '${_req}' (check CMAKE_INSTALL_LIBDIR=lib and CMAKE_INSTALL_LIBEXECDIR=libexec)."
        exit 1
    fi
done

if [ ! -f "${PKG_DIR}/share/licenses/jumpup/LICENSE" ] && [ -f "${SOURCE_DIR}/LICENSE" ]; then
    install -Dm0644 "${SOURCE_DIR}/LICENSE" "${PKG_DIR}/share/licenses/jumpup/LICENSE"
fi
if [ ! -f "${PKG_DIR}/share/licenses/jumpup/THIRD_PARTY_NOTICES.md" ] && [ -f "${SOURCE_DIR}/THIRD_PARTY_NOTICES.md" ]; then
    install -Dm0644 "${SOURCE_DIR}/THIRD_PARTY_NOTICES.md" "${PKG_DIR}/share/licenses/jumpup/THIRD_PARTY_NOTICES.md"
fi

if [ ! -f "${PKG_DIR}/share/licenses/jumpup/LICENSE" ]; then
    err "Missing GPL-2.0-only LICENSE file at share/licenses/jumpup/LICENSE."
    exit 1
fi

install -m 0755 "${SCRIPT_DIR}/install-helper.sh" "${PKG_DIR}/install-helper.sh"

cat > "${PKG_DIR}/README-PORTABLE.txt" <<EOF
JumpUp Portable Linux Build (${PKG_NAME})
==================================================

Quick Start
-----------
1. Extract this archive anywhere (e.g., ~/Applications/${PKG_NAME}).
2. Install the privileged network helper + Polkit policy (recommended):
     sudo ./install-helper.sh
   (Use --prefix /usr if desired, or --dry-run to preview changes.)
3. Launch JumpUp:
     ./bin/jumpup-launch
   Or run the daemon directly:
     ./bin/jumpup

Privilege Separation & Network Helper Notes
-------------------------------------------
JumpUp enables multi-WAN policy routing and nftables anti-leak protection by
default. This requires either:
  a) Installing the Polkit policy and helper via:
       sudo ./install-helper.sh
     (Prompts for admin authentication via pkexec on launch.)
  b) Optionally enabling zero-prompt systemd socket activation (opt-in):
       sudo usermod -aG jumpup "\$USER"   # then log out and back in
       sudo systemctl enable --now jumpup-nethelper.socket
     Note: jumpup-nethelper.socket restricts /run/jumpup/nethelper.sock to
     root and members of the 'jumpup' group (SocketGroup=jumpup,
     SocketMode=0660); install-helper.sh provisions the 'jumpup' group.
  c) Running the helper manually in another terminal:
       sudo ./libexec/jumpup/jumpup-nethelper --socket /tmp/jumpup-nethelper.sock
     and starting JumpUp with:
       ./bin/jumpup --nethelper-sock /tmp/jumpup-nethelper.sock

If JumpUp cannot reach jumpup-nethelper and lacks CAP_NET_ADMIN, it exits
with status 77 (EPERM).

Shared Libraries & ABI Compatibility
------------------------------------
bin/jumpup sets RUNPATH=\$ORIGIN/../lib so lib/libjumpup_steer.so loads
automatically without LD_PRELOAD. System libraries (libtorrent-rasterbar,
libnftables, libmnl, tomlplusplus, systemd-libs, openssl, boost-libs) are
dynamically linked from the host system.

License
-------
JumpUp is distributed under GPL-2.0-only (links libnftables GPL-2.0-only).
See share/licenses/jumpup/LICENSE for the full license text.
EOF
chmod 0644 "${PKG_DIR}/README-PORTABLE.txt"

# Validate RUNPATH/RPATH contains $ORIGIN/../lib.
if command -v readelf >/dev/null 2>&1; then
    _rpath_line=$(readelf -d "${PKG_DIR}/bin/jumpup" | grep -E 'RPATH|RUNPATH' || true)
    case "$_rpath_line" in
        *'$ORIGIN/../lib'*)
            ;;
        *)
            err "bin/jumpup missing expected \$ORIGIN/../lib RPATH/RUNPATH (got: ${_rpath_line:-<none>})."
            exit 1
            ;;
    esac
fi

sh -n "${PKG_DIR}/bin/jumpup-launch"
sh -n "${PKG_DIR}/install-helper.sh"

tar -C "$STAGE_ROOT" -cJf "$OUT_ARCHIVE" "$PKG_NAME"
printf 'Built portable archive: %s\n' "$OUT_ARCHIVE"
