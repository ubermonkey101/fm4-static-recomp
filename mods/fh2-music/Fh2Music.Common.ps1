# Copyright (c) 2026, i2kiselev
# BSD 3-Clause License: see LICENSE in the repository root.
# Shared by Install-Mod.ps1, Uninstall-Mod.ps1 and maintainer\Update-Manifest.ps1 (Windows PowerShell 5.1).
# Reads Forza Horizon 2's radio music from the player's own disc (a folder or an .iso/.xiso image,
# opened read-only) and writes each song out as the MP3 the disc already holds, with tags.

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$script:ModRoot = $PSScriptRoot
$script:Manifest = Get-Content -LiteralPath (Join-Path $ModRoot 'manifest.json') -Raw -Encoding UTF8 | ConvertFrom-Json
$script:ModLog = $null

function Write-ModLog([string]$Text) {
    $line = '{0:yyyy-MM-dd HH:mm:ss}  {1}' -f (Get-Date), $Text
    Write-Host $Text
    if ($script:ModLog) { Add-Content -LiteralPath $script:ModLog -Value $line -Encoding UTF8 }
}

if (-not ('Fh2Music.Disc' -as [type])) {
    Add-Type -Language CSharp -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.IO;
using System.Security.Cryptography;
using System.Text;

namespace Fh2Music {

// One file of the disc: a byte range of a folder's file or of an image.
public sealed class DiscFile {
    public string Container;
    public long Offset;
    public long Length;
    public Stream Open() {
        var stream = new FileStream(Container, FileMode.Open, FileAccess.Read, FileShare.Read, 1 << 20);
        stream.Position = Offset;
        return stream;
    }
}

public static class Disc {
    // Where an image's game partition starts: a trimmed xiso, then the XGD3, XGD2 and XGD1 full images.
    static readonly long[] Partitions = { 0, 0x2080000, 0xFD90000, 0x18300000 };
    static readonly byte[] Magic = Encoding.ASCII.GetBytes("MICROSOFT*XBOX*MEDIA");

    // Finds `path` (folders split by '/') in a folder or in an XDVDFS image; null when absent.
    public static DiscFile Find(string source, string path) {
        if (Directory.Exists(source)) {
            string full = Path.Combine(source, path.Replace('/', Path.DirectorySeparatorChar));
            if (!File.Exists(full)) return null;
            var file = new DiscFile();
            file.Container = full; file.Offset = 0; file.Length = new FileInfo(full).Length;
            return file;
        }
        using (var stream = new FileStream(source, FileMode.Open, FileAccess.Read, FileShare.Read)) {
            long partition = -1;
            foreach (long candidate in Partitions) {
                if (candidate + 0x10000 + 0x800 > stream.Length) continue;
                stream.Position = candidate + 0x10000;
                byte[] header = ReadExactly(stream, 0x800);
                if (StartsWith(header, 0, Magic)) { partition = candidate; break; }
            }
            if (partition < 0) throw new InvalidDataException("Not an Xbox 360 disc image (no XDVDFS header): " + source);
            stream.Position = partition + 0x10000 + 20;
            byte[] root = ReadExactly(stream, 8);
            long sector = BitConverter.ToUInt32(root, 0);
            long size = BitConverter.ToUInt32(root, 4);
            string[] parts = path.Split('/');
            for (int i = 0; i < parts.Length; ++i) {
                stream.Position = partition + sector * 2048;
                byte[] table = ReadExactly(stream, (int)size);
                long foundSector, foundSize; bool isFolder;
                if (!FindEntry(table, 0, parts[i], out foundSector, out foundSize, out isFolder, 0)) return null;
                if (i == parts.Length - 1) {
                    if (isFolder) return null;
                    var file = new DiscFile();
                    file.Container = source; file.Offset = partition + foundSector * 2048; file.Length = foundSize;
                    return file;
                }
                if (!isFolder) return null;
                sector = foundSector; size = foundSize;
            }
            return null;
        }
    }

    // XDVDFS folders are binary trees of entries: left and right child offsets in 4-byte units.
    static bool FindEntry(byte[] table, int offset, string name, out long sector, out long size, out bool isFolder, int depth) {
        sector = 0; size = 0; isFolder = false;
        if (depth > 64 || offset + 14 > table.Length) return false;
        int left = BitConverter.ToUInt16(table, offset);
        int right = BitConverter.ToUInt16(table, offset + 2);
        if (left == 0xFFFF && right == 0xFFFF) return false;
        int nameLength = table[offset + 13];
        if (offset + 14 + nameLength > table.Length) return false;
        string entryName = Encoding.ASCII.GetString(table, offset + 14, nameLength);
        int compare = string.Compare(name, entryName, StringComparison.OrdinalIgnoreCase);
        if (compare == 0) {
            sector = BitConverter.ToUInt32(table, offset + 4);
            size = BitConverter.ToUInt32(table, offset + 8);
            isFolder = (table[offset + 12] & 0x10) != 0;
            return true;
        }
        // The tree is sorted, but a case-insensitive search of both sides costs nothing here.
        if (left != 0 && FindEntry(table, left * 4, name, out sector, out size, out isFolder, depth + 1)) return true;
        if (right != 0 && FindEntry(table, right * 4, name, out sector, out size, out isFolder, depth + 1)) return true;
        return false;
    }

    public static byte[] ReadAll(DiscFile file) {
        using (var stream = file.Open()) return ReadExactly(stream, checked((int)file.Length));
    }

    public static string Sha256(DiscFile file) {
        using (var stream = file.Open())
        using (var sha = SHA256.Create()) {
            byte[] buffer = new byte[1 << 20];
            long left = file.Length;
            while (left > 0) {
                int read = stream.Read(buffer, 0, (int)Math.Min(buffer.Length, left));
                if (read <= 0) throw new EndOfStreamException();
                sha.TransformBlock(buffer, 0, read, null, 0);
                left -= read;
            }
            sha.TransformFinalBlock(buffer, 0, 0);
            return Hex(sha.Hash);
        }
    }

    internal static byte[] ReadExactly(Stream stream, int count) {
        byte[] data = new byte[count];
        int done = 0;
        while (done < count) {
            int read = stream.Read(data, done, count - done);
            if (read <= 0) throw new EndOfStreamException();
            done += read;
        }
        return data;
    }

    static bool StartsWith(byte[] data, int offset, byte[] prefix) {
        for (int i = 0; i < prefix.Length; ++i) if (data[offset + i] != prefix[i]) return false;
        return true;
    }

    internal static string Hex(byte[] hash) {
        var text = new StringBuilder(hash.Length * 2);
        foreach (byte b in hash) text.Append(b.ToString("x2"));
        return text.ToString();
    }
}

public sealed class Sound {
    public int Index;
    public string Name;
    public long Offset;     // in the bank file
    public long Length;
    public long Samples;
    public int Rate;
    public int Channels;
    public uint Mode;
}

public static class Fsb4 {
    const uint ModeMpeg = 0x200;

    // The subsounds of an FSB4 bank; their data follows the headers back to back.
    public static List<Sound> Read(DiscFile bank) {
        var sounds = new List<Sound>();
        using (var stream = bank.Open()) {
            byte[] header = Disc.ReadExactly(stream, 48);
            if (Encoding.ASCII.GetString(header, 0, 4) != "FSB4") throw new InvalidDataException("Not an FSB4 bank");
            int count = BitConverter.ToInt32(header, 4);
            int headersSize = BitConverter.ToInt32(header, 8);
            long dataSize = BitConverter.ToUInt32(header, 12);
            byte[] headers = Disc.ReadExactly(stream, headersSize);
            long position = 48 + headersSize;
            int offset = 0;
            for (int i = 0; i < count; ++i) {
                int size = BitConverter.ToUInt16(headers, offset);
                var sound = new Sound();
                sound.Index = i;
                sound.Name = Encoding.ASCII.GetString(headers, offset + 2, 30).TrimEnd('\0');
                int zero = sound.Name.IndexOf('\0');
                if (zero >= 0) sound.Name = sound.Name.Substring(0, zero);
                sound.Samples = BitConverter.ToUInt32(headers, offset + 32);
                sound.Length = BitConverter.ToUInt32(headers, offset + 36);
                sound.Mode = BitConverter.ToUInt32(headers, offset + 48);
                sound.Rate = BitConverter.ToInt32(headers, offset + 52);
                sound.Channels = BitConverter.ToUInt16(headers, offset + 62);
                sound.Offset = position;
                if ((sound.Mode & ModeMpeg) == 0) throw new InvalidDataException("Sound " + i + " (" + sound.Name + ") is not MPEG audio");
                position += sound.Length;
                offset += size;
                sounds.Add(sound);
            }
            if (position != 48 + headersSize + dataSize || position != bank.Length)
                throw new InvalidDataException("The bank's sounds do not fill it exactly");
        }
        return sounds;
    }
}

public static class Mp3 {
    static readonly int[] Bitrates = { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0 };
    static readonly int[] Rates = { 44100, 48000, 32000, 0 };

    // Copies one sound out as an MP3 file behind an ID3v2.3 tag. Checks that the sound is whole
    // MPEG-1 Layer III frames from start to end. Returns the written file's SHA-256.
    public static string Write(DiscFile bank, Sound sound, string path, string title, string artist,
                               string album, int track, string comment) {
        byte[] audio;
        using (var stream = bank.Open()) {
            stream.Position = bank.Offset + sound.Offset;
            audio = Disc.ReadExactly(stream, checked((int)sound.Length));
        }
        int frames = CountFrames(audio);
        if (frames == 0) throw new InvalidDataException(sound.Name + ": no MP3 frames");
        byte[] tag = Tag(title, artist, album, track, comment);
        string temporary = path + ".partial";
        using (var output = new FileStream(temporary, FileMode.Create, FileAccess.Write, FileShare.None))
        using (var sha = SHA256.Create()) {
            output.Write(tag, 0, tag.Length);
            output.Write(audio, 0, audio.Length);
            sha.TransformBlock(tag, 0, tag.Length, null, 0);
            sha.TransformFinalBlock(audio, 0, audio.Length);
            output.Flush(true);
            if (File.Exists(path)) File.Delete(path);
            output.Close();
            File.Move(temporary, path);
            return Disc.Hex(sha.Hash);
        }
    }

    public static int CountFrames(byte[] data) {
        int position = 0, frames = 0;
        while (position < data.Length) {
            if (position + 4 > data.Length || data[position] != 0xFF || (data[position + 1] & 0xFE) != 0xFA)
                throw new InvalidDataException("Not a clean MPEG-1 Layer III stream at byte " + position);
            int bitrate = Bitrates[data[position + 2] >> 4];
            int rate = Rates[(data[position + 2] >> 2) & 3];
            if (bitrate == 0 || rate == 0) throw new InvalidDataException("Bad MP3 frame header at byte " + position);
            position += 144000 * bitrate / rate + ((data[position + 2] >> 1) & 1);
            ++frames;
        }
        if (position != data.Length) throw new InvalidDataException("The last MP3 frame is cut short");
        return frames;
    }

    static byte[] Tag(string title, string artist, string album, int track, string comment) {
        var frames = new MemoryStream();
        TextFrame(frames, "TIT2", title);
        TextFrame(frames, "TPE1", artist);
        TextFrame(frames, "TALB", album);
        if (track > 0) TextFrame(frames, "TRCK", track.ToString());
        if (!string.IsNullOrEmpty(comment)) {
            byte[] text = Encoding.Unicode.GetBytes(comment);
            var body = new MemoryStream();
            body.WriteByte(1);                       // UTF-16 with a byte order mark
            body.Write(Encoding.ASCII.GetBytes("eng"), 0, 3);
            body.Write(new byte[] { 0xFF, 0xFE, 0, 0 }, 0, 4);   // empty description
            body.Write(new byte[] { 0xFF, 0xFE }, 0, 2);
            body.Write(text, 0, text.Length);
            Frame(frames, "COMM", body.ToArray());
        }
        byte[] content = frames.ToArray();
        var tag = new MemoryStream();
        tag.Write(Encoding.ASCII.GetBytes("ID3"), 0, 3);
        tag.WriteByte(3); tag.WriteByte(0); tag.WriteByte(0);
        int size = content.Length;
        tag.WriteByte((byte)((size >> 21) & 0x7F)); tag.WriteByte((byte)((size >> 14) & 0x7F));
        tag.WriteByte((byte)((size >> 7) & 0x7F)); tag.WriteByte((byte)(size & 0x7F));
        tag.Write(content, 0, content.Length);
        return tag.ToArray();
    }

    static void TextFrame(Stream frames, string id, string value) {
        if (string.IsNullOrEmpty(value)) return;
        byte[] text = Encoding.Unicode.GetBytes(value);
        byte[] body = new byte[3 + text.Length];
        body[0] = 1; body[1] = 0xFF; body[2] = 0xFE;
        Buffer.BlockCopy(text, 0, body, 3, text.Length);
        Frame(frames, id, body);
    }

    static void Frame(Stream frames, string id, byte[] body) {
        frames.Write(Encoding.ASCII.GetBytes(id), 0, 4);
        int size = body.Length;
        frames.WriteByte((byte)(size >> 24)); frames.WriteByte((byte)(size >> 16));
        frames.WriteByte((byte)(size >> 8)); frames.WriteByte((byte)size);
        frames.WriteByte(0); frames.WriteByte(0);
        frames.Write(body, 0, body.Length);
    }
}

}
'@
}

# The FH2 files the mod reads, checked against the manifest. Throws when the disc is not the one
# the manifest names.
function Open-Fh2Disc([string]$Source) {
    $full = [IO.Path]::GetFullPath($Source)
    if (-not (Test-Path -LiteralPath $full)) { throw "No such file or folder: $full" }
    $files = @{}
    foreach ($entry in $Manifest.source_files) {
        $file = [Fh2Music.Disc]::Find($full, $entry.path)
        if (-not $file) { throw "$($entry.path) is not on $full. Give the Forza Horizon 2 disc folder or image." }
        if ($file.Length -ne $entry.size) {
            throw "$($entry.path) is $($file.Length) bytes, not $($entry.size): this is not the disc the mod knows ($($Manifest.source_disc))."
        }
        Write-ModLog "Checking $($entry.path) ($([math]::Round($file.Length / 1MB)) MB) ..."
        $sha = [Fh2Music.Disc]::Sha256($file)
        if ($sha -ne $entry.sha256) {
            throw "$($entry.path) does not match the disc the mod knows ($($Manifest.source_disc)): SHA-256 $sha."
        }
        $files[$entry.path] = $file
    }
    $files
}

# Song names, artists and stations from RadioSystem.xml. The file is not well-formed XML (bare &),
# so its MusicTrack elements are read one by one.
function Read-Fh2Playlist([byte[]]$Xml) {
    $text = [Text.Encoding]::UTF8.GetString($Xml)
    $tracks = @{}
    $stations = [regex]::Matches($text, '(?s)<RadioStation name="([^"]+)"[^>]*>(.*?)</RadioStation>')
    foreach ($station in $stations) {
        foreach ($track in [regex]::Matches($station.Groups[2].Value, '<MusicTrack\b[^>]*>')) {
            $attributes = @{}
            foreach ($a in [regex]::Matches($track.Value, '(\w+)="([^"]*)"')) { $attributes[$a.Groups[1].Value] = $a.Groups[2].Value }
            if (-not $attributes.ContainsKey('fmodname')) { continue }
            $name = $attributes['fmodname']
            if ($tracks.ContainsKey($name)) { continue }
            $tracks[$name] = [pscustomobject]@{
                FmodName = $name
                Title = if ($attributes.ContainsKey('name')) { $attributes['name'] } else { '' }
                Artist = if ($attributes.ContainsKey('artist')) { $attributes['artist'] } else { '' }
                Station = $station.Groups[1].Value
            }
        }
    }
    $tracks
}

function Get-SafeFileName([string]$Name) {
    $invalid = [IO.Path]::GetInvalidFileNameChars()
    $clean = -join ($Name.ToCharArray() | ForEach-Object { if ($invalid -contains $_) { '_' } else { $_ } })
    $clean.Trim().TrimEnd('.')
}

# Writes the songs the manifest lists under $Destination (race\<station>, menu\<area>) and
# returns one record per file. -Only keeps the songs of one top folder (race or menu).
# With -Check, each file's SHA-256 must match the manifest.
function Export-Fh2Music($Files, [string]$Destination, [switch]$Check, [string]$Only) {
    $bank = $Files['media/audio/radio/Radio_Music.fsb']
    $sounds = [Fh2Music.Fsb4]::Read($bank)
    $names = @([Text.Encoding]::ASCII.GetString([Fh2Music.Disc]::ReadAll($Files['media/audio/radio/Radio_Music.lst'])) -split "`r?`n" |
        Where-Object { $_ } | ForEach-Object { [IO.Path]::GetFileNameWithoutExtension(($_ -split ',')[0]) })
    if ($names.Count -ne $sounds.Count) { throw "Radio_Music.lst names $($names.Count) sounds; the bank holds $($sounds.Count)." }
    $playlist = Read-Fh2Playlist ([Fh2Music.Disc]::ReadAll($Files['media/audio/radio/RadioSystem.xml']))

    $songs = @($Manifest.songs | Where-Object { -not $Only -or $_.folder.StartsWith("$Only\") })
    $records = New-Object Collections.Generic.List[object]
    $written = 0
    foreach ($song in $songs) {
        $sound = $sounds[$song.index]
        $fmodName = $names[$song.index]
        if (-not $fmodName.StartsWith($sound.Name)) { throw "Sound $($song.index) is $($sound.Name), not $fmodName." }
        if ($song.fmod_name -and $song.fmod_name -ne $fmodName) { throw "Sound $($song.index) is $fmodName, not $($song.fmod_name)." }
        $info = $playlist[$fmodName]
        if (-not $info) { throw "RadioSystem.xml does not name $fmodName." }
        if ($info.Artist -eq 'None' -or -not $info.Title) {
            # The festival areas' copies are named None01, None02 ...: the radio's copy of the same
            # song (HZ2_PreRace_Chromeo_Jealous -> HZ2_R1_Chromeo_Jealous) has its name.
            $tail = $fmodName -replace '^HZ2_[^_]+_', ''
            $radio = @($playlist.Values | Where-Object { $_.FmodName -match '^HZ2_R\d_' -and ($_.FmodName -replace '^HZ2_R\d_', '') -eq $tail })
            if ($radio.Count -eq 0) { throw "RadioSystem.xml names $fmodName only as $($info.Title)." }
            $info = $radio[0]
        }
        $folder = Join-Path $Destination $song.folder
        [void](New-Item -ItemType Directory -Force -Path $folder)
        $fileName = Get-SafeFileName ("{0} - {1}{2}" -f $info.Artist, $info.Title, $song.suffix)
        $path = Join-Path $folder ($fileName + '.mp3')
        $album = "Forza Horizon 2 - $($song.album)"
        $sha = [Fh2Music.Mp3]::Write($bank, $sound, $path, $info.Title, $info.Artist, $album, $song.track, $fmodName)
        if ($Check -and $sha -ne $song.sha256) {
            throw "$path came out different from the manifest (SHA-256 $sha). Send the log."
        }
        $written++
        Write-ModLog ("  {0,2}/{1}  {2}\{3}.mp3" -f $written, $songs.Count, $song.folder, $fileName)
        $records.Add([pscustomobject]@{
            index = $song.index; fmod_name = $fmodName; folder = $song.folder; album = $song.album
            track = $song.track; suffix = $song.suffix; file = "$($song.folder)\$fileName.mp3"
            seconds = [math]::Round($sound.Samples / $sound.Rate, 1); sha256 = $sha
        })
    }
    $records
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

function Assert-NotRunning {
    $running = @(Get-Process -Name 'fm4_static_recomp', 'FM4StaticRecompLauncher' -ErrorAction SilentlyContinue)
    if ($running.Count -gt 0) {
        throw "Close the game and the launcher first ($(@($running | ForEach-Object ProcessName | Sort-Object -Unique) -join ', ') running)."
    }
}

# launcher.toml: one `key = "value"` line per setting; strings escape " and \ with a backslash.
function Get-TomlLine([string]$Settings, [string]$Key) {
    $line = Get-Content -LiteralPath $Settings -Encoding UTF8 | Where-Object { $_ -match "^\s*$Key\s*=" } | Select-Object -First 1
    # A plain string: Get-Content's lines carry provider properties that ConvertTo-Json would keep.
    if ($line) { [string]$line.ToString() } else { $null }
}

function Set-TomlString([string]$Settings, [string]$Key, [string]$Value) {
    $lines = @(Get-Content -LiteralPath $Settings -Encoding UTF8 | Where-Object { $_ -notmatch "^\s*$Key\s*=" })
    if ($null -ne $Value) {
        $escaped = ($Value -replace '\\', '\\' -replace '"', '\"')
        $lines += "$Key = `"$escaped`""
    }
    Write-TomlLines $Settings $lines
}

function Set-TomlLine([string]$Settings, [string]$Key, [string]$Line) {
    $lines = @(Get-Content -LiteralPath $Settings -Encoding UTF8 | Where-Object { $_ -notmatch "^\s*$Key\s*=" })
    if ($Line) { $lines += $Line }
    Write-TomlLines $Settings $lines
}

function Write-TomlLines([string]$Settings, [string[]]$Lines) {
    $utf8 = New-Object Text.UTF8Encoding $false
    [IO.File]::WriteAllText($Settings, (($Lines -join "`n") + "`n"), $utf8)
}
