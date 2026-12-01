# Immersive head movement (cockpit camera)

More G-force head motion, rotation, sideways movement and speed-driven road bumpiness in the
cockpit view, with a live window (the backslash key, `\`; `--bind_head_motion=<key>` picks
another) to set every intensity while driving. The mouse pointer shows while it (or the tonemap
window) is open.

The mod has two halves:

- **Data** (any build): `Install-HeadMotion.ps1` writes a tuned `Media\Camera\CameraPhysics.xml`
  from the game's original and a preset. It adds the layers the game lacks.
- **Code** (this branch's build, Rev 1 discs): the backslash window scales those layers live and saves
  its intensities in `head_motion.ini` beside `graphics.toml`. Without the data half it still
  scales the game's own layers.

## How the game does it

The cockpit camera's motion is data: `<DriverCam>` in `Media\Camera\CameraPhysics.xml` (48
layers). Each layer maps an input (`Gs_Longitudinal`, `Gs_Lateral`, slip, bumps, collisions,
speed, suspension, head tracking) through a curve and an optional spring (`SpringK`,
`SpringDPercent`) to an output: `CarSpaceXYZOffset` / `CameraSpaceXYZOffset` (metres),
`CarSpaceYPROffset` / `CameraSpaceYPROffset` (degrees: x yaw, y pitch, z roll), impulses, FOV,
vignette, tone. Each sign of an input has its own layer (clamp `[-1, 0]` or `[0, 1]`). Noise
layers (`Perlin`, `Simplex`, `HeightGrid`, `Sin`) can also map their input to the noise frequency,
so speed-driven noise gets both stronger and faster with speed.

The game reads `CameraPhysics.xml` when the profile's `Options/CameraEffects` is on, otherwise
`CameraPhysicsSansEffects.xml` (a 27-layer `<DriverCam>`). The backslash window works on either.

The game's own G-force layers, at 1 g:

| Layer | Input | Output | Game |
|---|---|---|---|
| 0, 1 | accelerating | head back, pitch | 3 cm, 1.2 deg |
| 2, 3 | braking | head forward and down, pitch | 3 cm and 0.5 cm, 1.0 deg |
| 6, 7 | cornering | yaw, roll | 0.35 deg, 1.3 deg |
| none | cornering | sideways | none |
| 30 | speed | road texture | 1 mm side, 4 mm up |
| 35 | body pitch | pitch | 3 deg on hard dives |
| none | body roll | roll | none |

## In memory (Rev 1)

The loader `sub_82690708` picks the file and parses each section with `sub_826902B0`; a section
object's layer vector is at +0x20 (begin, end), 0x110 bytes a layer, parsed by `sub_8268F160`.
Layer fields: +0x40 Enabled, +0x44 InputType, +0x48 NoiseType, +0x4C OutputType, +0x54/+0x58
input clamp, +0x68 noise frequency mapping, +0x6C/+0x80 its curve, +0x98 NoiseFreq, +0x9C
NoiseSeed, +0xA0/+0xA4 noise range, +0xA8 InputToParamMapping, +0xAC/+0xC0 its curve (inputs,
outputs), +0xD4 mirrored, +0xE0 Param (x, y, z, w), +0xF0 ImpulseInputSizeCutoff, +0xF4
ImpulseDelay, +0xF8 Sprung, +0xFC SpringK, +0x100 SpringDPercent. Enum values are in
`src/head_motion.h`. Inputs the stock file never uses: `RPM`, `WindBuffer`, `ShoulderYaw`,
`ShoulderRoll`; outputs: `Saturation`, `Sepia`, `Blur`.

The section objects are the cameras. Each camera's update calls `sub_82378C20`, which runs the
evaluator `sub_82345D10` on the camera's layers (camera + 0x20) with the camera's car (camera +
0x14). Each layer's output (layer + 0x10) is summed after the vector: +0x10 car-space
yaw/pitch/roll (radians), +0x20 car-space xyz (metres), +0x30 camera-space yaw/pitch/roll, +0x40
camera-space xyz, +0x50 FOV, then tone, vignette and the steering wheel; `sub_822AEA38` clamps
them (rotations to +-pi, pitch +-pi/2, positions +-3 m). The horizon correction adds its pitch and
roll to the car-space sums there.

The view's own world matrix is two pointers behind the cockpit camera (on a Rev 1 test drive:
`cam 0x504>0x41C>0x3D0`, stored forward, up, right, with its inverse nearby). The camera's +0x14
is not the car body: nothing behind it travels. Pointers in guest memory are followed only into
committed, readable pages (`QueryRegionInfo`): the range-access query reports reserved pages as
readable, and reading one crashed the game.

## The window

- **Muscle** (large-scale corrections, the head's mass held by the neck: acceleration, braking,
  cornering, body lean) and **Brain** (processed corrections to quick disturbances: surface bumps,
  road bumpiness, high-speed shake, slip, collisions) each have a strength, a sluggishness (the
  springs' response time: stiffness / sluggishness squared), their own movement axes (side, up,
  fore-aft) and rotation axes (yaw, pitch, roll), and their sources, each of which can move to
  the other group. By default the brain is quicker (0.75) and the muscles slower (1.4) than the
  camera file.
- **Horizon correction** (muscle): how much the view levels its pitch and roll to the world;
  100 % locks it to the horizon. It follows with the muscles' sluggishness. It calibrates itself
  while you drive (the window shows how far it is):
  1. Up to two pointers behind the cockpit camera, a few objects a frame, it finds the view's
     world matrix: the rotation that travels, stays upright and points the way it travels.
  2. With the correction above 0 %, the view wiggles 1 degree in pitch for 2 s, then in roll, and
     the view's tilt from frame to frame is matched against the head's sums, which gives which way
     the game's pitch and roll turn it. A poor match tries again.
  Then the car's tilt is the view's minus the head's last frame, and the correction cancels that
  share of car plus head. `--fm4_head_motion_attitude` (`<car|cam>:<site>:<rows>:<pitch
  sign>:<roll sign>`, as the calibration logs it) skips the calibration;
  `--fm4_head_motion_probe=true` logs the rotations found twice a second.
- **Soft suspension** (brain): how much a soft spring (20 Hz at 0 %, 1.5 Hz at 100 %) smooths the
  brain group's quick motion, its layers without a spring of their own (bumps, road, shake).
- What the head reacts to (per source), and road bumpiness at low and high speed.

## Presets

- `immersive` (the installer's default): about 2.5x the game's G-force motion, 6 cm sideways in
  corners, head roll with the body's roll, and road texture and undulation (movement and
  rotation) that grow with speed.
- `test`: the first spike (G-force only).

## Files

- `make_camera_physics.py`: writes a tuned file from the original and a preset. Presets name
  each layer they change by index and check its input and output types.
- `Install-HeadMotion.ps1 [-GameFolder <game>] [-Preset <name>]`: keeps the original once as
  `CameraPhysics.xml.head-motion-original` (checked by hash) and installs the preset from it.
- `Uninstall-HeadMotion.ps1 [-GameFolder <game>]`: puts the original back.
- `src/head_motion.*` (logic, `tests/head_motion_test.cpp`) and `src/head_motion_debug.*` (the
  hooks' side and the backslash window).

Logs: the installer's `head-motion.log` (in `logs` beside the game folder, else here); the game's
`runtime.log` has "Head motion" lines (the file loaded, every cockpit layer, each applied change).

The game's file is not in this repository; the installer generates the tuned one on your PC.
