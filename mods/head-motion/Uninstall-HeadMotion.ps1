# Copyright (c) 2026, i2kiselev
# BSD 3-Clause License: see LICENSE in the repository root.
# Puts the game's own Media\Camera\CameraPhysics.xml back from the copy the installer kept.
[CmdletBinding()]
param(
    [string]$GameFolder = 'D:\Games\RecomLibrary\fm4-static-recomp\data\game'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$originalHash = '420C98C461C521B049104554ADAB948F442A5975C3B44F52BA9232665A306C5D'
$target = Join-Path $GameFolder 'Media\Camera\CameraPhysics.xml'
$backup = "$target.head-motion-original"
$logFolder = Join-Path (Split-Path $GameFolder -Parent) 'logs'
if (-not (Test-Path -LiteralPath $logFolder)) { $logFolder = $PSScriptRoot }
$log = Join-Path $logFolder 'head-motion.log'

function Write-Log([string]$Text) {
    $line = '{0:yyyy-MM-dd HH:mm:ss} {1}' -f (Get-Date), $Text
    Add-Content -LiteralPath $log -Value $line -Encoding UTF8
    Write-Host $Text
}

if (-not (Test-Path -LiteralPath $backup)) {
    $hash = (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash
    if ($hash -eq $originalHash) { Write-Log 'Uninstall: the original is already in place.'; return }
    throw "No kept original at $backup, and CameraPhysics.xml is not the original (SHA-256 $hash)."
}
if ((Get-FileHash -LiteralPath $backup -Algorithm SHA256).Hash -ne $originalHash) {
    throw "The kept original $backup has changed; not restoring it."
}
if (Get-Process fm4_static_recomp -ErrorAction SilentlyContinue) { throw 'The game is running: close it first.' }
Move-Item -LiteralPath $backup -Destination $target -Force
Write-Log "Uninstall: restored the original $target"
