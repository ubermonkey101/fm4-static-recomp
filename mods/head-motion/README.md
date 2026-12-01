# Immersive head movement (cockpit camera)

More G-force head motion, rotation and sideways movement in the cockpit view.

## How the game does it

The cockpit camera's motion is data: `<DriverCam>` in `Media\Camera\CameraPhysics.xml` (48
layers). Each layer maps an input (`Gs_Longitudinal`, `Gs_Lateral`, slip, bumps, collisions,
speed, head tracking) through a three-point curve and an optional spring (`SpringK`,
`SpringDPercent`) to an output: `CarSpaceXYZOffset` / `CameraSpaceXYZOffset` (metres),
`CarSpaceYPROffset` / `CameraSpaceYPROffset` (degrees: x yaw, y pitch, z roll), impulses, FOV,
vignette, tone. Each sign of an input has its own layer (clamp `[-1, 0]` or `[0, 1]`).

The game's own G-force layers, at 1 g:

| Layer | Input | Output | Game |
|---|---|---|---|
| 0, 1 | accelerating | head back, pitch | 3 cm, 1.2 deg |
| 2, 3 | braking | head forward and down, pitch | 3 cm and 0.5 cm, 1.0 deg |
| 6, 7 | cornering | yaw, roll | 0.35 deg, 1.3 deg |
| none | cornering | sideways | none |

The curves reach full output at about 1 g (1.05 for cornering); race cars pull more, which is
clamped.

`CameraPhysicsSansEffects.xml` has a shorter `<DriverCam>` (27 layers); which file the game reads,
and when, is still to be confirmed (`--fm4_log_file_opens=true`).

## Files

- `make_camera_physics.py`: writes a tuned file from the original and a preset. Presets name
  each layer they change by index and check its input and output types.
- `presets\*.json`: `test` is the spike preset (about 2.5x, plus 6 cm sideways).
- `Install-HeadMotion.ps1 [-GameFolder <game>] [-Preset <name>]`: keeps the original once as
  `CameraPhysics.xml.head-motion-original` (checked by hash) and installs the preset from it.
- `Uninstall-HeadMotion.ps1 [-GameFolder <game>]`: puts the original back.

Logs: `data\logs\head-motion.log` beside the game folder.

The game's file is not in this repository; the installer generates the tuned one on your PC.
