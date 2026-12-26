# JumpUp License, OpenSSL Linking Exception, and Third-Party Notices

## 1. JumpUp License & Component Boundary

JumpUp is licensed under the **GNU General Public License, version 2 only (`GPL-2.0-only`)** (see `LICENSE` for the full license text), with the following component boundary and OpenSSL linking exception:

1. **Privileged Network Helper (`jumpup-nethelper`, `jumpup_route`, `jumpup_route_cli`, `jumpup_platform_linux_fw`):**
   - Strictly licensed under **`GPL-2.0-only`** without modification.
   - Links `libnftables` (`GPL-2.0-only`) and `libmnl` (`LGPL-2.1-or-later`).
   - Contains **zero** `OpenSSL`, `libtorrent-rasterbar`, or `Boost` linkage.

2. **JumpUp Daemon (`jumpup`), Engine (`jumpup_engine`), Steer Shim (`libjumpup_steer.so`), and Non-`libnftables` Libraries — OpenSSL Linking Exception:**
   - The `jumpup` daemon communicates with `jumpup-nethelper` exclusively over IPC (`AF_UNIX` socket or `--stdio` pipe) and contains **zero** `libnftables` linkage or symbols.
   - **Additional Permission (OpenSSL Exception):** As a special exception granted by the JumpUp copyright holders, permission is granted to link all non-`libnftables` JumpUp source files and targets (`jumpup`, `jumpup_engine`, `jumpup_common`, `jumpup_platform_core`, `jumpup_platform_desktop`, `jumpup_config`, `jumpup_diag`, `jumpup_net_discover`, `jumpup_health_mon`, `jumpup_bw_meter`, `jumpup_peer_sched`, `jumpup_piece_sched*`, `jumpup_recovery_mgr`, `jumpup_verifier*`, `jumpup_mptcp`, `jumpup_stats`, `jumpup_ui`, `jumpup_steer*`, `jumpup_nethelper_client`) with the OpenSSL library (including OpenSSL 3.x under the Apache License 2.0, whether directly or transitively via `libtorrent-rasterbar`), and to distribute the resulting combined executables under `GPL-2.0-only` provided that the source code for all JumpUp components is made available under `GPL-2.0-only`.

---

## 2. Third-Party Libraries & Licenses

| Component | License | Where Used | Notes |
|---|---|---|---|
| **libtorrent-rasterbar** (`>= 2.0` / `2.1.x`) | BSD-3-Clause | `jumpup`, `jumpup_engine` | BitTorrent protocol engine |
| **OpenSSL** (`3.x`) | Apache-2.0 | Transitively via `libtorrent-rasterbar` (when `JUMPUP_ENABLE_ENGINE=ON`) | Covered by the OpenSSL Linking Exception above for `jumpup`; never linked by `jumpup-nethelper`, `jumpup_common`, `jumpup_stats`, or `jumpup_ui` |
| **Boost** (`>= 1.78`, headers / Asio / System) | BSL-1.0 | `jumpup`, `jumpup_engine` | Required via `LibtorrentRasterbar::torrent-rasterbar` (`find_dependency(Boost)`); `jumpup_stats` and `jumpup_ui` have zero Boost usage |
| **libmnl** | LGPL-2.1-or-later | `jumpup_platform_core`, `jumpup_route_core`, `jumpup-nethelper` | Linux `rtnetlink` socket messaging |
| **libnftables / libnftnl** | GPL-2.0-only | `jumpup_route`, `jumpup-nethelper`, `jumpup_route_cli` | Strictly isolated from `jumpup` |
| **toml++ (`tomlplusplus`)** | MIT | `jumpup_config` | TOML configuration parser/serializer |
| **systemd (`libsystemd` / `sd-bus`)** | LGPL-2.1-or-later | `jumpup_platform_desktop` (Linux SNI tray / D-Bus) | Optional on Linux desktop |
| **zlib** | Zlib | Transitively via `libtorrent-rasterbar` | Compression |
| **GoogleTest** *(test builds only)* | BSD-3-Clause | `tests/unit/*` | Not shipped in runtime packages |

---

## 3. Corresponding Source Availability (`GPL-2.0-only` §3)

Complete source code for JumpUp is hosted at:
- <https://github.com/JustPirate/Jumpup>

For binary releases that bundle third-party shared libraries (such as AppImage `--bundle-libs`, Windows `RUNTIME_DEPENDENCY_SET`, or macOS `fixup_bundle()`), release artifacts include corresponding JumpUp source archives and this notice document alongside the binaries. If you require corresponding source code for any bundled GPL/LGPL dependency distributed in a release bundle, it is archived with the corresponding release or provided on written request via the repository issue tracker.
