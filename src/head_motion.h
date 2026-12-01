// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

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
  float spring_k = 0;              // +0xFC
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
  // Brain: how much the view levels itself to the horizon (roll and pitch against the world),
  // 0 to 1; at 1 it stays locked to the horizon.
  float horizon = 0.0f;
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

// The layer as the settings make it from its file values: param scaled by master, its source,
// and its source's group's strength and axis (movement or rotation, by the output); its spring
// (sprung offsets and impulses) by that group's sluggishness; road bumpiness's curve by speed.
// Types and everything else stay. A disabled
// layer or a kOther one comes back unchanged.
Layer Apply(const Layer& file, const Settings& settings);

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

// Where the car's rotation matrix is and how to read it (fm4_head_motion_attitude), as
// "<car|cam>:<offset>:<rows>:<pitch sign>:<roll sign>", for example "car:0x1C0:ruf:1:-1".
// The matrix is three rows of four floats from the car object (the camera's +0x14) or the camera
// object; <rows> says which axis each stored row is (r, u, f; upper case: the row is that axis
// negated). The signs turn the game's head pitch and roll into Attitude's (nose up, right side
// down positive).
struct AttitudeSource {
  bool from_car = true;
  uint32_t offset = 0;
  std::array<int, 3> axis_row{0, 1, 2};      // the stored row holding right, up, forward
  std::array<float, 3> axis_sign{1, 1, 1};   // -1 when that row is the axis negated
  float pitch_sign = 1;
  float roll_sign = 1;
  bool operator==(const AttitudeSource&) const = default;
};
std::optional<AttitudeSource> ParseAttitudeSource(std::string_view text);
// The car's attitude from the three stored rows (x, y, z each).
Attitude AttitudeFromStoredRows(const AttitudeSource& source,
                                const std::array<std::array<float, 3>, 3>& rows);

// One "key = value" per line; Parse skips unknown keys, clamps values and keeps defaults for
// what is missing. Nothing parseable gives std::nullopt.
std::string Serialize(const Settings& settings);
std::optional<Settings> Parse(std::string_view text);

}  // namespace fm4_static_recomp::headmotion
