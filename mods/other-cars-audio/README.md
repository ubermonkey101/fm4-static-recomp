# Other cars' volume mod

Makes the other cars louder than the game mixes them, to hear who is near without turning
everything up. It is set on the game's own **AUDIO** options page, as a second slider under the
master volume:

| Setting | Values | Default |
|---|---|---|
| OTHER CARS VOLUME | 100 to 400 % of the game's own volume, in steps of 10 | 100: the game as it was |

It applies while the slider moves, and at once to a race that is paused. Leaving the page without
keeping the changes, or restoring the defaults, treats it like the page's other settings. The
player's own car is never changed. The setting is kept in `other_cars_audio.ini` in the config
folder; `--fm4_other_cars_volume` is the value used until that file exists.

Rev 1 only, like the other mods here. The slider needs the page without the SUBTITLES choice: with
that choice the page has no room for it, and stays the game's own.

## How it works

- **The volume.** Each car's audio update gives all its sounds one group volume, and FMOD stops
  that at 1 in three places: the game's wrapper, the group and the voice's connection to the mixer.
  Two hooks let the group of a car the camera does not follow go past 1. Everything else the game
  does (distance, doppler, the master volume, fades) still applies on top.
- **The slider.** The page's own layout has one slider and five choices. The multiscreen setup's
  has four choices and two sliders in the same style, so the page is made from that file, with its
  title and heading texts replaced, and gets one more item. That file has the description column
  too, but transparent and without its text's name; the mod shows it and finds the text by path.

## Files

| File | What |
|---|---|
| `src/other_cars_audio.cpp` | The setting and the page's rows, no game code |
| `src/other_cars_audio_game.cpp` | The hooks (`config/rexglue/analysis/fragments-rev1.toml`) and the setting's file |
| `tests/` | Unit tests (`fm4_unit_tests`, tag `[other_cars_audio]`) |
