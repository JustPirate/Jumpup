# JumpUp macOS Verification Kit

> **Truthfulness Notice (`RULES.md`):** This verification kit is authored for native macOS (`Darwin`) execution. Any steps not yet run on a real Mac remain **`NOT TESTED`** until executed locally or in macOS CI.

## Prerequisites (macOS 12+ / Apple Silicon or Intel)

1. **Xcode Command Line Tools** (AppleClang + SDK):
   ```bash
   xcode-select --install
   ```
2. **Homebrew Dependencies:**
   ```bash
   brew install cmake ninja pkg-config boost openssl@3 libtorrent-rasterbar tomlplusplus googletest
   ```
   *(For `Engine=OFF` testing with `--preset macos-clang`, only `cmake ninja tomlplusplus googletest` are required.)*

## Quick Start

From the repository root:

```bash
bash tests/macos/verify_macos.sh
```

### Common Options

| Flag | Default | Purpose |
|---|---|---|
| `--preset <name>` | `macos-clang-engine` | CMake preset (`macos-clang-engine` for `Engine=ON` via Homebrew, or `macos-clang` for `Engine=OFF`) |
| `--skip-build` | off | Reuse an existing `build/<preset>` directory |
| `--skip-pack` | off | Skip `cpack -G "DragNDrop;TGZ"` and `JumpUp.app` bundle validation |
| `--run-picker` | off | Exercise `POST /api/v1/fs/pick-dir` (`osascript` native folder dialog; requires macOS GUI session) |
| `--run-elevated` | off | Verify `sudo` + `--pf-uid $(id -u)` `pfctl -a com.apple/jumpup_antileak -sr` rule scoping and cleanup |
| `--run-multiwan` | off | Verify 2-WAN `en*` `IP_BOUND_IF` socket distribution and `netstat -ibn` counters |
| `--torrent <path>` | `""` | Official `.torrent` file (e.g. Ubuntu/Debian/Arch ISO) for `--run-multiwan` |
| `--magnet <uri>` | `""` | Magnet URI alternative for `--run-multiwan` |
| `--duration <sec>` | `45` | Observation window (seconds) for `--run-multiwan` |
| `--keep-temp` | off | Keep temporary logs and extracted `.app` bundle directory |

### Examples

```bash
# 1. Standard consumer build, CTest, JumpUp.app + .dmg/.tar.gz verification, and live UI smoke test:
bash tests/macos/verify_macos.sh

# 2. Include interactive native macOS folder picker check:
bash tests/macos/verify_macos.sh --skip-build --skip-pack --run-picker

# 3. Optional elevated pf anchor verification (run as normal user; script invokes sudo internally with --pf-uid):
bash tests/macos/verify_macos.sh --skip-build --skip-pack --run-elevated

# 4. Optional live 2-WAN download check (e.g. Wi-Fi en0 + USB Ethernet en7):
bash tests/macos/verify_macos.sh --skip-build --skip-pack --run-multiwan --torrent ~/Downloads/ubuntu.torrent
```

## What Each Stage Checks

1. **Toolchain & Homebrew:** Verifies `xcode-select -p`, `cmake`, `ninja`, `curl`, `python3`, `brew`, and required formulas (`libtorrent-rasterbar`, `boost`, `openssl@3`, `tomlplusplus`, `googletest`).
2. **Build & CTest:** Runs `cmake --preset <preset>`, `cmake --build --preset <preset>`, `ctest --output-on-failure`, and `jumpup --version` / `--help`.
3. **`JumpUp.app` Bundle & CPack:** Runs `cpack -G "DragNDrop;TGZ"`, inspects `JumpUp.app/Contents/MacOS/{jumpup-launch,jumpup}`, `Info.plist`, `Resources/jumpup.icns`, `Resources/org.jumpup.daemon.plist`, `Contents/Frameworks/*.dylib`, checks `otool -L` to ensure no unrewritten `/opt/homebrew/` or `/usr/local/` dependency paths remain, verifies `codesign --verify --deep --strict`, and mounts the `.dmg` to confirm `JumpUp.app` + `Applications` symlink.
4. **Live Daemon & Web UI Smoke Test:** Starts `jumpup --non-interactive` on an ephemeral port with a temporary config directory, polls `/api/v1/auth/status`, validates `local.token`, tests `Host: jumpup.localhost:<port>`, verifies `/api/v1/status` (`platform == "macos"`, `socket_bind_supported == true`, `pbr_supported == false`), checks `/api/v1/interfaces`, `/api/v1/fs/browse`, optional `/api/v1/fs/pick-dir`, and cleanly shuts down via `/api/v1/system/shutdown`.
5. **Optional Elevated `pf` & Multi-WAN Checks:** Explicitly reports **`NOT TESTED`** unless `--run-elevated` or `--run-multiwan` (with 2+ active `en*` WANs and `--torrent`/`--magnet`) are provided.

## Known Upstream `libtorrent` 2.1.3 macOS Limitation

On macOS, `libtorrent` 2.1.3's `bind_to_device.hpp` calls `setsockopt(IPPROTO_IP, IP_BOUND_IF)` unconditionally (which fails with `EINVAL` on IPv6 sockets) and falls back via `enum_net_interfaces()` (which can select link-local `fe80::` if unguarded). Accordingly, JumpUp emits BSD device IDs (`enX`) for macOS WANs with usable IPv4 (engaging `IP_BOUND_IF` for IPv4 TCP/uTP/DHT/trackers) and emits normalized global IPv6 literals for IPv6-only macOS WANs.

## Manual Desktop & GUI Checks (Run Interactively)

1. Drag `JumpUp.app` from the `.dmg` into `/Applications` and launch it; verify the menu bar status item (`NSStatusBar`) appears and `http://jumpup.localhost:8080/` opens in a standalone Chromium `--app=` window (or default browser).
2. Trigger a `magnet:` link in Safari/Chrome or open a `.torrent` file from Finder to confirm `jumpup-launch` receives the Apple Event (`application:openURLs:` / `application:openFiles:`) and forwards it to the running daemon.
