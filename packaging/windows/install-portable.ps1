[CmdletBinding(SupportsShouldProcess = $true)]
param(
    [switch]$DesktopShortcut,
    [switch]$SkipHandlers,
    [switch]$Uninstall
)

$ErrorActionPreference = "Stop"

function Resolve-PortableBinary {
    param([string]$Root)
    $candidates = @(
        (Join-Path $Root "bin\jumpup-launch.exe"),
        (Join-Path $Root "jumpup-launch.exe")
    )
    foreach ($c in $candidates) {
        if (Test-Path -LiteralPath $c -PathType Leaf) {
            return (Resolve-Path -LiteralPath $c).Path
        }
    }
    throw "Could not find jumpup-launch.exe under '$Root'."
}

function Resolve-PortableIcon {
    param([string]$Root, [string]$FallbackExe)
    $candidates = @(
        (Join-Path $Root "share\icons\jumpup.ico"),
        (Join-Path $Root "icons\jumpup.ico"),
        (Join-Path $Root "jumpup.ico")
    )
    foreach ($c in $candidates) {
        if (Test-Path -LiteralPath $c -PathType Leaf) {
            return (Resolve-Path -LiteralPath $c).Path
        }
    }
    return "$FallbackExe,0"
}

function Set-Shortcut {
    param(
        [string]$ShortcutPath,
        [string]$TargetPath,
        [string]$WorkingDirectory,
        [string]$IconLocation,
        [string]$Description
    )
    $shell = New-Object -ComObject WScript.Shell
    $sc = $shell.CreateShortcut($ShortcutPath)
    $sc.TargetPath = $TargetPath
    $sc.WorkingDirectory = $WorkingDirectory
    $sc.IconLocation = $IconLocation
    $sc.Description = $Description
    $sc.Save()
}

$StartMenuShortcut = Join-Path ([Environment]::GetFolderPath("Programs")) "JumpUp.lnk"
$DesktopShortcutPath = Join-Path ([Environment]::GetFolderPath("Desktop")) "JumpUp.lnk"

$MagnetKey = "HKCU:\Software\Classes\magnet"
$TorrentExtKey = "HKCU:\Software\Classes\.torrent"
$TorrentProgIdKey = "HKCU:\Software\Classes\JumpUp.Torrent"

if ($Uninstall) {
    foreach ($lnk in @($StartMenuShortcut, $DesktopShortcutPath)) {
        if (Test-Path -LiteralPath $lnk) {
            if ($PSCmdlet.ShouldProcess($lnk, "Remove shortcut")) {
                Remove-Item -LiteralPath $lnk -Force
            }
        }
    }
    foreach ($reg in @($MagnetKey, $TorrentProgIdKey)) {
        if (Test-Path -LiteralPath $reg) {
            if ($PSCmdlet.ShouldProcess($reg, "Remove registry handler")) {
                Remove-Item -LiteralPath $reg -Recurse -Force
            }
        }
    }
    if (Test-Path -LiteralPath $TorrentExtKey) {
        $cur = (Get-ItemProperty -LiteralPath $TorrentExtKey -ErrorAction SilentlyContinue)."(default)"
        if ($cur -eq "JumpUp.Torrent") {
            if ($PSCmdlet.ShouldProcess($TorrentExtKey, "Unregister .torrent default association")) {
                Remove-ItemProperty -LiteralPath $TorrentExtKey -Name "(default)" -ErrorAction SilentlyContinue
            }
        }
    }
    Write-Output "JumpUp portable shortcuts and user handlers removed."
    exit 0
}

$RootDir = $PSScriptRoot
$LauncherExe = Resolve-PortableBinary -Root $RootDir
$LauncherDir = Split-Path -Parent $LauncherExe
$IconLocation = Resolve-PortableIcon -Root $RootDir -FallbackExe $LauncherExe

if ($PSCmdlet.ShouldProcess($StartMenuShortcut, "Create Start Menu shortcut")) {
    $startMenuDir = Split-Path -Parent $StartMenuShortcut
    if (-not (Test-Path -LiteralPath $startMenuDir)) {
        New-Item -ItemType Directory -Path $startMenuDir -Force | Out-Null
    }
    Set-Shortcut -ShortcutPath $StartMenuShortcut `
                 -TargetPath $LauncherExe `
                 -WorkingDirectory $LauncherDir `
                 -IconLocation $IconLocation `
                 -Description "JumpUp Multi-WAN BitTorrent Client"
}

if ($DesktopShortcut) {
    if ($PSCmdlet.ShouldProcess($DesktopShortcutPath, "Create Desktop shortcut")) {
        Set-Shortcut -ShortcutPath $DesktopShortcutPath `
                     -TargetPath $LauncherExe `
                     -WorkingDirectory $LauncherDir `
                     -IconLocation $IconLocation `
                     -Description "JumpUp Multi-WAN BitTorrent Client"
    }
}

if (-not $SkipHandlers) {
    $OpenCmd = "`"$LauncherExe`" `"%1`""
    if ($PSCmdlet.ShouldProcess($MagnetKey, "Register HKCU magnet: URI handler")) {
        New-Item -Path $MagnetKey -Force | Out-Null
        Set-ItemProperty -LiteralPath $MagnetKey -Name "(default)" -Value "URL:Magnet Protocol"
        Set-ItemProperty -LiteralPath $MagnetKey -Name "URL Protocol" -Value ""
        New-Item -Path (Join-Path $MagnetKey "DefaultIcon") -Force | Out-Null
        Set-ItemProperty -LiteralPath (Join-Path $MagnetKey "DefaultIcon") -Name "(default)" -Value $IconLocation
        New-Item -Path (Join-Path $MagnetKey "shell\open\command") -Force | Out-Null
        Set-ItemProperty -LiteralPath (Join-Path $MagnetKey "shell\open\command") -Name "(default)" -Value $OpenCmd
    }

    if ($PSCmdlet.ShouldProcess($TorrentProgIdKey, "Register HKCU .torrent file association")) {
        New-Item -Path $TorrentProgIdKey -Force | Out-Null
        Set-ItemProperty -LiteralPath $TorrentProgIdKey -Name "(default)" -Value "BitTorrent Metadata File"
        New-Item -Path (Join-Path $TorrentProgIdKey "DefaultIcon") -Force | Out-Null
        Set-ItemProperty -LiteralPath (Join-Path $TorrentProgIdKey "DefaultIcon") -Name "(default)" -Value $IconLocation
        New-Item -Path (Join-Path $TorrentProgIdKey "shell\open\command") -Force | Out-Null
        Set-ItemProperty -LiteralPath (Join-Path $TorrentProgIdKey "shell\open\command") -Name "(default)" -Value $OpenCmd

        New-Item -Path $TorrentExtKey -Force | Out-Null
        Set-ItemProperty -LiteralPath $TorrentExtKey -Name "(default)" -Value "JumpUp.Torrent"
        Set-ItemProperty -LiteralPath $TorrentExtKey -Name "Content Type" -Value "application/x-bittorrent"
    }
}

Write-Output "JumpUp portable installation complete ($LauncherExe)."
