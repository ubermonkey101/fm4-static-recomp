# Copyright (c) 2026, i2kiselev
# BSD 3-Clause License: see LICENSE in the repository root.
# Installs a head motion preset: keeps the game's own Media\Camera\CameraPhysics.xml once as
# CameraPhysics.xml.head-motion-original, then writes the tuned file from that original.
# Running it again with another preset re-tunes from the original. Needs Python 3 on PATH.
[CmdletBinding()]
param(
    # The game folder (the one holding default.xex and Media).
    [string]$GameFolder = 'D:\Games\RecomLibrary\fm4-static-recomp\data\game',
    # A preset name from the presets folder, or the path of a preset JSON.
    [string]$Preset = 'immersive'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

# The game's own CameraPhysics.xml (Rev 1 and 1.0 discs).
$originalHash = '420C98C461C521B049104554ADAB948F442A5975C3B44F52BA9232665A306C5D'

$camera = Join-Path $GameFolder 'Media\Camera'
$target = Join-Path $camera 'CameraPhysics.xml'
$backup = "$target.head-motion-original"
$logFolder = Join-Path (Split-Path $GameFolder -Parent) 'logs'
if (-not (Test-Path -LiteralPath $logFolder)) { $logFolder = $PSScriptRoot }
$log = Join-Path $logFolder 'head-motion.log'

function Write-Log([string]$Text) {
    $line = '{0:yyyy-MM-dd HH:mm:ss} {1}' -f (Get-Date), $Text
    Add-Content -LiteralPath $log -Value $line -Encoding UTF8
    Write-Host $Text
}

if (-not (Test-Path -LiteralPath $target)) { throw "No CameraPhysics.xml in ${camera}: check -GameFolder." }
if (Get-Process fm4_static_recomp -ErrorAction SilentlyContinue) {
    throw 'The game is running: close it first (it reads the camera file when it starts).'
}

$presetPath = if (Test-Path -LiteralPath $Preset) { $Preset } else { Join-Path $PSScriptRoot "presets\$Preset.json" }
if (-not (Test-Path -LiteralPath $presetPath)) { throw "No preset $presetPath" }

Write-Log "Install: preset $presetPath into $target"
if (Test-Path -LiteralPath $backup) {
    Write-Log "Using the kept original $backup"
} else {
    $hash = (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash
    if ($hash -ne $originalHash) {
        throw "CameraPhysics.xml is not the game's original (SHA-256 $hash). Restore it first."
    }
    Copy-Item -LiteralPath $target -Destination $backup
    Write-Log "Kept the original as $backup"
}
$backupHash = (Get-FileHash -LiteralPath $backup -Algorithm SHA256).Hash
if ($backupHash -ne $originalHash) { throw "The kept original $backup has changed (SHA-256 $backupHash)." }

$python = Get-Command python -ErrorAction SilentlyContinue
if (-not $python) { $python = Get-Command py -ErrorAction Stop }
$temp = "$target.head-motion-new"
$output = & $python.Source -I (Join-Path $PSScriptRoot 'make_camera_physics.py') $backup $presetPath $temp 2>&1
$code = $LASTEXITCODE
$output | ForEach-Object { Write-Log "  $_" }
if ($code -ne 0) {
    Remove-Item -LiteralPath $temp -ErrorAction SilentlyContinue
    throw "The generator failed (exit $code); the camera file is unchanged."
}
Move-Item -LiteralPath $temp -Destination $target -Force
Write-Log ("Installed. SHA-256 {0}" -f (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash)
