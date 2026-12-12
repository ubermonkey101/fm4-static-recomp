# Lens effects mod

A camera lens over the race picture: **barrel distortion** that bends the picture towards its
edges, and **horizontal streaks** from every bright pixel on screen (the sun, glints on cars and
glass, bright sky through trees), in the style of Forza Horizon 5, and a **soft glow** around
them. One switch on the launcher's
MODS page (**LENS EFFECTS**, game option `--fm4_lens_effects`), with these settings:

| Setting | Option | Default |
|---|---|---|
| Distortion | `fm4_lens_distortion` | 30 % (0 to 100; the whole picture stays on screen; 100 magnifies the centre 1.43x) |
| Colour fringe | `fm4_lens_fringe` | 0 % |
| Sharp distortion | `fm4_lens_sharp` | on: DLSS or FSR 2/3/4 upscale up to 1.25x larger than the screen while distorting |
| Streaks | `fm4_lens_streaks` | 100 % (0 to 200) |
| Streak length | `fm4_lens_streak_length` | 60 % of the screen width |
| Streak threshold | `fm4_lens_streak_threshold` | 85 % (the brightest channel; the brightest streak furthest) |
| Glow | `fm4_lens_glow` | 50 % (0 to 200) |
| Glow size | `fm4_lens_glow_size` | 30 % (of a quarter of the screen's height) |
| Glow falloff | `fm4_lens_glow_falloff` | 50 % (0: wide and even, 100: tight) |
| Dirty lens | `fm4_lens_dirt` | 50 % (0 to 200) |
| Dirt amount | `fm4_lens_dirt_amount` | 100 % (0 to 200) |
| Dirt size | `fm4_lens_dirt_size` | 100 % (50 to 200) |
| Ghosts | `fm4_lens_ghosts` | 0 % |

The debug overlay (F3) has a **Lens effects** section with the settings as sliders for the
session and a view of only what streaks, to tune the threshold.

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

The streaks: a bright pass at half the width and height that keeps only the squared excess over
the threshold, and cuts a pixel to a fifth when a ring around it is as bright (an area, not a
highlight); then a horizontal-only pyramid, up to 10 levels: halvings, then doublings that add
each wider level back at 1.7 times, so a small highlight's light is carried out along a long tail
instead of staying a glow. The bright pass itself is not added back, so a highlight gets no extra
glow of its own. The result is limited softly to 1, tinted blue-white and added to the scene.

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
