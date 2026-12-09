# Copyright (c) 2026, i2kiselev
# BSD 3-Clause License: see LICENSE in the repository root.
# Installs the mod in this folder (manifest.json) into an FM4 Static Recomp launcher install and rebuilds the game.
#   powershell -NoProfile -ExecutionPolicy Bypass -File Install-Mod.ps1 -LauncherFolder "D:\FM4"
[CmdletBinding()]
param(
    # The folder with FM4StaticRecompLauncher.exe (found by itself when the mod sits inside it).
    [string]$LauncherFolder
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'Mod.Common.ps1')

$launcher = Resolve-LauncherFolder $LauncherFolder
$paths = Get-InstallPaths $launcher
[void](New-Item -ItemType Directory -Force -Path (Split-Path $paths.Log -Parent))
$script:ModLog = $paths.Log
Write-ModLog "$($Manifest.title) $($Manifest.mod_version) for FM4 Static Recomp $($Manifest.base_version): installing into $launcher"

if ($paths.Version -ne $Manifest.base_version) {
    throw "The launcher's active version is $($paths.Version); this mod is for $($Manifest.base_version) only."
}
if (-not (Test-Path -LiteralPath (Join-Path $paths.Build 'fm4_static_recomp.exe'))) {
    throw "Version $($paths.Version) is not built yet: finish the launcher's setup first."
}
Assert-NotRunning

$discHash = (Get-FileHash -LiteralPath (Join-Path $paths.Game 'default.xex') -Algorithm SHA256).Hash
if ($Manifest.rev1_xex_sha256 -notcontains $discHash) {
    Write-ModLog 'WARNING: the game folder is not a Rev 1 disc. The mod builds, but its hooks are Rev 1 only and do nothing on 1.0.'
}

# Every file must be vanilla, already this mod's (a rerun after a failed build), or an earlier
# version of these mods' (installed over: the backup the earlier install kept is the original).
$installed = Test-Path -LiteralPath $paths.Installed
if ($installed) {
    $earlier = Get-Content -Raw -LiteralPath $paths.Installed | ConvertFrom-Json
    Write-ModLog "Installing over the mods installed before (version $($earlier.mod_version))."
}
foreach ($file in $Manifest.files) {
    $target = Join-Path $paths.Source $file.path
    $present = Test-Path -LiteralPath $target
    $current = if ($present) { Get-NormalizedSha256 $target } else { $null }
    if ($current -eq $file.mod_sha256) { continue }
    if ($file.base_sha256) {
        if ($current -eq $file.base_sha256) { continue }
        $saved = Join-Path $paths.Backup $file.path
        $earlierMod = $installed -and (Test-Path -LiteralPath $saved) -and
            ((Get-NormalizedSha256 $saved) -eq $file.base_sha256)
        if (-not $earlierMod) {
            throw "$($file.path) is not the $($Manifest.base_version) original (changed by another mod or by hand). Nothing was changed."
        }
    }
    elseif ($present -and -not $installed) {
        throw "$($file.path) already exists and is not this mod's. Nothing was changed."
    }
}

# Back up each original not backed up yet (all of them on a first install).
$backedUp = $false
foreach ($file in $Manifest.files) {
    if (-not $file.base_sha256) { continue }
    $saved = Join-Path $paths.Backup $file.path
    if (Test-Path -LiteralPath $saved) { continue }
    $target = Join-Path $paths.Source $file.path
    if ((Get-NormalizedSha256 $target) -ne $file.base_sha256) {
        throw "No original of $($file.path) to back up. Nothing was changed."
    }
    if (-not $backedUp) {
        Write-ModLog 'Backing up the files the mod replaces ...'
        $backedUp = $true
    }
    [void](New-Item -ItemType Directory -Force -Path (Split-Path $saved -Parent))
    Copy-Item -LiteralPath $target -Destination $saved -Force
}
Write-ModLog 'Copying the mod files ...'
foreach ($file in $Manifest.files) {
    $target = Join-Path $paths.Source $file.path
    [void](New-Item -ItemType Directory -Force -Path (Split-Path $target -Parent))
    Copy-Item -LiteralPath (Join-Path $ModRoot "files\$($file.path)") -Destination $target -Force
    Set-FreshTimestamp $target
    Write-ModLog "  $($file.path)"
}
[IO.File]::WriteAllText($paths.Installed, ([ordered]@{
    mod_version = $Manifest.mod_version
    base_version = $Manifest.base_version
    installed = (Get-Date).ToString('o')
} | ConvertTo-Json) + "`r`n")

if (-not (Invoke-InstallBuild $paths)) {
    Write-ModLog 'Putting the original files back and rebuilding the vanilla game ...'
    Restore-Vanilla $paths
    Remove-Item -LiteralPath $paths.State -Recurse -Force
    if (Invoke-InstallBuild $paths) {
        throw "The mod did not build; the vanilla game is back. Send $($paths.Log) and $(Join-Path $paths.Data 'logs\fm4-mod-build.log')."
    }
    throw "The mod did not build, and neither did the vanilla game afterwards. Run the launcher's setup again (or reinstall), and send $($paths.Log)."
}

# Data parts: mods that change game files rather than code (head motion: the camera file).
$headMotion = Join-Path $ModRoot 'head-motion\Install-HeadMotion.ps1'
if (Test-Path -LiteralPath $headMotion) {
    Write-ModLog 'Installing the head motion camera file ...'
    & $headMotion -GameFolder $paths.Game
}

Write-ModLog ''
Write-ModLog 'Installed. Start the game from the launcher as usual.'
foreach ($line in $Manifest.summary) { Write-ModLog "  $line" }
Write-ModLog 'A launcher update replaces the mod with the new vanilla version; README.txt has the details.'
