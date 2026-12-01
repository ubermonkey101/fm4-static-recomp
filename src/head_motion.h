// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The head motion mod's logic (no game or UI code): the cockpit camera's motion layers as the
// game parsed them from <DriverCam> in Media\Camera\CameraPhysics.xml, what each one reacts to,
// and the intensities the head motion window (backslash) applies to them live.
namespace fm4_static_recomp::headmotion {

// The game's enum values (its name tables at 0x82056CF0, 0x82056E40, 0x82056DF0, 0x82056E18).
enum Input : uint32_t {
  kConstantOne = 0,
  kGsLateral = 1,
  kGsLongitudinal = 2,
  kWorldCollision = 3,
  kCarCollisionLongitudinal = 8,
  kSlip = 9,
  kSlipLongitudinal = 11,
  kSpeed = 12,
  kSpeedMph = 13,
  kRpm = 14,
  kSuspensionBiasLateral = 15,
  kSuspensionBiasLongitudinal = 16,
  kSurfaceBumpFL = 17,
  kSurfaceBumpRL = 20,
  kInputCount = 32,
};
enum Output : uint32_t {
  kCarYprOffset = 0,
  kCarYprImpulse = 1,
  kCarXyzOffset = 2,
  kCarXyzImpulse = 3,
  kCameraYprOffset = 4,
  kCameraYprImpulse = 5,
  kCameraXyzOffset = 6,
  kCameraXyzImpulse = 7,
  kOutputCount = 15,
};
enum Noise : uint32_t { kNoiseNone = 0, kNoiseCount = 5 };
enum Mapping : uint32_t { kThreePoint = 3, kFivePoint = 4, kMappingCount = 5 };

const char* InputName(uint32_t input);
const char* OutputName(uint32_t output);
const char* NoiseName(uint32_t noise);

// One layer's fields the mod reads (offsets in the game's 0x110-byte layer).
struct Layer {
  bool enabled = true;             // +0x40
  uint32_t input = 0;              // +0x44
  uint32_t noise = 0;              // +0x48
  uint32_t output = 0;             // +0x4C
  float clamp_min = 0;             // +0x54
  float clamp_max = 0;             // +0x58
  uint32_t mapping = 0;            // +0xA8
  std::array<float, 5> curve_in{};   // +0xAC
  std::array<float, 5> curve_out{};  // +0xC0
  std::array<float, 4> param{};    // +0xE0: metres (x side, y up, z fore-aft) or degrees (yaw, pitch, roll)
  bool sprung = false;             // +0xF8
  float spring_k = 0;              // +0xFC: the spring's stiffness, its angular frequency squared
  float spring_d = 0;              // +0x100: its damping, a share of critical damping
};

// What a layer reacts to, as the window groups them. kOther is left as the file has it (FOV,
// vignette, tone, steering wheel, head tracking, the constant head tilt, the speed push).
enum class Source {
  kAcceleration,
  kBraking,
  kCornering,
  kBody,           // the car's body pitch and roll on its suspension
  kSurfaceBumps,   // each wheel's bump on the road surface
  kRoadBumpiness,  // speed-driven noise from low speed up: rises with speed
  kSpeedShake,     // speed-driven noise from 100 mph up (the game's high-speed shake)
  kSlip,
  kCollisions,
  kOther,
};
inline constexpr int kSourceCount = int(Source::kOther);
const char* SourceName(Source source);

bool IsMotionOutput(uint32_t output);
bool IsRotationOutput(uint32_t output);
bool IsImpulseOutput(uint32_t output);
Source Classify(const Layer& layer);
int CurvePoints(const Layer& layer);  // 3, 5, or 0 for a mapping without points

// The two ways a head reacts, each with its own movement and rotation. Muscle: large-scale
// corrections, the head's mass shoved by sustained loads and held by the neck (acceleration,
// braking, cornering, the body's lean): slow. Brain: processed corrections to quick disturbances
// (bumps, road, shake, slip, hits) and the horizon correction: sharp. Which group a source is in
// is a setting.
enum class Group { kMuscle, kBrain };
inline constexpr int kGroupCount = 2;
const char* GroupName(Group group);
Group DefaultGroup(Source source);

struct GroupSettings {
  float strength = 1.0f;
  // How slowly the group's springs follow: 1 = the camera file's, 2 = twice as slow (spring
  // stiffness / 4), 0.5 = twice as quick. Layers without a spring (noise) are not affected.
  float sluggishness = 1.0f;
  std::array<float, 3> translation{1, 1, 1};  // side, up, fore-aft (negative turns it round)
  std::array<float, 3> rotation{1, 1, 1};     // yaw, pitch, roll
  bool operator==(const GroupSettings&) const = default;
};

struct Settings {
  bool enabled = true;  // false leaves every layer as the file has it
  float master = 1.0f;
  std::array<float, kSourceCount> source{1, 1, 1, 1, 1, 1, 1, 1, 1};
  std::array<Group, kSourceCount> source_group = [] {
    std::array<Group, kSourceCount> groups{};
    for (int i = 0; i < kSourceCount; ++i) groups[i] = DefaultGroup(Source(i));
    return groups;
  }();
  // By default the brain corrects quicker than the camera file, the muscles follow slower.
  std::array<GroupSettings, kGroupCount> group{GroupSettings{.sluggishness = 1.4f},
                                               GroupSettings{.sluggishness = 0.75f}};
  // Muscle: how much the view levels itself to the horizon (roll and pitch against the world),
  // 0 to 1; at 1 it stays locked to the horizon. It follows the muscles' sluggishness.
  float horizon = 0.0f;
  // Brain: how much a soft suspension smooths the brain group's quick motion (bumps, road, shake:
  // its layers without a spring of their own), 0 to 1: 0 raw, 1 through a soft spring.
  float suspension = 0.0f;
  // Road bumpiness against speed: the multiplier at kBumpLowMph and below, at kBumpHighMph and
  // above, blended in between.
  float bump_low_speed = 1.0f;
  float bump_high_speed = 1.0f;

  bool operator==(const Settings&) const = default;
};
inline constexpr float kBumpLowMph = 20.0f;
inline constexpr float kBumpHighMph = 140.0f;
inline constexpr float kMultiplierMax = 5.0f;
inline constexpr float kSluggishnessMin = 0.25f, kSluggishnessMax = 4.0f;

// The soft suspension's spring at `amount` (0..1): from 20 Hz (barely any smoothing) down to
// 1.5 Hz, logarithmically; damping 0.7 of critical.
struct Spring {
  float k = 0;
  float d = 0;
};
Spring SoftSuspension(float amount);

// The layer as the settings make it from its file values: param scaled by master, its source,
// and its source's group's strength and axis (movement or rotation, by the output); its spring
// (sprung offsets and impulses) by that group's sluggishness; a brain layer without a spring gets
// the soft suspension's; road bumpiness's curve by speed. Types and everything else stay. A
// disabled layer or a kOther one comes back unchanged.
Layer Apply(const Layer& file, const Settings& settings);

// How far (0..1) the smoothed horizon correction moves toward its target in `seconds`, following
// the muscles' sluggishness (a time constant of 0.15 s at 1).
float HorizonFollow(float seconds, float sluggishness);

// Horizon correction. The car's (or camera's) attitude against the world from its rotation
// matrix rows (right, up, forward; world up is +Y): pitch (nose up positive) and roll (right
// side down positive), in radians.
struct Attitude {
  float pitch = 0;
  float roll = 0;
};
Attitude AttitudeFromRows(const std::array<float, 3>& right, const std::array<float, 3>& up,
                          const std::array<float, 3>& forward);
// What to add to the head's pitch and roll so that `amount` (0..1) of the view's tilt against the
// world goes away: the car's attitude plus the head's own pitch and roll from the layers.
Attitude HorizonCorrection(const Attitude& car, const Attitude& head, float amount);

// Where a matrix is in memory, from an object, up to two pointers deep: an offset into the
// object, or into the object a pointer in it points to, or one further. Written "0x9A8",
// "0x56C>0x9A8" or "0x27C>0x56C>0x9A8" (pointer slots, then the offset).
using Site = uint64_t;
constexpr Site MakeSite(uint32_t offset) { return offset & 0xFFFF; }
constexpr Site MakeSite(uint32_t slot, uint32_t offset) {
  return (Site(1) << 48) | (Site(slot & 0xFFFF) << 32) | (offset & 0xFFFF);
}
constexpr Site MakeSite(uint32_t slot1, uint32_t slot2, uint32_t offset) {
  return (Site(2) << 48) | (Site(slot1 & 0xFFFF) << 32) | (Site(slot2 & 0xFFFF) << 16) |
         (offset & 0xFFFF);
}
constexpr int SiteHops(Site site) { return int(site >> 48) & 3; }
// The pointer slot of hop `i` (0 or 1).
constexpr uint32_t SiteSlot(Site site, int i) {
  return uint32_t(i == 0 ? (site >> 32) : (site >> 16)) & 0xFFFF;
}
constexpr uint32_t SiteOffset(Site site) { return uint32_t(site) & 0xFFFF; }
std::string SiteText(Site site);
std::optional<Site> ParseSite(std::string_view text);

// Where the horizon correction reads an attitude and how (fm4_head_motion_attitude, or what the
// calibration found), as "<car|cam>:<site>:<rows>:<pitch sign>:<roll sign>", for example
// "cam:0x27C>0x56C>0x9A8:ruf:1:-1". The matrix is three rows of four floats from the camera's
// car object (+0x14; the car body's own attitude) or from the camera object (the view's: the car's
// attitude plus the head's). <rows> says which axis each stored row is (r, u, f; upper case: the
// row is that axis negated). The signs turn the game's head pitch and roll into Attitude's (nose
// up, right side down positive).
struct AttitudeSource {
  bool from_car = false;
  Site site = 0;
  std::array<int, 3> axis_row{0, 1, 2};      // the stored row holding right, up, forward
  std::array<float, 3> axis_sign{1, 1, 1};   // -1 when that row is the axis negated
  float pitch_sign = 1;
  float roll_sign = 1;
  bool operator==(const AttitudeSource&) const = default;
};
std::optional<AttitudeSource> ParseAttitudeSource(std::string_view text);
std::string AttitudeSourceText(const AttitudeSource& source);
// The attitude from the three stored rows (x, y, z each).
Attitude AttitudeFromStoredRows(const AttitudeSource& source,
                                const std::array<std::array<float, 3>, 3>& rows);

// A rotation found in memory: three unit, orthogonal rows of a 4x4 matrix (row vectors, as on
// the console) and, when its fourth row is a position (the rows' fourth column 0, then 1), that.
using Vec3 = std::array<float, 3>;
struct RotationBlock {
  Site site = 0;
  std::array<Vec3, 3> rows{};
  Vec3 position{};
  bool has_position = false;
};

// Finds, while the player drives, what the horizon correction needs, with no setting:
// 1. The view's world matrix among the rotations in and behind the cockpit camera: the one whose
//    position travels, which keeps one row upright (wheels spin, so theirs do not) and has a level
//    row pointing the way it travels (forward).
// 2. Which way the game's head pitch and roll turn it: for two seconds each, the head's pitch and
//    then its roll get a small square-wave wiggle on top of what the layers do, and the view's
//    tilt from frame to frame is matched against the head's sums from frame to frame (the car's
//    own tilt changes slowly, so it drops out). A failed match tries again.
// The result is a "cam" AttitudeSource; the view's right row keeps its stored sign, which the roll
// sign takes into account.
class HorizonCalibrator {
 public:
  enum class Stage { kFindingView, kLearningSigns, kReady };

  // A sample of the rotations in and behind the camera (about 30 a second).
  void AddView(const std::vector<RotationBlock>& blocks);
  // While learning: what to add to the head's pitch and roll (game units) `seconds` into the
  // learning, and the view's matrix with the head's summed pitch and roll (game units, wiggle
  // included) of the frame it shows. Past the learning's end it decides; ShouldRestartClock() is
  // true once when a failed match starts over.
  Attitude Wiggle(float seconds) const;
  void AddResponse(const RotationBlock& view, const Attitude& head_sums, float seconds);
  bool ShouldRestartClock();

  Stage stage() const { return stage_; }
  // The view's matrix and axes, once found (its signs are not known until kReady).
  const std::optional<AttitudeSource>& view() const { return view_; }
  const std::optional<AttitudeSource>& result() const { return result_; }
  int attempts() const { return attempts_; }
  std::string Describe() const;

  static constexpr float kWiggle = 0.0175f;        // radians (1 degree)
  static constexpr float kWigglePeriod = 0.4f;     // seconds
  static constexpr float kWiggleEach = 2.0f;       // seconds of pitch, then of roll
  static constexpr float kLearningEnd = 2 * kWiggleEach + 0.2f;

 private:
  struct Track {
    bool seen = false;
    RotationBlock last;
    int frames = 0;
    std::array<int, 3> up_votes{};
    std::array<float, 3> up_sign{};
    int moving = 0;
    float distance = 0;
    std::array<float, 3> along{};
    std::array<float, 3> along_abs{};
  };
  // Lock-in of the tilt against the wiggle: the slope and correlation of tilt on wiggle.
  struct Fit {
    int n = 0;
    double t = 0, d = 0, td = 0, tt = 0, dd = 0;
    void Add(double tilt, double wiggle);
    double Slope() const;
    double Correlation() const;
  };
  void PickView();
  void Decide();

  Stage stage_ = Stage::kFindingView;
  std::vector<std::pair<Site, Track>> tracks_;
  std::optional<AttitudeSource> view_;
  std::optional<AttitudeSource> result_;
  Fit pitch_, roll_;
  std::optional<std::pair<Attitude, Attitude>> last_;  // the last (tilt, head sums)
  int attempts_ = 0;
  bool restart_clock_ = false;
  std::string last_failure_;
};

// One "key = value" per line; Parse skips unknown keys, clamps values and keeps defaults for
// what is missing. Nothing parseable gives std::nullopt.
std::string Serialize(const Settings& settings);
std::optional<Settings> Parse(std::string_view text);

}  // namespace fm4_static_recomp::headmotion
