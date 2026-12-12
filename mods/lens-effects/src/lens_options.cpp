// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
// The fm4_lens_* options (percent) as the SDK's present_lens_* values and as launcher.toml lines; no
// game or SDK code.
#include <algorithm>
#include <cmath>

#include "config/host_config.h"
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
  values.sharpen = Percent(options.sharpen_percent, 0.0, 100.0) / 100.0;
  values.contrast = Percent(options.contrast_percent, 0.0, 100.0) / 100.0;
  values.vignette = Percent(options.vignette_percent, 0.0, 100.0) / 100.0;
  values.shake = Percent(options.shake_percent, 0.0, 100.0) / 100.0;
  return values;
}

std::string LauncherKey(std::string_view option) {
  constexpr std::string_view kPrefix = "fm4_lens_";
  return "mod_lens_effects_" + std::string(option.substr(kPrefix.size()));
}

std::string WithOptions(std::string launcher_toml, const std::map<std::string, std::string>& options) {
  for (const auto& [option, value] : options) {
    launcher_toml = config::SetValue(launcher_toml, LauncherKey(option), value);
  }
  return launcher_toml;
}

float ShakeLevel(ShakeState& state, float speed, float vertical_speed, float seconds) {
  // From 15 m/s (54 km/h) to 85 m/s (306 km/h).
  const float t = std::clamp((speed - 15.0f) / 70.0f, 0.0f, 1.0f);
  const float from_speed = 0.35f * t * t * (3.0f - 2.0f * t);
  if (!state.started || seconds < 1.0e-4f) {
    if (!state.started) {
      state = {true, vertical_speed, 0, 0};
    }
    return std::clamp(from_speed + state.kick, 0.0f, 1.0f);
  }
  const float acceleration = (vertical_speed - state.vertical) / seconds;
  state.vertical = vertical_speed;
  state.slow += (acceleration - state.slow) * (1.0f - std::exp(-seconds / 0.25f));
  // Below 3 m/s^2 is the road; a kerb at speed is well above 10. Hardly any at walking pace.
  const float sudden = std::clamp((std::abs(acceleration - state.slow) - 3.0f) / 25.0f, 0.0f, 1.0f) *
                       std::clamp(speed / 10.0f, 0.0f, 1.0f);
  state.kick = std::max(state.kick * std::exp(-seconds / 0.18f), 0.8f * sudden);
  return std::clamp(from_speed + state.kick, 0.0f, 1.0f);
}

}  // namespace fm4_static_recomp::lens
