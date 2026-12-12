// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <string>

// The lens effects mod (mods/lens-effects): barrel distortion, horizontal streaks from bright
// pixels, a glow and a dirty lens, drawn by the ShiftGlue SDK's presenter on the scene without the HUD
// (linux/patches/sdk-0001-lens-effects.patch). The game's fm4_lens_* options, in percent, are
// mapped onto the SDK's present_lens_* settings here.
namespace fm4_static_recomp::lens {

// Whether the SDK this build uses draws lens effects (its present_lens_* settings exist).
bool Available();

// Whether the mod is on (fm4_lens_effects).
bool Enabled();

// Maps the fm4_lens_* options onto the SDK's settings; call once the command line is parsed and
// after any change. While the picture is distorted, the upscalers' mirror pasting
// (present_upscaler_mirrors) is turned off so the mirrors bend with the cabin around them; it
// comes back as it was otherwise.
void Apply();

// The F3 section: the settings as sliders for the session, and a view of what streaks.
void DrawDebugSection();

// Pure mapping, for tests: the SDK's value for an option's percent.
struct SdkValues {
  double distortion = 0.0;
  double fringe = 0.0;
  double overscan = 1.0;
  double streaks = 0.0;
  double streak_length = 0.6;
  double streak_threshold = 0.85;
  double ghosts = 0.0;
  double glow = 0.0;
  double glow_size = 0.3;
  double glow_falloff = 0.5;
  double dirt = 0.0;
  double dirt_amount = 1.0;
  double dirt_size = 1.0;
};
struct Options {
  bool enabled = true;
  double distortion_percent = 30.0;
  double fringe_percent = 0.0;
  bool sharp = true;
  double streaks_percent = 100.0;
  double streak_length_percent = 60.0;
  double streak_threshold_percent = 85.0;
  double ghosts_percent = 0.0;
  double glow_percent = 50.0;
  double glow_size_percent = 30.0;
  double glow_falloff_percent = 50.0;
  double dirt_percent = 50.0;
  double dirt_amount_percent = 100.0;
  double dirt_size_percent = 100.0;
};
SdkValues ToSdk(const Options& options);

}  // namespace fm4_static_recomp::lens
