// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The head motion mod's logic (no game or UI code): each camera view's motion layers as the game
// parsed them from Media\Camera\CameraPhysics.xml, what each one reacts to, and the settings the
// head motion window (backslash) applies to them live, per view.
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

// Which way a movement layer moves the head along fore-aft (+z is forward): +1 only forward, -1
// only back, 0 both ways or not at all. From the sign of param z times what the layer's input
// mapping can give over its clamp range (the curve held at its end points; a mapping without
// points is the input itself). Noise layers move both ways.
int ForeAftDirection(const Layer& layer);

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
  // Side, up, fore (the head moving forward) and aft (moving back); negative turns it round.
  // A layer that moves the head both ways along fore-aft (collisions, noise) takes the mean of
  // fore and aft (ForeAftDirection).
  std::array<float, 4> translation{1, 1, 1, 1};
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
  // Brain: how much the car's own suspension softness smooths the brain group's movements, 0 to
  // 2 (1 = as the car's softness says; see BrainFilterFactor). Never the muscles'.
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

inline constexpr float kSuspensionMax = 2.0f;

// The car's suspension as the game holds it for the car being driven (its body: mass, front
// weight share, and per axle the spring rate and bump damping, both stored times the mass).
struct CarSuspension {
  float mass = 0;         // the database's CurbWeight units (hundreds of kg)
  float front_share = 0;  // of the weight, 0..1
  std::array<float, 2> spring{};  // front, rear
  std::array<float, 2> bump{};
};
// How soft the car rides, 0 (a stiff race car) to 1 (the softest road cars), from its ride
// frequency (spring over the mass on each axle; 85 %, on a log scale between the stiffest and
// softest stock cars in the game's database) and its damping against that (15 %: less damping,
// more float). Also an estimate of the ride frequency in Hz. std::nullopt when the numbers are
// not a car's.
struct Softness {
  float value = 0;
  float ride_hz = 0;
};
std::optional<Softness> CarSoftness(const CarSuspension& car);

// The brain's suspension filter: softness times the setting (0..2), 0..1. At 0 nothing is
// filtered; up to 1 the brain's layers go through a spring from 20 Hz down to 1.2 Hz
// (logarithmically), damping 0.7 of critical; a layer with a spring of its own keeps the softer.
float BrainFilterFactor(float softness, float amount);
struct Spring {
  float k = 0;  // stiffness: the angular frequency squared
  float d = 0;
};
std::optional<Spring> BrainFilter(float factor);  // std::nullopt below a factor of 0.02
float SpringHz(float k);

// The layer as the settings make it from its file values: param scaled by master, its source,
// and its source's group's strength and axis (movement or rotation, by the output); its spring
// (sprung offsets and impulses) by that group's sluggishness; a brain layer through the brain's
// suspension filter (`filter_factor`, BrainFilterFactor); road bumpiness's curve by speed. Types
// and everything else stay. A disabled layer or a kOther one comes back unchanged.
Layer Apply(const Layer& file, const Settings& settings, float filter_factor = 0);

// How far (0..1) the smoothed horizon correction moves toward its target in `seconds`, following
// the muscles' sluggishness (a time constant of 0.15 s at 1).
float HorizonFollow(float seconds, float sluggishness);

// Horizon correction. The car's attitude against the world from its rotation matrix rows
// (right, up, forward; world up is +Y): pitch (nose up positive) and roll (right side down
// positive), in radians.
struct Attitude {
  float pitch = 0;
  float roll = 0;
};
Attitude AttitudeFromRows(const std::array<float, 3>& right, const std::array<float, 3>& up,
                          const std::array<float, 3>& forward);
// What to add to the head's pitch and roll so that `amount` (0..1) of the view's tilt against the
// world goes away: the car's attitude plus the head's own pitch and roll from the layers.
Attitude HorizonCorrection(const Attitude& car, const Attitude& head, float amount);

// One "key = value" per line; Parse skips unknown keys, clamps values and keeps `base` for what is
// missing. Nothing parseable gives std::nullopt.
std::string Serialize(const Settings& settings);
std::optional<Settings> Parse(std::string_view text, const Settings& base = Settings{});

// The camera views, in the order of the game's camera physics sections (its table at 0x82D70F38:
// FollowCam, FollowCam2, DriverCam, Hood, BumperHigh). Each has its own settings.
enum class View { kChase, kChaseNear, kCockpit, kHood, kBumper };
inline constexpr int kViewCount = 5;
const char* ViewKey(View view);    // the settings file's prefix: "cockpit", "hood", ...
const char* ViewLabel(View view);  // the window's tab
using ViewSettings = std::array<Settings, kViewCount>;

// The mod's defaults, as tuned on the test PC: the cockpit (CockpitDefaults) and the chase, hood
// and bumper views (OutsideViewDefaults: the cockpit's, with more muscle sway to the side and
// fore). Neutral is every multiplier 1, the camera file's springs and no horizon correction: the
// game's own feel.
Settings CockpitDefaults();
Settings OutsideViewDefaults();
Settings NeutralSettings();
ViewSettings DefaultViewSettings();

// Every view's settings, each line prefixed "<view>." ("cockpit.master = 1.000"). Parsing keeps
// each view's default for what is missing; lines without a view prefix (the settings file before
// views) belong to the cockpit. Nothing parseable gives std::nullopt.
std::string SerializeViews(const ViewSettings& views);
std::optional<ViewSettings> ParseViews(std::string_view text);

// The global switch ("global.enabled = 0|1" in the same file; on when missing). Off puts every
// view back to the game's own camera.
std::string SerializeGlobalEnabled(bool enabled);
bool ParseGlobalEnabled(std::string_view text);

// The game's own camera layers, per view, from a CameraPhysics.xml (the installer keeps the game's
// as CameraPhysics.xml.head-motion-original beside the tuned one): what the mod writes back when a
// view is off. Only the fields Apply and the off state write are read, with the input and output
// types to check them against. Missing sections are empty.
using VanillaLayers = std::array<std::vector<Layer>, kViewCount>;
VanillaLayers ParseCameraPhysics(std::string_view xml);

// A layer as the game's own file has it: `original`'s values where its types match the layer's
// (the installed file kept the game's layers in place and appended its own), else the installed
// file's; a layer the game's file does not have (one the tuned file added) is disabled.
Layer Vanilla(const Layer& file, const Layer* original);

}  // namespace fm4_static_recomp::headmotion
