# Copyright (c) 2026, i2kiselev
# BSD 3-Clause License: see LICENSE in the repository root.
# Copies the radio music of your own Forza Horizon 2 disc into an FM4 Static Recomp launcher install
# and sets the launcher's CUSTOM SOUNDTRACK folders to it.
#   powershell -NoProfile -ExecutionPolicy Bypass -File Install-Mod.ps1 -Source "<FH2 disc folder or image>" -LauncherFolder "D:\FM4"
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string]$Source,
    [string]$LauncherFolder,
    [string]$Destination,
    [switch]$RaceOnly,
    [switch]$NoLauncherSettings
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'Fh2Music.Common.ps1')

$launcher = Resolve-LauncherFolder $LauncherFolder
$data = Join-Path $launcher 'data'
$settings = Join-Path $data 'config\launcher.toml'
if (-not (Test-Path -LiteralPath $settings)) { throw "No ${settings}: finish the launcher's setup first." }
[void](New-Item -ItemType Directory -Force -Path (Join-Path $data 'logs'))
$script:ModLog = Join-Path $data 'logs\fh2-music.log'
if (-not $Destination) { $Destination = Join-Path $data 'music\fh2' }
$Destination = [IO.Path]::GetFullPath($Destination)
$state = Join-Path $Destination 'fh2-music-installed.json'

Write-ModLog "$($Manifest.title) $($Manifest.mod_version): installing into $Destination"
Write-ModLog "Source: $Source"
$active = Get-TomlLine $settings 'active_version'
if ($active -and $active -match '"(\d+)\.(\d+)\.(\d+)') {
    $version = New-Object Version ([int]$Matches[1]), ([int]$Matches[2]), ([int]$Matches[3])
    if ($version -lt [Version]$Manifest.minimum_launcher_version) {
        throw "The active game version is $version; CUSTOM SOUNDTRACK needs $($Manifest.minimum_launcher_version) or later. Update in the launcher first."
    }
}
if (-not $NoLauncherSettings) { Assert-NotRunning }

# A folder of an earlier install is replaced; any other folder must be empty, so nothing of yours is deleted.
$previous = $null
if (Test-Path -LiteralPath $state) {
    $previous = Get-Content -LiteralPath $state -Raw -Encoding UTF8 | ConvertFrom-Json
    Write-ModLog 'Replacing the songs of an earlier install ...'
    foreach ($folder in 'menu', 'race') {
        $path = Join-Path $Destination $folder
        if (Test-Path -LiteralPath $path) { Remove-Item -LiteralPath $path -Recurse -Force }
    }
} elseif ((Test-Path -LiteralPath $Destination) -and @(Get-ChildItem -LiteralPath $Destination -Force).Count -gt 0) {
    throw "$Destination is not empty and holds no earlier install of this mod. Give an empty folder with -Destination."
}
[void](New-Item -ItemType Directory -Force -Path $Destination)

$files = Open-Fh2Disc $Source
Write-ModLog "Copying $($Manifest.songs.Count) songs (about 410 MB) ..."
try {
    $records = Export-Fh2Music $files $Destination -Check
} catch {
    Write-ModLog "Failed: $($_.Exception.Message)"
    foreach ($folder in 'menu', 'race') {
        $path = Join-Path $Destination $folder
        if (Test-Path -LiteralPath $path) { Remove-Item -LiteralPath $path -Recurse -Force }
    }
    throw
}
Write-ModLog "All $($records.Count) songs match the manifest."

# The settings from before the first install are what an uninstall puts back.
$menuFolder = Join-Path $Destination 'menu'
$raceFolder = Join-Path $Destination 'race'
$record = [ordered]@{
    mod_version = $Manifest.mod_version
    installed = (Get-Date).ToString('s')
    launcher = $launcher
    destination = $Destination
    settings_changed = (-not $NoLauncherSettings)
    menu_changed = (-not $NoLauncherSettings -and -not $RaceOnly)
    previous_menu_line = if ($previous) { $previous.previous_menu_line } else { Get-TomlLine $settings 'menu_music_folder' }
    previous_race_line = if ($previous) { $previous.previous_race_line } else { Get-TomlLine $settings 'race_music_folder' }
    files = @($records | ForEach-Object { $_.file })
}
if ($previous -and -not $previous.settings_changed) {
    $record.previous_menu_line = Get-TomlLine $settings 'menu_music_folder'
    $record.previous_race_line = Get-TomlLine $settings 'race_music_folder'
}
$utf8 = New-Object Text.UTF8Encoding $false
[IO.File]::WriteAllText($state, ($record | ConvertTo-Json -Depth 4), $utf8)

if ($NoLauncherSettings) {
    Write-ModLog 'Launcher settings left as they were (-NoLauncherSettings).'
} else {
    Set-TomlString $settings 'race_music_folder' $raceFolder
    Write-ModLog "RACE MUSIC FOLDER: $raceFolder"
    if ($RaceOnly) {
        if ($previous -and $previous.menu_changed) { Set-TomlLine $settings 'menu_music_folder' $previous.previous_menu_line }
        Write-ModLog 'MENU MUSIC FOLDER left as it was (-RaceOnly).'
    } else {
        Set-TomlString $settings 'menu_music_folder' $menuFolder
        Write-ModLog "MENU MUSIC FOLDER: $menuFolder"
    }
}

Write-ModLog ''
Write-ModLog 'Installed. Start the launcher and press PLAY.'
Write-ModLog '  Racing: the three FH2 radio stations (Horizon Pulse, Horizon Bass Arena, Horizon XS), 64 songs, shuffled.'
if (-not $RaceOnly) { Write-ModLog '  Menus: the 19 mixes FH2 plays at the festival (pre-race, Autoshow, workshop), shuffled.' }
Write-ModLog "  The game's log (data\logs\runtime.log) names each song it picks: 'Custom race music selected'."
