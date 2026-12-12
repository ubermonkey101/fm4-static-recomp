// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include <catch2/catch_test_macros.hpp>

#include <limits>

#include "other_cars_audio.h"

using namespace fm4_static_recomp::otheraudio;

TEST_CASE("The slider's value stays in range and on a step", "[other_cars_audio]") {
  CHECK(ClampPercent(100) == 100);
  CHECK(ClampPercent(0) == 100);
  CHECK(ClampPercent(1000) == 400);
  CHECK(ClampPercent(254) == 250);
  CHECK(ClampPercent(256) == 260);
  CHECK(ClampPercent(std::numeric_limits<double>::quiet_NaN()) == 100);
}

TEST_CASE("The setting survives a round trip through its file", "[other_cars_audio]") {
  CHECK(!ParseSettings(""));
  CHECK(!ParseSettings("other_cars_volume = loud\n"));
  CHECK(ParseSettings("other_cars_volume = 250\n") == 250);
  CHECK(ParseSettings("other_cars_volume = 9000\n") == 400);
  const std::string first = FormatSettings("", 180);
  CHECK(ParseSettings(first) == 180);
  CHECK(ParseSettings(FormatSettings(first, 300)) == 300);
}

TEST_CASE("The page's rows: four choices, the master volume, the other cars",
          "[other_cars_audio]") {
  for (uint32_t i = 0; i < kChoiceRows; ++i) {
    CHECK(RowAt(i) == Row::kChoice);
  }
  CHECK(RowAt(4) == Row::kMaster);
  CHECK(RowAt(5) == Row::kOtherCars);
}
