<#
.SYNOPSIS
    JumpUp Windows Production Consumer Verification Kit.

.DESCRIPTION
    Reproducible verification script for native Windows 10/11 machines.
    Covers toolchain checks, CMake preset configure/build/CTest, CPack ZIP/NSIS
    packaging and DLL bundling inspection, live daemon + Web UI smoke checks,
    and optional elevated WFP / multi-WAN IP_UNICAST_IF hardware checks.

    Follows JumpUp RULES.md: any check not executed on native hardware is
    explicitly reported as NOT TESTED and never fabricated as PASS.
#>
[CmdletBinding()]
param(
    [string]$BuildPreset = "windows-msvc-engine",
    [switch]$SkipBuild,
    [switch]$SkipPack,
    [switch]$RunElevatedChecks,
    [switch]$RunMultiWanLive,
    [string]$DownloadTorrentPath = "",
    [string]$MagnetUri = "",
    [int]$MultiWanDurationSec = 45,
    [switch]$KeepTemp
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$RepoRoot = (Resolve-Path (Join-Path $ScriptDir "..\..")).Path
$BuildDir = Join-Path $RepoRoot ("build\" + $BuildPreset)

$Results = [System.Collections.Generic.List[pscustomobject]]::new()
$FailCount = 0

function Add-CheckResult {
    param(
        [string]$Check,
        [ValidateSet("PASS", "FAIL", "NOT TESTED")]
        [string]$Status,
        [string]$Details
    )
    $script:Results.Add([pscustomobject]@{
        Check   = $Check
        Status  = $Status
        Details = $Details
    })
    if ($Status -eq "FAIL") {
        $script:FailCount++
    }
    $prefix = switch ($Status) {
        "PASS"       { "[PASS]" }
        "FAIL"       { "[FAIL]" }
        "NOT TESTED" { "[NOT TESTED]" }
    }
    Write-Host ("{0} {1}: {2}" -f $prefix, $Check, $Details)
}

function Write-Section {
    param([string]$Title)
    Write-Host ""
    Write-Host ("=== {0} ===" -f $Title) -ForegroundColor Cyan
}

function Find-BinaryInBuild {
    param(
        [string]$Root,
        [string]$FileName
    )
    $candidates = @(
        (Join-Path $Root $FileName),
        (Join-Path $Root ("RelWithDebInfo\" + $FileName)),
        (Join-Path $Root ("Release\" + $FileName)),
        (Join-Path $Root ("Debug\" + $FileName))
    )
    foreach ($c in $candidates) {
        if (Test-Path -LiteralPath $c -PathType Leaf) {
            return (Resolve-Path -LiteralPath $c).Path
        }
    }
    $found = Get-ChildItem -Path $Root -Filter $FileName -File -Recurse -ErrorAction SilentlyContinue |
        Where-Object { $_.FullName -notmatch '\\_CPack_Packages\\' -and $_.FullName -notmatch '\\vcpkg_installed\\' } |
        Select-Object -First 1
    if ($found) {
        return $found.FullName
    }
    return $null
}

function Get-FreeTcpPort {
    $listener = [System.Net.Sockets.TcpListener]::new([System.Net.IPAddress]::Loopback, 0)
    $listener.Start()
    $port = ([System.Net.IPEndPoint]$listener.LocalEndpoint).Port
    $listener.Stop()
    return $port
}

function Invoke-HttpJson {
    param(
        [string]$Method,
        [string]$Url,
        [string]$HostHeader = "",
        [hashtable]$Headers = @{},
        [string]$Body = "",
        [int]$TimeoutSec = 5
    )
    $req = [System.Net.HttpWebRequest]::Create($Url)
    $req.Method = $Method
    $req.Timeout = $TimeoutSec * 1000
    $req.ReadWriteTimeout = $TimeoutSec * 1000
    $req.AllowAutoRedirect = $false
    if (-not [string]::IsNullOrEmpty($HostHeader)) {
        $req.Host = $HostHeader
    }
    foreach ($k in $Headers.Keys) {
        if ($k -ieq "Content-Type") {
            $req.ContentType = [string]$Headers[$k]
        } else {
            $req.Headers[$k] = [string]$Headers[$k]
        }
    }
    if (-not [string]::IsNullOrEmpty($Body)) {
        if ([string]::IsNullOrEmpty($req.ContentType)) {
            $req.ContentType = "application/json"
        }
        $bytes = [System.Text.Encoding]::UTF8.GetBytes($Body)
        $req.ContentLength = $bytes.Length
        $stream = $req.GetRequestStream()
        try {
            $stream.Write($bytes, 0, $bytes.Length)
        } finally {
            $stream.Dispose()
        }
    } elseif ($Method -eq "POST" -and [string]::IsNullOrEmpty($req.ContentType)) {
        $req.ContentLength = 0
    }

    try {
        $resp = [System.Net.HttpWebResponse]$req.GetResponse()
        try {
            $sr = [System.IO.StreamReader]::new($resp.GetResponseStream(), [System.Text.Encoding]::UTF8)
            try {
                $text = $sr.ReadToEnd()
            } finally {
                $sr.Dispose()
            }
            return [pscustomobject]@{
                StatusCode = [int]$resp.StatusCode
                Body       = $text
                Json       = ($text | ConvertFrom-Json)
            }
        } finally {
            $resp.Dispose()
        }
    } catch [System.Net.WebException] {
        $wresp = $_.Exception.Response
        if ($null -ne $wresp) {
            try {
                $httpResp = [System.Net.HttpWebResponse]$wresp
                $sr = [System.IO.StreamReader]::new($httpResp.GetResponseStream(), [System.Text.Encoding]::UTF8)
                try {
                    $errBody = $sr.ReadToEnd()
                } finally {
                    $sr.Dispose()
                }
                throw ("HTTP {0}: {1}" -f [int]$httpResp.StatusCode, $errBody)
            } finally {
                $wresp.Dispose()
            }
        }
        throw
    }
}

function Test-IsAdministrator {
    $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    $principal = [Security.Principal.WindowsPrincipal]::new($identity)
    return $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}

function Find-Makensis {
    $cmd = Get-Command makensis -ErrorAction SilentlyContinue
    if ($cmd) {
        return $cmd.Source
    }
    foreach ($cand in @(
        "C:\Program Files (x86)\NSIS\makensis.exe",
        "C:\Program Files\NSIS\makensis.exe"
    )) {
        if (Test-Path -LiteralPath $cand -PathType Leaf) {
            return $cand
        }
    }
    return $null
}

function Start-JumpUpDaemon {
    param(
        [string]$ExePath,
        [string]$ConfigPath,
        [int]$Port,
        [string]$WorkDir,
        [string]$Tag = "smoke"
    )
    $appDataDir = Join-Path $WorkDir ("appdata_" + $Tag)
    $localAppDataDir = Join-Path $WorkDir ("localappdata_" + $Tag)
    New-Item -ItemType Directory -Force -Path $appDataDir, $localAppDataDir | Out-Null

    $stdoutLog = Join-Path $WorkDir ("jumpup_" + $Tag + ".stdout.log")
    $stderrLog = Join-Path $WorkDir ("jumpup_" + $Tag + ".stderr.log")

    $psi = [System.Diagnostics.ProcessStartInfo]::new()
    $psi.FileName = $ExePath
    $psi.Arguments = ('--non-interactive --config "{0}" --ui-bind 127.0.0.1 --ui-port {1}' -f $ConfigPath, $Port)
    $psi.WorkingDirectory = (Split-Path -Parent $ExePath)
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow = $true
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.EnvironmentVariables["APPDATA"] = $appDataDir
    $psi.EnvironmentVariables["LOCALAPPDATA"] = $localAppDataDir
    $psi.EnvironmentVariables.Remove("XDG_RUNTIME_DIR")

    $proc = [System.Diagnostics.Process]::Start($psi)
    $outTask = $proc.StandardOutput.ReadToEndAsync()
    $errTask = $proc.StandardError.ReadToEndAsync()

    $baseUrl = "http://127.0.0.1:$Port"
    $ready = $false
    for ($i = 0; $i -lt 150; $i++) {
        if ($proc.HasExited) {
            break
        }
        try {
            $res = Invoke-HttpJson -Method "GET" -Url "$baseUrl/api/v1/auth/status" -TimeoutSec 2
            if ($res.StatusCode -eq 200) {
                $ready = $true
                break
            }
        } catch {
        }
        Start-Sleep -Milliseconds 100
    }

    return [pscustomobject]@{
        Process         = $proc
        OutTask         = $outTask
        ErrTask         = $errTask
        StdoutLog       = $stdoutLog
        StderrLog       = $stderrLog
        Ready           = $ready
        BaseUrl         = $baseUrl
        Port            = $Port
        AppDataDir      = $appDataDir
        LocalAppDataDir = $localAppDataDir
        ConfigDir       = (Split-Path -Parent $ConfigPath)
    }
}

function Stop-JumpUpDaemon {
    param(
        $Handle,
        [string]$LocalToken = ""
    )
    if ($null -eq $Handle -or $null -eq $Handle.Process) {
        return
    }
    $proc = $Handle.Process
    try {
        if (-not $proc.HasExited -and $Handle.Ready) {
            try {
                $hdrs = @{ "Content-Type" = "application/json" }
                if (-not [string]::IsNullOrEmpty($LocalToken)) {
                    $hdrs["X-JumpUp-Local-Token"] = $LocalToken
                }
                [void](Invoke-HttpJson -Method "POST" -Url ($Handle.BaseUrl + "/api/v1/system/shutdown") -Headers $hdrs -Body "{}" -TimeoutSec 3)
            } catch {
            }
            $null = $proc.WaitForExit(10000)
        }
        if (-not $proc.HasExited) {
            $proc.Kill()
            $null = $proc.WaitForExit(5000)
        }
    } finally {
        try {
            if ($Handle.OutTask.Wait(2000)) {
                Set-Content -LiteralPath $Handle.StdoutLog -Value $Handle.OutTask.Result -Encoding UTF8
            }
        } catch {}
        try {
            if ($Handle.ErrTask.Wait(2000)) {
                Set-Content -LiteralPath $Handle.StderrLog -Value $Handle.ErrTask.Result -Encoding UTF8
            }
        } catch {}
    }
}

$WorkRoot = Join-Path ([System.IO.Path]::GetTempPath()) ("jumpup-win-verify-" + [System.Guid]::NewGuid().ToString("N").Substring(0, 8))
New-Item -ItemType Directory -Force -Path $WorkRoot | Out-Null

try {
    # =========================================================================
    # 1. Toolchain & Dependency Check
    # =========================================================================
    Write-Section "1. Toolchain & Dependency Check"

    $cmakeCmd = Get-Command cmake -ErrorAction SilentlyContinue
    if ($cmakeCmd) {
        $cmakeVer = (& cmake --version | Select-Object -First 1)
        Add-CheckResult "Toolchain: cmake" "PASS" "$cmakeVer ($($cmakeCmd.Source))"
    } else {
        Add-CheckResult "Toolchain: cmake" "FAIL" "cmake not found in PATH"
    }

    $ninjaCmd = Get-Command ninja -ErrorAction SilentlyContinue
    $msbuildCmd = Get-Command msbuild -ErrorAction SilentlyContinue
    if ($ninjaCmd) {
        Add-CheckResult "Toolchain: build tool" "PASS" "ninja $(& ninja --version) ($($ninjaCmd.Source))"
    } elseif ($msbuildCmd) {
        Add-CheckResult "Toolchain: build tool" "PASS" "msbuild ($($msbuildCmd.Source))"
    } else {
        Add-CheckResult "Toolchain: build tool" "FAIL" "Neither ninja nor msbuild found in PATH"
    }

    $clCmd = Get-Command cl -ErrorAction SilentlyContinue
    if ($clCmd) {
        Add-CheckResult "Toolchain: MSVC cl.exe" "PASS" $clCmd.Source
    } elseif (-not $SkipBuild -and $BuildPreset -match "msvc") {
        Add-CheckResult "Toolchain: MSVC cl.exe" "FAIL" "cl.exe not found in PATH (run from Developer PowerShell for VS 2022 or run vcvars64.bat)"
    } else {
        Add-CheckResult "Toolchain: MSVC cl.exe" "NOT TESTED" "cl.exe not in PATH (skipped due to -SkipBuild or non-MSVC preset)"
    }

    if ($BuildPreset -eq "windows-msvc-engine") {
        if ([string]::IsNullOrEmpty($env:VCPKG_ROOT) -and -not [string]::IsNullOrEmpty($env:VCPKG_INSTALLATION_ROOT)) {
            $env:VCPKG_ROOT = $env:VCPKG_INSTALLATION_ROOT
        }
        if ([string]::IsNullOrEmpty($env:VCPKG_ROOT)) {
            $vcpkgCmd = Get-Command vcpkg -ErrorAction SilentlyContinue
            if ($vcpkgCmd) {
                $env:VCPKG_ROOT = Split-Path -Parent $vcpkgCmd.Source
            }
        }
        if (-not [string]::IsNullOrEmpty($env:VCPKG_ROOT) -and (Test-Path (Join-Path $env:VCPKG_ROOT "scripts\buildsystems\vcpkg.cmake"))) {
            Add-CheckResult "Dependency: vcpkg toolchain" "PASS" "VCPKG_ROOT=$($env:VCPKG_ROOT)"
        } elseif (-not $SkipBuild) {
            Add-CheckResult "Dependency: vcpkg toolchain" "FAIL" "VCPKG_ROOT is not set or scripts\buildsystems\vcpkg.cmake missing"
        } else {
            Add-CheckResult "Dependency: vcpkg toolchain" "NOT TESTED" "VCPKG_ROOT unset (-SkipBuild)"
        }
    }

    $makensisExe = Find-Makensis
    if ($makensisExe) {
        $nsisDir = Split-Path -Parent $makensisExe
        if ($env:PATH -notlike "*$nsisDir*") {
            $env:PATH = "$nsisDir;$env:PATH"
        }
        Add-CheckResult "Packaging: NSIS makensis" "PASS" $makensisExe
    } else {
        Add-CheckResult "Packaging: NSIS makensis" "NOT TESTED" "makensis.exe not found (NSIS .exe installer check will be skipped)"
    }

    $wixCmd = Get-Command wix -ErrorAction SilentlyContinue
    if (-not $wixCmd) {
        $wixCmd = Get-Command candle -ErrorAction SilentlyContinue
    }
    if ($wixCmd) {
        Add-CheckResult "Packaging: WiX Toolset (optional)" "PASS" $wixCmd.Source
    } else {
        Add-CheckResult "Packaging: WiX Toolset (optional)" "NOT TESTED" "wix/candle not installed (optional; default Windows generators are ZIP;NSIS)"
    }

    # =========================================================================
    # 2. Configure, Build, & CTest
    # =========================================================================
    Write-Section "2. Configure, Build & CTest ($BuildPreset)"

    if (-not $SkipBuild) {
        if ($FailCount -gt 0) {
            Add-CheckResult "Configure/Build ($BuildPreset)" "FAIL" "Aborted due to missing required toolchain prerequisites"
        } else {
            Push-Location $RepoRoot
            try {
                Write-Host "Running: cmake --preset $BuildPreset"
                & cmake --preset $BuildPreset
                if ($LASTEXITCODE -ne 0) {
                    throw "cmake --preset $BuildPreset failed with exit code $LASTEXITCODE"
                }
                Add-CheckResult "CMake Configure ($BuildPreset)" "PASS" "Configured $BuildDir"

                Write-Host "Running: cmake --build --preset $BuildPreset"
                & cmake --build --preset $BuildPreset
                if ($LASTEXITCODE -ne 0) {
                    throw "cmake --build --preset $BuildPreset failed with exit code $LASTEXITCODE"
                }
                Add-CheckResult "CMake Build ($BuildPreset)" "PASS" "Built $BuildPreset"

                Write-Host "Running: ctest --test-dir $BuildDir --output-on-failure"
                & ctest --test-dir $BuildDir --output-on-failure
                if ($LASTEXITCODE -ne 0) {
                    throw "ctest failed with exit code $LASTEXITCODE"
                }
                Add-CheckResult "CTest Suite ($BuildPreset)" "PASS" "All CTest targets passed"
            } catch {
                Add-CheckResult "Build/CTest ($BuildPreset)" "FAIL" $_.Exception.Message
            } finally {
                Pop-Location
            }
        }
    } else {
        Add-CheckResult "Build/CTest ($BuildPreset)" "NOT TESTED" "Skipped via -SkipBuild"
    }

    $vcpkgBinDir = Join-Path $BuildDir "vcpkg_installed\x64-windows\bin"
    if (Test-Path -LiteralPath $vcpkgBinDir) {
        $env:PATH = "$vcpkgBinDir;$env:PATH"
    }

    $JumpUpExe = Find-BinaryInBuild -Root $BuildDir -FileName "jumpup.exe"
    $JumpUpLaunchExe = Find-BinaryInBuild -Root $BuildDir -FileName "jumpup-launch.exe"

    if ($JumpUpExe) {
        $verOut = (& $JumpUpExe --version | Out-String).Trim()
        if ($LASTEXITCODE -eq 0 -and $verOut -match "jumpup") {
            Add-CheckResult "Binary CLI: jumpup.exe --version" "PASS" "$verOut ($JumpUpExe)"
        } else {
            Add-CheckResult "Binary CLI: jumpup.exe --version" "FAIL" "Unexpected exit ($LASTEXITCODE) or output: $verOut"
        }
        $null = & $JumpUpExe --help
        if ($LASTEXITCODE -eq 0) {
            Add-CheckResult "Binary CLI: jumpup.exe --help" "PASS" "Exit code 0"
        } else {
            Add-CheckResult "Binary CLI: jumpup.exe --help" "FAIL" "Exit code $LASTEXITCODE"
        }
    } else {
        Add-CheckResult "Binary discovery: jumpup.exe" "FAIL" "jumpup.exe not found under $BuildDir"
    }

    if ($JumpUpLaunchExe) {
        Add-CheckResult "Binary discovery: jumpup-launch.exe" "PASS" $JumpUpLaunchExe
    } else {
        Add-CheckResult "Binary discovery: jumpup-launch.exe" "FAIL" "jumpup-launch.exe not found under $BuildDir"
    }

    # =========================================================================
    # 3. Packaging Check (CPack ZIP;NSIS + DLL Bundling)
    # =========================================================================
    Write-Section "3. CPack Packaging & DLL Bundling"

    if (-not $SkipPack -and (Test-Path (Join-Path $BuildDir "CPackConfig.cmake"))) {
        $DistDir = Join-Path $WorkRoot "dist"
        New-Item -ItemType Directory -Force -Path $DistDir | Out-Null
        $generators = if ($makensisExe) { "ZIP;NSIS" } else { "ZIP" }

        try {
            & cpack --config (Join-Path $BuildDir "CPackConfig.cmake") -G $generators -B $DistDir
            if ($LASTEXITCODE -ne 0) {
                throw "cpack -G $generators failed with exit code $LASTEXITCODE"
            }

            $zipPkg = Get-ChildItem -Path $DistDir -Filter "*.zip" | Select-Object -First 1
            if ($null -eq $zipPkg) {
                Add-CheckResult "CPack ZIP Archive" "FAIL" "No .zip generated in $DistDir"
            } else {
                $ExtractDir = Join-Path $WorkRoot "zip-extract"
                Expand-Archive -Path $zipPkg.FullName -DestinationPath $ExtractDir -Force
                $TopDir = Get-ChildItem -Path $ExtractDir -Directory | Select-Object -First 1
                $PkgRoot = if ($TopDir) { $TopDir.FullName } else { $ExtractDir }

                $pkgDaemon = Join-Path $PkgRoot "bin\jumpup.exe"
                $pkgLauncher = Join-Path $PkgRoot "bin\jumpup-launch.exe"
                $pkgInstallPs1 = Join-Path $PkgRoot "install-portable.ps1"
                $pkgIcon = Join-Path $PkgRoot "share\icons\jumpup.ico"
                $pkgLicense = Join-Path $PkgRoot "share\licenses\jumpup\LICENSE"

                $missing = @()
                foreach ($req in @($pkgDaemon, $pkgLauncher, $pkgInstallPs1, $pkgIcon, $pkgLicense)) {
                    if (-not (Test-Path -LiteralPath $req -PathType Leaf)) {
                        $missing += $req
                    }
                }
                if ($BuildPreset -match "engine") {
                    $ltDll = Get-ChildItem -Path (Join-Path $PkgRoot "bin") -Filter "*torrent-rasterbar*.dll" -ErrorAction SilentlyContinue | Select-Object -First 1
                    if (-not $ltDll) {
                        $missing += "bin\torrent-rasterbar.dll"
                    }
                }
                if ($missing.Count -gt 0) {
                    Add-CheckResult "CPack ZIP Layout & DLL Bundling" "FAIL" ("Missing in $($zipPkg.Name): " + ($missing -join ", "))
                } else {
                    $dllNames = (Get-ChildItem -Path (Join-Path $PkgRoot "bin") -Filter "*.dll" -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Name) -join ", "
                    Add-CheckResult "CPack ZIP Layout & DLL Bundling" "PASS" "$($zipPkg.Name) contains jumpup.exe, jumpup-launch.exe, install-portable.ps1, DLLs: [$dllNames]"

                    $savedPath = $env:PATH
                    try {
                        $normalizedVcpkgBin = $vcpkgBinDir.TrimEnd('\', '/')
                        $filteredPath = @(
                            $savedPath -split ';' | Where-Object {
                                -not [string]::IsNullOrWhiteSpace($_) -and
                                -not [string]::Equals($_.TrimEnd('\', '/'), $normalizedVcpkgBin, [System.StringComparison]::OrdinalIgnoreCase)
                            }
                        ) -join ';'
                        $env:PATH = $filteredPath
                        $verPkg = (& $pkgDaemon --version | Out-String).Trim()
                    } finally {
                        $env:PATH = $savedPath
                    }
                    if ($LASTEXITCODE -eq 0 -and $verPkg -match "jumpup") {
                        Add-CheckResult "Packaged ZIP jumpup.exe execution" "PASS" "$verPkg (standalone without build PATH)"
                    } else {
                        Add-CheckResult "Packaged ZIP jumpup.exe execution" "FAIL" "Failed to run packaged jumpup.exe (missing DLL or exit $LASTEXITCODE)"
                    }

                    & $pkgInstallPs1 -WhatIf | Out-Null
                    if ($LASTEXITCODE -eq 0) {
                        Add-CheckResult "Portable installer script (-WhatIf)" "PASS" "install-portable.ps1 -WhatIf succeeded"
                    } else {
                        Add-CheckResult "Portable installer script (-WhatIf)" "FAIL" "install-portable.ps1 -WhatIf exited with $LASTEXITCODE"
                    }
                }
            }

            if ($makensisExe) {
                $exePkg = Get-ChildItem -Path $DistDir -Filter "*.exe" | Select-Object -First 1
                if ($exePkg -and $exePkg.Length -gt 0) {
                    Add-CheckResult "CPack NSIS Installer (.exe)" "PASS" "$($exePkg.Name) ($([Math]::Round($exePkg.Length / 1MB, 2)) MiB) generated"
                } else {
                    Add-CheckResult "CPack NSIS Installer (.exe)" "FAIL" "No .exe installer generated by CPack NSIS"
                }
                Add-CheckResult "Interactive NSIS GUI Install/Uninstall" "NOT TESTED" "Requires manual interactive installer execution on Windows desktop"
            } else {
                Add-CheckResult "CPack NSIS Installer (.exe)" "NOT TESTED" "makensis.exe unavailable"
            }
        } catch {
            Add-CheckResult "CPack Packaging" "FAIL" $_.Exception.Message
        }
    } else {
        Add-CheckResult "CPack Packaging" "NOT TESTED" "Skipped via -SkipPack or CPackConfig.cmake missing"
    }

    # =========================================================================
    # 4. Live Local Daemon + Web UI Smoke Test
    # =========================================================================
    Write-Section "4. Live Local Daemon + Web UI Smoke Test"

    if ($JumpUpExe) {
        $SmokeDownloads = Join-Path $WorkRoot "downloads_smoke"
        New-Item -ItemType Directory -Force -Path $SmokeDownloads | Out-Null
        $SmokeCfgPath = Join-Path $WorkRoot "config.toml"
        $escapedDownloads = $SmokeDownloads.Replace("\", "\\")
        @"
[general]
save_dir = "$escapedDownloads"
onboarding_completed = true
log_level = "info"

[ui]
bind = "127.0.0.1"
port = 8080
enable_tray = false
"@ | Set-Content -LiteralPath $SmokeCfgPath -Encoding UTF8

        $port = Get-FreeTcpPort
        $daemon = Start-JumpUpDaemon -ExePath $JumpUpExe -ConfigPath $SmokeCfgPath -Port $port -WorkDir $WorkRoot -Tag "smoke"
        $localToken = ""
        try {
            if (-not $daemon.Ready) {
                $errTail = ""
                if (Test-Path $daemon.StderrLog) {
                    $errTail = (Get-Content $daemon.StderrLog -Tail 20) -join " | "
                }
                Add-CheckResult "Live Daemon Startup" "FAIL" "Daemon failed to respond on $($daemon.BaseUrl)/api/v1/auth/status ($errTail)"
            } else {
                Add-CheckResult "Live Daemon Startup" "PASS" "Listening on $($daemon.BaseUrl)"

                # Check local.token
                $tokenCandidates = @(
                    (Join-Path $daemon.ConfigDir "local.token"),
                    (Join-Path $daemon.AppDataDir "jumpup\local.token"),
                    (Join-Path $daemon.LocalAppDataDir "jumpup\local.token")
                )
                $tokenFile = $tokenCandidates | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } | Select-Object -First 1
                if ($tokenFile) {
                    $localToken = (Get-Content -LiteralPath $tokenFile -Raw).Trim()
                }
                if ($localToken.Length -ge 16) {
                    Add-CheckResult "Token File: local.token" "PASS" "Generated at $tokenFile ($($localToken.Length) chars)"
                } else {
                    Add-CheckResult "Token File: local.token" "FAIL" "local.token not found or empty in config/APPDATA candidates"
                }

                # Host: jumpup.localhost:<port> check
                try {
                    $hostRes = Invoke-HttpJson -Method "GET" -Url ($daemon.BaseUrl + "/api/v1/auth/status") -HostHeader ("jumpup.localhost:" + $port)
                    if ($hostRes.StatusCode -eq 200 -and $null -ne $hostRes.Json.auth_required) {
                        Add-CheckResult "Web UI Host Validation (jumpup.localhost)" "PASS" "HTTP 200 for Host: jumpup.localhost:$port"
                    } else {
                        Add-CheckResult "Web UI Host Validation (jumpup.localhost)" "FAIL" "Unexpected response status=$($hostRes.StatusCode)"
                    }
                } catch {
                    Add-CheckResult "Web UI Host Validation (jumpup.localhost)" "FAIL" $_.Exception.Message
                }

                # /api/v1/status capabilities check
                try {
                    $stRes = Invoke-HttpJson -Method "GET" -Url ($daemon.BaseUrl + "/api/v1/status") -HostHeader ("jumpup.localhost:" + $port)
                    $caps = $stRes.Json.capabilities
                    if ($stRes.Json.platform -eq "windows" -and $caps.socket_bind_supported -eq $true -and $caps.pbr_supported -eq $false) {
                        Add-CheckResult "Platform Capabilities (/api/v1/status)" "PASS" "platform=windows, socket_bind_supported=true, pbr_supported=false, has_elevation=$($caps.has_elevation)"
                    } else {
                        Add-CheckResult "Platform Capabilities (/api/v1/status)" "FAIL" "Unexpected platform/capabilities: $($stRes.Body)"
                    }
                } catch {
                    Add-CheckResult "Platform Capabilities (/api/v1/status)" "FAIL" $_.Exception.Message
                }

                # /api/v1/fs/browse?path=__drives__
                try {
                    $brRes = Invoke-HttpJson -Method "GET" -Url ($daemon.BaseUrl + "/api/v1/fs/browse?path=__drives__") -HostHeader ("jumpup.localhost:" + $port)
                    $dirs = @($brRes.Json.directories | ForEach-Object { $_.path })
                    $hasDrive = ($dirs | Where-Object { $_ -match '^[A-Za-z]:\\$' }).Count -gt 0
                    if ($brRes.Json.current_path -eq "__drives__" -and $hasDrive -and ($brRes.Json.native_picker_available -is [bool])) {
                        Add-CheckResult "Folder Browser (__drives__ & native_picker_available)" "PASS" ("Drives=[{0}], native_picker_available={1}" -f ($dirs -join ", "), $brRes.Json.native_picker_available)
                    } else {
                        Add-CheckResult "Folder Browser (__drives__ & native_picker_available)" "FAIL" "Unexpected __drives__ payload: $($brRes.Body)"
                    }
                } catch {
                    Add-CheckResult "Folder Browser (__drives__ & native_picker_available)" "FAIL" $_.Exception.Message
                }

                # /api/v1/interfaces
                try {
                    $ifRes = Invoke-HttpJson -Method "GET" -Url ($daemon.BaseUrl + "/api/v1/interfaces") -HostHeader ("jumpup.localhost:" + $port)
                    $ifaces = @($ifRes.Json.interfaces)
                    $nonLoop = @($ifaces | Where-Object { $_.type -ne "loopback" })
                    $badGuid = @($nonLoop | Where-Object { $_.native_id -notmatch '^\{[0-9A-Fa-f-]{36}\}$' })
                    if ($ifaces.Count -gt 0 -and $badGuid.Count -eq 0) {
                        $summaryList = ($nonLoop | ForEach-Object { "$($_.ifname)=$($_.native_id) [$($_.state)]" }) -join "; "
                        Add-CheckResult "Interface Discovery (/api/v1/interfaces)" "PASS" ("Found $($ifaces.Count) interfaces; non-loopback: $summaryList")
                    } elseif ($ifaces.Count -eq 0) {
                        Add-CheckResult "Interface Discovery (/api/v1/interfaces)" "FAIL" "No interfaces returned"
                    } else {
                        Add-CheckResult "Interface Discovery (/api/v1/interfaces)" "FAIL" "Non-loopback adapter missing {GUID} native_id"
                    }
                } catch {
                    Add-CheckResult "Interface Discovery (/api/v1/interfaces)" "FAIL" $_.Exception.Message
                }
            }
        } finally {
            Stop-JumpUpDaemon -Handle $daemon -LocalToken $localToken
        }

        if ($daemon.Ready) {
            if ($daemon.Process.HasExited -and $daemon.Process.ExitCode -eq 0) {
                if ($tokenFile -and (Test-Path -LiteralPath $tokenFile)) {
                    Add-CheckResult "Clean Shutdown & Token Cleanup" "FAIL" "local.token remained on disk after exit: $tokenFile"
                } else {
                    Add-CheckResult "Clean Shutdown & Token Cleanup" "PASS" "Exited cleanly (code 0) and removed local.token"
                }
            } else {
                Add-CheckResult "Clean Shutdown & Token Cleanup" "FAIL" "Daemon exit code=$($daemon.Process.ExitCode)"
            }
        }
    } else {
        Add-CheckResult "Live Daemon + Web UI Smoke Test" "NOT TESTED" "jumpup.exe binary unavailable"
    }

    # =========================================================================
    # 5. Optional Elevated WFP / Route & Live Multi-WAN Checks
    # =========================================================================
    Write-Section "5. Optional Elevated & Multi-WAN Hardware Checks"

    if ($RunElevatedChecks) {
        if (-not (Test-IsAdministrator)) {
            Add-CheckResult "Elevated WFP & Route Controller Check" "FAIL" "-RunElevatedChecks requires an elevated Administrator PowerShell session"
        } elseif (-not $JumpUpExe) {
            Add-CheckResult "Elevated WFP & Route Controller Check" "FAIL" "jumpup.exe binary unavailable"
        } else {
            $ElevDir = Join-Path $WorkRoot "elevated"
            $ElevDownloads = Join-Path $ElevDir "downloads"
            New-Item -ItemType Directory -Force -Path $ElevDownloads | Out-Null
            $ElevCfgPath = Join-Path $ElevDir "config.toml"
            $escapedElevDl = $ElevDownloads.Replace("\", "\\")
            @"
[general]
save_dir = "$escapedElevDl"
onboarding_completed = true
log_level = "info"

[ui]
bind = "127.0.0.1"
port = 8080
enable_tray = false
"@ | Set-Content -LiteralPath $ElevCfgPath -Encoding UTF8

            $elevPort = Get-FreeTcpPort
            $elevDaemon = Start-JumpUpDaemon -ExePath $JumpUpExe -ConfigPath $ElevCfgPath -Port $elevPort -WorkDir $WorkRoot -Tag "elevated"
            $elevToken = ""
            try {
                if (-not $elevDaemon.Ready) {
                    Add-CheckResult "Elevated Daemon Startup" "FAIL" "Elevated daemon did not start on $($elevDaemon.BaseUrl)"
                } else {
                    $tokPath = Join-Path $elevDir "local.token"
                    if (Test-Path $tokPath) {
                        $elevToken = (Get-Content -LiteralPath $tokPath -Raw).Trim()
                    }
                    $stRes = Invoke-HttpJson -Method "GET" -Url ($elevDaemon.BaseUrl + "/api/v1/status")
                    if ($stRes.Json.capabilities.has_elevation -ne $true) {
                        Add-CheckResult "Elevated Capability Detection" "FAIL" "has_elevation was false inside Administrator session"
                    } else {
                        Add-CheckResult "Elevated Capability Detection" "PASS" "capabilities.has_elevation = true"
                    }

                    $wfpActiveXml = Join-Path $ElevDir "wfp_active.xml"
                    $null = & netsh wfp show filters file="$wfpActiveXml"
                    if ($LASTEXITCODE -eq 0 -and (Test-Path $wfpActiveXml)) {
                        $wfpMatch = Select-String -Path $wfpActiveXml -Pattern "JumpUp Loopback Permit" -SimpleMatch -CaseSensitive -Quiet
                        if ($wfpMatch) {
                            Add-CheckResult "Elevated WFP Filter Creation" "PASS" "Found JumpUp WFP filters in netsh wfp show filters"
                        } else {
                            Add-CheckResult "Elevated WFP Filter Creation" "FAIL" "No JumpUp WFP filters found while elevated daemon ran (requires >=1 active WAN)"
                        }
                    } else {
                        Add-CheckResult "Elevated WFP Filter Creation" "FAIL" "netsh wfp show filters failed (exit $LASTEXITCODE)"
                    }
                }
            } finally {
                Stop-JumpUpDaemon -Handle $elevDaemon -LocalToken $elevToken
            }

            $wfpAfterXml = Join-Path $ElevDir "wfp_after.xml"
            $null = & netsh wfp show filters file="$wfpAfterXml"
            if ($LASTEXITCODE -eq 0 -and (Test-Path $wfpAfterXml)) {
                $stillPresent = Select-String -Path $wfpAfterXml -Pattern "JumpUp Loopback Permit" -SimpleMatch -CaseSensitive -Quiet
                if ($stillPresent) {
                    Add-CheckResult "Elevated WFP Filter Cleanup on Exit" "FAIL" "JumpUp WFP filters remained after daemon exit"
                } else {
                    Add-CheckResult "Elevated WFP Filter Cleanup on Exit" "PASS" "Dynamic WFP filters cleaned up on exit"
                }
            }
        }
    } else {
        Add-CheckResult "Elevated WFP & Route Controller Check" "NOT TESTED" "Pass -RunElevatedChecks from an Administrator PowerShell"
    }

    if ($RunMultiWanLive) {
        if (-not $JumpUpExe) {
            Add-CheckResult "Multi-WAN Live IP_UNICAST_IF Steering" "FAIL" "jumpup.exe binary unavailable"
        } else {
            $defaultRoutes = @(Get-NetRoute -AddressFamily IPv4 -DestinationPrefix "0.0.0.0/0" -ErrorAction SilentlyContinue |
                Where-Object { $_.NextHop -ne "0.0.0.0" } |
                Sort-Object -Property InterfaceIndex -Unique)
            if ($defaultRoutes.Count -lt 2) {
                Add-CheckResult "Multi-WAN Live IP_UNICAST_IF Steering" "NOT TESTED" ("Detected $($defaultRoutes.Count) IPv4 default-gateway adapter(s); >= 2 active WANs required")
            } elseif ([string]::IsNullOrEmpty($DownloadTorrentPath) -and [string]::IsNullOrEmpty($MagnetUri)) {
                Add-CheckResult "Multi-WAN Live IP_UNICAST_IF Steering" "NOT TESTED" "2+ WANs detected, but no -DownloadTorrentPath or -MagnetUri supplied"
            } else {
                $MwDir = Join-Path $WorkRoot "multiwan"
                $MwDownloads = Join-Path $MwDir "downloads"
                New-Item -ItemType Directory -Force -Path $MwDownloads | Out-Null
                $MwCfgPath = Join-Path $MwDir "config.toml"
                $escapedMwDl = $MwDownloads.Replace("\", "\\")
                @"
[general]
save_dir = "$escapedMwDl"
onboarding_completed = true
log_level = "info"

[ui]
bind = "127.0.0.1"
port = 8080
enable_tray = false
"@ | Set-Content -LiteralPath $MwCfgPath -Encoding UTF8

                $mwPort = Get-FreeTcpPort
                $mwDaemon = Start-JumpUpDaemon -ExePath $JumpUpExe -ConfigPath $MwCfgPath -Port $mwPort -WorkDir $WorkRoot -Tag "multiwan"
                $mwToken = ""
                try {
                    if (-not $mwDaemon.Ready) {
                        Add-CheckResult "Multi-WAN Live IP_UNICAST_IF Steering" "FAIL" "Daemon failed to start for multi-WAN test"
                    } else {
                        $tokPath = Join-Path $MwDir "local.token"
                        if (Test-Path $tokPath) {
                            $mwToken = (Get-Content -LiteralPath $tokPath -Raw).Trim()
                        }

                        $ifRes = Invoke-HttpJson -Method "GET" -Url ($mwDaemon.BaseUrl + "/api/v1/interfaces")
                        $eligibleWans = @($ifRes.Json.interfaces | Where-Object { $_.is_eligible_wan -eq $true -and $_.enabled -eq $true })
                        if ($eligibleWans.Count -lt 2) {
                            Add-CheckResult "Multi-WAN Live IP_UNICAST_IF Steering" "NOT TESTED" "JumpUp reported $($eligibleWans.Count) eligible enabled WAN(s); >= 2 needed"
                        } else {
                            $beforeBytes = @{}
                            foreach ($r in $defaultRoutes) {
                                $adapter = Get-NetAdapter -InterfaceIndex $r.InterfaceIndex -ErrorAction SilentlyContinue
                                if ($adapter) {
                                    $st = Get-NetAdapterStatistics -Name $adapter.Name -ErrorAction SilentlyContinue
                                    if ($st) {
                                        $beforeBytes[$adapter.Name] = [uint64]$st.ReceivedBytes
                                    }
                                }
                            }

                            $payloadObj = @{}
                            if (-not [string]::IsNullOrEmpty($DownloadTorrentPath)) {
                                $rawBytes = [System.IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $DownloadTorrentPath).Path)
                                $payloadObj["torrent_base64"] = [Convert]::ToBase64String($rawBytes)
                            } else {
                                $payloadObj["magnet_uri"] = $MagnetUri
                            }
                            $payloadJson = $payloadObj | ConvertTo-Json -Compress
                            $hdrs = @{ "Content-Type" = "application/json" }
                            if (-not [string]::IsNullOrEmpty($mwToken)) {
                                $hdrs["X-JumpUp-Local-Token"] = $mwToken
                            }
                            $addRes = Invoke-HttpJson -Method "POST" -Url ($mwDaemon.BaseUrl + "/api/v1/torrents") -Headers $hdrs -Body $payloadJson -TimeoutSec 15
                            if ($addRes.StatusCode -lt 200 -or $addRes.StatusCode -ge 300) {
                                throw "Failed to add torrent: HTTP $($addRes.StatusCode)"
                            }

                            $observedLocalIps = [System.Collections.Generic.HashSet[string]]::new()
                            $deadline = (Get-Date).AddSeconds([Math]::Max(10, $MultiWanDurationSec))
                            while ((Get-Date) -lt $deadline) {
                                $conns = @(Get-NetTCPConnection -OwningProcess $mwDaemon.Process.Id -ErrorAction SilentlyContinue |
                                    Where-Object { $_.LocalAddress -ne "127.0.0.1" -and $_.LocalAddress -ne "::1" -and $_.LocalAddress -ne "0.0.0.0" -and $_.LocalAddress -ne "::" })
                                foreach ($c in $conns) {
                                    [void]$observedLocalIps.Add($c.LocalAddress)
                                }
                                Start-Sleep -Seconds 2
                            }

                            $activeAdaptersWithRx = @()
                            foreach ($name in $beforeBytes.Keys) {
                                $stNow = Get-NetAdapterStatistics -Name $name -ErrorAction SilentlyContinue
                                if ($stNow -and ([uint64]$stNow.ReceivedBytes -gt $beforeBytes[$name])) {
                                    $deltaKb = [Math]::Round(([uint64]$stNow.ReceivedBytes - $beforeBytes[$name]) / 1024.0, 1)
                                    $activeAdaptersWithRx += "${name} (+${deltaKb} KiB)"
                                }
                            }

                            if ($observedLocalIps.Count -ge 2 -and $activeAdaptersWithRx.Count -ge 2) {
                                Add-CheckResult "Multi-WAN Live IP_UNICAST_IF Steering" "PASS" ("Observed $($observedLocalIps.Count) distinct WAN local socket IPs [" + ($observedLocalIps -join ", ") + "]; Rx deltas: " + ($activeAdaptersWithRx -join ", "))
                            } else {
                                Add-CheckResult "Multi-WAN Live IP_UNICAST_IF Steering" "FAIL" ("Expected sockets & Rx on >=2 WANs; local IPs=[" + ($observedLocalIps -join ", ") + "], Rx=[" + ($activeAdaptersWithRx -join ", ") + "]")
                            }
                        }
                    }
                } catch {
                    Add-CheckResult "Multi-WAN Live IP_UNICAST_IF Steering" "FAIL" $_.Exception.Message
                } finally {
                    Stop-JumpUpDaemon -Handle $mwDaemon -LocalToken $mwToken
                }
            }
        }
    } else {
        Add-CheckResult "Multi-WAN Live IP_UNICAST_IF Steering" "NOT TESTED" "Pass -RunMultiWanLive -DownloadTorrentPath <iso.torrent> with 2+ active WAN adapters"
    }
} finally {
    if (-not $KeepTemp -and (Test-Path -LiteralPath $WorkRoot)) {
        Remove-Item -LiteralPath $WorkRoot -Recurse -Force -ErrorAction SilentlyContinue
    } elseif ($KeepTemp) {
        Write-Host ""
        Write-Host "Preserved temp artifacts at: $WorkRoot" -ForegroundColor Yellow
    }
}

Write-Section "Verification Summary"
$Results | Format-Table -AutoSize -Wrap

$passTotal = @($Results | Where-Object { $_.Status -eq "PASS" }).Count
$notTestedTotal = @($Results | Where-Object { $_.Status -eq "NOT TESTED" }).Count
Write-Host ("Totals: {0} PASS, {1} FAIL, {2} NOT TESTED" -f $passTotal, $FailCount, $notTestedTotal)

if ($FailCount -gt 0) {
    exit 1
}
exit 0
