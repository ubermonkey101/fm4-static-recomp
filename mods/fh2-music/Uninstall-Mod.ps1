# Copyright (c) 2026, i2kiselev
# BSD 3-Clause License: see LICENSE in the repository root.
# Removes the FH2 songs Install-Mod.ps1 copied and puts the launcher's music folders back as they were.
#   powershell -NoProfile -ExecutionPolicy Bypass -File Uninstall-Mod.ps1 -LauncherFolder "D:\FM4"
[CmdletBinding()]
param(
    [string]$LauncherFolder,
    [string]$Destination
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'Fh2Music.Common.ps1')

$launcher = Resolve-LauncherFolder $LauncherFolder
$data = Join-Path $launcher 'data'
$settings = Join-Path $data 'config\launcher.toml'
$script:ModLog = Join-Path $data 'logs\fh2-music.log'
if (-not $Destination) { $Destination = Join-Path $data 'music\fh2' }
$Destination = [IO.Path]::GetFullPath($Destination)
$state = Join-Path $Destination 'fh2-music-installed.json'
if (-not (Test-Path -LiteralPath $state)) { throw "The mod is not installed in $Destination (no $state)." }
$record = Get-Content -LiteralPath $state -Raw -Encoding UTF8 | ConvertFrom-Json
Write-ModLog "$($Manifest.title): removing from $Destination"

if ($record.settings_changed -and (Test-Path -LiteralPath $settings)) {
    Assert-NotRunning
    $keys = @(@{ Key = 'race_music_folder'; Ours = (Join-Path $Destination 'race'); Line = $record.previous_race_line; Changed = $true })
    $keys += @{ Key = 'menu_music_folder'; Ours = (Join-Path $Destination 'menu'); Line = $record.previous_menu_line; Changed = [bool]$record.menu_changed }
    foreach ($entry in $keys) {
        if (-not $entry.Changed) { continue }
        $current = Get-TomlLine $settings $entry.Key
        $escaped = $entry.Ours -replace '\\', '\\'
        if ($current -and $current.Contains($escaped)) {
            Set-TomlLine $settings $entry.Key $entry.Line
            Write-ModLog "$($entry.Key) put back to: $(if ($entry.Line) { $entry.Line } else { 'ORIGINAL MUSIC' })"
        } else {
            Write-ModLog "$($entry.Key) was changed after the install; left as it is."
        }
    }
}

foreach ($folder in 'menu', 'race') {
    $path = Join-Path $Destination $folder
    if (Test-Path -LiteralPath $path) { Remove-Item -LiteralPath $path -Recurse -Force }
}
Remove-Item -LiteralPath $state -Force
if (@(Get-ChildItem -LiteralPath $Destination -Force).Count -eq 0) { Remove-Item -LiteralPath $Destination -Force }
Write-ModLog 'Removed.'
