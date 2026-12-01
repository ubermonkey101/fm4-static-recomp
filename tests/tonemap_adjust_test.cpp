#include <catch2/catch_test_macros.hpp>

#include <cmath>

#include "tonemap_adjust.h"

using fm4_static_recomp::AdjustTonemapBlock;
using fm4_static_recomp::ApplyContrast;
using fm4_static_recomp::FilmicCurveOf;
using fm4_static_recomp::FilmicCurveValid;
using fm4_static_recomp::FilmicOutput;
using fm4_static_recomp::ExposureOffsetStops;
using fm4_static_recomp::FormatTonemapBlock;
using fm4_static_recomp::ParseTonemapOverrides;
using fm4_static_recomp::TonemapBlock;

namespace {

// Catalunya's TrackSettings.xml: ToneMapAdaptiveExposure keys and exposures.
TonemapBlock Catalunya() {
  TonemapBlock block{};
  block[8] = 0.05f;
  block[9] = 0.16f;
  block[10] = 0.85f;
  block[11] = 1.0f;
  block[12] = 1.25f;
  block[13] = 0.0f;
  block[14] = 0.001f;
  block[15] = -0.5f;
  return block;
}

}  // namespace

TEST_CASE("The exposure offset is tenths of a stop within three stops", "[tonemap_adjust]") {
  CHECK(ExposureOffsetStops(0) == 0.0f);
  CHECK(ExposureOffsetStops(10) == 1.0f);
  CHECK(ExposureOffsetStops(-5) == -0.5f);
  CHECK(ExposureOffsetStops(99) == 3.0f);
  CHECK(ExposureOffsetStops(-99) == -3.0f);
}

TEST_CASE("The exposure offset shifts the auto-exposure at every key and nothing else",
          "[tonemap_adjust]") {
  TonemapBlock block = Catalunya();
  CHECK(AdjustTonemapBlock(block, 1.0f, 0, {}));
  CHECK(block[12] == 2.25f);
  CHECK(block[13] == 1.0f);
  CHECK(block[14] == 0.001f + 1.0f);
  CHECK(block[15] == 0.5f);
  TonemapBlock rest = Catalunya();
  for (size_t i = 0; i < 12; ++i) {
    CHECK(block[i] == rest[i]);
  }
  for (size_t i = 16; i < 20; ++i) {
    CHECK(block[i] == rest[i]);
  }
}

TEST_CASE("No offset and no overrides leave the block as the game made it", "[tonemap_adjust]") {
  TonemapBlock block = Catalunya();
  CHECK_FALSE(AdjustTonemapBlock(block, 0.0f, 0, {}));
  CHECK(block == Catalunya());
}

TEST_CASE("Overrides replace floats by index, after the offset", "[tonemap_adjust]") {
  const auto overrides = ParseTonemapOverrides("7=0.5, 12=2");
  REQUIRE(overrides);
  REQUIRE(overrides->size() == 2);
  TonemapBlock block = Catalunya();
  CHECK(AdjustTonemapBlock(block, 1.0f, 0, *overrides));
  CHECK(block[7] == 0.5f);
  CHECK(block[12] == 2.0f);
  CHECK(block[13] == 1.0f);
}

TEST_CASE("A bad override entry rejects the whole text", "[tonemap_adjust]") {
  CHECK(ParseTonemapOverrides("")->empty());
  CHECK_FALSE(ParseTonemapOverrides("20=1"));
  CHECK_FALSE(ParseTonemapOverrides("1=x"));
  CHECK_FALSE(ParseTonemapOverrides("1=2,"));
  CHECK_FALSE(ParseTonemapOverrides("-1=2"));
  CHECK_FALSE(ParseTonemapOverrides("1"));
}

TEST_CASE("The log names the block's vectors", "[tonemap_adjust]") {
  const std::string text = FormatTonemapBlock(Catalunya());
  CHECK(text.find("adaptiveExposure [12-15] (1.25, 0, 0.001, -0.5)") != std::string::npos);
  CHECK(text.find("filmicParams1 [0-3]") == 0);
}

namespace {

// Alps' filmicTone as the runtime log shows the block (white, shoulder, linear strength and
// angle, toe strength, numerator and denominator, exposure).
TonemapBlock Alps() {
  TonemapBlock block{};
  const float filmic[] = {1.0f, 0.6f, 0.04f, 0.63f, 0.22f, 0.003f, 0.14f, 0.309999f};
  for (size_t i = 0; i < 8; ++i) {
    block[i] = filmic[i];
  }
  return block;
}

// The picture of a scene value under the block's curve and exposure.
double Picture(const TonemapBlock& block, double scene) {
  const auto curve = FilmicCurveOf(block);
  return FilmicOutput(curve, scene * curve.exposure);
}

// The scene value the block's curve makes middle grey.
double GreyScene(const TonemapBlock& block) {
  double low = 1e-6;
  double high = 100.0;
  for (int i = 0; i < 200; ++i) {
    const double middle = std::sqrt(low * high);
    (Picture(block, middle) < 0.18 ? low : high) = middle;
  }
  return low;
}

}  // namespace

TEST_CASE("The game's filmic curve rises from 0 to 1 at its white point", "[tonemap_adjust]") {
  const auto curve = FilmicCurveOf(Alps());
  CHECK(FilmicCurveValid(curve));
  CHECK(std::abs(FilmicOutput(curve, 0.0)) < 1e-9);
  CHECK(std::abs(FilmicOutput(curve, curve.white) - 1.0) < 1e-9);
  CHECK(FilmicOutput(curve, 0.05) < FilmicOutput(curve, 0.1));
}

TEST_CASE("Contrast keeps middle grey and spreads the stops around it", "[tonemap_adjust]") {
  const TonemapBlock game = Alps();
  const double grey = GreyScene(game);
  for (const int percent : {-50, -25, 25, 50}) {
    TonemapBlock block = game;
    REQUIRE(ApplyContrast(block, percent));
    CHECK(std::abs(Picture(block, grey) - 0.18) < 1e-4);
    // More contrast: darker shadows and brighter highlights; less: the reverse.
    const bool more = percent > 0;
    CHECK((Picture(block, grey / 16) < Picture(game, grey / 16)) == more);
    CHECK((Picture(block, grey * 4) > Picture(game, grey * 4)) == more);
    // Only the linear section and the exposure change.
    for (const size_t kept : {0, 1, 4, 5, 6}) {
      CHECK(block[kept] == game[kept]);
    }
    CHECK(FilmicCurveValid(FilmicCurveOf(block)));
  }
}

TEST_CASE("Contrast's exposure matches the curves the plan was checked on", "[tonemap_adjust]") {
  // Exposure scales from the numeric check: +50 % x1.19, -50 % x0.36 on Alps.
  TonemapBlock more = Alps();
  REQUIRE(ApplyContrast(more, 50));
  CHECK(std::abs(more[7] / 0.309999 - 1.19) < 0.01);
  TonemapBlock less = Alps();
  REQUIRE(ApplyContrast(less, -50));
  CHECK(std::abs(less[7] / 0.309999 - 0.36) < 0.01);
}

TEST_CASE("Contrast leaves a curve it cannot solve, and 0, as they are", "[tonemap_adjust]") {
  TonemapBlock block = Alps();
  CHECK_FALSE(ApplyContrast(block, 0));
  CHECK(block == Alps());
  TonemapBlock broken = Alps();
  broken[6] = 0.0f;  // toe denominator
  const TonemapBlock broken_before = broken;
  CHECK_FALSE(ApplyContrast(broken, 30));
  CHECK(broken == broken_before);
  TonemapBlock empty{};
  CHECK_FALSE(ApplyContrast(empty, 30));
  CHECK(empty == TonemapBlock{});
}

TEST_CASE("Contrast is limited to 50 percent either way", "[tonemap_adjust]") {
  TonemapBlock at_limit = Alps();
  TonemapBlock beyond = Alps();
  REQUIRE(ApplyContrast(at_limit, 50));
  REQUIRE(ApplyContrast(beyond, 90));
  CHECK(at_limit == beyond);
}

TEST_CASE("AdjustTonemapBlock applies contrast with the exposure offset", "[tonemap_adjust]") {
  TonemapBlock block = Alps();
  block[12] = 1.0f;
  CHECK(AdjustTonemapBlock(block, 0.5f, 20, {}));
  CHECK(block[12] == 1.5f);
  CHECK(block[2] < Alps()[2]);
}
