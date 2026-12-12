// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "../src/lens_effects.h"

using Catch::Matchers::WithinAbs;
using fm4_static_recomp::lens::Options;
using fm4_static_recomp::lens::ToSdk;

TEST_CASE("Lens effects: the defaults distort and streak", "[lens_effects]") {
  const auto values = ToSdk(Options{});
  CHECK_THAT(values.distortion, WithinAbs(0.3, 1e-9));
  CHECK_THAT(values.streaks, WithinAbs(1.0, 1e-9));
  CHECK_THAT(values.overscan, WithinAbs(1.25, 1e-9));
  CHECK_THAT(values.ghosts, WithinAbs(0.0, 1e-9));
  CHECK_THAT(values.glow, WithinAbs(0.5, 1e-9));
  CHECK_THAT(values.glow_size, WithinAbs(0.3, 1e-9));
  CHECK_THAT(values.glow_falloff, WithinAbs(0.5, 1e-9));
  CHECK_THAT(values.dirt, WithinAbs(0.5, 1e-9));
  CHECK_THAT(values.streak_threshold, WithinAbs(0.85, 1e-9));
}

TEST_CASE("Lens effects: off draws nothing", "[lens_effects]") {
  Options options;
  options.enabled = false;
  const auto values = ToSdk(options);
  CHECK(values.distortion == 0.0);
  CHECK(values.streaks == 0.0);
  CHECK(values.fringe == 0.0);
  CHECK(values.ghosts == 0.0);
  CHECK(values.glow == 0.0);
  CHECK(values.dirt == 0.0);
}

TEST_CASE("Lens effects: options are clamped to their ranges", "[lens_effects]") {
  Options options;
  options.distortion_percent = 250.0;
  options.streaks_percent = -5.0;
  options.streak_length_percent = 1.0;
  options.streak_threshold_percent = 120.0;
  options.glow_percent = 500.0;
  options.glow_size_percent = 500.0;
  options.dirt_percent = 500.0;
  options.dirt_size_percent = 1.0;
  options.sharp = false;
  const auto values = ToSdk(options);
  CHECK_THAT(values.distortion, WithinAbs(1.0, 1e-9));
  CHECK_THAT(values.streaks, WithinAbs(0.0, 1e-9));
  CHECK_THAT(values.streak_length, WithinAbs(0.1, 1e-9));
  CHECK_THAT(values.streak_threshold, WithinAbs(1.0, 1e-9));
  CHECK_THAT(values.overscan, WithinAbs(1.0, 1e-9));
  CHECK_THAT(values.glow, WithinAbs(2.0, 1e-9));
  CHECK_THAT(values.glow_size, WithinAbs(1.0, 1e-9));
  CHECK_THAT(values.dirt, WithinAbs(2.0, 1e-9));
  CHECK_THAT(values.dirt_size, WithinAbs(0.5, 1e-9));
}
