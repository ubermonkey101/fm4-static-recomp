# Look around mod

The right stick turns the camera you are in about its own pivot point, smoothly and as far as you
push it. It never jumps to another view.

- **Cockpit:** the interior stays drawn the whole time. Stick down turns your head round to look
  back through the cabin (seats, rear window); it never switches to the view from outside the
  car's rear. The same goes for left and right: the head turns, the eye stays in the seat.
- **Bumper and hood:** the camera turns where it is, without moving out to the car's edge.
- **Chase cameras:** the camera swings round the car as far as you push the stick, easing all the
  way instead of cutting.

How far you push sets how much of the turn you get: full right looks 90 degrees right, half right
45, full down 180. Pulled straight down, the head turns over the side you last pushed (the right at
first). Let go and it turns back ahead. The look-back button (RB on the default layout) still looks
back, as a turn inside the car.

In the cockpit the head also leans toward the side you push: no lean looking to the side (90
degrees), rising evenly to the full lean looking straight back (180), so you see past the seat to
the rear seats and window. Stick down-left leans left, down-right leans right. The full lean is
**LEAN WHEN LOOKING BACK** on the MODS page (0 to 0.6 m, 0.3 by default; `fm4_look_around_lean`).

Switch it off on the launcher's **MODS** page (**LOOK AROUND**) or with `--fm4_look_around=false`;
off gives the game's own fixed look directions.

Rev 1 only. It reads player 1's stick; split screen is not handled yet (both players' cameras
would follow player 1's stick).

## How it works

The cockpit, bumper and hood cameras share one update (`sub_8268CF90`). It turns the look with an
angle spring at the camera + 0xE4 toward a target the game sets to fixed angles (0, 45, 90, 135,
180 degrees each way). A gap of 60 degrees or more makes the spring jump straight to the target,
and a byte in the spring makes it jump to 180. Once the look settles on 90, 135 or 180 degrees the
update moves the eye to the car's side or rear edge, 0.61 m out from its bounds: that is the
external look-back view.

The mod's hooks (`config/rexglue/analysis/fragments-rev1.toml`, `src/game_hooks.cpp`):

| Hook | Where | What |
|---|---|---|
| `Fm4CockpitLookStep` | `0x8268CFF0`, before the spring step | the stick's yaw becomes the target; the jump-to-180 byte becomes a target of 180 |
| `Fm4CockpitFixedLookView` | `0x8268D010`, the spring settled | skips the move of the eye outside the car |
| `Fm4CameraLookSpringStep` | the chase cameras' update | the stick's yaw becomes the chase look target (not while the mouse's hold look is in use) |
| `Fm4AngleSpringCut` | the spring's 60-degree cut | the look springs ease the whole way |
| `Fm4CockpitEye` | `0x8268D1A4`, the eye in car space at r1 + 80 before it goes to the world | the cockpit's head leans sideways (+x is the car's right) |
| `Fm4CameraLookingAway` | `0x82691B68`, the cockpit's "looking away" (true past 45 degrees) | answers no for the cockpit camera, so the game keeps drawing the car |

The look spring's byte at +0 also sets the angle straight to any target beyond 45 degrees; the
mod clears it each frame, so the turn eases.

The logic (stick to yaw) is `src/look_around.cpp`, tested in `tests/look_around_test.cpp`; the
game side is `src/look_around_game.cpp`.

## Log

Every line starts `Look around:` in the runtime log: whether the mod is on, each change of camera,
stick and the game's own target (with the target the mod set and the spring's angle), a line a
second while the stick turns the camera, and each time the game would have moved the eye outside.
