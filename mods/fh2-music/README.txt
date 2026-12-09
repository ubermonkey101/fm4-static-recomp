FM4 Static Recomp: Forza Horizon 2 radio for FM4
================================================

Plays the music of your own Forza Horizon 2 disc (Xbox 360, USA) in FM4 Static Recomp, through
the launcher's CUSTOM SOUNDTRACK. For a launcher install of FM4 Static Recomp 0.3.2 or later.

This mod contains no music. The installer reads the songs from your copy of Forza Horizon 2
and writes them into your FM4 install. FH2 keeps its radio as ordinary MP3s inside one FMOD
sound bank (media\audio\radio\Radio_Music.fsb). They are copied out byte for byte, with no
re-encoding. The installer adds the title, artist and station names that the disc's own
RadioSystem.xml gives. Your disc is only read. It is never changed.

What you get
- RACE MUSIC: the three FH2 radio stations, 64 songs, one folder per station:
    Horizon Pulse (22), Horizon Bass Arena (22), Horizon XS (20).
- The menus keep FM4's own music.
- In the launcher, SETTINGS -> CUSTOM SOUNDTRACK -> RACE MUSIC chooses how the songs play:
    REPLACE ORIGINAL (the default): races play only the FH2 radio.
    ADD TO ORIGINAL: each new race song comes from FH2 or from FM4's own soundtrack, half and half.
- The launcher's MODS page lists FORZA HORIZON 2 RADIO. Switching it off makes races play FM4's
  own music again and keeps the songs installed.
- FM4 shuffles each set and controls the fades and volume as it does for its own soundtrack.
  The MUSIC ON CRASH option applies to these songs too.
  MUSIC FILTER does not apply, because FM4 never filters custom music.
- Not included: the DJs and station jingles, because FM4 cannot place them between songs.

The songs go to <launcher folder>\data\music\fh2 (about 300 MB). The installer also sets
SETTINGS -> CUSTOM SOUNDTRACK -> RACE MUSIC FOLDER to point there. Reinstalling over version
1.0.0 deletes its menu songs and puts your menu music setting back as it was.

Your FH2 disc
Give one of the following with -Source:
- a folder holding the disc's files (the folder with default.xex and media), or
- a disc image: a trimmed .iso or .xiso, or a full .iso dump.
Before it copies anything, the installer checks the radio files against manifest.json and
stops if your disc is a different release.

Install
1. Close the launcher and the game.
2. In PowerShell (no administrator needed), run:

   powershell -NoProfile -ExecutionPolicy Bypass -File "<this folder>\Install-Mod.ps1" -Source "<your FH2 disc folder or image>" -LauncherFolder "D:\FM4"

   Options:
     -NoLauncherSettings  Only copy the songs, then choose the folders yourself in the launcher.
     -Destination "<folder>"  Put the songs in another empty folder.
3. Start the launcher and press PLAY.

Uninstall

   powershell -NoProfile -ExecutionPolicy Bypass -File "<this folder>\Uninstall-Mod.ps1" -LauncherFolder "D:\FM4"

This deletes the copied songs and puts the race music folder setting back as it was before the
install. If you changed a folder setting yourself since the install, it is left alone. Choosing
ORIGINAL MUSIC in the launcher also turns the mod off without deleting anything.

Logs
- data\logs\fh2-music.log: what the installer did.
- data\logs\runtime.log: the game's log. Lines starting "Custom race music" name each song as it
  is chosen. With ADD TO ORIGINAL, "next song from" says whether FH2 or FM4 plays next.

maintainer\Update-Manifest.ps1 regenerates manifest.json from a disc. Players never need it.
