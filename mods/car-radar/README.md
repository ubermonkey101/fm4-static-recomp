# Car radar mod

A radar seen from above that fades in when other cars come near the player: the player's car in
the middle with its nose up, the cars around it as outlines pointing the way they face (white far
off, amber then red as they close in), and a bar on the rim on the side a car is alongside. It
fades out again once nobody is within range. One switch on the launcher's MODS page (**CAR
RADAR**, game option `--fm4_car_radar`), with these settings. It comes up when a car is inside
70 % of the range (so 14 m at 20 m) and stays up until the nearest is past 80 %; while it's up, it
shows every car out to the full range.

Settings:

| Setting | Option | Default |
|---|---|---|
| Also in the chase views | `fm4_car_radar_external_views` | off: only the cockpit, hood and bumper views |
| Range | `fm4_car_radar_range` | 20 m (10 to 40) |
| Size | `fm4_car_radar_size` | 0.8 (0.5 to 2) |
| Opacity | `fm4_car_radar_opacity` | 0.5 (0.3 to 1) |
| Height on screen | `fm4_car_radar_y` | 0.7 of the screen down (`fm4_car_radar_x` across, 0.5, has no launcher setting) |

The radar shows only while driving (not in the pause menu, replays or the results), and leaves out
cars more than 5 m above or below the player (bridges, crossovers).

The debug overlay (F3) has a **Car radar** section: which camera is in use and whether the radar
shows in it, how many cars are in range, a **Show the radar now** box (any view, cars near or not)
for placing it, and the settings as sliders for the session.

The look and behaviour were designed after the Assetto Corsa app
[Car Radar](https://github.com/itsjustdel/Car-Radar) (range, fading at the edge, warnings for a
car alongside). That project has no licence, so none of its code is used: this is a
reimplementation.

## Files

| Folder | What |
|---|---|
| `src/car_radar.cpp` | The logic, no game code: cars in the player's frame, the fades, the side warnings |
| `src/car_radar_game.cpp` | The game side: the race's cars, the camera in use, what the overlay draws; the options |
| `src/car_radar_overlay.cpp` | The drawing (ImGui) and the F3 section |
| `tests/` | Unit tests (`fm4_unit_tests`, tag `[car_radar]`) |

## What it reads in the game (Rev 1)

- The cars: every `CAICar` (vtable `0x82003010`, the player's too, `+0x14` = 0 for the human) seen
  by the constructor hook `Fm4AiCarCreated`, whose `CCarDynamics` (`[+0x818] - 0x960`, vtable
  `0x8200316C`) stepped lately (`LogCarStep`). The dynamics hold the position at `+0x10` and the
  orientation's rows at `+0x20` (right, up, forward, 16 bytes each).
  (`mods/ai-drivers/SPIKE-ai-emotes.md`, section 1.)
- The camera: the cockpit, hood and bumper cameras' update `sub_8268CF90` (hook
  `Fm4InCarCameraUpdate`, `config/rexglue/analysis/fragments-rev1.toml`) and the chase cameras'
  look spring step (`Fm4CameraLookSpringStep`). Whichever ran in the last few frames is the view.

## Logs

The game log's `Car radar:` lines: the cars found, the camera as it changes, the player's rows
checked against its velocity once a race, and a line every 5 s while the radar shows.
