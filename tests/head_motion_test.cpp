#include <cmath>
#include <string>
#include <string_view>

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
  muscle.translation = {2, 1, 1, 1};
  GroupSettings& brain = s.group[size_t(Group::kBrain)];
  brain.translation = {3, 1, 1, 1};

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

namespace {

// A car as the game holds it: the database's stock values times the mass.
CarSuspension Car(float mass, float front_share, float spring_front, float spring_rear,
                  float bump_front, float bump_rear) {
  return {mass, front_share, {spring_front * mass, spring_rear * mass},
          {bump_front * mass, bump_rear * mass}};
}

}  // namespace

TEST_CASE("The car's softness comes from its springs, mass and damping", "[head_motion]") {
  // The Abarth 500 as read from the game in a race (stock: 50.375 / 27.125 springs, 9.3 mass).
  const auto abarth = CarSoftness({9.3f, 0.65f, {468.488f, 252.263f}, {36.3751f, 19.5867f}});
  REQUIRE(abarth);
  CHECK(abarth->ride_hz == Approx(0.16f * 12.45f).epsilon(0.01));
  CHECK(abarth->value == Approx(0.645f).epsilon(0.01));
  // A soft classic and a Le Mans prototype from the database's stock values.
  const auto dino = CarSoftness(Car(10.79568f, 0.41f, 17.138f, 24.662f, 1.6f, 2.3f));
  const auto prototype = CarSoftness(Car(7.5f, 0.47f, 120.4375f, 135.8125f, 12.2f, 13.8f));
  REQUIRE(dino);
  REQUIRE(prototype);
  CHECK(dino->value > abarth->value);
  CHECK(dino->value > 0.85f);
  CHECK(prototype->value < 0.1f);
  CHECK(dino->ride_hz < abarth->ride_hz);
  CHECK(prototype->ride_hz > abarth->ride_hz);
  // Less damping for the same springs: a little softer.
  const auto floaty = CarSoftness({9.3f, 0.65f, {468.488f, 252.263f}, {20.0f, 10.0f}});
  REQUIRE(floaty);
  CHECK(floaty->value > abarth->value);
  // Numbers that are not a car's.
  CHECK_FALSE(CarSoftness({0, 0.65f, {468, 252}, {36, 19}}));
  CHECK_FALSE(CarSoftness({9.3f, 1.5f, {468, 252}, {36, 19}}));
  CHECK_FALSE(CarSoftness({9.3f, 0.65f, {0, 252}, {36, 19}}));
}

TEST_CASE("The brain's suspension filter: a factor, not a multiplier", "[head_motion]") {
  CHECK(BrainFilterFactor(0.6f, 1) == Approx(0.6f));
  CHECK(BrainFilterFactor(0.6f, 0.5f) == Approx(0.3f));
  CHECK(BrainFilterFactor(0.8f, 2) == Approx(1));  // capped
  CHECK(BrainFilterFactor(0.8f, 0) == 0);
  CHECK_FALSE(BrainFilter(0));
  CHECK_FALSE(BrainFilter(0.01f));
  CHECK(SpringHz(BrainFilter(0.02f)->k) < 20.0f);
  CHECK(SpringHz(BrainFilter(1)->k) == Approx(1.2f));
  CHECK(BrainFilter(0.6f)->k < BrainFilter(0.3f)->k);  // softer car, lower cutoff

  Settings s;
  const float factor = 0.6f;
  const Layer road = RoadTexture();  // road bumpiness: brain, no spring of its own
  CHECK_FALSE(Apply(road, s, 0).sprung);  // no filter: as the file has it
  const Layer filtered = Apply(road, s, factor);
  CHECK(filtered.sprung);
  CHECK(filtered.spring_k == Approx(BrainFilter(factor)->k));
  CHECK(filtered.spring_d == Approx(0.7f));
  CHECK(filtered.param == road.param);  // smoothed, not scaled

  // A brain layer with a stiffer spring of its own gets the filter's softer one.
  Layer slip = MakeLayer(10, kCameraYprOffset, -2, 2);
  slip.sprung = true;
  slip.spring_k = 20000;
  slip.spring_d = 0.46f;
  const Layer slip_filtered = Apply(slip, s, factor);
  CHECK(slip_filtered.spring_k == Approx(BrainFilter(factor)->k));
  CHECK(slip_filtered.spring_d == Approx(0.46f));
  // ... and keeps its own when that is already softer.
  slip.spring_k = 10;
  CHECK(Apply(slip, s, factor).spring_k < BrainFilter(factor)->k);

  // The muscles are never filtered.
  Layer side = MakeLayer(kGsLateral, kCarXyzOffset, 0, 1);
  CHECK_FALSE(Apply(side, s, 1).sprung);
  Layer braking = MakeLayer(kGsLongitudinal, kCarXyzOffset, -1.5f, 0);
  braking.sprung = true;
  braking.spring_k = 50000;
  s.group[size_t(Group::kMuscle)].sluggishness = 1;
  CHECK(Apply(braking, s, 1).spring_k == Approx(50000));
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


TEST_CASE("Each view has its own settings; each starts as tuned", "[head_motion]") {
  const ViewSettings defaults = DefaultViewSettings();
  CHECK(defaults[size_t(View::kCockpit)] == CockpitDefaults());
  CHECK(defaults[size_t(View::kCockpit)].group[0].translation[0] == Approx(-0.49f));
  CHECK(defaults[size_t(View::kCockpit)].group[0].translation[2] == Approx(1.5f));
  CHECK(defaults[size_t(View::kHood)] == OutsideViewDefaults());
  CHECK(defaults[size_t(View::kHood)].group[0].translation[0] == Approx(-1.75f));
  CHECK(defaults[size_t(View::kHood)].group[0].translation[2] == Approx(5.0f));
  for (const Settings& s : defaults) {
    CHECK(s.enabled);
    CHECK(s.horizon == Approx(0.65f));
    CHECK(s.suspension == Approx(2));
  }
  const Settings neutral = NeutralSettings();
  CHECK(neutral.horizon == 0);
  CHECK(neutral.group[0].sluggishness == 1);
  CHECK(neutral.group[1].sluggishness == 1);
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
  CHECK(text.find("cockpit.horizon = 0.650") != std::string::npos);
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
  CHECK((*loaded)[size_t(View::kCockpit)].bump_low_speed == Approx(0.65f));
  CHECK((*loaded)[size_t(View::kHood)].master == Approx(2));
  CHECK((*loaded)[size_t(View::kChase)] == OutsideViewDefaults());
  CHECK_FALSE(ParseViews("nothing\n"));
}

namespace {

constexpr std::string_view kCameraXml = R"(<CameraPhysics>
  <FollowCam NumLayers="1">
    <Layer Enabled="1" InputType="SpeedMPH" NoiseType="Simplex" OutputType="CameraSpaceXYZOffset" InputToParamMapping="Linear" Param.x="0.002" Param.y="0.032" Param.z="0.031" Param.w="0.000000" Sprung="0"/>
  </FollowCam>
  <DriverCam NumLayers="2">
    <Layer Enabled="1" InputType="Gs_Longitudinal" NoiseType="None" OutputType="CarSpaceXYZOffset" InputToParamMapping="ThreePoint" InputToParamCurveInput0="0.0" InputToParamCurveOutput0="0.0" InputToParamCurveInput1="0.25" InputToParamCurveOutput1="0.55" InputToParamCurveInput2="1.0" InputToParamCurveOutput2="1.0" Param.x="-0.000000" Param.y="-0.000001" Param.z="-0.030000" Param.w="0.000000" Sprung="1" SpringK="287.100159" SpringDPercent="1.965292"/>
    <Layer Enabled="0" InputType="Gs_Lateral" NoiseType="None" OutputType="CarSpaceYPROffset" InputToParamMapping="Linear" Param.x="0.35" Param.y="0" Param.z="-1.3" Param.w="0" Sprung="0"/>
  </DriverCam>
</CameraPhysics>
)";

}  // namespace

TEST_CASE("The game's camera file is read per view", "[head_motion]") {
  const VanillaLayers views = ParseCameraPhysics(kCameraXml);
  REQUIRE(views[size_t(View::kChase)].size() == 1);
  REQUIRE(views[size_t(View::kCockpit)].size() == 2);
  CHECK(views[size_t(View::kHood)].empty());
  const Layer& accel = views[size_t(View::kCockpit)][0];
  CHECK(accel.enabled);
  CHECK(accel.input == kGsLongitudinal);
  CHECK(accel.output == kCarXyzOffset);
  CHECK(accel.mapping == kThreePoint);
  CHECK(accel.param[2] == Approx(-0.03f));
  CHECK(accel.curve_out[1] == Approx(0.55f));
  CHECK(accel.sprung);
  CHECK(accel.spring_k == Approx(287.100159f));
  CHECK(accel.spring_d == Approx(1.965292f));
  CHECK_FALSE(views[size_t(View::kCockpit)][1].enabled);
  CHECK(views[size_t(View::kChase)][0].noise == 2);  // Simplex
}

TEST_CASE("Off puts the game's own layer back and disables the tuned file's own", "[head_motion]") {
  const VanillaLayers views = ParseCameraPhysics(kCameraXml);
  const Layer& original = views[size_t(View::kCockpit)][0];
  // The installed (tuned) layer: same types, 8 cm instead of 3, a softer spring.
  Layer tuned = original;
  tuned.param[2] = -0.08f;
  tuned.spring_k = 100;
  tuned.curve_out[1] = 0.9f;
  const Layer back = Vanilla(tuned, &original);
  CHECK(back.param[2] == Approx(-0.03f));
  CHECK(back.spring_k == Approx(287.100159f));
  CHECK(back.curve_out[1] == Approx(0.55f));
  CHECK(back.enabled);

  // A layer only the tuned file has.
  Layer added = tuned;
  added.output = kCarYprOffset;
  CHECK_FALSE(Vanilla(added, nullptr).enabled);

  // Types that differ: not the same layer, so the installed file's values stay.
  Layer other = tuned;
  other.input = kSpeedMph;
  const Layer kept = Vanilla(other, &original);
  CHECK(kept.param[2] == Approx(-0.08f));

  // A layer without a spring keeps what memory holds there.
  const Layer& lateral = views[size_t(View::kCockpit)][1];
  Layer in_memory = lateral;
  in_memory.enabled = true;
  in_memory.spring_k = 42;
  in_memory.sprung = true;  // the soft suspension's
  const Layer off = Vanilla(in_memory, &lateral);
  CHECK_FALSE(off.sprung);
  CHECK(off.spring_k == Approx(42));
  CHECK_FALSE(off.enabled);  // disabled in the game's file
}

TEST_CASE("The global switch is saved and read", "[head_motion]") {
  CHECK(ParseGlobalEnabled(""));
  CHECK(ParseGlobalEnabled("cockpit.master = 1\n"));
  CHECK_FALSE(ParseGlobalEnabled(SerializeGlobalEnabled(false)));
  CHECK(ParseGlobalEnabled(SerializeGlobalEnabled(true)));
  const std::string file = SerializeGlobalEnabled(false) + SerializeViews(DefaultViewSettings());
  CHECK_FALSE(ParseGlobalEnabled(file));
  const auto views = ParseViews(file);  // the views ignore the global line
  REQUIRE(views);
  CHECK(*views == DefaultViewSettings());
}

TEST_CASE("The old fixed suspension setting is not read as the new smoothing", "[head_motion]") {
  const auto views = ParseViews("cockpit.suspension = 0.000\nhood.suspension = 0.500\n");
  // Nothing parseable for the new setting: the defaults stand.
  CHECK_FALSE(views);
  const auto mixed = ParseViews("cockpit.master = 1\ncockpit.suspension = 0\n");
  REQUIRE(mixed);
  CHECK((*mixed)[size_t(View::kCockpit)].suspension == Approx(2));
  CHECK((*mixed)[size_t(View::kHood)].suspension == Approx(2));
  const auto saved = ParseViews("cockpit.suspension_smoothing = 0.4\n");
  REQUIRE(saved);
  CHECK((*saved)[size_t(View::kCockpit)].suspension == Approx(0.4f));
}

TEST_CASE("Fore and aft scale the head moving forward and back apart", "[head_motion]") {
  // The game's cockpit layers 0 (accelerating: head back) and 2 (braking: head forward).
  Layer accel = MakeLayer(kGsLongitudinal, kCarXyzOffset, 0, 1);
  accel.curve_in = {0, 0.25f, 1, 0, 0};
  accel.curve_out = {0, 0.55f, 1, 0, 0};
  accel.param = {0, 0, -0.03f, 0};
  Layer brake = MakeLayer(kGsLongitudinal, kCarXyzOffset, -1.5f, 0);
  brake.curve_in = {-1.5f, -1, 0, 0, 0};
  brake.curve_out = {-1.1f, -1, 0, 0, 0};
  brake.param = {0, 0.005f, -0.03f, 0};
  // Layer 14: a linear mapping of a collision both ways.
  Layer hit = MakeLayer(kWorldCollision, kCarXyzOffset, -11.5f, 11);
  hit.mapping = 0;
  hit.param = {0, 0, 0.016f, 0};
  Layer noise = RoadTexture();
  noise.param = {0, 0, 0.01f, 0};
  CHECK(ForeAftDirection(accel) == -1);
  CHECK(ForeAftDirection(brake) == 1);
  CHECK(ForeAftDirection(hit) == 0);
  CHECK(ForeAftDirection(noise) == 0);
  // A one-way curve whose clamp reaches past its first point is still one way.
  Layer push = MakeLayer(kSpeedMph, kCarXyzOffset, -1, 240);
  push.curve_in = {145, 190, 240, 0, 0};
  push.curve_out = {0, 1, 3, 0, 0};
  push.param = {0, 0, -0.4f, 0};
  CHECK(ForeAftDirection(push) == -1);

  Settings s;
  s.group[size_t(Group::kMuscle)].translation = {1, 2, 3, 0.5f};
  s.group[size_t(Group::kBrain)].translation = {1, 1, 3, 1};
  CHECK(Apply(accel, s).param[2] == Approx(-0.03f * 0.5f));  // aft
  CHECK(Apply(brake, s).param[2] == Approx(-0.03f * 3));     // fore
  CHECK(Apply(brake, s).param[1] == Approx(0.005f * 2));     // up is not fore-aft
  CHECK(Apply(hit, s).param[2] == Approx(0.016f * 2));       // both ways: the mean
}

TEST_CASE("A saved fore_aft sets both fore and aft", "[head_motion]") {
  const auto views = ParseViews("hood.muscle_fore_aft = 2.5\ncockpit.brain_aft = 0.5\n");
  REQUIRE(views);
  const GroupSettings& hood = (*views)[size_t(View::kHood)].group[size_t(Group::kMuscle)];
  CHECK(hood.translation[2] == Approx(2.5f));
  CHECK(hood.translation[3] == Approx(2.5f));
  const GroupSettings& brain = (*views)[size_t(View::kCockpit)].group[size_t(Group::kBrain)];
  CHECK(brain.translation[2] == Approx(1.99f));
  CHECK(brain.translation[3] == Approx(0.5f));
  const std::string text = SerializeViews(*views);
  CHECK(text.find("hood.muscle_fore = 2.500") != std::string::npos);
  CHECK(text.find("hood.muscle_aft = 2.500") != std::string::npos);
  CHECK(text.find("fore_aft") == std::string::npos);
}
