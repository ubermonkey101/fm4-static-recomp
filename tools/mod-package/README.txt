FM4 Static Recomp: FM4 mods (tonemap controls, HUD toggle, head motion)
========================================================================

For a launcher install of FM4 Static Recomp 0.3.3 built from a Rev 1 disc.

What it adds
- Tonemap controls
  - F6 -> GRAPHICS -> EXPOSURE: -2.0 to +2.0 stops, saved. It shifts the game's own
    auto-exposure inside its HDR tonemap, so the game still adapts to tunnels, shade and
    the cockpit and lands that much brighter or darker.
    Launch option: --fm4_exposure_offset=N (tenths of a stop, -30 to 30).
  - F6 -> GRAPHICS -> CONTRAST: -50 % to +50 %, saved. It reshapes the track's own filmic
    tonemap curve (its linear section) in the HDR pipeline: plus deepens shadows and lifts
    highlights, minus flattens them, and middle grey stays where the game puts it.
    Launch option: --fm4_contrast_offset=N (percent, -50 to 50).
  - F9: the tonemap debug window, mid-race too: live exposure and contrast sliders (not
    saved), the game's tonemap numbers, and overrides of single numbers.
  - F10: compare. Shows the game's own tonemap until pressed again (settings are kept).
- HUD toggle
  - Lap time and position starts hidden while driving. Clicking the right stick (or F8)
    shows it, clicking again hides it; the choice lasts through pauses.
    Launch option --fm4_hud_timers_toggle=false turns the toggle off.
- Head motion
  - G-force head movement, rotation, sideways movement and speed-driven road bumpiness in the
    cockpit (a tuned Media\Camera\CameraPhysics.xml, generated from the game's own on install;
    the original is kept beside it).
  - Backslash (\): the head motion window, also mid-race, with the mouse pointer shown. A tab
    per camera view (cockpit, hood, bumper, chase), each with Muscle and Brain groups
    (strength, sluggishness, movement and rotation axes, what they react to), horizon
    correction, suspension smoothing (the car's own suspension softness, read live, smooths
    the brain's movements) and road bumpiness against speed, under a switch for the
    whole mod. Changes save themselves to data\config\head_motion.ini. Off (a view's switch
    or the mod's) gives the game's own camera. The cockpit starts tuned; the other views
    start as the game has them.
    Launch option --bind_head_motion=<key> picks another key.
  - Needs Python 3 on PATH for the install (it generates the camera file).

The game's code is recompiled on your PC, so the mod is source: the installer puts its files
into the launcher's copy of the source and rebuilds the game there with the launcher's own
build tools (a few minutes). It checks first that every file it replaces is the 0.3.3
original (or an earlier version of these mods, which it installs over), keeps those
originals, and puts them back if the build fails.

Install
1. Close the launcher and the game.
2. Extract this zip anywhere (for example into the launcher folder).
3. In PowerShell (no administrator needed), with your launcher folder:

   powershell -NoProfile -ExecutionPolicy Bypass -File "<this folder>\Install-Mod.ps1" -LauncherFolder "D:\FM4"

4. Start the launcher and press PLAY as usual.

Uninstall

   powershell -NoProfile -ExecutionPolicy Bypass -File "<this folder>\Uninstall-Mod.ps1" -LauncherFolder "D:\FM4"

Notes
- A launcher update builds the new version from its own (vanilla) source: install a mod for
  that version again afterwards.
- Logs: data\logs\fm4-mod.log and data\logs\fm4-mod-build.log; the game's own log
  (data\logs\runtime.log) has "Tonemap", "HUD toggle" and "Head motion" lines; the camera
  file's install logs to data\logs\head-motion.log.
- Rev 1 only: on a 1.0 disc the game builds and runs, but none of this does anything.
