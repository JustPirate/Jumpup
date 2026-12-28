#!/bin/sh
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
DEFAULT_SOURCE_DIR=$(CDPATH= cd -- "${SCRIPT_DIR}/../.." && pwd)
PORTABLE_DIR="${SCRIPT_DIR}/../portable"

SOURCE_DIR="$DEFAULT_SOURCE_DIR"
BUILD_DIR=""
OUT_DIR=""
VERSION="1.0.0"
DIR_ONLY=0
BUNDLE_LIBS=0
APPIMAGETOOL=""

print_usage() {
    cat <<'EOF'
Usage: build_appimage.sh [OPTIONS]

Assemble and validate a JumpUp AppDir and optionally package it into an AppImage.

Options:
  --source-dir <dir>    Path to JumpUp source repository (default: repo root)
  --build-dir <dir>     CMake build directory (default: <source-dir>/build-appimage)
  --out-dir <dir>       Output directory for AppDir / AppImage (default: <source-dir>/dist)
  --version <ver>       Package version label (default: 1.0.0)
  --dir-only            Stop after assembling and validating AppDir
  --bundle-libs         Bundle non-glibc/C++ shared library dependencies into AppDir/usr/lib
                        (GPL-2.0-only source-distribution obligations apply)
  --appimagetool <path> Path to appimagetool binary (default: search PATH)
  -h, --help            Show this help message and exit
EOF
}

err() {
    printf 'build_appimage.sh: error: %s\n' "$*" >&2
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
        --dir-only)
            DIR_ONLY=1
            shift
            ;;
        --bundle-libs)
            BUNDLE_LIBS=1
            shift
            ;;
        --appimagetool)
            [ "$#" -ge 2 ] || { err "--appimagetool requires a value."; exit 2; }
            APPIMAGETOOL=$2
            shift 2
            ;;
        --appimagetool=*)
            APPIMAGETOOL=${1#--appimagetool=}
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
    BUILD_DIR="${SOURCE_DIR}/build-appimage"
fi
if [ -z "$OUT_DIR" ]; then
    OUT_DIR="${SOURCE_DIR}/dist"
fi

ARCH=$(uname -m)
APPDIR="${OUT_DIR}/AppDir"
OUT_APPIMAGE="${OUT_DIR}/JumpUp-${VERSION}-${ARCH}.AppImage"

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

rm -rf "$APPDIR"
mkdir -p "$APPDIR" "$OUT_DIR"

DESTDIR="$APPDIR" cmake --install "$BUILD_DIR" --strip

if [ ! -f "${APPDIR}/usr/share/licenses/jumpup/LICENSE" ] && [ -f "${SOURCE_DIR}/LICENSE" ]; then
    install -Dm0644 "${SOURCE_DIR}/LICENSE" "${APPDIR}/usr/share/licenses/jumpup/LICENSE"
fi
if [ ! -f "${APPDIR}/usr/share/licenses/jumpup/THIRD_PARTY_NOTICES.md" ] && [ -f "${SOURCE_DIR}/THIRD_PARTY_NOTICES.md" ]; then
    install -Dm0644 "${SOURCE_DIR}/THIRD_PARTY_NOTICES.md" "${APPDIR}/usr/share/licenses/jumpup/THIRD_PARTY_NOTICES.md"
fi

for _req in \
    "usr/bin/jumpup" \
    "usr/bin/jumpup-launch" \
    "usr/lib/libjumpup_steer.so" \
    "usr/libexec/jumpup/jumpup-nethelper" \
    "usr/lib/sysusers.d/jumpup.conf" \
    "usr/share/applications/jumpup.desktop" \
    "usr/share/icons/hicolor/scalable/apps/jumpup.svg" \
    "usr/share/licenses/jumpup/LICENSE"
do
    if [ ! -e "${APPDIR}/${_req}" ]; then
        err "Missing required AppDir file '${_req}'."
        exit 1
    fi
done

# appimagetool requires a top-level .desktop file whose Exec= command resolves
# on PATH (AppRun adds $APPDIR/usr/bin to PATH).
sed -E 's#^Exec=[^[:space:]]*/jumpup-launch([[:space:]]|$)#Exec=jumpup-launch\1#' \
    "${APPDIR}/usr/share/applications/jumpup.desktop" > "${APPDIR}/jumpup.desktop"
chmod 0644 "${APPDIR}/jumpup.desktop"

cp "${APPDIR}/usr/share/icons/hicolor/scalable/apps/jumpup.svg" "${APPDIR}/jumpup.svg"
cp "${APPDIR}/usr/share/icons/hicolor/scalable/apps/jumpup.svg" "${APPDIR}/.DirIcon"
chmod 0644 "${APPDIR}/jumpup.svg" "${APPDIR}/.DirIcon"

install -m 0755 "${SCRIPT_DIR}/AppRun" "${APPDIR}/AppRun"
install -m 0755 "${PORTABLE_DIR}/install-helper.sh" "${APPDIR}/install-helper.sh"

is_excluded_syslib() {
    _bn=$1
    case "$_bn" in
        linux-vdso.so*|ld-linux*.so*|\
        libc.so*|libm.so*|libpthread.so*|libdl.so*|librt.so*|\
        libresolv.so*|libutil.so*|libanl.so*|libnsl.so*|libnss_*.so*|\
        libstdc++.so*|libgcc_s.so*|libjumpup_steer.so*)
            return 0
            ;;
        *)
            return 1
            ;;
    esac
}

if [ "$BUNDLE_LIBS" -eq 1 ]; then
    printf 'Bundling non-core shared libraries into %s/usr/lib (GPL-2.0-only source obligations apply)...\n' "$APPDIR"
    if ! command -v ldd >/dev/null 2>&1; then
        err "--bundle-libs requires 'ldd'."
        exit 1
    fi
    _tmp_libs=$(mktemp "${TMPDIR:-/tmp}/jumpup-appimage-libs.XXXXXX")
    for _elf in \
        "${APPDIR}/usr/bin/jumpup" \
        "${APPDIR}/usr/libexec/jumpup/jumpup-nethelper" \
        "${APPDIR}/usr/lib/libjumpup_steer.so"
    do
        ldd "$_elf" 2>/dev/null | awk '/=> \// { print $3 }' >> "$_tmp_libs" || true
    done
    sort -u "$_tmp_libs" | while IFS= read -r _libpath; do
        [ -n "$_libpath" ] && [ -f "$_libpath" ] || continue
        _libbase=$(basename -- "$_libpath")
        if is_excluded_syslib "$_libbase"; then
            continue
        fi
        if [ ! -e "${APPDIR}/usr/lib/${_libbase}" ]; then
            cp -L "$_libpath" "${APPDIR}/usr/lib/${_libbase}"
            chmod 0644 "${APPDIR}/usr/lib/${_libbase}"
        fi
    done
    rm -f "$_tmp_libs"
fi

sh -n "${APPDIR}/AppRun"
sh -n "${APPDIR}/usr/bin/jumpup-launch"
sh -n "${APPDIR}/install-helper.sh"

if command -v desktop-file-validate >/dev/null 2>&1; then
    desktop-file-validate "${APPDIR}/jumpup.desktop"
fi

if [ "$DIR_ONLY" -eq 1 ]; then
    printf 'Validated AppDir (--dir-only): %s\n' "$APPDIR"
    exit 0
fi

if [ -z "$APPIMAGETOOL" ]; then
    if command -v appimagetool >/dev/null 2>&1; then
        APPIMAGETOOL=$(command -v appimagetool)
    else
        err "appimagetool not found in PATH (pass --dir-only or --appimagetool <path>)."
        exit 1
    fi
fi

if [ ! -x "$APPIMAGETOOL" ]; then
    err "appimagetool is not executable: '$APPIMAGETOOL'."
    exit 1
fi

APPIMAGE_EXTRACT_AND_RUN="${APPIMAGE_EXTRACT_AND_RUN:-1}" \
ARCH="$ARCH" \
"$APPIMAGETOOL" "$APPDIR" "$OUT_APPIMAGE"

printf 'Built AppImage: %s\n' "$OUT_APPIMAGE"
