# Copyright (c) 2026, i2kiselev
# BSD 3-Clause License: see LICENSE in the repository root.
# Shared by Install-TonemapMod.ps1 and Uninstall-TonemapMod.ps1 (Windows PowerShell 5.1).

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$script:ModRoot = $PSScriptRoot
$script:Manifest = Get-Content -LiteralPath (Join-Path $ModRoot 'manifest.json') -Raw | ConvertFrom-Json
$script:ModLog = $null

function Write-ModLog([string]$Text) {
    $line = '{0:yyyy-MM-dd HH:mm:ss}  {1}' -f (Get-Date), $Text
    Write-Host $Text
    if ($script:ModLog) { Add-Content -LiteralPath $script:ModLog -Value $line -Encoding UTF8 }
}

# SHA-256 of a file with its carriage returns dropped, so CRLF and LF copies hash alike.
function Get-NormalizedSha256([string]$Path) {
    $bytes = [IO.File]::ReadAllBytes($Path)
    $stream = New-Object IO.MemoryStream ($bytes.Length)
    foreach ($b in $bytes) { if ($b -ne 13) { $stream.WriteByte($b) } }
    $sha = [Security.Cryptography.SHA256]::Create()
    try { $hash = $sha.ComputeHash($stream.ToArray()) } finally { $sha.Dispose() }
    -join ($hash | ForEach-Object { $_.ToString('x2') })
}

# The launcher folder: the one given, else the first folder holding FM4StaticRecompLauncher.exe
# among this mod's folder and its parents.
function Resolve-LauncherFolder([string]$Given) {
    if ($Given) {
        $full = [IO.Path]::GetFullPath($Given)
        if (-not (Test-Path -LiteralPath (Join-Path $full 'FM4StaticRecompLauncher.exe'))) {
            throw "No FM4StaticRecompLauncher.exe in $full. Give the folder you start the launcher from."
        }
        return $full
    }
    $folder = Get-Item -LiteralPath $ModRoot
    while ($folder) {
        if (Test-Path -LiteralPath (Join-Path $folder.FullName 'FM4StaticRecompLauncher.exe')) { return $folder.FullName }
        $folder = $folder.Parent
    }
    throw 'Give the launcher folder: -LauncherFolder "D:\FM4" (the folder with FM4StaticRecompLauncher.exe).'
}

# The paths of the install the mod changes.
function Get-InstallPaths([string]$LauncherFolder) {
    $data = Join-Path $LauncherFolder 'data'
    $settings = Join-Path $data 'config\launcher.toml'
    if (-not (Test-Path -LiteralPath $settings)) { throw "No ${settings}: finish the launcher's setup first." }
    $active = Select-String -LiteralPath $settings -Pattern '^\s*active_version\s*=\s*"([^"]+)"' | Select-Object -First 1
    if (-not $active) { throw "$settings names no active version: finish the launcher's setup first." }
    $version = $active.Matches[0].Groups[1].Value
    $source = Join-Path $data "source\$version"
    $state = Join-Path $source '.tonemap-mod'
    [pscustomobject]@{
        Data = $data
        Version = $version
        Source = $source
        Toolchain = Join-Path $data 'toolchain'
        Game = Join-Path $data 'game'
        Build = Join-Path $source 'out\build\win-amd64-release'
        State = $state
        Backup = Join-Path $state 'backup'
        Installed = Join-Path $state 'installed.json'
        Log = Join-Path $data 'logs\tonemap-mod.log'
    }
}

function Assert-NotRunning {
    $running = @(Get-Process -Name 'fm4_static_recomp', 'FM4StaticRecompLauncher' -ErrorAction SilentlyContinue)
    if ($running.Count -gt 0) {
        throw "Close the game and the launcher first ($(@($running | ForEach-Object ProcessName | Sort-Object -Unique) -join ', ') running)."
    }
}

# Builds the install's source with the launcher's toolchain, then rewrites the launcher's
# settings schema (graphics-settings.json), as the launcher's setup does.
function Invoke-InstallBuild($Paths) {
    $buildLog = Join-Path $Paths.Data 'logs\tonemap-mod-build.log'
    Write-ModLog "Building (a few minutes; log: $buildLog) ..."
    $previous = $env:FM4_TOOLCHAIN_ROOT
    $env:FM4_TOOLCHAIN_ROOT = $Paths.Toolchain
    Push-Location -LiteralPath $Paths.Source
    try {
        $build = Join-Path $Paths.Source 'tools\build.ps1'
        # Windows PowerShell turns each stderr line of a redirected native command into an
        # error record, which Stop would throw on: the exit code decides instead.
        $ErrorActionPreference = 'Continue'
        & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $build *> $buildLog
        $exit = $LASTEXITCODE
        $ErrorActionPreference = 'Stop'
    }
    finally {
        Pop-Location
        $env:FM4_TOOLCHAIN_ROOT = $previous
    }
    if ($exit -ne 0) {
        Write-ModLog "The build failed (exit $exit). Its last lines:"
        Get-Content -LiteralPath $buildLog -Tail 25 | ForEach-Object { Write-ModLog "  $_" }
        return $false
    }
    Write-ModLog 'Built.'
    $schemaLog = Join-Path $Paths.Data 'logs\tonemap-mod-schema.log'
    $env:FM4_TOOLCHAIN_ROOT = $Paths.Toolchain
    try {
        . (Join-Path $Paths.Source 'tools\release-common.ps1')
        Write-Fm4GraphicsSchema -ExecutableDirectory $Paths.Build -GameRoot $Paths.Game -LogPath $schemaLog
    }
    finally { $env:FM4_TOOLCHAIN_ROOT = $previous }
    Write-ModLog "Wrote the launcher's settings list (graphics-settings.json)."
    return $true
}

# A copied file keeps its old modified time; the build's codegen and compile steps go by those
# times, so every file put in place is stamped now (a restored hook TOML older than the last
# codegen would otherwise leave the mod's hooks in the generated code).
function Set-FreshTimestamp([string]$Path) {
    (Get-Item -LiteralPath $Path).LastWriteTime = Get-Date
}

# Puts back the files the mod replaced and removes the ones it added.
function Restore-Vanilla($Paths) {
    foreach ($file in $script:Manifest.files) {
        $target = Join-Path $Paths.Source $file.path
        if ($file.base_sha256) {
            $saved = Join-Path $Paths.Backup $file.path
            if (-not (Test-Path -LiteralPath $saved)) { throw "The backup of $($file.path) is missing from $($Paths.Backup)." }
            Copy-Item -LiteralPath $saved -Destination $target -Force
            Set-FreshTimestamp $target
        }
        elseif (Test-Path -LiteralPath $target) {
            Remove-Item -LiteralPath $target -Force
        }
        Write-ModLog "  restored $($file.path)"
    }
}
