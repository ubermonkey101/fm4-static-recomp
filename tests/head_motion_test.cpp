#include <cmath>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_message.hpp>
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

TEST_CASE("The attitude source setting is read and checked", "[head_motion]") {
  const auto car = ParseAttitudeSource("car:0x1C0:ruf:1:-1");
  REQUIRE(car);
  CHECK(car->from_car);
  CHECK(car->site == MakeSite(0x1C0));
  CHECK(car->axis_row == std::array<int, 3>{0, 1, 2});
  CHECK(car->pitch_sign == 1);
  CHECK(car->roll_sign == -1);

  // Stored rows forward, up, right; forward negated (a right-handed camera looking down -z).
  const auto cam = ParseAttitudeSource("cam:64:Fur:+1:+1");
  REQUIRE(cam);
  CHECK_FALSE(cam->from_car);
  CHECK(cam->site == MakeSite(64));
  CHECK(cam->axis_row == std::array<int, 3>{2, 1, 0});
  CHECK(cam->axis_sign == std::array<float, 3>{1, 1, -1});
  // A level car heading along -z: forward stored as (0, 0, -1) reads as level.
  const Attitude level = AttitudeFromStoredRows(*cam, {{{0, 0, -1}, {0, 1, 0}, {1, 0, 0}}});
  CHECK(level.pitch == Approx(0));
  CHECK(level.roll == Approx(0));

  // Through pointers: *(*(cam + 0x27C) + 0x56C) + 0x9A8.
  const auto via = ParseAttitudeSource("cam:0x27C>0x56C>0x9A8:Ruf:-1:1");
  REQUIRE(via);
  CHECK(SiteHops(via->site) == 2);
  CHECK(SiteSlot(via->site, 0) == 0x27C);
  CHECK(SiteSlot(via->site, 1) == 0x56C);
  CHECK(SiteOffset(via->site) == 0x9A8);
  CHECK(SiteText(via->site) == "0x27C>0x56C>0x9A8");
  CHECK(AttitudeSourceText(*via) == "cam:0x27C>0x56C>0x9A8:Ruf:-1:1");
  CHECK(SiteText(MakeSite(0x40, 0x1C0)) == "0x40>0x1C0");
  CHECK(SiteText(MakeSite(0x1C0)) == "0x1C0");
  CHECK_FALSE(ParseAttitudeSource("car:0x40>:ruf:1:1"));
  CHECK_FALSE(ParseAttitudeSource("car:0x40>0x1C2:ruf:1:1"));
  CHECK_FALSE(ParseAttitudeSource("car:0x4>0x8>0xC>0x10:ruf:1:1"));  // three hops

  CHECK_FALSE(ParseAttitudeSource(""));
  CHECK_FALSE(ParseAttitudeSource("car:0x1C0:ruf:1"));        // a part missing
  CHECK_FALSE(ParseAttitudeSource("car:0x1C2:ruf:1:1"));      // not 4-aligned
  CHECK_FALSE(ParseAttitudeSource("car:0x1C0:rrf:1:1"));      // r twice
  CHECK_FALSE(ParseAttitudeSource("wheel:0x1C0:ruf:1:1"));
  CHECK_FALSE(ParseAttitudeSource("car:0x1C0:ruf:2:1"));
  CHECK_FALSE(ParseAttitudeSource("car:0x1C0:ruf:1:1:extra"));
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

Vec3 Negate(const Vec3& v) { return {-v[0], -v[1], -v[2]}; }

}  // namespace

TEST_CASE("Body rows give back their attitude", "[head_motion]") {
  const auto rows = Body(1.2f, 0.1f, -0.2f);
  const Attitude a = AttitudeFromRows(rows[0], rows[1], rows[2]);
  CHECK(a.pitch == Approx(0.1f));
  CHECK(a.roll == Approx(-0.2f));
}

namespace {

// A car driving round a hilly circle; the view (two pointers behind the camera) is the car's tilt
// plus the head's, with `follows` false for a matrix that ignores the head (the car body).
struct Drive {
  static constexpr float kDt = 1.0f / 30, kRadius = 40, kSpeed = 20;
  static constexpr float kPitchSign = -1, kRollSign = 1;  // how the game's sums tilt the view
  static constexpr Site kView = MakeSite(0x27C, 0x56C, 0x9A8);
  bool follows = true;
  Vec3 last{};
  float heading = 0, pitch = 0;
  Attitude shown;  // the head's sums the view shows: last frame's

  std::vector<RotationBlock> Step(int i, const Attitude& head) {
    const float t = i * kDt;
    const float theta = kSpeed * t / kRadius;
    const Vec3 position{kRadius * std::sin(theta), 5 * std::sin(2 * theta),
                        kRadius * std::cos(theta)};
    if (i > 0) {
      const Vec3 d{position[0] - last[0], position[1] - last[1], position[2] - last[2]};
      heading = std::atan2(d[0], d[2]);
      pitch = std::atan2(d[1], std::hypot(d[0], d[2]));
    }
    last = position;
    const float roll = 0.05f * std::sin(1.3f * t);
    const Attitude view_tilt = follows ? Attitude{pitch + kPitchSign * shown.pitch,
                                                  roll + kRollSign * shown.roll}
                                       : Attitude{pitch, roll};
    shown = head;
    const auto view = Body(heading, view_tilt.pitch, view_tilt.roll);
    // The view's inverse (the view matrix): rows transposed, position turned round.
    std::array<Vec3, 3> inverse;
    for (int r = 0; r < 3; ++r)
      for (int c = 0; c < 3; ++c) inverse[r][c] = view[c][r];
    const auto wheel = Body(heading, pitch + 12 * t, roll);  // spins about the right axis
    return {
        {MakeSite(0x200), Body(0, 0, 0), {0, 0, 0}, true},            // static
        {MakeSite(0x30, 0x100), wheel, position, true},
        {MakeSite(0x27C, 0x56C, 0xAA8), inverse, {-position[2], position[1], position[0]}, true},
        {kView, {view[2], view[1], Negate(view[0])}, position, true},  // stored f, u, -r
    };
  }
};

// The head's own sums: the layers' motion, larger than the wiggle.
Attitude LayerMotion(int i) {
  const float t = i * Drive::kDt;
  return {0.03f * std::sin(2 * t) + 0.01f * std::sin(17 * t),
          0.04f * std::sin(1.7f * t + 1) + 0.01f * std::sin(23 * t)};
}

}  // namespace

TEST_CASE("The calibrator finds the view and learns the head's signs", "[head_motion]") {
  HorizonCalibrator calibrator;
  Drive drive;
  int learning_from = -1;
  for (int i = 0; i < 30 * 40 && calibrator.stage() != HorizonCalibrator::Stage::kReady; ++i) {
    const bool learning = calibrator.stage() == HorizonCalibrator::Stage::kLearningSigns;
    if (learning && learning_from < 0) learning_from = i;
    const float seconds = learning ? (i - learning_from) * Drive::kDt : 0;
    const Attitude wiggle = calibrator.Wiggle(seconds);
    const Attitude layers = LayerMotion(i);
    const Attitude shown = drive.shown;  // what this step's view shows
    const auto blocks = drive.Step(i, {layers.pitch + wiggle.pitch, layers.roll + wiggle.roll});
    if (!learning) {
      calibrator.AddView(blocks);
    } else {
      calibrator.AddResponse(blocks.back(), shown, seconds);
      if (calibrator.ShouldRestartClock()) learning_from = i + 1;
    }
  }
  INFO(calibrator.Describe());
  REQUIRE(calibrator.stage() == HorizonCalibrator::Stage::kReady);
  const AttitudeSource& found = *calibrator.result();
  CHECK_FALSE(found.from_car);
  CHECK(found.site == Drive::kView);
  CHECK(found.axis_row == std::array<int, 3>{2, 1, 0});
  // The right row keeps its stored sign (stored negated here), so the roll sign turns round with
  // it: the two together read the view's roll and the head's roll the same way.
  CHECK(found.axis_sign == std::array<float, 3>{1, 1, 1});
  CHECK(found.pitch_sign == Drive::kPitchSign);
  CHECK(found.roll_sign == -Drive::kRollSign);
  CHECK(calibrator.attempts() <= 2);  // the layers' motion can spoil a try

  // What matters: with it, the correction levels the view. The view shows the car's tilt plus the
  // head's; taking the head's sums away by their signs leaves the car's, and the full correction
  // added to the head cancels both.
  drive.Step(30 * 41, {0.02f, -0.03f});
  const auto after = drive.Step(30 * 41 + 1, {}).back().rows;  // shows {0.02, -0.03}
  const Attitude view = AttitudeFromStoredRows(found, after);
  const Attitude head{found.pitch_sign * 0.02f, found.roll_sign * -0.03f};
  const Attitude car{view.pitch - head.pitch, view.roll - head.roll};
  const Attitude fix = HorizonCorrection(car, head, 1);
  // Shown next: the head's sums plus the fix in game units (sign * fix).
  const Attitude sums{0.02f + found.pitch_sign * fix.pitch, -0.03f + found.roll_sign * fix.roll};
  drive.Step(30 * 41 + 2, sums);
  const Attitude level = AttitudeFromStoredRows(found, drive.Step(30 * 41 + 3, {}).back().rows);
  // Within what the car itself tilts in the two frames between the reading and the view.
  CHECK(level.pitch == Approx(0).margin(0.01));
  CHECK(level.roll == Approx(0).margin(0.01));
  // What it found reads back through the setting's own format.
  const auto parsed = ParseAttitudeSource(AttitudeSourceText(found));
  REQUIRE(parsed);
  CHECK(*parsed == found);
}

TEST_CASE("A matrix that ignores the wiggle is not taken; the calibrator tries again",
          "[head_motion]") {
  HorizonCalibrator calibrator;
  Drive drive;
  drive.follows = false;  // the car body: the head's sums do not turn it
  int learning_from = -1;
  bool restarted = false;
  for (int i = 0; i < 30 * 20; ++i) {
    const bool learning = calibrator.stage() == HorizonCalibrator::Stage::kLearningSigns;
    if (learning && learning_from < 0) learning_from = i;
    const float seconds = learning ? (i - learning_from) * Drive::kDt : 0;
    const Attitude wiggle = calibrator.Wiggle(seconds);
    const Attitude shown = drive.shown;
    const auto blocks = drive.Step(i, wiggle);
    if (!learning) {
      calibrator.AddView(blocks);
    } else {
      calibrator.AddResponse(blocks.back(), shown, seconds);
      if (calibrator.ShouldRestartClock()) {
        restarted = true;
        learning_from = i + 1;
      }
    }
  }
  CHECK(restarted);
  CHECK(calibrator.stage() == HorizonCalibrator::Stage::kLearningSigns);
  CHECK_FALSE(calibrator.result());
  CHECK(calibrator.attempts() >= 2);
}

TEST_CASE("The calibrator waits while the car stands still", "[head_motion]") {
  HorizonCalibrator calibrator;
  const RotationBlock view{MakeSite(0x40), Body(0.3f, 0, 0), {10, 0, 10}, true};
  for (int i = 0; i < 300; ++i) {
    calibrator.AddView({view});
  }
  CHECK(calibrator.stage() == HorizonCalibrator::Stage::kFindingView);
  CHECK_FALSE(calibrator.view());
  CHECK(calibrator.Wiggle(0.5f).pitch == 0);  // no wiggle before learning
}
