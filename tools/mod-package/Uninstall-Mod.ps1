# Copyright (c) 2026, i2kiselev
# BSD 3-Clause License: see LICENSE in the repository root.
# Removes the mod in this folder (manifest.json) from an FM4 Static Recomp launcher install and rebuilds the vanilla game.
#   powershell -NoProfile -ExecutionPolicy Bypass -File Uninstall-Mod.ps1 -LauncherFolder "D:\FM4"
[CmdletBinding()]
param(
    [string]$LauncherFolder
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'Mod.Common.ps1')

$launcher = Resolve-LauncherFolder $LauncherFolder
$paths = Get-InstallPaths $launcher
$script:ModLog = $paths.Log
Write-ModLog "$($Manifest.title): removing from $launcher (version $($paths.Version))"
if (-not (Test-Path -LiteralPath $paths.Installed)) {
    throw "The mod is not installed in version $($paths.Version) (no $($paths.Installed))."
}
Assert-NotRunning

Restore-Vanilla $paths
foreach ($file in $Manifest.files) {
    if (-not $file.base_sha256) { continue }
    if ((Get-NormalizedSha256 (Join-Path $paths.Source $file.path)) -ne $file.base_sha256) {
        throw "$($file.path) was put back but is not the $($Manifest.base_version) original. Run the launcher's setup again."
    }
}
# The record and backups stay until the vanilla game has built, so a failed run can be repeated.
if (-not (Invoke-InstallBuild $paths)) {
    throw "The vanilla game did not build. Run this again; if it fails again, run the launcher's setup again, and send $($paths.Log)."
}
Remove-Item -LiteralPath $paths.State -Recurse -Force
$headMotion = Join-Path $ModRoot 'head-motion\Uninstall-HeadMotion.ps1'
if (Test-Path -LiteralPath $headMotion) {
    Write-ModLog 'Putting the game''s own camera file back ...'
    & $headMotion -GameFolder $paths.Game
}
Write-ModLog 'Removed; the vanilla game is built. Settings the mod saved in graphics.toml are ignored by it.'
