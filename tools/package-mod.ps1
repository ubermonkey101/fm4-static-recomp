# Copyright (c) 2026, i2kiselev
# BSD 3-Clause License: see LICENSE in the repository root.
# Packs this branch as a mod for a vanilla launcher install into .artifacts\<Name>-<mod>-for-<base>.zip:
# the source files this branch changes since the base release (those the launcher's source payload
# holds), their base and mod hashes (carriage returns dropped), and the install scripts in
# tools\mod-package.
[CmdletBinding()]
param(
    [string]$BaseCommit = '160ef51f716ebc6f90692d368d68f3a820fcecfe',
    [string]$BaseVersion = '0.3.3',
    [string]$ModVersion = '1.2.0',
    [string]$Name = 'FM4-Mods',
    [string]$Title = 'FM4 mods (tonemap controls, HUD toggle, head motion)',
    # What the installer prints when it is done, one line each.
    [string[]]$Summary = @(
        'F6: the GRAPHICS page, last rows EXPOSURE and CONTRAST (saved).',
        'F9: the tonemap debug window (live exposure and contrast, the tonemap numbers, overrides).',
        "F10: compare with the game's own tonemap (on/off).",
        'Right stick click (or F8) while driving: show or hide Lap time and position (hidden at the start).',
        'Backslash (\): the head motion window, a tab per camera view (saved).'
    )
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$git = (Get-Command git.exe -ErrorAction Stop).Source

function Invoke-Git([string[]]$Arguments) {
    $output = & $git -C $root @Arguments
    if ($LASTEXITCODE -ne 0) { throw "git $($Arguments -join ' ') failed." }
    $output
}

# A blob's exact bytes (PowerShell's pipeline would re-encode them).
function Get-GitBlob([string]$Spec) {
    $start = New-Object Diagnostics.ProcessStartInfo $git
    $start.Arguments = "-C `"$root`" cat-file blob `"$Spec`""
    $start.UseShellExecute = $false
    $start.RedirectStandardOutput = $true
    $process = [Diagnostics.Process]::Start($start)
    $buffer = New-Object IO.MemoryStream
    $process.StandardOutput.BaseStream.CopyTo($buffer)
    $process.WaitForExit()
    if ($process.ExitCode -ne 0) { throw "git cat-file blob $Spec failed." }
    $buffer.ToArray()
}

function Get-NormalizedSha256Bytes([byte[]]$Bytes) {
    $stream = New-Object IO.MemoryStream ($Bytes.Length)
    foreach ($b in $Bytes) { if ($b -ne 13) { $stream.WriteByte($b) } }
    $sha = [Security.Cryptography.SHA256]::Create()
    try { $hash = $sha.ComputeHash($stream.ToArray()) } finally { $sha.Dispose() }
    -join ($hash | ForEach-Object { $_.ToString('x2') })
}

# The changed files the launcher's source payload holds (tools/package-source.ps1), and the AI
# drivers mod's code and assets (mods/ai-drivers) and the car radar's and other cars' volume mods'
# code (mods/car-radar, mods/other-cars-audio), which
# CMakeLists.txt builds from there.
$changed = @(Invoke-Git @('diff', '--name-status', '--no-renames', $BaseCommit, 'HEAD') | ForEach-Object {
    $status, $path = $_ -split "`t", 2
    if ($path -match '^(src/|config/rexglue/|CMakeLists\.txt$|mods/ai-drivers/(src|assets)/|mods/(car-radar|other-cars-audio)/src/)') {
        if ($status -notin 'A', 'M') { throw "Only added and changed files can be packed: $status $path" }
        [pscustomobject]@{ Status = $status; Path = $path }
    }
})
if ($changed.Count -eq 0) { throw "Nothing changed since $BaseCommit." }
$dirty = @(Invoke-Git (@('status', '--porcelain', '--') + @($changed | ForEach-Object Path)))
if ($dirty.Count -ne 0) { throw "Commit these first: $($dirty -join '; ')" }

$name = "$Name-$ModVersion-for-$BaseVersion"
$artifacts = Join-Path $root '.artifacts'
$staging = Join-Path $artifacts $name
if (Test-Path -LiteralPath $staging) { Remove-Item -LiteralPath $staging -Recurse -Force }
[void](New-Item -ItemType Directory -Force -Path $staging)

$files = foreach ($entry in $changed) {
    $source = Join-Path $root $entry.Path
    $target = Join-Path $staging "files\$($entry.Path)"
    [void](New-Item -ItemType Directory -Force -Path (Split-Path $target -Parent))
    Copy-Item -LiteralPath $source -Destination $target
    $base = if ($entry.Status -eq 'M') { Get-NormalizedSha256Bytes (Get-GitBlob "${BaseCommit}:$($entry.Path)") } else { $null }
    [ordered]@{
        path = $entry.Path.Replace('/', '\')
        base_sha256 = $base
        mod_sha256 = Get-NormalizedSha256Bytes ([IO.File]::ReadAllBytes($source))
    }
}
$manifest = [ordered]@{
    schema_version = 1
    title = $Title
    summary = @($Summary)
    mod_version = $ModVersion
    mod_commit = (Invoke-Git @('rev-parse', 'HEAD')).Trim()
    base_version = $BaseVersion
    base_commit = $BaseCommit
    # Rev 1 Europe and Rev 1 USA default.xex (guide/manual-install.md): the mod's hooks need one.
    rev1_xex_sha256 = @('B34DFB88978819CCCDA6DAFD755E7139970A58FBF6707DFBCBA06846857F52BD',
                        'E0A93EE8A3E16DBB5C327B940EFB38E9D125809A4281AB75CBFA9CD987285D4C')
    files = @($files)
}
[IO.File]::WriteAllText((Join-Path $staging 'manifest.json'), ($manifest | ConvertTo-Json -Depth 4) + "`r`n",
    [Text.UTF8Encoding]::new($false))
foreach ($script in 'Mod.Common.ps1', 'Install-Mod.ps1', 'Uninstall-Mod.ps1', 'README.txt') {
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot "mod-package\$script") -Destination $staging
}
# Data parts the installer applies to the game folder (head motion's camera file generator).
$headMotion = Join-Path $root 'mods\head-motion'
if (Test-Path -LiteralPath $headMotion) {
    $target = Join-Path $staging 'head-motion'
    [void](New-Item -ItemType Directory -Force -Path $target)
    foreach ($item in 'make_camera_physics.py', 'Install-HeadMotion.ps1', 'Uninstall-HeadMotion.ps1',
                      'README.md', 'presets') {
        Copy-Item -LiteralPath (Join-Path $headMotion $item) -Destination $target -Recurse
    }
}

$zip = Join-Path $artifacts "$name.zip"
if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip -Force }
Add-Type -AssemblyName System.IO.Compression.FileSystem
[IO.Compression.ZipFile]::CreateFromDirectory($staging, $zip, [IO.Compression.CompressionLevel]::Optimal, $true)
foreach ($file in $files) { '{0}  {1}' -f $(if ($file.base_sha256) { 'changed' } else { 'added  ' }), $file.path }
$zip
