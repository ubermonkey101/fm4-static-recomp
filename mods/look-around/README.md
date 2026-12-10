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
45. Let go and it turns back ahead. The look-back button (RB on the default layout) still looks
back, as a turn inside the car. The turn is four times as quick as the game's own look (its
smoothing cut by 75%).

In the cockpit the stick is split between the driver's window and the cabin. The third of the
stick's circle on the window side (from up round to 120 degrees toward the window) turns the head
out of the window, up to 120 degrees. The other two thirds turn it toward the cabin, one for one
with the stick: across the cabin at 90, straight back at full down (180), and on past 180 as the
stick carries on round toward the window side, until it reaches the window's third at 240 degrees
and the look comes round to the window side. The cabin's side comes from where the driver sits, so
a right-hand-drive car is the mirror image. Letting go while looking back past 170 degrees turns
the head back the way it came, across the cabin.

The head also leans: toward the cabin when looking back over it (none at 90 degrees, the full lean
from 180 on), toward the window when looking out of it past 90 degrees. The lean slides rather than
jumps where the look comes round from the cabin's side to the window's. The full lean is **LEAN
WHEN LOOKING BACK** on the MODS page (0 to 0.6 m, 0.3 by default; `fm4_look_around_lean`).

Bumper, hood and chase cameras keep the even mapping: right 90, left 90, down 180 over the side
last pushed (the right at first).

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
