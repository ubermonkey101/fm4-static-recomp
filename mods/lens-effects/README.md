# Lens effects mod

A camera lens over the race picture: **barrel distortion** that bends the picture towards its
edges, a **soft glow** around every bright pixel on screen (the sun, glints on cars and glass),
larger the brighter the pixel, and a **dirty lens** that bright light shows up. One switch on the launcher's
MODS page (**LENS EFFECTS**, game option `--fm4_lens_effects`), with these settings:

| Setting | Option | Default |
|---|---|---|
| Distortion | `fm4_lens_distortion` | 25 % (0 to 100; a fisheye, the corners stay filled) |
| Colour fringe | `fm4_lens_fringe` | 40 % |
| Sharp distortion | `fm4_lens_sharp` | on: DLSS or FSR 2/3/4 upscale up to 1.25x larger than the screen while distorting |
| Glow | `fm4_lens_glow` | 111 % (0 to 200) |
| Glow threshold | `fm4_lens_glow_threshold` | 85 % (50 to 100; the brightest channel) |
| Glow size | `fm4_lens_glow_size` | 13 % (100: from an eighth of the screen's height around a pixel just over the threshold to all of it around a white one) |
| Glow falloff | `fm4_lens_glow_falloff` | 11 % (0: wide and even, 100: tight) |
| Dirty lens | `fm4_lens_dirt` | 0 % (0 to 200) |
| Dirt threshold | `fm4_lens_dirt_threshold` | 85 % (0 to 100; the brightest channel) |
| Dirt amount | `fm4_lens_dirt_amount` | 100 % (0 to 200) |
| Dirt size | `fm4_lens_dirt_size` | 100 % (50 to 1000) |
| Camera shake | `fm4_lens_shake` | 50 % |
| Dark corners | `fm4_lens_vignette` | 29 % |
| Sharpening | `fm4_lens_sharpen` | 0 % |
| Contrast | `fm4_lens_contrast` | 0 % |
| Ghosts | `fm4_lens_ghosts` | 0 % |

The defaults are as tuned in the game on 2026-12-12: dirt is off, so with it at 0
its settings do nothing.

The debug overlay (F3) has a **Lens effects** section with the settings as sliders and a view of
only what glows, to tune the glow threshold. A change there is saved half a second after the last one,
in whole percents, to the lines of `launcher.toml` (`mod_lens_effects_*`) the MODS page keeps; the
launcher reads them again before it plays, saves or shows the page. The view is not saved.

## Where it runs

The effects are drawn by the ShiftGlue SDK's Vulkan presenter
(`linux/patches/sdk-0001-lens-effects.patch`), on the scene without the HUD, so they show only
where the game draws a HUD over a scene (races and replays), never in menus.

- **With DLSS, FSR 2, 3 or 4** (and Neural Rendering, if any): after the upscaler, before the HUD
  is put back and before RCAS sharpening. While distorting, the upscaler writes an image larger
  than the screen by the centre's magnification (at most 1.25x), so the middle of the picture keeps
  full detail; the warp uses a Catmull-Rom filter.
- **Without one** (Off or FSR 1, the Steam Deck): at the render size, the HUD put back undistorted
  in the same pass, before the usual upscale and sharpening.

While distorting, `present_upscaler_mirrors` is turned off so the rear-view mirrors bend with the
cabin instead of being pasted back straight.

The lights: a bright pass at half the width and height keeps the squared excess over the glow
threshold of highlights (not of broad bright areas), and in alpha its fifth power, which only the
brightest have. Both go down a pyramid of eight levels from an eighth of the scene and are summed
back up. The near part (the colour, half the glow size) is around every highlight; the far part (the
alpha, four times the size) grows with the brightness. So at the defaults on a 720-line picture a
small light at 91 % has a glow of about 11 pixels, one at 97 % 34 and a white one 63. The dirt has a
pass and a pyramid of its own, with its own threshold; broad areas such as the sky light it in full.

## Building

The SDK must be built with the patch:

- **Steam Deck / Linux:** `linux/setup-linux.py` applies `linux/patches/sdk-*.patch` to the
  managed SDK checkout.
- **Windows:** the launcher's build uses the prebuilt SDK bundle, which has no lens effects. Build
  against a patched SDK source tree or a patched bundle (`tools/package-sdk.ps1`) instead.

A build with an unpatched SDK still runs: the options do nothing, the log says so once, and the F3
section says the SDK lacks the effects.

## Files

| File | What |
|---|---|
| `src/lens_effects.cpp` | The game options, their mapping onto the SDK's `present_lens_*`, the F3 section |
| `src/lens_options.cpp` | The mapping alone (unit-tested) |
| `tests/` | Unit tests (`fm4_unit_tests`, tag `[lens_effects]`) |
| `../../linux/patches/sdk-0001-lens-effects.patch` | The SDK side: the passes and shaders |

## Streak length, glow and roll-off (2026-12-11)

- **Brighter streaks are longer.** The bright pass also stores the excess to the sixth power in
  alpha. Going back up the pyramid, each level blends from its colour (every highlight) to that
  alpha in the highlights' hue (only the brightest), smoothly from the second level to the widest:
  the far part of a streak comes only from the brightest highlights, so dimmer ones stay short.
- **Roll-off to white:** the streaks, glow and ghosts are added per channel as
  `1 - headroom * exp(-light / headroom)`: a little light adds as it is, more brings the channel
  ever closer to 1 without clipping, so strong light turns the colour smoothly to white instead of
  clipping each channel (and shifting the hue).

## Flare taper, glow shape, dirty lens, full-picture warp (2026-12-11, second round)

- **Flares** no longer level off at one brightness: the soft limit sits well above white (a limit
  of 3) and only tames large bright areas. The near pyramid levels are also spread up and down,
  less at each wider level, so a flare is thick at its highlight and tapers to a thin line.
- **Glow:** seven levels from an eighth of the scene's size down, summed back up with a 3x3 tent.
  The size sets how many levels take part; the falloff shares the light between them.
- **Dirty lens:** the dust and smears are drawn once from a fixed hash (`lens_dirt.cs.glsl`) and
  stay put on the screen; a wide sum of the same levels lights them.
- **Distortion:** the source offset is the output offset times `1 - c (1 - x^2)(1 - y^2)`. The
  border maps onto itself, so nothing is cropped and nothing is empty (the radial barrel before
  lost about 10 % off the top and bottom at 30 %).

## Action camera look (2026-12-11, third round)

- **Fisheye**, replacing the border-to-border warp above (it bent most halfway out and flattened at
  the border, which read as a bulge): the flat picture is shown as an equidistant lens would see
  it, `tan(bend r) / tan(bend)`, so lines bend more towards the edges. The corner's angle is
  60 degrees times the square root of the setting; the game's own corners are at about 45, which is
  a setting of 56 %. The corners are pinned: at 50 % about 8 % is lost at the top and at the bottom
  and 3 % at each side, along the middle lines.
- **Shake** (`ShakeLevel`): a little with speed, and a kick from sudden vertical acceleration of
  the player's car body (kerbs, bumps, landings), from the radar mod's player car. Only while
  driving: none in menus, replays or on pause. The presenter moves the picture (not the HUD) with
  smooth noise, zoomed by up to 1.5 % so nothing empty shows.
- **Look:** dark corners, sharpening and contrast on the scene, before the flares are added.
- **Highlights only:** a pixel whose surroundings (12 taps, up to 9 % of the screen's height away)
  are nearly as bright loses its light, down to none, so clouds and white walls no longer glow and
  wash out. Tuned on frames of a real race (Bernese Alps at noon).

## Glow by brightness, dirt threshold and size, no streaks (2026-12-12)

The horizontal streaks and their options (`fm4_lens_streaks`, `_streak_length`, `_streak_threshold`)
are gone, with their passes; the sections above that describe them are history. Their threshold is
the **glow threshold** now, at the same default. Lines of `launcher.toml` for the old options are
ignored. Dirt size goes up to 1000 % (200 before) and grows from the middle of the picture; 100 %
looks as before. The dirt's light no longer comes from highlights alone, but from everything above
the dirt threshold.
