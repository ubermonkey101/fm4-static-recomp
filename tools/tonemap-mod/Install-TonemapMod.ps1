# Copyright (c) 2026, i2kiselev
# BSD 3-Clause License: see LICENSE in the repository root.
# Installs the tonemap mod into an FM4 Static Recomp launcher install and rebuilds the game.
#   powershell -NoProfile -ExecutionPolicy Bypass -File Install-TonemapMod.ps1 -LauncherFolder "D:\FM4"
[CmdletBinding()]
param(
    # The folder with FM4StaticRecompLauncher.exe (found by itself when the mod sits inside it).
    [string]$LauncherFolder
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'TonemapMod.Common.ps1')

$launcher = Resolve-LauncherFolder $LauncherFolder
$paths = Get-InstallPaths $launcher
[void](New-Item -ItemType Directory -Force -Path (Split-Path $paths.Log -Parent))
$script:ModLog = $paths.Log
Write-ModLog "Tonemap mod $($Manifest.mod_version) for FM4 Static Recomp $($Manifest.base_version): installing into $launcher"

if ($paths.Version -ne $Manifest.base_version) {
    throw "The launcher's active version is $($paths.Version); this mod is for $($Manifest.base_version) only."
}
if (-not (Test-Path -LiteralPath (Join-Path $paths.Build 'fm4_static_recomp.exe'))) {
    throw "Version $($paths.Version) is not built yet: finish the launcher's setup first."
}
Assert-NotRunning

$discHash = (Get-FileHash -LiteralPath (Join-Path $paths.Game 'default.xex') -Algorithm SHA256).Hash
if ($Manifest.rev1_xex_sha256 -notcontains $discHash) {
    Write-ModLog 'WARNING: the game folder is not a Rev 1 disc. The mod builds, but its hooks are Rev 1 only: EXPOSURE and F9/F10 do nothing on 1.0.'
}

# Every file must be vanilla (or already this mod's: a rerun after a failed build).
$installed = Test-Path -LiteralPath $paths.Installed
foreach ($file in $Manifest.files) {
    $target = Join-Path $paths.Source $file.path
    $present = Test-Path -LiteralPath $target
    $current = if ($present) { Get-NormalizedSha256 $target } else { $null }
    if ($current -eq $file.mod_sha256) { continue }
    if ($file.base_sha256) {
        if ($current -ne $file.base_sha256) {
            throw "$($file.path) is not the $($Manifest.base_version) original (changed by another mod or by hand). Nothing was changed."
        }
    }
    elseif ($present) {
        throw "$($file.path) already exists and is not this mod's. Nothing was changed."
    }
}

if (-not $installed) {
    Write-ModLog 'Backing up the files the mod replaces ...'
    foreach ($file in $Manifest.files) {
        if (-not $file.base_sha256) { continue }
        $saved = Join-Path $paths.Backup $file.path
        [void](New-Item -ItemType Directory -Force -Path (Split-Path $saved -Parent))
        Copy-Item -LiteralPath (Join-Path $paths.Source $file.path) -Destination $saved -Force
    }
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
        throw "The mod did not build; the vanilla game is back. Send $($paths.Log) and $(Join-Path $paths.Data 'logs\tonemap-mod-build.log')."
    }
    throw "The mod did not build, and neither did the vanilla game afterwards. Run the launcher's setup again (or reinstall), and send $($paths.Log)."
}

Write-ModLog ''
Write-ModLog 'Installed. Start the game from the launcher as usual.'
Write-ModLog '  F6: the GRAPHICS page, last row EXPOSURE (saved).'
Write-ModLog '  F9: the tonemap debug window (live exposure, the tonemap numbers, overrides).'
Write-ModLog "  F10: compare with the game's own tonemap (on/off)."
Write-ModLog 'A launcher update replaces the mod with the new vanilla version.'
