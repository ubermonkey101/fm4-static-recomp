// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
// The fm4_lens_* options (percent) as the SDK's present_lens_* values; no game or SDK code.
#include <algorithm>

#include "lens_effects.h"

namespace fm4_static_recomp::lens {
namespace {

double Percent(double value, double low, double high) { return std::clamp(value, low, high); }

}  // namespace

SdkValues ToSdk(const Options& options) {
  SdkValues values;
  values.streak_length = Percent(options.streak_length_percent, 10.0, 100.0) / 100.0;
  values.streak_threshold = Percent(options.streak_threshold_percent, 50.0, 100.0) / 100.0;
  values.overscan = options.sharp ? 1.25 : 1.0;
  values.glow_size = Percent(options.glow_size_percent, 0.0, 100.0) / 100.0;
  values.glow_falloff = Percent(options.glow_falloff_percent, 0.0, 100.0) / 100.0;
  values.dirt_amount = Percent(options.dirt_amount_percent, 0.0, 200.0) / 100.0;
  values.dirt_size = Percent(options.dirt_size_percent, 50.0, 200.0) / 100.0;
  if (!options.enabled) {
    return values;
  }
  values.distortion = Percent(options.distortion_percent, 0.0, 100.0) / 100.0;
  values.fringe = Percent(options.fringe_percent, 0.0, 100.0) / 100.0;
  values.streaks = Percent(options.streaks_percent, 0.0, 200.0) / 100.0;
  values.ghosts = Percent(options.ghosts_percent, 0.0, 100.0) / 100.0;
  values.glow = Percent(options.glow_percent, 0.0, 200.0) / 100.0;
  values.dirt = Percent(options.dirt_percent, 0.0, 200.0) / 100.0;
  return values;
}

}  // namespace fm4_static_recomp::lens
