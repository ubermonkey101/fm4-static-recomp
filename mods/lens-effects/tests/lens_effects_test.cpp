// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "../src/lens_effects.h"

using Catch::Matchers::WithinAbs;
using fm4_static_recomp::lens::Options;
using fm4_static_recomp::lens::ToSdk;

TEST_CASE("Lens effects: the defaults are as tuned in the game", "[lens_effects]") {
  const auto values = ToSdk(Options{});
  CHECK_THAT(values.distortion, WithinAbs(0.25, 1e-9));
  CHECK_THAT(values.fringe, WithinAbs(0.4, 1e-9));
  CHECK_THAT(values.vignette, WithinAbs(0.29, 1e-9));
  CHECK_THAT(values.overscan, WithinAbs(1.25, 1e-9));
  CHECK_THAT(values.ghosts, WithinAbs(0.0, 1e-9));
  CHECK_THAT(values.glow, WithinAbs(1.11, 1e-9));
  CHECK_THAT(values.glow_size, WithinAbs(0.13, 1e-9));
  CHECK_THAT(values.glow_falloff, WithinAbs(0.11, 1e-9));
  CHECK_THAT(values.dirt, WithinAbs(0.0, 1e-9));
  CHECK_THAT(values.glow_threshold, WithinAbs(0.85, 1e-9));
  CHECK_THAT(values.dirt_threshold, WithinAbs(0.85, 1e-9));
  CHECK_THAT(values.dirt_size, WithinAbs(1.0, 1e-9));
}

TEST_CASE("Lens effects: off draws nothing", "[lens_effects]") {
  Options options;
  options.enabled = false;
  const auto values = ToSdk(options);
  CHECK(values.distortion == 0.0);
  CHECK(values.fringe == 0.0);
  CHECK(values.ghosts == 0.0);
  CHECK(values.glow == 0.0);
  CHECK(values.dirt == 0.0);
  CHECK(values.shake == 0.0);
  CHECK(values.vignette == 0.0);
  CHECK(values.sharpen == 0.0);
  CHECK(values.contrast == 0.0);
}

TEST_CASE("Lens effects: options are clamped to their ranges", "[lens_effects]") {
  Options options;
  options.distortion_percent = 250.0;
  options.ghosts_percent = -5.0;
  options.glow_threshold_percent = 120.0;
  options.dirt_threshold_percent = -20.0;
  options.glow_percent = 500.0;
  options.glow_size_percent = 500.0;
  options.dirt_percent = 500.0;
  options.dirt_size_percent = 1.0;
  options.sharp = false;
  const auto values = ToSdk(options);
  CHECK_THAT(values.distortion, WithinAbs(1.0, 1e-9));
  CHECK_THAT(values.ghosts, WithinAbs(0.0, 1e-9));
  CHECK_THAT(values.glow_threshold, WithinAbs(1.0, 1e-9));
  CHECK_THAT(values.dirt_threshold, WithinAbs(0.0, 1e-9));
  CHECK_THAT(values.overscan, WithinAbs(1.0, 1e-9));
  CHECK_THAT(values.glow, WithinAbs(2.0, 1e-9));
  CHECK_THAT(values.glow_size, WithinAbs(1.0, 1e-9));
  CHECK_THAT(values.dirt, WithinAbs(2.0, 1e-9));
  CHECK_THAT(values.dirt_size, WithinAbs(0.5, 1e-9));
  options.dirt_size_percent = 5000.0;
  CHECK_THAT(ToSdk(options).dirt_size, WithinAbs(10.0, 1e-9));
}

TEST_CASE("Lens effects: F3 changes go to the MODS page's lines of launcher.toml", "[lens_effects]") {
  using fm4_static_recomp::lens::LauncherKey;
  using fm4_static_recomp::lens::WithOptions;
  CHECK(LauncherKey("fm4_lens_glow_threshold") == "mod_lens_effects_glow_threshold");
  const std::string before =
      "skip_intro = true\nmod_lens_effects = true\nmod_lens_effects_dirt_amount = 80\n"
      "race_music_folder = \"D:\\\\music\"\n";
  const std::string after = WithOptions(
      before, {{"fm4_lens_dirt", "70"}, {"fm4_lens_dirt_amount", "47"}, {"fm4_lens_sharp", "false"}});
  CHECK(after ==
        "skip_intro = true\nmod_lens_effects = true\nmod_lens_effects_dirt_amount = 47\n"
        "race_music_folder = \"D:\\\\music\"\nmod_lens_effects_dirt = 70\n"
        "mod_lens_effects_sharp = false\n");
  CHECK(WithOptions(before, {}) == before);
}

TEST_CASE("Lens effects: the shake grows with speed and kicks over a kerb", "[lens_effects]") {
  using fm4_static_recomp::lens::ShakeLevel;
  using fm4_static_recomp::lens::ShakeState;
  constexpr float kTick = 1.0f / 60.0f;
  ShakeState state;
  CHECK(ShakeLevel(state, 0.0f, 0.0f, kTick) == 0.0f);
  float slow = 0, fast = 0;
  for (int i = 0; i < 60; ++i) slow = ShakeLevel(state, 25.0f, 0.0f, kTick);
  for (int i = 0; i < 60; ++i) fast = ShakeLevel(state, 80.0f, 0.0f, kTick);
  CHECK(slow > 0.0f);
  CHECK(fast > slow);
  // A hill: the vertical speed changes steadily, no kick.
  float vertical = 0, hill = 0;
  for (int i = 0; i < 60; ++i) hill = ShakeLevel(state, 80.0f, vertical += 2.0f * kTick, kTick);
  CHECK_THAT(hill, WithinAbs(fast, 1e-4));
  // A kerb: half a metre per second within a tick.
  const float kerb = ShakeLevel(state, 80.0f, vertical += 0.5f, kTick);
  CHECK(kerb > fast + 0.3f);
  float after = kerb;
  for (int i = 0; i < 90; ++i) after = ShakeLevel(state, 80.0f, vertical, kTick);
  CHECK_THAT(after, WithinAbs(fast, 0.01));
  CHECK(ShakeLevel(state, 200.0f, vertical + 50.0f, kTick) <= 1.0f);
}
