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

Each layer's input comes from `sub_82345198`, a switch on the input type that asks the camera's
car (`*(target + 0x2D2C)`) for it. The slip inputs (Slip, Slip_Lateral, Slip_Longitudinal) are each
a load-weighted mean over the four wheels: sum(slip x load) / sum(load), the slip from per-wheel
fields at car + 0x420 x wheel + 0x1130 (combined), + 0x10D8 (lateral) and + 0x10C0 (longitudinal),
the load the wheel's normal force (two components, floored at 0) over a quarter of the car's
weight (mass x 9.80665 / 4), so 1 is a static share and an airborne wheel counts 0.

The section objects are the cameras. Each camera's update calls `sub_82378C20`, which runs the
evaluator `sub_82345D10` on the camera's layers (camera + 0x20) with the camera's car (camera +
0x14). Each layer's output (layer + 0x10) is summed after the vector: +0x10 car-space
yaw/pitch/roll (radians), +0x20 car-space xyz (metres), +0x30 camera-space yaw/pitch/roll, +0x40
camera-space xyz, +0x50 FOV, then tone, vignette and the steering wheel; `sub_822AEA38` clamps
them (rotations to +-pi, pitch +-pi/2, positions +-3 m). The horizon correction adds its pitch and
roll to the car-space sums there.

The cockpit camera's update (`sub_8268CF90`, vtable 0x82004D0C + 0xC) keeps no matrix of its
own: it stores the eye at +0xC0 and the look-at point at +0xD0, through its target at +0x14
(vtable 0x82002750). The target's +0x2D2C is the car (vtable 0x820080B4), whose local-to-world
transform (+0x414: `sub_82309970`, `sub_823099C8`) works on the body at car - 0x950: position at
+0x00, then rows right (+0x10), up (+0x20) and forward (+0x30) of four floats. Forward is the
eye-to-look-at direction; right puts the left-hand-drive seat at -x. The head's summed pitch and
roll turn the view against Attitude's signs: +20 degrees of game pitch looks down, +20 of roll
lifts the right side (measured by setting the constant-tilt layer 39 to those values).

Pointers in guest memory are read only in committed, readable pages (`QueryRegionInfo`): the
range-access query reports reserved pages as readable, and reading one crashed the game.

## The window

One tab per camera view (cockpit, hood, bumper, near and far chase), each with every setting below,
under a switch for the whole mod. Changes save themselves a second later to `head_motion.ini`
(`global.enabled`, then `<view>.<setting>` lines; a file from before views is the cockpit's).
Off (a view's own switch or the mod's) is the game's own camera: the mod reads the game's file the
installer kept (`CameraPhysics.xml.head-motion-original`), writes its values back and disables the
layers the tuned file added. Every view starts as tuned on the test PC (`CockpitDefaults()` for the cockpit,
`OutsideViewDefaults()` for the chase, hood and bumper views, which sway further); "Copy the
cockpit's settings" copies the cockpit's current settings into another view.

- **Muscle** (large-scale corrections, the head's mass held by the neck: acceleration, braking,
  cornering, body lean) and **Brain** (processed corrections to quick disturbances: surface bumps,
  road bumpiness, high-speed shake, slip, collisions) each have a strength, a sluggishness (the
  springs' response time: stiffness / sluggishness squared), their own movement axes (side, up,
  fore: the head moving forward, aft: moving back) and rotation axes (yaw, pitch, roll), and their sources, each of which can move to
  the other group. By default the brain is quicker (0.75) and the muscles slower (1.4) than the
  camera file.
- **Fore and aft** are split by which way each layer moves the head: param z (+ is forward) times
  what its input mapping can give over its clamp range. Braking moves it forward, accelerating
  back; layers that move it both ways (collisions, speed noise) take the mean of fore and aft. A
  settings file's old `fore_aft` sets both.
- **Horizon correction** (muscle): how much the view levels its pitch and roll to the world;
  100 % locks it to the horizon. It follows with the muscles' sluggishness. Every frame it reads
  the car body's attitude (above) and cancels that share of the car's pitch and roll plus the
  head's. Nothing to calibrate. Tested: at 100 %, the head forced to +20 degrees of pitch, then
  of roll, left the view level.
- **Suspension smoothing** (brain, 0-200 %, 200 % by default): a smoothing filter on the brain
  group's movements only, never the muscles'. Its factor is the car's softness times the setting:
  a spring from 20 Hz (factor 0, nothing filtered) down to 1.2 Hz (factor 1); a brain layer with a
  spring of its own keeps the softer one. The window shows the car's softness, its ride frequency,
  springs and mass, and the filter.
  The softness is read live from the car being driven, tuning and upgrades included: its body's
  mass (+0xD0, the database's CurbWeight), front weight share (+0x15B8) and per wheel (four blocks
  0x420 apart) the spring rate (+0x1B5C) and bump damping (+0x1B60), both stored times the mass. 85 %
  of it is the ride frequency (sqrt of spring over each axle's weight share, on a log scale from
  the softest stock cars in the game's database, index 9.1, to the stiffest, 22.6), 15 % the
  damping against it. A stock Abarth 500: 65 %, ride ~2 Hz, filter ~3.3 Hz.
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
