#include <cmath>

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

TEST_CASE("Default settings keep amounts and make the brain quicker, the muscles slower",
          "[head_motion]") {
  Layer roll = MakeLayer(kGsLateral, kCarYprOffset, 0, 1);
  roll.param = {0.8f, 0, -3, 0};
  roll.sprung = true;
  roll.spring_k = 485;
  const Layer r = Apply(roll, Settings{});
  CHECK(r.param == roll.param);
  CHECK(r.curve_out == roll.curve_out);
  CHECK(r.spring_k < roll.spring_k);  // cornering is muscle: softer spring, slower

  Layer slip = MakeLayer(10, kCameraYprOffset, -2, 2);
  slip.param = {0.5f, 0, 0, 0};
  slip.sprung = true;
  slip.spring_k = 750;
  const Layer s = Apply(slip, Settings{});
  CHECK(s.param == slip.param);
  CHECK(s.spring_k > slip.spring_k);  // slip is brain: stiffer spring, quicker
}

TEST_CASE("Sources start in their group and can move", "[head_motion]") {
  const Settings defaults;
  for (Source source : {Source::kAcceleration, Source::kBraking, Source::kCornering, Source::kBody}) {
    CHECK(defaults.source_group[size_t(source)] == Group::kMuscle);
  }
  for (Source source : {Source::kSurfaceBumps, Source::kRoadBumpiness, Source::kSpeedShake,
                        Source::kSlip, Source::kCollisions}) {
    CHECK(defaults.source_group[size_t(source)] == Group::kBrain);
  }
  Settings s;
  s.group[size_t(Group::kMuscle)].strength = 2;
  s.group[size_t(Group::kBrain)].strength = 0.5f;
  Layer side = MakeLayer(kGsLateral, kCarXyzOffset, 0, 1);
  side.param = {0.06f, 0, 0, 0};
  CHECK(Apply(side, s).param[0] == Approx(0.12f));
  s.source_group[size_t(Source::kCornering)] = Group::kBrain;
  CHECK(Apply(side, s).param[0] == Approx(0.03f));
}

TEST_CASE("Param scales by master, source and its group's strength and axes", "[head_motion]") {
  Layer roll = MakeLayer(kGsLateral, kCarYprOffset, 0, 1);  // cornering: muscle
  roll.param = {0.8f, 0.5f, -3, 7};
  Layer side = MakeLayer(kGsLateral, kCarXyzOffset, 0, 1);
  side.param = {0.06f, 0.01f, 0.02f, 7};
  Layer jolt = MakeLayer(7, kCameraXyzImpulse, -3, 0);  // collisions: brain
  jolt.param = {0.1f, 0, 0, 0};

  Settings s;
  s.master = 2;
  s.source[size_t(Source::kCornering)] = 1.5f;
  GroupSettings& muscle = s.group[size_t(Group::kMuscle)];
  muscle.strength = 0.5f;
  muscle.rotation = {1, 0, -0.5f};  // yaw kept, pitch off, roll halved and turned round
  muscle.translation = {2, 1, 1};
  GroupSettings& brain = s.group[size_t(Group::kBrain)];
  brain.translation = {3, 1, 1};

  const Layer r = Apply(roll, s);  // 2 x 1.5 x 0.5
  CHECK(r.param[0] == Approx(0.8f * 1.5f));
  CHECK(r.param[1] == Approx(0));
  CHECK(r.param[2] == Approx(-3 * 1.5f * -0.5f));
  CHECK(r.param[3] == 7);  // w is not an axis

  const Layer t = Apply(side, s);  // 1.5 x muscle side 2
  CHECK(t.param[0] == Approx(0.06f * 1.5f * 2));
  CHECK(t.param[1] == Approx(0.01f * 1.5f));

  CHECK(Apply(jolt, s).param[0] == Approx(0.1f * 2 * 3));  // master 2 x brain side 3
}

TEST_CASE("Sluggishness scales each group's springs, impulses too", "[head_motion]") {
  Settings s;
  s.group[size_t(Group::kMuscle)].sluggishness = 2;  // twice as slow: stiffness / 4
  s.group[size_t(Group::kBrain)].sluggishness = 0.5f;  // twice as quick: stiffness x 4
  Layer braking = MakeLayer(kGsLongitudinal, kCarXyzOffset, -1.5f, 0);
  braking.sprung = true;
  braking.spring_k = 176;
  CHECK(Apply(braking, s).spring_k == Approx(44));

  Layer slip = MakeLayer(10, kCameraYprOffset, -2, 2);
  slip.sprung = true;
  slip.spring_k = 750;
  CHECK(Apply(slip, s).spring_k == Approx(3000));

  Layer jolt = MakeLayer(7, kCameraYprImpulse, -3, 0);  // impulses have a spring, unflagged
  jolt.spring_k = 131;
  CHECK(Apply(jolt, s).spring_k == Approx(524));

  braking.sprung = false;  // no spring: left alone
  CHECK(Apply(braking, s).spring_k == Approx(176));
}

TEST_CASE("Attitude comes from the rotation rows", "[head_motion]") {
  const Attitude level = AttitudeFromRows({1, 0, 0}, {0, 1, 0}, {0, 0, 1});
  CHECK(level.pitch == Approx(0));
  CHECK(level.roll == Approx(0));
  // Nose up 30 degrees: forward tips up, up tips back.
  const float c = std::cos(0.5236f), sn = std::sin(0.5236f);
  const Attitude nose_up = AttitudeFromRows({1, 0, 0}, {0, c, -sn}, {0, sn, c});
  CHECK(nose_up.pitch == Approx(0.5236f));
  CHECK(nose_up.roll == Approx(0));
  // Right side down 20 degrees.
  const float c2 = std::cos(0.349f), s2 = std::sin(0.349f);
  const Attitude right_down = AttitudeFromRows({c2, -s2, 0}, {s2, c2, 0}, {0, 0, 1});
  CHECK(right_down.roll == Approx(0.349f));
  CHECK(right_down.pitch == Approx(0));
}

TEST_CASE("Horizon correction takes away that share of the tilt", "[head_motion]") {
  const Attitude car{0.1f, -0.2f};
  const Attitude head{0.02f, 0.05f};
  const Attitude none = HorizonCorrection(car, head, 0);
  CHECK(none.pitch == Approx(0));
  CHECK(none.roll == Approx(0));
  const Attitude locked = HorizonCorrection(car, head, 1);
  CHECK(car.pitch + head.pitch + locked.pitch == Approx(0));
  CHECK(car.roll + head.roll + locked.roll == Approx(0));
  const Attitude half = HorizonCorrection(car, head, 0.5f);
  CHECK(half.roll == Approx(0.075f));
  CHECK(HorizonCorrection(car, head, 3).roll == Approx(locked.roll));  // clamped to 1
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
  s.group[0] = {1.5f, 2.25f, {-1, 0.5f, 2}, {0.75f, 1, -1.5f}};
  s.group[1] = {0.5f, 0.5f, {1, 2, 3}, {-1, 0, 1}};
  s.source_group[size_t(Source::kSlip)] = Group::kMuscle;
  s.source_group[size_t(Source::kBody)] = Group::kBrain;
  s.horizon = 0.6f;
  s.bump_low_speed = 0.25f;
  s.bump_high_speed = 2;
  const auto loaded = Parse(Serialize(s));
  REQUIRE(loaded);
  CHECK(*loaded == s);
}

TEST_CASE("Loading clamps values, skips junk and keeps defaults", "[head_motion]") {
  // "response" is the old single spring setting: skipped, the groups keep their defaults.
  const auto loaded = Parse("master = 99\r\nbraking = -2\nnonsense\nroll = -9\nresponse = 0\n"
                            "brain_sluggishness = 0\nhorizon = 7\ncornering = abc\nunknown = 3\n");
  REQUIRE(loaded);
  CHECK(loaded->master == kMultiplierMax);
  CHECK(loaded->source[size_t(Source::kBraking)] == 0);
  // The old shared "roll" goes to both groups.
  CHECK(loaded->group[0].rotation[2] == -kMultiplierMax);
  CHECK(loaded->group[1].rotation[2] == -kMultiplierMax);
  CHECK(loaded->group[size_t(Group::kBrain)].sluggishness == kSluggishnessMin);
  CHECK(loaded->group[size_t(Group::kMuscle)].sluggishness == Settings{}.group[0].sluggishness);
  CHECK(loaded->horizon == 1);
  CHECK(loaded->source[size_t(Source::kCornering)] == 1);
  CHECK(loaded->enabled);
  CHECK_FALSE(Parse("nothing here\n"));
  CHECK_FALSE(Parse(""));
}

TEST_CASE("The soft suspension springs brain layers without a spring", "[head_motion]") {
  const Spring off = SoftSuspension(0);
  const Spring soft = SoftSuspension(1);
  CHECK(std::sqrt(off.k) / 6.2831853f == Approx(20.0f));
  CHECK(std::sqrt(soft.k) / 6.2831853f == Approx(1.5f));
  CHECK(SoftSuspension(0.5f).k < off.k);
  CHECK(SoftSuspension(0.5f).k > soft.k);

  Settings s;
  const Layer road = RoadTexture();  // road bumpiness: brain, no spring
  CHECK_FALSE(Apply(road, s).sprung);  // 0 %: as the file has it
  s.suspension = 1;
  const Layer applied = Apply(road, s);
  CHECK(applied.sprung);
  CHECK(applied.spring_k == Approx(soft.k));
  CHECK(applied.spring_d == Approx(0.7f));

  Layer side = MakeLayer(kGsLateral, kCarXyzOffset, 0, 1);  // cornering: muscle
  CHECK_FALSE(Apply(side, s).sprung);
  Layer slip = MakeLayer(10, kCameraYprOffset, -2, 2);  // brain, with its own spring
  slip.sprung = true;
  slip.spring_k = 750;
  slip.spring_d = 0.46f;
  CHECK(Apply(slip, s).spring_d == Approx(0.46f));
}

TEST_CASE("The horizon follows with the muscles' sluggishness", "[head_motion]") {
  CHECK(HorizonFollow(0, 1) == 0);
  CHECK(HorizonFollow(0.15f, 1) == Approx(1 - std::exp(-1.0f)));
  CHECK(HorizonFollow(0.1f, 2) < HorizonFollow(0.1f, 1));  // more sluggish: slower
  CHECK(HorizonFollow(10, 1) == Approx(1));
}

namespace {

using Vec3 = std::array<float, 3>;

// Rows (right, up, forward) of a body heading `yaw`, nose up `pitch`, right side down `roll`.
std::array<Vec3, 3> Body(float yaw, float pitch, float roll) {
  const Vec3 f{std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)};
  const Vec3 r0{std::cos(yaw), 0, -std::sin(yaw)};
  const Vec3 u0{-std::sin(yaw) * std::sin(pitch), std::cos(pitch), -std::cos(yaw) * std::sin(pitch)};
  Vec3 r, u;
  for (int i = 0; i < 3; ++i) {
    r[i] = r0[i] * std::cos(roll) - u0[i] * std::sin(roll);
    u[i] = u0[i] * std::cos(roll) + r0[i] * std::sin(roll);
  }
  return {r, u, f};
}

}  // namespace

TEST_CASE("Body rows give back their attitude", "[head_motion]") {
  const auto rows = Body(1.2f, 0.1f, -0.2f);
  const Attitude a = AttitudeFromRows(rows[0], rows[1], rows[2]);
  CHECK(a.pitch == Approx(0.1f));
  CHECK(a.roll == Approx(-0.2f));
}


TEST_CASE("Each view has its own settings; the cockpit starts tuned, the rest neutral",
          "[head_motion]") {
  const ViewSettings defaults = DefaultViewSettings();
  CHECK(defaults[size_t(View::kCockpit)] == CockpitDefaults());
  CHECK(defaults[size_t(View::kCockpit)].enabled);
  CHECK(defaults[size_t(View::kCockpit)].horizon == Approx(0.55f));
  for (View view : {View::kChase, View::kChaseNear, View::kHood, View::kBumper}) {
    const Settings& s = defaults[size_t(view)];
    CHECK(s == NeutralSettings());
    CHECK(s.horizon == 0);
    CHECK(s.group[0].sluggishness == 1);
    CHECK(s.group[1].sluggishness == 1);
  }
  // Neutral leaves a layer as the file has it, springs too.
  Layer roll = MakeLayer(kGsLateral, kCarYprOffset, 0, 1);
  roll.param = {0.8f, 0, -3, 0};
  roll.sprung = true;
  roll.spring_k = 485;
  const Layer applied = Apply(roll, NeutralSettings());
  CHECK(applied.param == roll.param);
  CHECK(applied.spring_k == Approx(485));
  CHECK(std::string(ViewKey(View::kHood)) == "hood");
  CHECK(std::string(ViewLabel(View::kCockpit)) == "Cockpit");
}

TEST_CASE("View settings survive a save and load", "[head_motion]") {
  ViewSettings views = DefaultViewSettings();
  views[size_t(View::kHood)].master = 2.5f;
  views[size_t(View::kHood)].horizon = 1;
  views[size_t(View::kChase)].enabled = false;
  views[size_t(View::kBumper)].group[1].rotation = {-1, 0.5f, 2};
  const std::string text = SerializeViews(views);
  CHECK(text.find("hood.master = 2.500") != std::string::npos);
  CHECK(text.find("cockpit.horizon = 0.550") != std::string::npos);
  const auto loaded = ParseViews(text);
  REQUIRE(loaded);
  CHECK(*loaded == views);
}

TEST_CASE("A settings file from before views is the cockpit's", "[head_motion]") {
  const auto loaded = ParseViews("master = 1.5\nhorizon = 0.3\nhood.master = 2\n");
  REQUIRE(loaded);
  CHECK((*loaded)[size_t(View::kCockpit)].master == Approx(1.5f));
  CHECK((*loaded)[size_t(View::kCockpit)].horizon == Approx(0.3f));
  // What the old file does not say keeps the cockpit's defaults.
  CHECK((*loaded)[size_t(View::kCockpit)].bump_low_speed == Approx(0.49f));
  CHECK((*loaded)[size_t(View::kHood)].master == Approx(2));
  CHECK((*loaded)[size_t(View::kChase)] == NeutralSettings());
  CHECK_FALSE(ParseViews("nothing\n"));
}
