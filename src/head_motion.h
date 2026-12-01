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
Source Classify(const Layer& layer);
int CurvePoints(const Layer& layer);  // 3, 5, or 0 for a mapping without points

struct Settings {
  bool enabled = true;  // false leaves every layer as the file has it
  float master = 1.0f;
  std::array<float, kSourceCount> source{1, 1, 1, 1, 1, 1, 1, 1, 1};
  std::array<float, 3> translation{1, 1, 1};  // side, up, fore-aft
  std::array<float, 3> rotation{1, 1, 1};     // yaw, pitch, roll
  float response = 1.0f;  // spring stiffness of the G-force and body layers (higher: snappier)
  // Road bumpiness against speed: the multiplier at kBumpLowMph and below, at kBumpHighMph and
  // above, blended in between.
  float bump_low_speed = 1.0f;
  float bump_high_speed = 1.0f;

  bool operator==(const Settings&) const = default;
};
inline constexpr float kBumpLowMph = 20.0f;
inline constexpr float kBumpHighMph = 140.0f;
inline constexpr float kMultiplierMax = 5.0f;
inline constexpr float kResponseMin = 0.25f, kResponseMax = 4.0f;

// The layer as the settings make it from its file values: param scaled by master, source and
// axis; the springs of G-force and body layers by response; road bumpiness's curve by speed.
// Types and everything else stay. A disabled layer or a kOther one comes back unchanged.
Layer Apply(const Layer& file, const Settings& settings);

// One "key = value" per line; Parse skips unknown keys, clamps values and keeps defaults for
// what is missing. Nothing parseable gives std::nullopt.
std::string Serialize(const Settings& settings);
std::optional<Settings> Parse(std::string_view text);

}  // namespace fm4_static_recomp::headmotion
