#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "${SCRIPT_DIR}/../.." && pwd)"

VERSION="1.0.0"
ARCH="$(uname -m)"

WORK_ROOT=""
cleanup() {
    if [ -n "$WORK_ROOT" ] && [ -d "$WORK_ROOT" ]; then
        rm -rf "$WORK_ROOT"
    fi
}
trap cleanup EXIT INT TERM

log_section() {
    printf '\n=== %s ===\n' "$1"
}

pass() {
    printf '[PASS] %s\n' "$1"
}

not_tested() {
    printf '[NOT TESTED] %s\n' "$1"
}

fail() {
    printf '[FAIL] %s\n' "$1" >&2
    exit 1
}

WORK_ROOT="$(mktemp -d "${TMPDIR:-/tmp}/jumpup-verify-pkg.XXXXXX")"

log_section "1. Verify Required Packaging Files & Documentation"
REQUIRED_FILES=(
    "LICENSE"
    "docs/PACKAGING.md"
    "cmake/packaging.cmake"
    "cmake/cpack.cmake"
    "cmake/CPackProjectConfig.cmake.in"
    "packaging/arch/PKGBUILD"
    "packaging/arch/jumpup.install"
    "packaging/debian/control"
    "packaging/debian/rules"
    "packaging/debian/changelog"
    "packaging/debian/copyright"
    "packaging/debian/postinst"
    "packaging/debian/prerm"
    "packaging/debian/postrm"
    "packaging/rpm/jumpup.spec"
    "packaging/systemd/jumpup-nethelper.socket"
    "packaging/systemd/jumpup.sysusers.conf"
    "packaging/portable/build_portable.sh"
    "packaging/portable/install-helper.sh"
    "packaging/appimage/AppRun"
    "packaging/appimage/build_appimage.sh"
    ".github/workflows/release.yml"
)

for rel in "${REQUIRED_FILES[@]}"; do
    f="${REPO_ROOT}/${rel}"
    [ -f "$f" ] || fail "Missing required file: ${rel}"
    [ -s "$f" ] || fail "Required file is empty: ${rel}"
done
pass "All ${#REQUIRED_FILES[@]} packaging manifests and docs/PACKAGING.md exist"

for exe in \
    "packaging/debian/rules" \
    "packaging/debian/postinst" \
    "packaging/debian/prerm" \
    "packaging/debian/postrm" \
    "packaging/portable/build_portable.sh" \
    "packaging/portable/install-helper.sh" \
    "packaging/appimage/AppRun" \
    "packaging/appimage/build_appimage.sh" \
    "tests/packaging/verify_packaging.sh"
do
    [ -x "${REPO_ROOT}/${exe}" ] || fail "Expected executable bit on: ${exe}"
done
pass "Executable permissions verified on packaging scripts"

log_section "2. Shell Syntax & Release Workflow YAML Checks"
for sh_file in \
    "packaging/arch/jumpup.install" \
    "packaging/debian/postinst" \
    "packaging/debian/prerm" \
    "packaging/debian/postrm" \
    "packaging/portable/build_portable.sh" \
    "packaging/portable/install-helper.sh" \
    "packaging/appimage/AppRun" \
    "packaging/appimage/build_appimage.sh"
do
    sh -n "${REPO_ROOT}/${sh_file}" || fail "sh -n failed: ${sh_file}"
done
bash -n "${REPO_ROOT}/packaging/arch/PKGBUILD" || fail "bash -n failed: packaging/arch/PKGBUILD"
bash -n "${REPO_ROOT}/tests/packaging/verify_packaging.sh" || fail "bash -n failed: verify_packaging.sh"
pass "POSIX sh -n and bash -n syntax checks passed"

if command -v python3 >/dev/null 2>&1; then
    if python3 -c "import yaml" >/dev/null 2>&1; then
        python3 - "${REPO_ROOT}/.github/workflows/release.yml" <<'PY'
import sys, yaml

with open(sys.argv[1], "r", encoding="utf-8") as f:
    doc = yaml.safe_load(f)

assert isinstance(doc, dict), "release.yml must parse to a YAML mapping"
on_cfg = doc.get("on") if "on" in doc else doc.get(True)
assert isinstance(on_cfg, dict), "missing trigger config"
assert "v*" in on_cfg.get("push", {}).get("tags", []), "missing v* tag trigger"
assert "workflow_dispatch" in on_cfg, "missing workflow_dispatch trigger"

jobs = doc.get("jobs", {})
for j in ("build-arch", "build-deb", "build-rpm", "build-portable-appimage", "publish-release"):
    assert j in jobs, f"missing job: {j}"

pub = jobs["publish-release"]
assert pub.get("permissions", {}).get("contents") == "write", "publish-release needs contents: write"
assert set(pub.get("needs", [])) >= {
    "build-arch",
    "build-deb",
    "build-rpm",
    "build-portable-appimage",
}, "publish-release must depend on all 4 build jobs"
assert "SHA256SUMS" in str(pub), "publish-release must generate/verify SHA256SUMS"
assert "softprops/action-gh-release" in str(pub), "publish-release must use softprops/action-gh-release"
PY
        pass "release.yml parsed and validated with PyYAML"
    else
        not_tested "release.yml PyYAML validation (python3 yaml module unavailable)"
    fi
else
    not_tested "release.yml PyYAML validation (python3 unavailable)"
fi

log_section "3. Debian, Fedora, & Cross-Manifest Version Validation"
grep -Eq "^pkgver=${VERSION}$" "${REPO_ROOT}/packaging/arch/PKGBUILD" \
    || fail "packaging/arch/PKGBUILD pkgver does not match ${VERSION}"
head -n 1 "${REPO_ROOT}/packaging/debian/changelog" | grep -Eq "^jumpup \\(${VERSION}-1\\) " \
    || fail "packaging/debian/changelog top entry does not match ${VERSION}-1"
grep -Eq "^Version:[[:space:]]*${VERSION}$" "${REPO_ROOT}/packaging/rpm/jumpup.spec" \
    || fail "packaging/rpm/jumpup.spec Version does not match ${VERSION}"
grep -Fq "version=\"${VERSION}.0\"" "${REPO_ROOT}/packaging/windows/jumpup.manifest" \
    || fail "packaging/windows/jumpup.manifest version does not match ${VERSION}.0"
grep -Eq "^VERSION=\"${VERSION}\"$" "${REPO_ROOT}/packaging/portable/build_portable.sh" \
    || fail "packaging/portable/build_portable.sh default VERSION does not match ${VERSION}"
grep -Eq "^VERSION=\"${VERSION}\"$" "${REPO_ROOT}/packaging/appimage/build_appimage.sh" \
    || fail "packaging/appimage/build_appimage.sh default VERSION does not match ${VERSION}"
pass "All packaging manifest versions match ${VERSION}"
if command -v dpkg-parsechangelog >/dev/null 2>&1; then
    dpkg-parsechangelog -l "${REPO_ROOT}/packaging/debian/changelog" >/dev/null \
        || fail "dpkg-parsechangelog failed"
    pass "dpkg-parsechangelog validated packaging/debian/changelog"
else
    grep -Eq '^jumpup \([0-9]+\.[0-9]+\.[0-9]+-[0-9]+\) [a-z]+; urgency=' "${REPO_ROOT}/packaging/debian/changelog" \
        || fail "Invalid debian/changelog header format"
    pass "debian/changelog header format validated (dpkg-parsechangelog unavailable)"
fi

grep -Fq 'Standards-Version: 4.6.2' "${REPO_ROOT}/packaging/debian/control" || fail "debian/control missing Standards-Version"
grep -Fq '${shlibs:Depends}' "${REPO_ROOT}/packaging/debian/control" || fail "debian/control missing \${shlibs:Depends}"
grep -Fq 'polkitd | policykit-1' "${REPO_ROOT}/packaging/debian/control" || fail "debian/control missing polkitd dependency"
grep -Fq 'dh_installsystemd --no-enable --no-start' "${REPO_ROOT}/packaging/debian/rules" || fail "debian/rules missing --no-enable --no-start"
grep -Fq 'JUMPUP_SYSTEMD_SYSTEM_UNIT_DIR=lib/systemd/system' "${REPO_ROOT}/packaging/debian/rules" || fail "debian/rules missing JUMPUP_SYSTEMD_SYSTEM_UNIT_DIR"
grep -Fq 'JUMPUP_SYSTEMD_USER_UNIT_DIR=lib/systemd/user' "${REPO_ROOT}/packaging/debian/rules" || fail "debian/rules missing JUMPUP_SYSTEMD_USER_UNIT_DIR"
grep -Fq 'JUMPUP_SYSTEMD_SYSUSERS_DIR=lib/sysusers.d' "${REPO_ROOT}/packaging/debian/rules" || fail "debian/rules missing JUMPUP_SYSTEMD_SYSUSERS_DIR"
grep -Fq 'groupadd -r jumpup' "${REPO_ROOT}/packaging/debian/postinst" || fail "debian/postinst missing jumpup group provisioning"
grep -Fq 'License: GPL-2.0-only' "${REPO_ROOT}/packaging/debian/copyright" || fail "debian/copyright missing GPL-2.0-only"
pass "Debian packaging manifests verified"

grep -Fq 'SocketUser=root' "${REPO_ROOT}/packaging/systemd/jumpup-nethelper.socket" || fail "jumpup-nethelper.socket missing SocketUser=root"
grep -Fq 'SocketGroup=jumpup' "${REPO_ROOT}/packaging/systemd/jumpup-nethelper.socket" || fail "jumpup-nethelper.socket missing SocketGroup=jumpup"
grep -Fq 'SocketMode=0660' "${REPO_ROOT}/packaging/systemd/jumpup-nethelper.socket" || fail "jumpup-nethelper.socket missing SocketMode=0660"
grep -Fq 'g jumpup - -' "${REPO_ROOT}/packaging/systemd/jumpup.sysusers.conf" || fail "jumpup.sysusers.conf missing 'g jumpup - -'"
if grep -rn '0666' \
    "${REPO_ROOT}/packaging/systemd" \
    "${REPO_ROOT}/packaging/arch" \
    "${REPO_ROOT}/packaging/debian" \
    "${REPO_ROOT}/packaging/rpm" \
    "${REPO_ROOT}/packaging/portable" \
    "${REPO_ROOT}/cmake/packaging.cmake" \
    "${REPO_ROOT}/cmake/cpack.cmake" >/dev/null 2>&1; then
    fail "Legacy 0666 socket mode still present in packaging files"
fi
pass "Systemd socket (0660 / jumpup group) and sysusers.d manifest verified"

for rpm_pat in \
    'Name:           jumpup' \
    'License:        GPL-2.0-only' \
    'BuildRequires:  rb_libtorrent-devel' \
    'BuildRequires:  libmnl-devel' \
    'BuildRequires:  nftables-devel' \
    'BuildRequires:  tomlplusplus-devel' \
    'Requires:       polkit' \
    '%autosetup -n Jumpup-%{version}' \
    'JUMPUP_SYSTEMD_SYSTEM_UNIT_DIR=lib/systemd/system' \
    'JUMPUP_SYSTEMD_USER_UNIT_DIR=lib/systemd/user' \
    'JUMPUP_SYSTEMD_SYSUSERS_DIR=lib/sysusers.d' \
    '%{_prefix}/lib/sysusers.d/jumpup.conf' \
    '%prep' \
    '%build' \
    '%install' \
    '%post' \
    '%preun' \
    '%postun' \
    '%files' \
    '%license LICENSE'
do
    grep -Fq "$rpm_pat" "${REPO_ROOT}/packaging/rpm/jumpup.spec" \
        || fail "jumpup.spec missing expected line/macro: ${rpm_pat}"
done
pass "Fedora jumpup.spec macros, sections, and dependencies verified"

log_section "4. Portable Tarball Build & Runtime Verification"
PORTABLE_BUILD="${WORK_ROOT}/build-portable"
PORTABLE_DIST="${WORK_ROOT}/dist-portable"
PORTABLE_EXTRACT="${WORK_ROOT}/portable-extract"

"${REPO_ROOT}/packaging/portable/build_portable.sh" \
    --source-dir "$REPO_ROOT" \
    --build-dir "$PORTABLE_BUILD" \
    --out-dir "$PORTABLE_DIST" \
    --version "$VERSION"

PORTABLE_TXZ="${PORTABLE_DIST}/jumpup-${VERSION}-linux-${ARCH}.tar.xz"
[ -f "$PORTABLE_TXZ" ] || fail "Expected portable archive missing: ${PORTABLE_TXZ}"

mkdir -p "$PORTABLE_EXTRACT"
tar -C "$PORTABLE_EXTRACT" -xJf "$PORTABLE_TXZ"
PORTABLE_TREE="${PORTABLE_EXTRACT}/jumpup-${VERSION}-linux-${ARCH}"
[ -d "$PORTABLE_TREE" ] || fail "Extracted portable directory missing: ${PORTABLE_TREE}"
[ -f "${PORTABLE_TREE}/lib/sysusers.d/jumpup.conf" ] || fail "Portable archive missing lib/sysusers.d/jumpup.conf"
grep -Fq 'g jumpup - -' "${PORTABLE_TREE}/lib/sysusers.d/jumpup.conf" || fail "Portable jumpup.conf missing 'g jumpup - -'"
grep -Fq 'SocketGroup=jumpup' "${PORTABLE_TREE}/lib/systemd/system/jumpup-nethelper.socket" || fail "Portable socket unit missing SocketGroup=jumpup"
grep -Fq 'SocketMode=0660' "${PORTABLE_TREE}/lib/systemd/system/jumpup-nethelper.socket" || fail "Portable socket unit missing SocketMode=0660"

if command -v readelf >/dev/null 2>&1; then
    RPATH_INFO="$(readelf -d "${PORTABLE_TREE}/bin/jumpup" | grep -E 'RPATH|RUNPATH' || true)"
    case "$RPATH_INFO" in
        *'$ORIGIN/../lib'*)
            pass "Portable bin/jumpup RUNPATH verified: ${RPATH_INFO}"
            ;;
        *)
            fail "Portable bin/jumpup missing \$ORIGIN/../lib RUNPATH (got: ${RPATH_INFO:-none})"
            ;;
    esac
fi

PORTABLE_VER="$("${PORTABLE_TREE}/bin/jumpup" --version)"
[ "$PORTABLE_VER" = "jumpup 1.0.0" ] || fail "Unexpected portable jumpup --version: '${PORTABLE_VER}'"
NH_VER="$("${PORTABLE_TREE}/libexec/jumpup/jumpup-nethelper" --version)"
[ "$NH_VER" = "jumpup-nethelper 1.0.0" ] || fail "Unexpected portable jumpup-nethelper --version: '${NH_VER}'"

DRY_RUN_OUT="$("${PORTABLE_TREE}/install-helper.sh" --dry-run)"
case "$DRY_RUN_OUT" in
    *"[dry-run]"*)
        pass "Portable binaries executed and install-helper.sh --dry-run passed"
        ;;
    *)
        fail "install-helper.sh --dry-run did not emit [dry-run] output"
        ;;
esac

log_section "5. Desktop, XML, & Systemd Unit Validation"
if command -v desktop-file-validate >/dev/null 2>&1; then
    desktop-file-validate "${PORTABLE_TREE}/share/applications/jumpup.desktop" \
        || fail "desktop-file-validate failed on portable jumpup.desktop"
    pass "desktop-file-validate passed on jumpup.desktop"
else
    not_tested "desktop-file-validate (tool unavailable)"
fi

if command -v xmllint >/dev/null 2>&1; then
    xmllint --noout "${PORTABLE_TREE}/share/polkit-1/actions/org.jumpup.nethelper.policy" \
        || fail "xmllint failed on Polkit policy"
    xmllint --noout "${PORTABLE_TREE}/share/icons/hicolor/scalable/apps/jumpup.svg" \
        || fail "xmllint failed on jumpup.svg"
    pass "xmllint passed on Polkit policy and jumpup.svg"
else
    not_tested "xmllint (tool unavailable)"
fi

if command -v systemd-analyze >/dev/null 2>&1; then
    SA_ROOT="${WORK_ROOT}/systemd-root"
    mkdir -p "${SA_ROOT}/usr/bin" "${SA_ROOT}/usr/libexec/jumpup" "${SA_ROOT}/usr/lib/systemd/system"
    printf '#!/bin/sh\nexit 0\n' > "${SA_ROOT}/usr/bin/jumpup"
    printf '#!/bin/sh\nexit 0\n' > "${SA_ROOT}/usr/libexec/jumpup/jumpup-nethelper"
    chmod 0755 "${SA_ROOT}/usr/bin/jumpup" "${SA_ROOT}/usr/libexec/jumpup/jumpup-nethelper"
    cp "${PORTABLE_TREE}/lib/systemd/system/jumpup-nethelper.service" \
       "${PORTABLE_TREE}/lib/systemd/system/jumpup-nethelper.socket" \
       "${PORTABLE_TREE}/lib/systemd/user/jumpup.service" \
       "${SA_ROOT}/usr/lib/systemd/system/"
    chmod 0644 "${SA_ROOT}/usr/lib/systemd/system/"*

    SA_OUT=""
    SA_RC=0
    SA_OUT="$(systemd-analyze verify --recursive-errors=no --root="$SA_ROOT" \
        "${SA_ROOT}/usr/lib/systemd/system/jumpup-nethelper.service" \
        "${SA_ROOT}/usr/lib/systemd/system/jumpup-nethelper.socket" \
        "${SA_ROOT}/usr/lib/systemd/system/jumpup.service" 2>&1)" || SA_RC=$?
    if [ "$SA_RC" -ne 0 ]; then
        case "$SA_OUT" in
            *"unrecognized option '--root'"*|*"Failed to connect to bus"*|*"Operation not permitted"*)
                not_tested "systemd-analyze verify (unsupported in this environment: ${SA_OUT})"
                ;;
            *)
                fail "systemd-analyze verify failed: ${SA_OUT}"
                ;;
        esac
    else
        pass "systemd-analyze verify passed on all 3 unit files"
    fi
else
    not_tested "systemd-analyze verify (tool unavailable)"
fi

log_section "6. AppImage AppDir Assembly & Validation (--dir-only)"
APPIMAGE_BUILD="${WORK_ROOT}/build-appimage"
APPIMAGE_DIST="${WORK_ROOT}/dist-appimage"
APPDIR="${APPIMAGE_DIST}/AppDir"

"${REPO_ROOT}/packaging/appimage/build_appimage.sh" \
    --source-dir "$REPO_ROOT" \
    --build-dir "$APPIMAGE_BUILD" \
    --out-dir "$APPIMAGE_DIST" \
    --version "$VERSION" \
    --dir-only

for app_req in \
    "AppRun" \
    "jumpup.desktop" \
    "jumpup.svg" \
    ".DirIcon" \
    "install-helper.sh" \
    "usr/bin/jumpup" \
    "usr/bin/jumpup-launch" \
    "usr/lib/libjumpup_steer.so" \
    "usr/libexec/jumpup/jumpup-nethelper" \
    "usr/lib/sysusers.d/jumpup.conf" \
    "usr/share/licenses/jumpup/LICENSE"
do
    [ -e "${APPDIR}/${app_req}" ] || fail "AppDir missing: ${app_req}"
done

if command -v desktop-file-validate >/dev/null 2>&1; then
    desktop-file-validate "${APPDIR}/jumpup.desktop" \
        || fail "desktop-file-validate failed on AppDir/jumpup.desktop"
fi
if command -v xmllint >/dev/null 2>&1; then
    xmllint --noout "${APPDIR}/jumpup.svg" || fail "xmllint failed on AppDir/jumpup.svg"
fi

"${APPDIR}/AppRun" --help >/dev/null || fail "AppDir/AppRun --help failed"
APP_VER="$("${APPDIR}/AppRun" --daemon --version)"
[ "$APP_VER" = "jumpup 1.0.0" ] || fail "Unexpected AppRun --daemon --version: '${APP_VER}'"
APP_NH_VER="$("${APPDIR}/usr/libexec/jumpup/jumpup-nethelper" --version)"
[ "$APP_NH_VER" = "jumpup-nethelper 1.0.0" ] || fail "Unexpected AppDir jumpup-nethelper --version: '${APP_NH_VER}'"
pass "AppDir layout, AppRun --help, AppRun --daemon --version, and jumpup-nethelper --version validated"

log_section "7. Arch Linux makepkg Build & Archive Verification"
if command -v makepkg >/dev/null 2>&1; then
    ARCH_STAGE="${WORK_ROOT}/arch-stage"
    ARCH_PKG_DIR="${WORK_ROOT}/arch-pkg"
    mkdir -p "${ARCH_STAGE}/Jumpup-${VERSION}" "${ARCH_PKG_DIR}"

    (
        cd "$REPO_ROOT"
        git -c "safe.directory=$REPO_ROOT" ls-files -z --cached --others --exclude-standard | tar --null -T - -cf -
    ) | (
        cd "${ARCH_STAGE}/Jumpup-${VERSION}"
        tar -xf -
    )

    TARBALL="${ARCH_PKG_DIR}/jumpup-${VERSION}.tar.gz"
    tar -C "$ARCH_STAGE" -czf "$TARBALL" "Jumpup-${VERSION}"
    TARBALL_SHA="$(sha256sum "$TARBALL" | awk '{print $1}')"

    cp "${REPO_ROOT}/packaging/arch/PKGBUILD" "${ARCH_PKG_DIR}/PKGBUILD"
    cp "${REPO_ROOT}/packaging/arch/jumpup.install" "${ARCH_PKG_DIR}/jumpup.install"
    sed -i \
        -e "s|^pkgver=.*|pkgver=${VERSION}|" \
        -e "s|^sha256sums=.*|sha256sums=('${TARBALL_SHA}')|" \
        "${ARCH_PKG_DIR}/PKGBUILD"

    (
        cd "$ARCH_PKG_DIR"
        if [ "$(id -u)" -eq 0 ]; then
            chmod 0755 "$WORK_ROOT"
            chown -R nobody "$ARCH_PKG_DIR"
            if command -v setpriv >/dev/null 2>&1; then
                setpriv --reuid="$(id -u nobody)" --regid="$(id -g nobody)" --clear-groups \
                    env HOME="$ARCH_PKG_DIR" USER=nobody makepkg --noconfirm
            else
                su -s /bin/bash nobody -c "HOME='$ARCH_PKG_DIR' makepkg --noconfirm"
            fi
        else
            makepkg --noconfirm
        fi
    )

    ARCH_PKG_FILE="$(find "$ARCH_PKG_DIR" -maxdepth 1 -type f -name 'jumpup-*.pkg.tar.zst' ! -name '*-debug-*' | head -n 1)"
    [ -n "$ARCH_PKG_FILE" ] && [ -f "$ARCH_PKG_FILE" ] \
        || fail "makepkg did not produce jumpup-*.pkg.tar.zst"

    PKG_LISTING="$(zstd -dc "$ARCH_PKG_FILE" | tar -tf -)"
    for pkg_entry in \
        "usr/bin/jumpup" \
        "usr/bin/jumpup-launch" \
        "usr/lib/libjumpup_steer.so" \
        "usr/lib/jumpup/jumpup-nethelper" \
        "usr/lib/systemd/system/jumpup-nethelper.socket" \
        "usr/lib/systemd/system/jumpup-nethelper.service" \
        "usr/lib/systemd/user/jumpup.service" \
        "usr/lib/sysusers.d/jumpup.conf" \
        "usr/share/polkit-1/actions/org.jumpup.nethelper.policy" \
        "usr/share/applications/jumpup.desktop" \
        "usr/share/icons/hicolor/scalable/apps/jumpup.svg" \
        "usr/share/licenses/jumpup/LICENSE"
    do
        printf '%s\n' "$PKG_LISTING" | grep -Fxq "$pkg_entry" \
            || fail "Arch package missing expected path: /${pkg_entry}"
    done
    pass "Arch Linux package built and verified: $(basename "$ARCH_PKG_FILE")"
else
    not_tested "Arch Linux makepkg build (makepkg unavailable)"
fi

log_section "8. Host Tool Availability & NOT TESTED Summary"
if command -v dpkg-deb >/dev/null 2>&1; then
    pass "dpkg-deb available on host (CI handles full dpkg-buildpackage)"
else
    not_tested "native .deb package build (dpkg-deb / dpkg-buildpackage unavailable on host)"
fi

if command -v rpmbuild >/dev/null 2>&1; then
    pass "rpmbuild available on host (CI handles full rpmbuild)"
else
    not_tested "native .rpm package build (rpmbuild unavailable on host)"
fi

if command -v appimagetool >/dev/null 2>&1; then
    pass "appimagetool available on host"
else
    not_tested "native SquashFS .AppImage binary build (appimagetool unavailable on host; AppDir validated via --dir-only)"
fi

printf '\nAll local packaging verification checks completed successfully.\n'
