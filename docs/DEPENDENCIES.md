# JumpUp External Dependencies Manifest

**Target OS:** Arch Linux (`x86_64`)  
**Verified Host Kernel:** `7.2.11-arch1-1` (`uname -a`)  
**Language Standard:** C++20 (`-std=c++20`)  
**Date Verified:** 2026-11-29

> **Compliance Notice (`RULES.md` §2.7–2.8):** Every package name, exact version, and `Licenses` string below was queried directly from `pacman -Qi` (installed host packages), `pacman -Si` (Arch `extra` sync repository for packages absent on the build host), `pkg-config --modversion`, `ldd` (on `/usr/lib/libtorrent-rasterbar.so` and `/usr/lib/libnftables.so`), and installed headers (`/usr/include/libtorrent/version.hpp`, `/usr/include/libtorrent/**`, `/usr/include/nftables/libnftables.h`, `/usr/lib/cmake/LibtorrentRasterbar/LibtorrentRasterbarConfig.cmake`) on 2026-11-29. No versions or capabilities have been assumed or extrapolated.

---

## 1. Build & Test Dependencies

| Arch Package | Host Status | Exact Observed Version | Minimum Version | Exact `pacman` `Licenses` | CMake / `pkg-config` | Rationale |
|---|---|---|---|---|---|---|
| `gcc` | Installed | `16.2.1+r23+gd564253eb6c8-1` | `13.0` | `GPL-3.0-or-later WITH GCC-exception-3.1  GFDL-1.3-or-later` | `CMAKE_CXX_COMPILER=g++` | Primary C++20 compiler (`g++`). |
| `clang` | Installed | `23.1.5-1` | `17.0` | `Apache-2.0 WITH LLVM-exception` | `CMAKE_CXX_COMPILER=clang++` | Secondary C++20 compiler verified in CI and `Makefile` builds. |
| `cmake` | Installed | `4.5.1-1` | `3.22` | `BSD-3-Clause  MIT` | `cmake`, `ctest` | Primary build system and CTest runner (`CMakeLists.txt`). |
| `ninja` | Installed | `1.13.2-3` | `1.10` | `Apache-2.0` | `-G Ninja` | Fast CMake build generator. |
| `make` | Installed | `4.4.1-3` | `4.3` | `GPL3` | `Makefile` | Fallback build driver when `cmake` is unavailable on host. |
| `pkgconf` | Installed | `3.0.11-1` | `1.8` | `ISC` | `pkg-config` | Resolves `.pc` flags for `gtest`, `libmnl`, `libnftables`, `libnftnl`, `tomlplusplus`, and `libtorrent-rasterbar` fallback. |
| `tomlplusplus` | Installed | `3.5.1-1` | `3.3.0` | `MIT` | `tomlplusplus::tomlplusplus` / `tomlplusplus` | TOML configuration parser and serializer used by `jumpup_config`. |
| `gtest` | Installed | `1.18.0-1` | `1.14` | `BSD-3-Clause` | `GTest::gtest_main` / `gtest_main` (`1.18.0`) | Unit testing framework for `jumpup_unit_tests` (`tests/unit/test_common.cpp`) and Phase 1+ suites. |

---

## 2. Core Runtime & Linux Networking Libraries

| Arch Package | Host Status | Exact Observed Version | Minimum Version | Exact `pacman` `Licenses` | CMake / `pkg-config` | Rationale |
|---|---|---|---|---|---|---|
| `libmnl` | Installed | `1.0.5-2` | `1.0.5` | `LGPL2.1` | `PkgConfig::MNL` / `libmnl` (`1.0.5`) | Minimalistic Netlink C library used by `route_mgr` for `NETLINK_ROUTE` tables, routes, and `ip rule` programming. |
| `nftables` | Installed | `1:1.1.7-3` | `1.0.9` | `GPL-2.0-only` | `PkgConfig::NFTABLES` / `libnftables` (`1.1.7`), `nft` CLI | Provides `libnftables` (`nft_ctx_*`, `/usr/include/nftables/libnftables.h` verified `GPL-2.0-only`) and `nft` CLI for `table inet jumpup_antileak` egress anti-leak rules. |
| `libnftnl` | Installed | `1.3.2-1` | `1.2.6` | `GPL-2.0-or-later` | `PkgConfig::NFTNL` / `libnftnl` (`1.3.2`) | Low-level Netlink `nf_tables` library (`Requires.private: libmnl`). |
| `libnetfilter_conntrack` | Installed | `1.1.1-1` | `1.0.9` | `GPL-2.0-or-later` | `libnetfilter_conntrack` (`1.1.1`) | Conntrack inspection and connection-mark diagnostics for PBR/anti-leak validation. |
| `libnl` | Installed | `3.12.0-1` | `3.9.0` | `LGPL-2.1-only` | `libnl-3.0`, `libnl-route-3.0` (`3.12.0`) | Supplementary Netlink route/generic netlink support. |
| `iproute2` | Installed | `7.3.0-1` | `6.7.0` | `GPL-2.0-or-later` | `ip`, `ss` CLI | Provides `ip rule`, `ip route`, and `ss -tinmp` for runtime and netns inspection. |
| `util-linux` | Installed | `2.42.4-1` | `2.39` | `BSD-2-Clause  BSD-3-Clause  BSD-4-Clause-UC  GPL-2.0-only  GPL-2.0-or-later  GPL-3.0-or-later  ISC  LGPL-2.1-or-later  LicenseRef-PublicDomain` | `unshare` CLI | Provides `unshare -Urn` for isolated Linux network namespace integration testing. |

---

## 3. BitTorrent Engine Dependencies (Runtime & Build)

| Arch Package | Host Status | Exact Observed Version | Minimum Version | Exact `pacman` `Licenses` | CMake / `pkg-config` | Rationale |
|---|---|---|---|---|---|---|
| `libtorrent-rasterbar` | Installed | `1:2.1.3-1` (`LIBTORRENT_VERSION "2.1.3.0"`, `LIBTORRENT_REVISION "93946d603"`) | `2.0.10` | `BSD-3-Clause` | `LibtorrentRasterbar::torrent-rasterbar` / `libtorrent-rasterbar` (`2.1.3`) | Core BitTorrent protocol, piece picker, BEP 3/29/52, DHT, and tracker engine (`/usr/include/libtorrent/version.hpp:25-26`). |
| `boost` | Installed | `1.92.0-2` | `1.83` | `BSL-1.0` | `Boost::headers` (via `find_package(Boost)`) | Headers required by `/usr/lib/cmake/LibtorrentRasterbar/LibtorrentRasterbarConfig.cmake` (`find_dependency(Boost)`) and `/usr/include/libtorrent/**` (plus `boost::asio::ip::tcp::resolver` / `boost::asio::error` in `jumpup_engine`). Non-engine targets (`jumpup_common`, `jumpup_stats`, `jumpup_ui`, `jumpup-nethelper`) use zero Boost headers. |
| `boost-libs` | Installed | `1.92.0-2` | `1.83` | `BSL-1.0` | Runtime shared libraries | Runtime Boost libraries linked by `libtorrent-rasterbar`. |
| `openssl` | Installed | `4.1.0-1` | `3.0` | `Apache-2.0` | `OpenSSL::SSL` / `openssl` (`4.1.0`) | TLS/crypto support for `libtorrent-rasterbar` (`TORRENT_USE_OPENSSL`, HTTPS trackers). |
| `zlib` | Installed | `1:1.4-1` | `1.2.13` | `Zlib` | `zlib` (`1.4`) | Compression support required by `libtorrent-rasterbar` / HTTP trackers. |

### 3.1 Transitive Runtime Shared Libraries (`ldd`)

Observed directly via `ldd /usr/lib/libtorrent-rasterbar.so /usr/lib/libnftables.so` (excluding glibc/GCC/C++ base runtime, OpenSSL, and zlib listed above):

| Arch Package | Host Status | Exact Observed Version | Minimum Version | Exact `pacman` `Licenses` | Shared Libraries (`ldd`) | Rationale |
|---|---|---|---|---|---|---|
| `brotli` | Installed | `1.2.1-1` | `1.1.0` | `MIT` | `libbrotlienc.so.1`, `libbrotlidec.so.1`, `libbrotlicommon.so.1` | Transitive runtime dependency of `/usr/lib/libtorrent-rasterbar.so`. |
| `zstd` | Installed | `1.6.0-1` | `1.5.0` | `BSD-3-Clause  GPL-2.0-only` | `libzstd.so.1` | Transitive runtime dependency of `/usr/lib/libtorrent-rasterbar.so`. |
| `jansson` | Installed | `2.15.1-1` | `2.14` | `MIT` | `libjansson.so.4` | Transitive runtime JSON library of `/usr/lib/libnftables.so`. |
| `gmp` | Installed | `6.3.0-3` | `6.3.0` | `GPL-2.0-or-later  LGPL-3.0-or-later` | `libgmp.so.10` | Transitive runtime multiprecision dependency of `/usr/lib/libnftables.so`. |

> **CMake Gating Note:** `LibtorrentRasterbarConfig.cmake` calls `find_dependency(Boost)`. With `JUMPUP_ENABLE_ENGINE=ON` (default), `CMakeLists.txt` requires `Boost` (including valid `BOOST_INCLUDEDIR/boost/config.hpp` and `BOOST_INCLUDEDIR/boost/version.hpp` if `BOOST_INCLUDEDIR` is defined) and `LibtorrentRasterbar::torrent-rasterbar`, failing configure with a `FATAL_ERROR` mentioning `Boost` if missing. Configuring with `-DJUMPUP_ENABLE_ENGINE=OFF` disables engine targets and builds `jumpup_common` and `jumpup_unit_tests` cleanly without `boost`.

---

## 4. Test & Verification Diagnostic Tools (Phase 1+ & Test Plan)

| Arch Package | Host Status | Exact Observed Version | Minimum Version | Exact `pacman` `Licenses` | Tool / Binary | Rationale |
|---|---|---|---|---|---|---|
| `procps-ng` | Installed | `4.0.7-1` | `4.0.0` | `GPL  LGPL` | `sysctl`, `ps` | Configures/verifies `net.ipv4.conf.<iface>.rp_filter=2` in netns E2E and runtime checks. |
| `python` | Installed | `3.14.10-1` | `3.11` | `PSF-2.0` | `python3` | Runs JSON/YAML/socket assertions in `tests/e2e/` and CI validation. |
| `nodejs` | Installed | `26.13.1-2` | `20.0` | `MIT` | `node` | Executes headless SPA DOM/JS/WebSocket E2E checks (`tests/e2e_full/lib/spa_e2e_check.mjs`). |
| `tcpdump` | Installed | `4.99.7-2` | `4.99` | `BSD-3-Clause` | `tcpdump` | Packet-capture leak verification (`RULES.md` §3.12, `REAL_WORLD_TEST_PLAN.md` §2); `tests/e2e/run_e2e.sh` falls back to `e2e_af_packet_probe` when `tcpdump` is absent in minimal environments. |
| `curl` | Installed | `8.23.0-2` | `8.0` | `curl` | `libcurl` (`8.23.0`) / `curl` CLI | HTTP/tracker diagnostics and API verification. *(Note: embedded UI HTTP/WebSocket uses in-tree C++20 `UiServer` sockets; `libmicrohttpd` and `Boost.Beast` are not used by any CMake target.)* |
| `wireshark-cli` | Not installed on host (`extra`) | `4.7.4-2` (`pacman -Si`) | `4.2` | `GPL-2.0-only` | `tshark` | Optional dissected BitTorrent/uTP/DNS leak verification (`RULES.md` §3.12). |
| `sysstat` | Not installed on host (`extra`) | `12.8.0-1` (`pacman -Si`) | `12.7` | `GPL-2.0-only` | `pidstat` | Per-process CPU and RSS memory monitoring (`REAL_WORLD_TEST_PLAN.md` §2). |
| `iperf3` | Not installed on host (`extra`) | `3.22.1-1` (`pacman -Si`) | `3.16` | `BSD-3-Clause` | `iperf3` | Optional baseline link sanity checks (never substituted for real BitTorrent swarms). |

---

## 5. License Vetting Notes (`RULES.md` §2.7)

- **Copyleft Impact & Isolation (`GPL-2.0-only` + OpenSSL Exception):**
  - `nftables` (`libnftables`, verified in `/usr/include/nftables/libnftables.h`) is licensed under **`GPL-2.0-only`**, and `libnftnl` / `libnetfilter_conntrack` are licensed under **`GPL-2.0-or-later`** (with transitive `gmp` under `GPL-2.0-or-later  LGPL-3.0-or-later` and `zstd` under `BSD-3-Clause  GPL-2.0-only`).
  - `libnftables` linkage is strictly isolated inside `jumpup-nethelper` (`jumpup_route`) and `jumpup_route_cli`, which have **zero** `OpenSSL`, `libtorrent-rasterbar`, or `Boost` linkage and remain strictly `GPL-2.0-only`.
  - The `jumpup` daemon (`cmake/daemon.cmake`) links `jumpup_platform_core` (zero `libnftables`) and delegates all routing/firewall operations to `jumpup-nethelper` over IPC; `THIRD_PARTY_NOTICES.md` grants an explicit **OpenSSL Linking Exception** permitting non-`libnftables` JumpUp targets to link `OpenSSL 3` (`Apache-2.0`, via `libtorrent-rasterbar`).
- **Permissive & Weak-Copyleft Libraries:**
  - `libmnl` (`LGPL2.1`), `libnl` (`LGPL-2.1-only`), and `libsystemd` (`LGPL-2.1-or-later`) permit dynamic linking without imposing GPL terms on the caller, provided LGPL requirements are respected.
  - `libtorrent-rasterbar` (`BSD-3-Clause`), `gtest` (`BSD-3-Clause`), `boost`/`boost-libs` (`BSL-1.0`), `zlib` (`Zlib`), `brotli` (`MIT`), `jansson` (`MIT`), `tomlplusplus` (`MIT`), `nodejs` (`MIT`), and `curl` (`curl`) are permissive and compatible with `GPL-2.0-only`; `openssl` (`Apache-2.0`) is incompatible with unexcepted `GPL-2.0-only` and is therefore used only by targets covered by JumpUp's OpenSSL Linking Exception (never linked with `libnftables`).

---

## 6. Arch Linux Reproducible Installation Command

For CI (`archlinux:latest`) and developer workstations:

```bash
pacman -Syu --noconfirm --needed \
  git base-devel cmake ninja pkgconf gcc clang \
  boost boost-libs libtorrent-rasterbar tomlplusplus \
  iproute2 nftables libmnl libnftnl libnetfilter_conntrack libnl \
  openssl zlib gtest procps-ng python nodejs tcpdump wireshark-cli sysstat util-linux
```

---

## 7. Cross-Platform Dependencies & Build Limits (Windows & macOS — Beta / Preview)

> **Verification & Honesty Notice (`RULES.md` §1.1, §1.6, §3.13):** Linux (`x86_64`) is the v1.0 GA target. Windows and macOS support is **Beta / Preview** — all live builds and runtime executions on **Windows** and **macOS** remain **`NOT TESTED`** on the Arch Linux build host. The dependency lists below match `CMakeLists.txt`, `cmake/platform.cmake`, `cmake/config.cmake`, `vcpkg.json`, `CMakePresets.json`, and `.github/workflows/ci.yml`.

### 7.1 Windows (`vcpkg` / `MSYS2 UCRT64`)

- **MSVC + `vcpkg` (`windows-msvc` / `windows-msvc-engine` presets, `x64-windows` triplet):**
  - Base (`Engine=OFF`): `vcpkg install tomlplusplus:x64-windows gtest:x64-windows`
  - Engine (`Engine=ON`, via `vcpkg.json` `"engine"` feature): additionally installs `libtorrent` and `openssl`.
  - Build tools: MSVC C++20 compiler, `cmake` (`>= 3.22`), `ninja`.
- **MSYS2 `UCRT64` (`windows-mingw` preset):**
  - Packages: `mingw-w64-ucrt-x86_64-gcc`, `mingw-w64-ucrt-x86_64-cmake`, `mingw-w64-ucrt-x86_64-ninja`, `mingw-w64-ucrt-x86_64-gtest`, `mingw-w64-ucrt-x86_64-tomlplusplus`.
- **Windows SDK System Libraries (`cmake/platform.cmake`, `cmake/ui.cmake`, `cmake/daemon.cmake`):**
  - `ws2_32` — Winsock2 (`IP_UNICAST_IF`, `IPV6_UNICAST_IF`, `bind()`, sockets).
  - `iphlpapi` — IP Helper API (`NotifyIpInterfaceChange`, `GetAdaptersAddresses`, `GetIfEntry2`, `CreateIpForwardEntry2`, `SetIpInterfaceEntry`).
  - `fwpuclnt` — Windows Filtering Platform (`WFP`: `FwpmEngineOpen0`, `FwpmFilterAdd0`).
  - `rpcrt4` — `UuidFromStringA` for adapter `{GUID}` parsing.
- **Engine & Protocol Limits on Windows:**
  - Portable CI jobs (`build-windows-msvc`, `build-windows-mingw`) configure with `-DJUMPUP_ENABLE_ENGINE=OFF` (building `jumpup_common`, `jumpup_platform_core`, core modules, `jumpup_ui`, `jumpup` daemon CLI, and `jumpup_unit_tests` **without** `Boost` or `libtorrent-rasterbar`), while `build-windows-msvc-engine` / `windows-msvc-engine` configure `-DJUMPUP_ENABLE_ENGINE=ON` using `vcpkg.json`'s `"engine"` feature (`libtorrent` + `openssl`).
  - `MPTCP` (`IPPROTO_MPTCP`) is **unsupported** on Windows (`mptcp_supported=false`).
  - **Host Test Status:** Windows live builds and runtime execution are **`NOT TESTED`** on the Arch Linux host.

### 7.2 macOS (`Homebrew` + AppleClang)

- **Homebrew (`macos-clang` preset):**
  - `brew install cmake ninja tomlplusplus googletest`
  - Compiler: AppleClang (`clang++`, C++20) with `-DCMAKE_PREFIX_PATH="$(brew --prefix)"`.
- **macOS System Frameworks & OS Tools (`cmake/platform.cmake`, `src/platform/macos/`):**
  - `SystemConfiguration` framework — dynamic network interface/store change notifications.
  - `CoreFoundation` framework — `CFRunLoop` / `CFString` support for `SystemConfiguration`.
  - `/sbin/pfctl` — Packet Filter (`pf`) anchor (`com.apple/jumpup_antileak`) used for `route-to` and anti-leak rules (requires `root`).
- **Engine & Protocol Limits on macOS:**
  - Portable CI job (`build-macos-clang`) configures with `-DJUMPUP_ENABLE_ENGINE=OFF` (building portable core modules, `jumpup_platform_core`, `jumpup_ui`, `jumpup` daemon CLI, and `jumpup_unit_tests` **without** `Boost` or `libtorrent-rasterbar`), while `build-macos-engine` / `macos-clang-engine` configure `-DJUMPUP_ENABLE_ENGINE=ON` using Homebrew `libtorrent-rasterbar`, `boost`, and `openssl@3`.
  - `MPTCP` (`IPPROTO_MPTCP`) is **unsupported** on macOS (`mptcp_supported=false`).
  - **Host Test Status:** macOS live builds and runtime execution are **`NOT TESTED`** on the Arch Linux host.
