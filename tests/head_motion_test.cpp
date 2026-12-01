#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "head_motion.h"

using namespace fm4_static_recomp::headmotion;
using Catch::Approx;

namespace {

Layer MakeLayer(uint32_t input, uint32_t output, float clamp_min, float clamp_max) {
  Layer layer;
  layer.input = input;
  layer.output = output;
  layer.clamp_min = clamp_min;
  layer.clamp_max = clamp_max;
  layer.mapping = kThreePoint;
  layer.curve_in = {0, 0.25f, 1, 0, 0};
  layer.curve_out = {0, 0.55f, 1, 0, 0};
  return layer;
}

// The game's layer 30: speed-driven Perlin from 0 mph, side 1 mm and up 4 mm.
Layer RoadTexture() {
  Layer layer = MakeLayer(kSpeedMph, kCarXyzOffset, 0, 190);
  layer.noise = 1;
  layer.curve_in = {0, 70.4f, 140.4f, 0, 0};
  layer.curve_out = {0, 0.51f, 0.7f, 0, 0};
  layer.param = {0.001f, 0.004f, 0, 0};
  return layer;
}

}  // namespace

TEST_CASE("Layers are grouped by what they react to", "[head_motion]") {
  CHECK(Classify(MakeLayer(kGsLongitudinal, kCarXyzOffset, -0.0f, 1)) == Source::kAcceleration);
  CHECK(Classify(MakeLayer(kGsLongitudinal, kCarYprOffset, -1.5f, 0.000003f)) == Source::kBraking);
  CHECK(Classify(MakeLayer(kGsLateral, kCarYprOffset, -1, 0)) == Source::kCornering);
  CHECK(Classify(MakeLayer(kSuspensionBiasLateral, kCarYprOffset, -1, 1)) == Source::kBody);
  CHECK(Classify(MakeLayer(19, kCarYprOffset, 0, 4)) == Source::kSurfaceBumps);
  CHECK(Classify(MakeLayer(7, kCameraYprImpulse, -3, 0)) == Source::kCollisions);
  CHECK(Classify(MakeLayer(10, kCameraYprOffset, -2, 2)) == Source::kSlip);
  CHECK(Classify(RoadTexture()) == Source::kRoadBumpiness);

  Layer shake = RoadTexture();
  shake.curve_in = {140, 190, 240, 0, 0};
  CHECK(Classify(shake) == Source::kSpeedShake);

  // Not head motion: FOV and vignette outputs, the constant tilt, speed without noise.
  CHECK(Classify(MakeLayer(kSpeedMph, 8, 0, 261)) == Source::kOther);
  CHECK(Classify(MakeLayer(kConstantOne, kCarYprOffset, 0, 0)) == Source::kOther);
  CHECK(Classify(MakeLayer(kSpeedMph, kCarXyzOffset, -1, 261)) == Source::kOther);
}

TEST_CASE("Default settings leave every layer as the file has it", "[head_motion]") {
  Layer layer = MakeLayer(kGsLateral, kCarYprOffset, 0, 1);
  layer.param = {0.8f, 0, -3, 0};
  layer.sprung = true;
  layer.spring_k = 485;
  const Layer applied = Apply(layer, Settings{});
  CHECK(applied.param == layer.param);
  CHECK(applied.spring_k == layer.spring_k);
  CHECK(applied.curve_out == layer.curve_out);
}

TEST_CASE("Param scales by master, source and the output's axes", "[head_motion]") {
  Layer roll = MakeLayer(kGsLateral, kCarYprOffset, 0, 1);
  roll.param = {0.8f, 0.5f, -3, 7};
  Layer side = MakeLayer(kGsLateral, kCarXyzOffset, 0, 1);
  side.param = {0.06f, 0.01f, 0.02f, 7};

  Settings s;
  s.master = 2;
  s.source[size_t(Source::kCornering)] = 1.5f;
  s.rotation = {1, 0, -0.5f};      // yaw kept, pitch off, roll halved and turned round
  s.translation = {2, 1, 1};

  const Layer r = Apply(roll, s);
  CHECK(r.param[0] == Approx(0.8f * 3));
  CHECK(r.param[1] == Approx(0));
  CHECK(r.param[2] == Approx(-3 * 3 * -0.5f));
  CHECK(r.param[3] == 7);  // w is not an axis

  const Layer t = Apply(side, s);
  CHECK(t.param[0] == Approx(0.06f * 3 * 2));
  CHECK(t.param[1] == Approx(0.01f * 3));
}

TEST_CASE("Response scales the springs of G-force layers only", "[head_motion]") {
  Settings s;
  s.response = 2;
  Layer braking = MakeLayer(kGsLongitudinal, kCarXyzOffset, -1.5f, 0);
  braking.sprung = true;
  braking.spring_k = 176;
  CHECK(Apply(braking, s).spring_k == Approx(352));

  Layer slip = MakeLayer(10, kCameraYprOffset, -2, 2);
  slip.sprung = true;
  slip.spring_k = 750;
  CHECK(Apply(slip, s).spring_k == Approx(750));

  braking.sprung = false;
  CHECK(Apply(braking, s).spring_k == Approx(176));
}

TEST_CASE("Road bumpiness's curve follows the low and high speed multipliers", "[head_motion]") {
  Settings s;
  s.bump_low_speed = 0.5f;
  s.bump_high_speed = 3;
  const Layer road = RoadTexture();
  const Layer applied = Apply(road, s);
  CHECK(applied.curve_out[0] == Approx(0));  // 0 x anything
  // 70.4 mph is 42 % of the way from 20 to 140 mph.
  const float t = (70.4f - kBumpLowMph) / (kBumpHighMph - kBumpLowMph);
  CHECK(applied.curve_out[1] == Approx(0.51f * (0.5f + 2.5f * t)));
  CHECK(applied.curve_out[2] == Approx(0.7f * 3));  // above 140 mph: the high multiplier
  CHECK(applied.param == road.param);               // the source multiplier is 1

  Layer braking = MakeLayer(kGsLongitudinal, kCarXyzOffset, -1.5f, 0);
  CHECK(Apply(braking, s).curve_out == braking.curve_out);
}

TEST_CASE("Off, a disabled layer and other layers come back unchanged", "[head_motion]") {
  Settings s;
  s.master = 3;
  Layer layer = MakeLayer(kGsLateral, kCarYprOffset, 0, 1);
  layer.param = {1, 1, 1, 0};
  s.enabled = false;
  CHECK(Apply(layer, s).param == layer.param);
  s.enabled = true;
  layer.enabled = false;
  CHECK(Apply(layer, s).param == layer.param);
  Layer fov = MakeLayer(kSpeedMph, 8, 0, 261);
  fov.param = {8, 0, 0, 0};
  CHECK(Apply(fov, s).param == fov.param);
}

TEST_CASE("Settings survive a save and load", "[head_motion]") {
  Settings s;
  s.enabled = false;
  s.master = 1.25f;
  s.source[size_t(Source::kRoadBumpiness)] = 2.5f;
  s.translation = {-1, 0.5f, 2};
  s.rotation = {0.75f, 1, -1.5f};
  s.response = 1.5f;
  s.bump_low_speed = 0.25f;
  s.bump_high_speed = 2;
  const auto loaded = Parse(Serialize(s));
  REQUIRE(loaded);
  CHECK(*loaded == s);
}

TEST_CASE("Loading clamps values, skips junk and keeps defaults", "[head_motion]") {
  const auto loaded = Parse("master = 99\r\nbraking = -2\nnonsense\nroll = -9\nresponse = 0\n"
                            "cornering = abc\nunknown = 3\n");
  REQUIRE(loaded);
  CHECK(loaded->master == kMultiplierMax);
  CHECK(loaded->source[size_t(Source::kBraking)] == 0);
  CHECK(loaded->rotation[2] == -kMultiplierMax);
  CHECK(loaded->response == kResponseMin);
  CHECK(loaded->source[size_t(Source::kCornering)] == 1);
  CHECK(loaded->enabled);
  CHECK_FALSE(Parse("nothing here\n"));
  CHECK_FALSE(Parse(""));
}
