# JumpUp Windows Verification Kit

> **Truthfulness Notice (`RULES.md`):** This verification kit is authored for native Windows 10/11 execution. Any steps not yet run on a real Windows machine remain **`NOT TESTED`** until executed locally or in Windows CI.

## Prerequisites (Windows 10 / 11 `x86_64`)

1. **Visual Studio 2022** with the **Desktop development with C++** workload (MSVC `cl.exe`, Windows 10/11 SDK).
2. **CMake >= 3.22** and **Ninja** (bundled with Visual Studio or installed via `winget install Kitware.CMake Ninja-build.Ninja`).
3. **vcpkg** with `VCPKG_ROOT` set (e.g., `C:\vcpkg`):
   ```powershell
   git clone https://github.com/microsoft/vcpkg.git C:\vcpkg
   C:\vcpkg\bootstrap-vcpkg.bat
   $env:VCPKG_ROOT = "C:\vcpkg"
   ```
   `vcpkg.json` declares `tomlplusplus` and `gtest` by default, plus the `engine` feature (`libtorrent` + `openssl`) activated automatically by the `windows-msvc-engine` CMake preset.
4. **NSIS (optional, required for `.exe` installer packaging):**
   ```powershell
   winget install NSIS.NSIS
   ```
   *(Ensure `C:\Program Files (x86)\NSIS` is on `PATH` or installed in the default location.)*

## Quick Start

Open **Developer PowerShell for VS 2022** (so `cl.exe` is in `PATH`) and run from the repository root:

```powershell
powershell -ExecutionPolicy Bypass -File tests\windows\verify_windows.ps1
```

### Common Options

| Parameter | Default | Purpose |
|---|---|---|
| `-BuildPreset <name>` | `windows-msvc-engine` | CMake preset (`windows-msvc-engine` for `Engine=ON` via `vcpkg`, or `windows-msvc` for `Engine=OFF`) |
| `-SkipBuild` | off | Reuse an existing `build\<BuildPreset>` directory without re-configuring/re-building |
| `-SkipPack` | off | Skip `cpack -G "ZIP;NSIS"` archive & DLL bundling validation |
| `-RunElevatedChecks` | off | Verify Administrator WFP filter (`netsh wfp show filters`) creation and dynamic cleanup on exit |
| `-RunMultiWanLive` | off | Verify live `IP_UNICAST_IF` `{GUID}` socket distribution across 2+ active WAN adapters |
| `-DownloadTorrentPath <path>` | `""` | Official `.torrent` file (e.g., Ubuntu/Debian/Arch ISO) used when `-RunMultiWanLive` is set |
| `-MagnetUri <uri>` | `""` | Magnet URI alternative when `-RunMultiWanLive` is set |
| `-MultiWanDurationSec <n>` | `45` | Observation window (seconds) for live multi-WAN socket & adapter Rx byte checks |
| `-KeepTemp` | off | Keep temporary logs, extracted ZIP archive, and test config directory after completion |

### Examples

```powershell
# 1. Full standard consumer build, CTest, ZIP/NSIS packaging, and live UI smoke test:
.\tests\windows\verify_windows.ps1

# 2. Optional Administrator WFP anti-leak & route-cleanup verification (run from elevated Admin PowerShell):
.\tests\windows\verify_windows.ps1 -SkipBuild -SkipPack -RunElevatedChecks

# 3. Optional real 2-WAN live ISO download verification (e.g. Wi-Fi + Ethernet / USB tether):
.\tests\windows\verify_windows.ps1 -SkipBuild -SkipPack -RunMultiWanLive -DownloadTorrentPath "$env:USERPROFILE\Downloads\ubuntu.torrent"
```

## What Each Stage Checks

1. **Toolchain & Dependencies:** Verifies `cmake`, `ninja`/`msbuild`, `cl.exe`, `VCPKG_ROOT`, and optional `makensis` / WiX.
2. **Build & CTest:** Runs `cmake --preset <BuildPreset>`, `cmake --build --preset <BuildPreset>`, `ctest --output-on-failure`, and `jumpup.exe --version` / `--help`.
3. **CPack Packaging & DLL Bundling:** Runs `cpack -G "ZIP;NSIS"` (or `ZIP` if NSIS is absent), extracts the portable `.zip`, verifies `bin\jumpup.exe`, `bin\jumpup-launch.exe`, `install-portable.ps1`, `share\icons\jumpup.ico`, `LICENSE`, and `bin\torrent-rasterbar.dll`, runs `jumpup.exe --version` from the standalone extracted archive, and dry-runs `install-portable.ps1 -WhatIf`.
4. **Live Daemon & Web UI Smoke Test:** Starts `jumpup.exe --non-interactive` on an ephemeral loopback port with a temporary config directory, waits for `/api/v1/auth/status`, validates `local.token`, tests `Host: jumpup.localhost:<port>`, verifies `GET /api/v1/status` (`platform == "windows"`, `socket_bind_supported == true`, `pbr_supported == false`), checks `GET /api/v1/fs/browse?path=__drives__` (`C:\` etc. and `native_picker_available`), checks `/api/v1/interfaces` `{GUID}` `native_id`s, and triggers `POST /api/v1/system/shutdown` cleanly.
5. **Optional Elevated / Multi-WAN Hardware Checks:** Explicitly reports **`NOT TESTED`** unless `-RunElevatedChecks` (Administrator) or `-RunMultiWanLive` (2+ active WANs + torrent/magnet) are requested and available.

## Manual Desktop & GUI Checks (Run Interactively)

The automated script does not click GUI dialogs or launch browsers. To verify consumer desktop integration manually:

1. Double-click `jumpup-launch.exe` (or install via the NSIS `.exe` / `install-portable.ps1`) and confirm the Web UI opens in an app window at `http://jumpup.localhost:8080/` and the system tray icon appears (`Open JumpUp`, `Pause All`/`Resume All`, `Quit`).
2. Click **Browse** -> **System Folder Dialog** in the Web UI to confirm the native Win32 `IFileOpenDialog` (`FOS_PICKFOLDERS`) opens and returns the selected folder.
3. Click a `magnet:` link in a browser or double-click a `.torrent` file to confirm `jumpup-launch.exe` forwards it to the running daemon.
