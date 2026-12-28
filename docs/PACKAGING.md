# JumpUp Packaging & Release Distribution Guide

**Platform Scope:** **Linux** (`x86_64`) is the `v1.0.0` General Availability (GA) target platform. **Windows** (`x64` MSVC + `vcpkg`, NSIS `.exe` + portable `.zip`) and **macOS** (AppleClang + Homebrew, `JumpUp.app` + `.dmg`/`.tar.gz`) packaging rules, presets (`CMakePresets.json`), `vcpkg.json`, and release jobs are **Beta / Preview**; live native Windows/macOS builds, installers (`.exe`/`.dmg`), and runtime execution remain **`NOT TESTED`** on the Arch Linux host (and are currently unsigned/ad-hoc signed — SmartScreen/Gatekeeper warnings apply).

**License:** **`GPL-2.0-only`** (`LICENSE`) with an **OpenSSL Linking Exception** for non-`libnftables` targets (`THIRD_PARTY_NOTICES.md`). `libnftables` (`GPL-2.0-only`) is strictly isolated inside `jumpup-nethelper` (zero OpenSSL linkage), while `jumpup` communicates via IPC. All packages install both `LICENSE` and `THIRD_PARTY_NOTICES.md`, and `release.yml` bundles the corresponding source tarball (`Jumpup-<ver>-source.tar.gz`).

**Base Version Baseline:** `CMakeLists.txt` (`project(jumpup VERSION 1.0.0 LANGUAGES CXX)`) and `--version` strings (`jumpup 1.0.0`, `jumpup-nethelper 1.0.0`) match the `1.0.0` release baseline and unit/packaging test invariants, while tag-driven release builds still support overriding package versions (`pkgver`, `debian/changelog`, `Version:`, `build_portable.sh --version`, `build_appimage.sh --version`) from the `v*` tag at package-build time.

---

## 1. Installed Layout, CMake Flags, & CPack (`cmake/packaging.cmake`, `cmake/cpack.cmake`)

Under `CMAKE_INSTALL_PREFIX` (typically `/usr` for distro packages):

| Artifact | Installed Path | Notes |
|---|---|---|
| Daemon binary | `${CMAKE_INSTALL_BINDIR}/jumpup` | Built with `INSTALL_RPATH=$ORIGIN/<rel_libdir>` (`cmake/daemon.cmake`) |
| Launcher script | `${CMAKE_INSTALL_BINDIR}/jumpup-launch` | POSIX `sh` launcher; preserves daemon exit code `77` on `EPERM`/`EACCES` |
| Socket-steering shim | `${CMAKE_INSTALL_LIBDIR}/libjumpup_steer.so` | Linked directly with `-Wl,--no-as-needed` (no manual `LD_PRELOAD`) |
| Privileged helper | `${CMAKE_INSTALL_LIBEXECDIR}/jumpup/jumpup-nethelper` | `lib/jumpup/jumpup-nethelper` on Arch (`-DCMAKE_INSTALL_LIBEXECDIR=lib`); `libexec/jumpup/jumpup-nethelper` on Debian/Ubuntu/Fedora/portable |
| `systemd` system units | `${JUMPUP_SYSTEMD_SYSTEM_UNIT_DIR}/jumpup-nethelper.{socket,service}` | Cache var defaults to `lib/systemd/system` so units always land in `/usr/lib/systemd/system` regardless of `lib64` or multiarch `CMAKE_INSTALL_LIBDIR` |
| `systemd` user unit | `${JUMPUP_SYSTEMD_USER_UNIT_DIR}/jumpup.service` | Cache var defaults to `lib/systemd/user` (`RestartPreventExitStatus=77`) |
| `systemd` `sysusers.d` | `${JUMPUP_SYSTEMD_SYSUSERS_DIR}/jumpup.conf` | Installed from `packaging/systemd/jumpup.sysusers.conf`; cache var defaults to `lib/sysusers.d` (`g jumpup - -`) |
| Polkit policy | `${CMAKE_INSTALL_DATADIR}/polkit-1/actions/org.jumpup.nethelper.policy` | Pins `org.freedesktop.policykit.exec.path` to `@CMAKE_INSTALL_FULL_LIBEXECDIR@/jumpup/jumpup-nethelper` |
| Desktop & icon | `${CMAKE_INSTALL_DATADIR}/applications/jumpup.desktop`, `icons/hicolor/scalable/apps/jumpup.svg` | Registers `magnet:` and `.torrent` handlers |
| License & notices | `${CMAKE_INSTALL_DATADIR}/licenses/jumpup/{LICENSE,THIRD_PARTY_NOTICES.md}` | `GPL-2.0-only` text + OpenSSL linking exception & dependency notices |

`cmake/cpack.cmake` and `cmake/CPackProjectConfig.cmake.in` configure CPack with generator-specific install prefixes (`/` for `TXZ`/`TGZ` portable archives, `/usr` for `DEB`/`RPM`), `CPACK_STRIP_FILES=TRUE`, `CPACK_DEBIAN_PACKAGE_SHLIBDEPS=ON` with `packaging/debian/{postinst,prerm,postrm}`, and Fedora `RPM` exclude-directory rules.

---

## 2. Native Linux Distribution Packages

### 2.1 Security Invariant: `jumpup` Group Access & `jumpup-nethelper.socket` Default Enablement

`packaging/systemd/jumpup-nethelper.socket` creates `/run/jumpup/nethelper.sock` with `SocketUser=root`, `SocketGroup=jumpup`, and `SocketMode=0660` (`Accept=no`), and `jumpup-nethelper` additionally verifies `SO_PEERCRED` peer credentials so only `root`, explicit `--allow-uid` overrides, or members of the `jumpup` system group (provisioned via `/usr/lib/sysusers.d/jumpup.conf`) can connect without an interactive prompt. In addition:

- **No distro package (`PKGBUILD`/`jumpup.install`, `debian/rules` + `postinst`, or `jumpup.spec`) force-enables or force-starts `jumpup-nethelper.socket` on install.**
- Out of the box, `jumpup` authenticates via **Polkit (`pkexec`)** using `/usr/share/polkit-1/actions/org.jumpup.nethelper.policy` (`auth_admin_keep`).
- Administrators who want zero-prompt background socket activation must explicitly add authorized users to the `jumpup` group and enable the socket unit after installation:

```bash
sudo usermod -aG jumpup "$USER"   # log out and back in for group membership to take effect
sudo systemctl enable --now jumpup-nethelper.socket
systemctl --user enable --now jumpup.service
```

---

### 2.2 Arch Linux (`packaging/arch/PKGBUILD` & `packaging/arch/jumpup.install`)

- **Package metadata:** `pkgname=jumpup`, `pkgver=1.0.0`, `pkgrel=1`, `arch=('x86_64')`, `license=('GPL-2.0-only')`, `options=('!debug')`.
- **Dependencies:**
  - `depends`: `boost-libs`, `curl`, `hicolor-icon-theme`, `iproute2`, `libmnl`, `libtorrent-rasterbar`, `nftables`, `openssl`, `polkit`, `systemd-libs`, `tomlplusplus`, `xdg-utils`, `zlib`
  - `makedepends`: `boost`, `cmake`, `ninja`, `pkgconf`, `systemd`
  - `optdepends`: `zenity`, `libnotify`, `mptcpd`
- **Arch-specific configure flags:** `build()` passes `-DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_INSTALL_LIBEXECDIR=lib -DJUMPUP_ENABLE_ENGINE=ON -DJUMPUP_BUILD_TESTS=OFF`, placing the helper at `/usr/lib/jumpup/jumpup-nethelper` and updating `JUMPUP_NETHELPER_INSTALL_PATH`, `jumpup-nethelper.service` `ExecStart=`, and `org.jumpup.nethelper.policy` `org.freedesktop.policykit.exec.path` accordingly.
- **Source archive prefix handling:** GitHub tag tarballs extract as `Jumpup-$pkgver/`, so `_jumpup_srcdir()` resolves either `$srcdir/Jumpup-$pkgver` or `$srcdir/$pkgname-$pkgver`.
- **`systemd` preset, `sysusers.d`, & socket activation (`jumpup.install`):** `post_install` / `post_upgrade` ensures the `jumpup` system group exists (`systemd-sysusers` / `groupadd -r jumpup` fallback alongside `/usr/lib/sysusers.d/jumpup.conf`), refreshes desktop/icon caches and `systemctl daemon-reload`, **does not** enable `jumpup-nethelper.socket`, explains out-of-the-box `pkexec` usage, and prints the `sudo usermod -aG jumpup "$USER"` (plus re-login), `sudo systemctl enable --now jumpup-nethelper.socket`, and `systemctl --user enable --now jumpup.service` opt-in commands. `pre_remove` safely stops `jumpup-nethelper.socket` and `jumpup-nethelper.service` if active.

**Local `makepkg` build instructions (isolated staging directory):**

```bash
WORKDIR=$(mktemp -d)
git archive --format=tar.gz --prefix=Jumpup-1.0.0/ -o "$WORKDIR/jumpup-1.0.0.tar.gz" HEAD
cp packaging/arch/PKGBUILD packaging/arch/jumpup.install "$WORKDIR/"
(cd "$WORKDIR" && makepkg -s --noconfirm)
# Output: $WORKDIR/jumpup-1.0.0-1-x86_64.pkg.tar.zst
```

---

### 2.3 Debian / Ubuntu (`packaging/debian/*`)

- **Source & binary control (`packaging/debian/control`):**
  - `Build-Depends`: `debhelper-compat (= 13)`, `cmake (>= 3.22)`, `ninja-build`, `pkgconf`, `libboost-dev`, `libtorrent-rasterbar-dev`, `libmnl-dev`, `libnftables-dev`, `libtomlplusplus-dev`, `libsystemd-dev`, `libssl-dev`, `zlib1g-dev`
  - `Depends`: `${shlibs:Depends}`, `${misc:Depends}`, `polkitd | policykit-1`, `pkexec | policykit-1`, `iproute2`, `nftables`, `curl`, `xdg-utils`, `hicolor-icon-theme`, `systemd`
  - `Recommends`: `zenity`, `mptcpd`, `libnotify-bin`
  - Using `${shlibs:Depends}` automatically resolves distro-specific shared-library SONAME/ABI transitions (such as `t64` time_t suffixes on Ubuntu 24.04+ vs Debian 12) without hardcoding package suffixes.
- **Build & debhelper rules (`packaging/debian/rules`):**
  - `dh $@ --buildsystem=cmake+ninja`
  - `override_dh_auto_configure` passes `-DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr -DJUMPUP_ENABLE_ENGINE=ON -DJUMPUP_BUILD_TESTS=OFF -DJUMPUP_SYSTEMD_SYSTEM_UNIT_DIR=lib/systemd/system -DJUMPUP_SYSTEMD_USER_UNIT_DIR=lib/systemd/user -DJUMPUP_SYSTEMD_SYSUSERS_DIR=lib/sysusers.d`.
  - `override_dh_installsystemd` passes `dh_installsystemd --no-enable --no-start` to enforce the `jumpup-nethelper.socket` opt-in security invariant (`SocketGroup=jumpup`, `SocketMode=0660`).
  - `override_dh_shlibdeps` passes `dh_shlibdeps --dpkg-shlibdeps-params=--ignore-missing-info` because `libjumpup_steer.so` (`cmake/steer.cmake`) is an internal unversioned shared library without `SOVERSION` (skipped by `dh_makeshlibs`), while external dependencies (`libtorrent-rasterbar`, `libmnl`, `libnftables`, `libtomlplusplus`, `libsystemd`, `libssl`) still resolve cleanly into `${shlibs:Depends}`.
- **Maintainer scripts & license:** `packaging/debian/copyright` (DEP-5 `GPL-2.0-only`), `changelog`, and `postinst` / `prerm` / `postrm` (also referenced by `CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA` in `cmake/cpack.cmake`). On `configure`, `postinst` idempotently provisions the `jumpup` system group (`systemd-sysusers` / `groupadd -r` / `addgroup --system` fallback) and prints the `usermod -aG jumpup "$USER"` + `systemctl enable --now jumpup-nethelper.socket` opt-in instructions.

**Building `.deb` on Debian / Ubuntu (or via CPack `DEB`):**

```bash
cp -r packaging/debian debian
sudo apt-get update && sudo apt-get build-dep -y .
dpkg-buildpackage -us -uc -b
```

Or via CPack inside a Debian/Ubuntu build environment:

```bash
cmake -B build-deb -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr -DJUMPUP_ENABLE_ENGINE=ON -DJUMPUP_BUILD_TESTS=OFF
cmake --build build-deb
cpack --config build-deb/CPackConfig.cmake -G DEB
```

> **Local Verification Status:** On the Arch Linux development host (`dpkg-deb` and `dpkg-buildpackage` absent), live `.deb` binary package generation is **`NOT TESTED`** locally; live `.deb` builds execute in `.github/workflows/release.yml` (`ubuntu:24.04` container).

---

### 2.4 Fedora (`packaging/rpm/jumpup.spec`)

- **Dependencies:**
  - `BuildRequires`: `gcc-c++`, `cmake >= 3.22`, `ninja-build`, `pkgconf-pkg-config`, `boost-devel`, `rb_libtorrent-devel`, `libmnl-devel`, `nftables-devel`, `tomlplusplus-devel`, `systemd-devel`, `systemd-rpm-macros`, `openssl-devel`, `zlib-devel`
  - `Requires`: `rb_libtorrent`, `libmnl`, `nftables`, `tomlplusplus`, `polkit`, `iproute`, `systemd-libs`, `curl`, `xdg-utils`, `hicolor-icon-theme`
  - `Recommends`: `zenity`, `mptcpd`, `libnotify`
- **Prep, Build, & Files:**
  - `%prep` uses `%autosetup -n Jumpup-%{version}` to match GitHub tag source archives (`Jumpup-<ver>/`).
  - `%build` passes `-DJUMPUP_SYSTEMD_SYSTEM_UNIT_DIR=lib/systemd/system -DJUMPUP_SYSTEMD_USER_UNIT_DIR=lib/systemd/user -DJUMPUP_SYSTEMD_SYSUSERS_DIR=lib/sysusers.d` under `%cmake -G Ninja`.
  - `%install` removes the CMake-installed `LICENSE` copy so `%license LICENSE` owns it cleanly without duplicate-file RPM warnings, and `%files` includes `%{_prefix}/lib/sysusers.d/jumpup.conf`.
- **`systemd` preset & group provisioning:** `%post` idempotently creates the `jumpup` system group (`systemd-sysusers` / `groupadd -r jumpup` fallback) before invoking `%systemd_post jumpup-nethelper.socket jumpup-nethelper.service` and `%systemd_user_post jumpup.service`, `%preun` invokes `%systemd_preun` / `%systemd_user_preun`, and `%postun` invokes `%systemd_postun_with_restart`. Because Fedora's default preset policy leaves non-whitelisted units disabled, `jumpup-nethelper.socket` (`SocketGroup=jumpup`, `SocketMode=0660`) is not force-enabled or force-started on install.

**Building `.rpm` on Fedora:**

```bash
rpmdev-setuptree
git archive --format=tar.gz --prefix=Jumpup-1.0.0/ -o ~/rpmbuild/SOURCES/jumpup-1.0.0.tar.gz HEAD
cp packaging/rpm/jumpup.spec ~/rpmbuild/SPECS/
sudo dnf builddep -y ~/rpmbuild/SPECS/jumpup.spec
rpmbuild -ba ~/rpmbuild/SPECS/jumpup.spec
```

> **Local Verification Status:** On the Arch Linux development host (`rpmbuild` absent), live `.rpm` binary package generation is **`NOT TESTED`** locally; live `.rpm` builds execute in `.github/workflows/release.yml` (`fedora:latest` container).

---

## 3. Portable Tarball & AppImage Evaluation (`packaging/portable/`, `packaging/appimage/`)

### 3.1 Privilege, Polkit, & FUSE Constraints (Verified in `src/app/main.cpp` & `src/nethelper/client.cpp`)

1. **`CAP_NET_ADMIN` / `jumpup-nethelper` requirement & Exit Code `77`:**
   - `jumpup` enables multi-WAN policy routing and `nftables` anti-leak protection by default (`enable_platform_route_antileak = true`).
   - On startup (`DaemonRunner::start()` in `src/app/main.cpp`), if `jumpup` lacks `CAP_NET_ADMIN` and cannot connect to `/run/jumpup/nethelper.sock` (or `--nethelper-sock` / `JUMPUP_NETHELPER_SOCK`) nor spawn `pkexec <jumpup-nethelper> --stdio`, startup fails with `EPERM`/`EACCES` and **`jumpup` exits with status `77`**.
   - Passing `--no-pkexec` (or setting `JUMPUP_NO_PKEXEC`) **only suppresses the interactive `pkexec` prompt**; it does **not** bypass the `jumpup-nethelper` / `CAP_NET_ADMIN` requirement. Both `packaging/bin/jumpup-launch.in` and `packaging/appimage/AppRun` preserve and report exit code `77`.
2. **Polkit fixed-path constraint (`packaging/polkit/org.jumpup.nethelper.policy.in`):**
   - Polkit only reads action files from `/usr/share/polkit-1/actions/org.jumpup.nethelper.policy` and requires `org.freedesktop.policykit.exec.path` to point to a fixed absolute, root-owned executable path (e.g., `/usr/local/libexec/jumpup/jumpup-nethelper` or `/usr/libexec/jumpup/jumpup-nethelper`).
3. **AppImage FUSE mount constraint:**
   - AppImages mount via user-space FUSE at `/tmp/.mount_JumpUp*` without `allow_root`. Consequently, `root` / `pkexec` receives `Permission denied` when attempting to execute binaries inside the FUSE mount, SquashFS cannot store `CAP_NET_ADMIN` file capabilities (`security.capability`), and a read-only AppImage cannot auto-install files into `/usr/share/polkit-1/actions/` or `/usr/lib/systemd/system/`.
4. **Helper discovery order (`find_nethelper_binary` in `src/nethelper/client.cpp`):**
   - Checks compile-time `JUMPUP_NETHELPER_INSTALL_PATH`, then standard host paths (`/usr/local/libexec/jumpup/jumpup-nethelper`, `/usr/libexec/jumpup/jumpup-nethelper`, `/usr/lib/jumpup/jumpup-nethelper`) **before** relative bundle paths (`/proc/self/exe` fallback, sibling `bin/jumpup-nethelper`, `../libexec/jumpup/jumpup-nethelper`, `../lib/jumpup/jumpup-nethelper`, and `PATH`).
   - Searching host paths before relative paths ensures that once an AppImage or portable user installs the helper via `sudo ./install-helper.sh`, `pkexec` invokes the root-owned host binary instead of the unprivileged binary inside `/tmp/.mount_*`.

### 3.2 Three Supported Privilege Modes for Portable / AppImage Users

| Mode | Commands | Tradeoffs |
|---|---|---|
| **1. Install host helper (Recommended)** | Extract tarball (or `./JumpUp-*.AppImage --appimage-extract`) and run `sudo ./install-helper.sh` (defaults to `--prefix /usr/local`; supports `--prefix /usr`, `--dry-run`, `--uninstall`). | Installs `jumpup-nethelper`, `/usr/share/polkit-1/actions/org.jumpup.nethelper.policy`, `/usr/lib/systemd/system/jumpup-nethelper.{service,socket}`, and `/usr/lib/sysusers.d/jumpup.conf` (and ensures the `jumpup` system group exists) without force-enabling the socket. AppImage & portable builds then prompt cleanly via `pkexec` (or allow optional `sudo usermod -aG jumpup "$USER"`, re-login, and `sudo systemctl enable --now jumpup-nethelper.socket`). |
| **2. Manual root helper** | Terminal 1: `sudo <unpacked>/libexec/jumpup/jumpup-nethelper --socket /tmp/jumpup-nethelper.sock`<br>Terminal 2: `./bin/jumpup --nethelper-sock /tmp/jumpup-nethelper.sock` (or `AppRun --daemon --nethelper-sock ...` / `JUMPUP_NETHELPER_SOCK`). | Zero persistent files installed on the host (`/usr`, `/etc`, `/usr/share/polkit-1`). Helper tears down routes/rules automatically when disconnected. |
| **3. Extract & grant `CAP_NET_ADMIN`** | Extract tarball (or `--appimage-extract`) and run `sudo setcap cap_net_admin=ep ./bin/jumpup` (or `usr/bin/jumpup`). | **Discouraged** compared to privilege separation because it grants `CAP_NET_ADMIN` directly to `libtorrent` and the HTTP/WebSocket UI process; also breaks if `LD_LIBRARY_PATH` is needed (`AT_SECURE` ignores `LD_LIBRARY_PATH` on capability-elevated binaries, though `$ORIGIN/../lib` `RUNPATH` still resolves `libjumpup_steer.so`). |

### 3.3 Portable Tarball (`packaging/portable/build_portable.sh`)

- Configures with `-DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_INSTALL_LIBDIR=lib -DCMAKE_INSTALL_LIBEXECDIR=libexec` so `libjumpup_steer.so` always lands in `lib/` (never `lib/x86_64-linux-gnu/` on multiarch hosts) and `bin/jumpup` preserves `RUNPATH=$ORIGIN/../lib`.
- Stages `jumpup-<ver>-linux-<arch>/` with `bin/{jumpup,jumpup-launch}`, `lib/libjumpup_steer.so`, `libexec/jumpup/jumpup-nethelper`, `lib/systemd/{system,user}/...`, `lib/sysusers.d/jumpup.conf`, `share/...`, `install-helper.sh`, and `README-PORTABLE.txt`, producing `jumpup-<ver>-linux-<arch>.tar.xz`.
- **Shared-library ABI assumption:** Because `build_portable.sh` does **not** bundle third-party `.so` dependencies, extracted portable tarballs assume ABI-compatible host runtime libraries (`libtorrent-rasterbar`, `libmnl`, `libnftables`, `tomlplusplus`, `systemd-libs`, `openssl`, `boost-libs`).

### 3.4 AppImage (`packaging/appimage/AppRun`, `packaging/appimage/build_appimage.sh`)

- `build_appimage.sh` supports `--dir-only` (assembles and validates `AppDir`, `AppRun`, `jumpup.desktop`, `jumpup.svg`/`.DirIcon`, and `install-helper.sh` without requiring `appimagetool`), `--bundle-libs`, and `--appimagetool <path>`.
- **Library bundling & `GPL-2.0-only` obligations:** When `--bundle-libs` is passed (as used in release CI), `build_appimage.sh` copies non-core shared dependencies into `AppDir/usr/lib/` while excluding core glibc/C++ runtime libraries (`linux-vdso.so*`, `ld-linux*.so*`, `libc.so*`, `libm.so*`, `libpthread.so*`, `libdl.so*`, `librt.so*`, `libresolv.so*`, `libutil.so*`, `libanl.so*`, `libnsl.so*`, `libnss_*.so*`, `libstdc++.so*`, `libgcc_s.so*`, `libjumpup_steer.so*`). Because bundled dependencies include `libnftables` (`GPL-2.0-only`) and `libnftnl` / `libgmp` / `libzstd` (`GPL-2.0-or-later` / `GPL-2.0-only`), distributing `--bundle-libs` artifacts triggers **`GPL-2.0-only` corresponding-source distribution obligations** (retain/provide the exact matching source tarballs alongside the release).
- **Local Verification Status:** `AppDir` assembly and validation (`--dir-only`) run natively on Arch Linux; final SquashFS `.AppImage` binary creation (`appimagetool` `1.9.1`, SHA-256 verified) runs in `.github/workflows/release.yml` (`debian:bookworm`, `glibc 2.36` baseline) and is **`NOT TESTED`** locally on Arch (`appimagetool` absent).

---

## 4. Automated Release Pipeline (`.github/workflows/release.yml`)

The release workflow runs on `v*` tag pushes and manual `workflow_dispatch` (with `tag` input, e.g., `v1.0.0`):

1. **Source staging:** Linux jobs validate `VERSION="${TAG#v}"` and create a deterministic `Jumpup-${VERSION}.tar.gz` from `HEAD` via `git archive` (Windows/macOS jobs check out directly and pass `-DCPACK_PACKAGE_VERSION="$VERSION"`).
2. **Parallel build jobs:**
   - `build-arch` (`archlinux:latest`): Builds `jumpup-*.pkg.tar.zst` via `makepkg -s --noconfirm` under a non-root `builder` user and inspects the archive layout.
   - `build-deb` (`ubuntu:24.04`): Copies `packaging/debian/` to `debian/`, updates `debian/changelog` to `${VERSION}~ubuntu24.04-1`, installs `Build-Depends`, runs `dpkg-buildpackage -us -uc -b`, and inspects `dpkg-deb --info`/`--contents`.
   - `build-rpm` (`fedora:latest`): Updates `Version:` in `jumpup.spec`, installs `BuildRequires` via `dnf builddep`, runs `rpmbuild -ba`, and inspects `rpm -qip`/`-qlp`.
   - `build-portable-appimage` (`debian:bookworm`, `glibc 2.36`): Runs `packaging/portable/build_portable.sh --version "$VERSION"` for `.tar.xz`, downloads & SHA-256-verifies pinned `appimagetool` `1.9.1`, and runs `packaging/appimage/build_appimage.sh --version "$VERSION" --bundle-libs` with `APPIMAGE_EXTRACT_AND_RUN=1 ARCH=x86_64`.
   - `build-windows` (`windows-latest`, MSVC + `vcpkg` `engine` feature, **Beta / Preview**): Builds with `JUMPUP_ENABLE_ENGINE=ON`, runs `ctest`, and runs `cpack -G "NSIS;ZIP"` to produce unsigned `.exe` and `.zip` packages. *(`NOT TESTED` locally on Linux host.)*
   - `build-macos` (`macos-latest`, AppleClang + Homebrew, **Beta / Preview**): Installs `boost`, `openssl@3`, `libtorrent-rasterbar`, `tomlplusplus`, `googletest`, builds `JumpUp.app` with `JUMPUP_ENABLE_ENGINE=ON`, runs `ctest`, and runs `cpack -G "DragNDrop;TGZ"` to produce ad-hoc signed `.dmg` and `.tar.gz` packages. *(`NOT TESTED` locally on Linux host.)*
3. **`publish-release`:** Downloads all 6 job artifacts, bundles `Jumpup-${VERSION}-source.tar.gz`, `LICENSE`, and `THIRD_PARTY_NOTICES.md` (`GPL-2.0-only` §3), generates and verifies `SHA256SUMS` (`sha256sum -c SHA256SUMS`), uploads the combined `jumpup-release-bundle` artifact, and publishes the GitHub Release via `softprops/action-gh-release@v2` on `refs/tags/v*` pushes.
4. **`publish-repos` (on `refs/tags/v*`):** Updates the `repo` branch with APT (`apt/`), DNF/RPM (`rpm/x86_64/`), Arch Pacman (`arch/x86_64/`), and macOS Homebrew Cask (`homebrew/Casks/jumpup.rb`) metadata so users can install via `sudo apt install jumpup`, `sudo pacman -S jumpup`, or `sudo dnf install jumpup` once a `v*` tag has been released.

---

## 5. Windows Packaging (`vcpkg`, NSIS `.exe`, & Portable `.zip`)

> **Verification Status (`RULES.md`):** Windows CMake/CPack/NSIS packaging is **`NOT TESTED`** locally on the Linux development host (MSVC, `vcpkg`, and `makensis` are absent). Run `tests/windows/verify_windows.ps1` on a Windows 10/11 machine to verify natively.

### 5.1 Dependencies (`vcpkg.json`) & Presets (`CMakePresets.json`)

- **`vcpkg.json`:** Declares `tomlplusplus` and `gtest` as base dependencies, and isolates `libtorrent` + `openssl` under `"features": { "engine": { ... } }` so `Engine=OFF` builds (`windows-msvc` with `-DVCPKG_MANIFEST_MODE=OFF`) do not build `libtorrent`.
- **`windows-msvc-engine` preset:** Uses MSVC + Ninja, `$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake`, `VCPKG_TARGET_TRIPLET=x64-windows`, `VCPKG_MANIFEST_MODE=ON`, `VCPKG_MANIFEST_FEATURES=engine`, and `JUMPUP_ENABLE_ENGINE=ON`.

### 5.2 Installed Layout, DLL Bundling, & Launcher (`cmake/packaging.cmake`, `cmake/cpack.cmake`)

| Artifact | Path in Archive / Install Dir | Notes |
|---|---|---|
| Daemon binary | `bin/jumpup.exe` | Standard Win32 console daemon (`--non-interactive` when spawned by launcher) |
| GUI launcher | `bin/jumpup-launch.exe` | `WIN32` subsystem (`packaging/windows/jumpup_launch_win.cpp`), embeds `jumpup.rc.in` + `jumpup.manifest` (`asInvoker`, `PerMonitorV2`, `longPathAware`) |
| Runtime DLLs | `bin/*.dll` | Bundled via `install(RUNTIME_DEPENDENCY_SET jumpup_runtime_deps ...)` from `vcpkg_installed/x64-windows/bin` (`torrent-rasterbar.dll`, `libssl-3-x64.dll`, `libcrypto-3-x64.dll`, `tomlplusplus.dll`, etc.) + `InstallRequiredSystemLibraries` |
| Portable helper | `install-portable.ps1` | Registers Start Menu / optional Desktop shortcuts and `HKCU\Software\Classes\{magnet,JumpUp.Torrent,.torrent}` handlers (`-Uninstall` supported) |
| App icon & license | `share/icons/jumpup.ico`, `share/licenses/jumpup/LICENSE` | Multi-resolution `.ico` (`16..256px`) |

### 5.3 Building & Verifying Locally on Windows

From **Developer PowerShell for VS 2022** with `VCPKG_ROOT` set and optional NSIS (`winget install NSIS.NSIS`):

```powershell
cmake --preset windows-msvc-engine
cmake --build --preset windows-msvc-engine
ctest --test-dir build/windows-msvc-engine --output-on-failure
cpack --config build/windows-msvc-engine/CPackConfig.cmake -G "ZIP;NSIS" -B dist-win
```

Or run the end-to-end Windows verification script:

```powershell
powershell -ExecutionPolicy Bypass -File tests\windows\verify_windows.ps1
```

---

## 6. macOS Packaging (`JumpUp.app`, DragNDrop `.dmg`, & `.tar.gz`)

> **Verification Status (`RULES.md`):** macOS CMake/CPack/`.dmg` packaging, `fixup_bundle`, and `codesign` are **`NOT TESTED`** locally on the Linux development host. Run `tests/macos/verify_macos.sh` on a Mac to verify natively.

### 6.1 Dependencies (Homebrew) & Presets (`CMakePresets.json`)

```bash
xcode-select --install
brew install cmake ninja pkg-config boost openssl@3 libtorrent-rasterbar tomlplusplus googletest
```

- **`macos-clang-engine` preset:** Uses AppleClang + Ninja, `CMAKE_PREFIX_PATH="$env{HOMEBREW_PREFIX};/opt/homebrew;/usr/local"`, `JUMPUP_ENABLE_ENGINE=ON`.
- **`macos-clang` preset:** Uses `JUMPUP_ENABLE_ENGINE=OFF` (only `tomlplusplus` and `googletest` required).

### 6.2 `JumpUp.app` Bundle Layout & Dylib Bundling (`cmake/packaging.cmake`, `cmake/cpack.cmake`)

| Bundle Path | Source / Purpose |
|---|---|
| `JumpUp.app/Contents/MacOS/jumpup-launch` | ObjC++ launcher (`packaging/macos/jumpup_launch_mac.mm`) handling `argv` and Finder/Safari Apple Events (`magnet:` / `.torrent`) |
| `JumpUp.app/Contents/MacOS/jumpup` | Core daemon binary launched by `jumpup-launch` or `LaunchAgent` |
| `JumpUp.app/Contents/Info.plist` | From `packaging/macos/Info.plist.in` (`org.jumpup.client`, `LSUIElement=true`, `CFBundleURLTypes` `magnet`, `CFBundleDocumentTypes` `.torrent`) |
| `JumpUp.app/Contents/Resources/jumpup.icns` | Multi-resolution macOS app icon |
| `JumpUp.app/Contents/Resources/org.jumpup.daemon.plist` | Optional `LaunchAgent` template (`packaging/macos/org.jumpup.daemon.plist.in`) |
| `JumpUp.app/Contents/Frameworks/*.dylib` | Non-system Homebrew `.dylib` dependencies copied and rewritten via `BundleUtilities` `fixup_bundle()` |

After `fixup_bundle()`, `cmake/packaging.cmake` signs `JumpUp.app` via `codesign --force --deep --sign "${JUMPUP_CODESIGN_IDENTITY:--}"` (ad-hoc `-` by default, or Developer ID when `JUMPUP_CODESIGN_IDENTITY` is set in the environment). CPack (`-G "DragNDrop;TGZ"`) produces `jumpup-<ver>-macos-<arch>.dmg` (with `/Applications` drag-install symlink) and `jumpup-<ver>-macos-<arch>.tar.gz`.

### 6.3 Building & Verifying Locally on macOS

```bash
cmake --preset macos-clang-engine
cmake --build --preset macos-clang-engine
ctest --test-dir build/macos-clang-engine --output-on-failure
cpack --config build/macos-clang-engine/CPackConfig.cmake -G "DragNDrop;TGZ" -B dist-mac
```

Or run the end-to-end macOS verification script:

```bash
bash tests/macos/verify_macos.sh
```
