// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "head_motion.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <charconv>
#include <cmath>

#include <fmt/format.h>

namespace fm4_static_recomp::headmotion {
namespace {

constexpr std::array<const char*, kInputCount> kInputNames{
    "ConstantOne",          "Gs_Lateral",
    "Gs_Longitudinal",      "WorldCollision",
    "WorldCollision_Lateral", "WorldCollision_Longitudinal",
    "CarCollision",         "CarCollision_Lateral",
    "CarCollision_Longitudinal", "Slip",
    "Slip_Lateral",         "Slip_Longitudinal",
    "Speed",                "SpeedMPH",
    "RPM",                  "SuspensionBias_Lateral",
    "SuspensionBias_Longitudinal", "SurfaceBumpOffset_FL",
    "SurfaceBumpOffset_FR", "SurfaceBumpOffset_RR",
    "SurfaceBumpOffset_RL", "WindBuffer",
    "ShoulderYaw",          "ShoulderRoll",
    "HeadHomeOffsetX",      "HeadHomeOffsetY",
    "HeadHomeOffsetZ",      "HeadTrackingX",
    "HeadTrackingY",        "HeadTrackingZ",
    "HeadTrackingYaw",      "HeadTrackingPitch"};
constexpr std::array<const char*, kOutputCount> kOutputNames{
    "CarSpaceYPROffset",    "CarSpaceYPRImpulse",    "CarSpaceXYZOffset",
    "CarSpaceXYZImpulse",   "CameraSpaceYPROffset",  "CameraSpaceYPRImpulse",
    "CameraSpaceXYZOffset", "CameraSpaceXYZImpulse", "FOV",
    "Saturation",           "Tone",                  "Sepia",
    "Blur",                 "Vignette",              "SteeringWheelAngle"};
constexpr std::array<const char*, kNoiseCount> kNoiseNames{"None", "Perlin", "Simplex",
                                                           "HeightGrid", "Sin"};
constexpr std::array<const char*, kSourceCount> kSourceNames{
    "acceleration", "braking", "cornering", "body", "surface_bumps",
    "road_bumpiness", "speed_shake", "slip", "collisions"};
constexpr std::array<const char*, 3> kTranslationKeys{"side", "up", "fore_aft"};
constexpr std::array<const char*, 3> kRotationKeys{"yaw", "pitch", "roll"};

// Speed-driven noise whose curve starts at this speed or above is the high-speed shake.
constexpr float kSpeedShakeFromMph = 100.0f;

float Clamp(float value, float low, float high) {
  return std::isfinite(value) ? std::clamp(value, low, high) : 1.0f;
}

}  // namespace

const char* InputName(uint32_t input) { return input < kInputCount ? kInputNames[input] : "?"; }
const char* OutputName(uint32_t output) {
  return output < kOutputCount ? kOutputNames[output] : "?";
}
const char* NoiseName(uint32_t noise) { return noise < kNoiseCount ? kNoiseNames[noise] : "?"; }
const char* SourceName(Source source) {
  return source == Source::kOther ? "other" : kSourceNames[size_t(source)];
}

bool IsMotionOutput(uint32_t output) { return output <= kCameraXyzImpulse; }

bool IsRotationOutput(uint32_t output) {
  return output == kCarYprOffset || output == kCarYprImpulse || output == kCameraYprOffset ||
         output == kCameraYprImpulse;
}

bool IsImpulseOutput(uint32_t output) {
  return output == kCarYprImpulse || output == kCarXyzImpulse || output == kCameraYprImpulse ||
         output == kCameraXyzImpulse;
}

Group DefaultGroup(Source source) {
  switch (source) {
    case Source::kAcceleration:
    case Source::kBraking:
    case Source::kCornering:
    case Source::kBody:
      return Group::kMuscle;
    default:
      return Group::kBrain;
  }
}

const char* GroupName(Group group) { return group == Group::kBrain ? "brain" : "muscle"; }

Attitude AttitudeFromRows(const std::array<float, 3>& right, const std::array<float, 3>& up,
                          const std::array<float, 3>& forward) {
  Attitude a;
  a.pitch = std::asin(std::clamp(forward[1], -1.0f, 1.0f));
  a.roll = std::atan2(-right[1], up[1]);
  return a;
}

Attitude HorizonCorrection(const Attitude& car, const Attitude& head, float amount) {
  amount = std::clamp(amount, 0.0f, 1.0f);
  return {-amount * (car.pitch + head.pitch), -amount * (car.roll + head.roll)};
}

std::optional<AttitudeSource> ParseAttitudeSource(std::string_view text) {
  std::array<std::string_view, 5> parts;
  for (size_t i = 0; i < parts.size(); ++i) {
    const size_t colon = text.find(':');
    if ((colon == std::string_view::npos) != (i == parts.size() - 1)) {
      return std::nullopt;
    }
    parts[i] = text.substr(0, colon);
    text = colon == std::string_view::npos ? std::string_view{} : text.substr(colon + 1);
  }
  AttitudeSource source;
  if (parts[0] == "car" || parts[0] == "cam") {
    source.from_car = parts[0] == "car";
  } else {
    return std::nullopt;
  }
  std::string_view offset = parts[1];
  int base = 10;
  if (offset.starts_with("0x") || offset.starts_with("0X")) {
    offset.remove_prefix(2);
    base = 16;
  }
  const auto [end, error] =
      std::from_chars(offset.data(), offset.data() + offset.size(), source.offset, base);
  if (error != std::errc{} || end != offset.data() + offset.size() || source.offset % 4 ||
      source.offset > 0x10000) {
    return std::nullopt;
  }
  if (parts[2].size() != 3) {
    return std::nullopt;
  }
  std::array<bool, 3> seen{};
  for (int row = 0; row < 3; ++row) {
    const char c = parts[2][row];
    const char lower = char(std::tolower(static_cast<unsigned char>(c)));
    const int axis = lower == 'r' ? 0 : lower == 'u' ? 1 : lower == 'f' ? 2 : -1;
    if (axis < 0 || seen[axis]) {
      return std::nullopt;
    }
    seen[axis] = true;
    source.axis_row[axis] = row;
    source.axis_sign[axis] = c == lower ? 1.0f : -1.0f;
  }
  for (int i = 0; i < 2; ++i) {
    std::string_view sign = parts[3 + i];
    if (sign.starts_with('+')) sign.remove_prefix(1);
    float& field = i == 0 ? source.pitch_sign : source.roll_sign;
    if (sign == "1") {
      field = 1;
    } else if (sign == "-1") {
      field = -1;
    } else {
      return std::nullopt;
    }
  }
  return source;
}

Attitude AttitudeFromStoredRows(const AttitudeSource& source,
                                const std::array<std::array<float, 3>, 3>& rows) {
  std::array<std::array<float, 3>, 3> axes;
  for (int axis = 0; axis < 3; ++axis) {
    for (int i = 0; i < 3; ++i) {
      axes[axis][i] = rows[source.axis_row[axis]][i] * source.axis_sign[axis];
    }
  }
  return AttitudeFromRows(axes[0], axes[1], axes[2]);
}

int CurvePoints(const Layer& layer) {
  return layer.mapping == kThreePoint ? 3 : layer.mapping == kFivePoint ? 5 : 0;
}

Source Classify(const Layer& layer) {
  if (!IsMotionOutput(layer.output)) {
    return Source::kOther;
  }
  switch (layer.input) {
    case kGsLongitudinal:
      // Each sign has its own layer: accelerating clamps to [0, x], braking to [-x, 0].
      return layer.clamp_min + layer.clamp_max >= 0 ? Source::kAcceleration : Source::kBraking;
    case kGsLateral:
      return Source::kCornering;
    case kSuspensionBiasLateral:
    case kSuspensionBiasLongitudinal:
      return Source::kBody;
    case kSpeed:
    case kSpeedMph:
      if (layer.noise == kNoiseNone) {
        return Source::kOther;
      }
      return CurvePoints(layer) && layer.curve_in[0] >= kSpeedShakeFromMph ? Source::kSpeedShake
                                                                           : Source::kRoadBumpiness;
    default:
      break;
  }
  if (layer.input >= kSurfaceBumpFL && layer.input <= kSurfaceBumpRL) {
    return Source::kSurfaceBumps;
  }
  if (layer.input >= kSlip && layer.input <= kSlipLongitudinal) {
    return Source::kSlip;
  }
  if (layer.input >= kWorldCollision && layer.input <= kCarCollisionLongitudinal) {
    return Source::kCollisions;
  }
  return Source::kOther;
}

Layer Apply(const Layer& file, const Settings& settings) {
  const Source source = Classify(file);
  if (!settings.enabled || !file.enabled || source == Source::kOther) {
    return file;
  }
  Layer layer = file;
  const GroupSettings& group = settings.group[size_t(settings.source_group[size_t(source)])];
  const float scale = settings.master * settings.source[size_t(source)] * group.strength;
  const std::array<float, 3>& axes =
      IsRotationOutput(file.output) ? group.rotation : group.translation;
  for (size_t i = 0; i < 3; ++i) {
    layer.param[i] = file.param[i] * scale * axes[i];
  }
  // A spring's response time goes with 1 / sqrt(stiffness): sluggishness s takes stiffness / s^2.
  if (file.sprung || IsImpulseOutput(file.output)) {
    const float s = std::clamp(group.sluggishness, kSluggishnessMin, kSluggishnessMax);
    layer.spring_k = file.spring_k / (s * s);
  }
  if (source == Source::kRoadBumpiness) {
    for (int i = 0; i < CurvePoints(file); ++i) {
      const float t = std::clamp((file.curve_in[i] - kBumpLowMph) / (kBumpHighMph - kBumpLowMph),
                                 0.0f, 1.0f);
      layer.curve_out[i] = file.curve_out[i] *
                           (settings.bump_low_speed + (settings.bump_high_speed - settings.bump_low_speed) * t);
    }
  }
  return layer;
}

std::string Serialize(const Settings& s) {
  std::string text = fmt::format("enabled = {}\nmaster = {:.3f}\n", s.enabled ? 1 : 0, s.master);
  for (int i = 0; i < kSourceCount; ++i) {
    text += fmt::format("{} = {:.3f}\n{}_group = {}\n", kSourceNames[i], s.source[i],
                        kSourceNames[i], s.source_group[i] == Group::kBrain ? 1 : 0);
  }
  for (int g = 0; g < kGroupCount; ++g) {
    const char* const name = GroupName(Group(g));
    const GroupSettings& group = s.group[g];
    text += fmt::format("{}_strength = {:.3f}\n{}_sluggishness = {:.3f}\n", name, group.strength,
                        name, group.sluggishness);
    for (int i = 0; i < 3; ++i) {
      text += fmt::format("{}_{} = {:.3f}\n", name, kTranslationKeys[i], group.translation[i]);
    }
    for (int i = 0; i < 3; ++i) {
      text += fmt::format("{}_{} = {:.3f}\n", name, kRotationKeys[i], group.rotation[i]);
    }
  }
  text += fmt::format("horizon = {:.3f}\nbump_low_speed = {:.3f}\nbump_high_speed = {:.3f}\n",
                      s.horizon, s.bump_low_speed, s.bump_high_speed);
  return text;
}

std::optional<Settings> Parse(std::string_view text) {
  Settings s;
  bool any = false;
  while (!text.empty()) {
    const size_t end = text.find('\n');
    std::string_view line = text.substr(0, end);
    text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
    const size_t equals = line.find('=');
    if (equals == std::string_view::npos) {
      continue;
    }
    auto trim = [](std::string_view v) {
      while (!v.empty() && (v.front() == ' ' || v.front() == '\t')) v.remove_prefix(1);
      while (!v.empty() && (v.back() == ' ' || v.back() == '\t' || v.back() == '\r')) v.remove_suffix(1);
      return v;
    };
    const std::string_view key = trim(line.substr(0, equals));
    const std::string_view value = trim(line.substr(equals + 1));
    float number = 0;
    const auto [ptr, error] = std::from_chars(value.data(), value.data() + value.size(), number);
    if (error != std::errc{} || ptr != value.data() + value.size()) {
      continue;
    }
    auto set = [&](float& field, float low, float high) {
      field = Clamp(number, low, high);
      any = true;
    };
    if (key == "enabled") {
      s.enabled = number != 0;
      any = true;
    } else if (key == "master") {
      set(s.master, 0, kMultiplierMax);
    } else if (key == "horizon") {
      set(s.horizon, 0, 1);
    } else if (key == "bump_low_speed") {
      set(s.bump_low_speed, 0, kMultiplierMax);
    } else if (key == "bump_high_speed") {
      set(s.bump_high_speed, 0, kMultiplierMax);
    } else {
      for (int i = 0; i < kSourceCount; ++i) {
        if (key == kSourceNames[i]) set(s.source[i], 0, kMultiplierMax);
        if (key.starts_with(kSourceNames[i]) && key.substr(strlen(kSourceNames[i])) == "_group") {
          s.source_group[i] = number != 0 ? Group::kBrain : Group::kMuscle;
          any = true;
        }
      }
      for (int g = 0; g < kGroupCount; ++g) {
        const std::string_view name = GroupName(Group(g));
        if (!key.starts_with(name) || key.size() <= name.size() + 1 || key[name.size()] != '_') {
          continue;
        }
        const std::string_view field = key.substr(name.size() + 1);
        GroupSettings& group = s.group[g];
        if (field == "strength") set(group.strength, 0, kMultiplierMax);
        if (field == "sluggishness") set(group.sluggishness, kSluggishnessMin, kSluggishnessMax);
        for (int i = 0; i < 3; ++i) {
          // Axes may be negative, to turn a direction around.
          if (field == kTranslationKeys[i]) set(group.translation[i], -kMultiplierMax, kMultiplierMax);
          if (field == kRotationKeys[i]) set(group.rotation[i], -kMultiplierMax, kMultiplierMax);
        }
      }
      // Before the groups had their own axes, one set applied to all: keep it for both.
      for (int i = 0; i < 3; ++i) {
        if (key == kTranslationKeys[i]) {
          for (GroupSettings& group : s.group) set(group.translation[i], -kMultiplierMax, kMultiplierMax);
        }
        if (key == kRotationKeys[i]) {
          for (GroupSettings& group : s.group) set(group.rotation[i], -kMultiplierMax, kMultiplierMax);
        }
      }
    }
  }
  return any ? std::optional<Settings>(s) : std::nullopt;
}

}  // namespace fm4_static_recomp::headmotion
