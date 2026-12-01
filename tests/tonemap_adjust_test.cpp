#include <catch2/catch_test_macros.hpp>

#include "tonemap_adjust.h"

using fm4_static_recomp::AdjustTonemapBlock;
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
  CHECK(AdjustTonemapBlock(block, 1.0f, {}));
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
  CHECK_FALSE(AdjustTonemapBlock(block, 0.0f, {}));
  CHECK(block == Catalunya());
}

TEST_CASE("Overrides replace floats by index, after the offset", "[tonemap_adjust]") {
  const auto overrides = ParseTonemapOverrides("7=0.5, 12=2");
  REQUIRE(overrides);
  REQUIRE(overrides->size() == 2);
  TonemapBlock block = Catalunya();
  CHECK(AdjustTonemapBlock(block, 1.0f, *overrides));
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
