# Copyright (c) 2026, i2kiselev
# BSD 3-Clause License: see LICENSE in the repository root.
# For the mod's maintainer, not for players: lists the songs of the FH2 disc in manifest.json with the
# SHA-256 of each file the installer writes, so every install can be checked against them.
# The manifest keeps names and hashes only, never audio.
#   powershell -NoProfile -ExecutionPolicy Bypass -File maintainer\Update-Manifest.ps1 -Source "<FH2 disc folder or image>" -Scratch "<empty folder>"
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string]$Source,
    [Parameter(Mandatory)] [string]$Scratch
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path (Split-Path $PSScriptRoot -Parent) 'Fh2Music.Common.ps1')

# FH2's stations: the three radio stations for racing, the music of the festival's areas for menus.
$plan = @(
    @{ Station = 'Radio1'; Folder = 'race\Horizon Pulse'; Album = 'Horizon Pulse' },
    @{ Station = 'Radio2'; Folder = 'race\Horizon Bass Arena'; Album = 'Horizon Bass Arena' },
    @{ Station = 'Radio3'; Folder = 'race\Horizon XS'; Album = 'Horizon XS' },
    @{ Station = 'Radio5_3d_PreRace'; Folder = 'menu\Pre-Race'; Album = 'Pre-Race' },
    @{ Station = 'Radio6_3d_Autoshow'; Folder = 'menu\Autoshow'; Album = 'Autoshow' },
    @{ Station = 'Radio7_3d_Workshop'; Folder = 'menu\Workshop'; Album = 'Workshop' }
)

$files = Open-Fh2Disc $Source
$sounds = [Fh2Music.Fsb4]::Read($files['media/audio/radio/Radio_Music.fsb'])
$names = @([Text.Encoding]::ASCII.GetString([Fh2Music.Disc]::ReadAll($files['media/audio/radio/Radio_Music.lst'])) -split "`r?`n" |
    Where-Object { $_ } | ForEach-Object { [IO.Path]::GetFileNameWithoutExtension(($_ -split ',')[0]) })
$xml = [Text.Encoding]::UTF8.GetString([Fh2Music.Disc]::ReadAll($files['media/audio/radio/RadioSystem.xml']))

$songs = New-Object Collections.Generic.List[object]
foreach ($entry in $plan) {
    $station = [regex]::Match($xml, "(?s)<RadioStation name=`"$($entry.Station)`"[^>]*>(.*?)</RadioStation>")
    if (-not $station.Success) { throw "No station $($entry.Station)" }
    $track = 0
    foreach ($match in [regex]::Matches($station.Groups[1].Value, '<MusicTrack\b[^>]*\bfmodname="([^"]+)"')) {
        $fmodName = $match.Groups[1].Value
        $index = [array]::IndexOf($names, $fmodName)
        if ($index -lt 0) { throw "$fmodName is not in the bank" }
        $track++
        $songs.Add([pscustomobject]@{
            index = $index; fmod_name = $fmodName; folder = $entry.Folder; album = $entry.Album
            track = $track; suffix = ''; sha256 = ''
        })
    }
}
$script:Manifest.songs = $songs.ToArray()

if (Test-Path -LiteralPath $Scratch) {
    if (@(Get-ChildItem -LiteralPath $Scratch -Force).Count -gt 0) { throw "$Scratch is not empty." }
}
$records = Export-Fh2Music $files $Scratch
$script:Manifest.songs = @($records | ForEach-Object {
    [ordered]@{
        index = $_.index; fmod_name = $_.fmod_name; folder = $_.folder; album = $_.album; track = $_.track
        suffix = $_.suffix; file = $_.file; seconds = $_.seconds; sha256 = $_.sha256
    }
})
$json = $script:Manifest | ConvertTo-Json -Depth 6
$utf8 = New-Object Text.UTF8Encoding $false
[IO.File]::WriteAllText((Join-Path $ModRoot 'manifest.json'), $json + "`n", $utf8)
$megabytes = [math]::Round((Get-ChildItem -LiteralPath $Scratch -Recurse -File | Measure-Object Length -Sum).Sum / 1MB)
Write-Host "manifest.json lists $($records.Count) songs ($megabytes MB)."
