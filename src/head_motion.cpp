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
constexpr std::array<const char*, 4> kTranslationKeys{"side", "up", "fore", "aft"};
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

int CurvePoints(const Layer& layer) {
  return layer.mapping == kThreePoint ? 3 : layer.mapping == kFivePoint ? 5 : 0;
}

namespace {
// The input mapping's output at `x`: the curve between its points, held at its ends.
float CurveAt(const Layer& layer, float x) {
  const int n = CurvePoints(layer);
  if (n == 0) {
    return x;
  }
  if (x <= layer.curve_in[0]) {
    return layer.curve_out[0];
  }
  for (int i = 1; i < n; ++i) {
    if (x <= layer.curve_in[i]) {
      const float span = layer.curve_in[i] - layer.curve_in[i - 1];
      const float t = span > 0 ? (x - layer.curve_in[i - 1]) / span : 1.0f;
      return layer.curve_out[i - 1] + (layer.curve_out[i] - layer.curve_out[i - 1]) * t;
    }
  }
  return layer.curve_out[n - 1];
}
}  // namespace

int ForeAftDirection(const Layer& layer) {
  constexpr float kTiny = 1e-4f;
  if (layer.noise != kNoiseNone || std::abs(layer.param[2]) < 1e-7f) {
    return 0;
  }
  float low = std::min(CurveAt(layer, layer.clamp_min), CurveAt(layer, layer.clamp_max));
  float high = std::max(CurveAt(layer, layer.clamp_min), CurveAt(layer, layer.clamp_max));
  for (int i = 0; i < CurvePoints(layer); ++i) {
    if (layer.curve_in[i] > layer.clamp_min && layer.curve_in[i] < layer.clamp_max) {
      low = std::min(low, layer.curve_out[i]);
      high = std::max(high, layer.curve_out[i]);
    }
  }
  const int sign = layer.param[2] > 0 ? 1 : -1;
  if (low >= -kTiny && high > kTiny) {
    return sign;
  }
  if (high <= kTiny && low < -kTiny) {
    return -sign;
  }
  return 0;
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

namespace {
constexpr float kTwoPi = 6.2831853f;
// The ride index (the mean over both axles of sqrt(spring / the axle's share of the weight), in
// the database's units) of the softest and stiffest stock cars in the game's database: about the
// 5th percentile (classic road cars, 9.1) and the maximum (Le Mans prototypes, 22.6).
constexpr float kSoftestRide = 9.1f, kStiffestRide = 22.6f;
// Damping per sqrt(spring x weight share): the stock cars' 5th and 95th percentiles.
constexpr float kLeastDamped = 0.83f, kMostDamped = 1.16f;
// Hz per ride index, so that a stock hot hatch (index 12.45) rides at about 2 Hz.
constexpr float kRideHz = 0.16f;
}  // namespace

std::optional<Softness> CarSoftness(const CarSuspension& car) {
  const float share[2] = {car.front_share / 2, (1 - car.front_share) / 2};  // one wheel's
  if (!(car.mass > 2 && car.mass < 60) || !(car.front_share > 0.2f && car.front_share < 0.8f)) {
    return std::nullopt;
  }
  float ride = 0, damping = 0;
  for (int axle = 0; axle < 2; ++axle) {
    const float spring = car.spring[axle] / car.mass;  // the database's units
    const float bump = car.bump[axle] / car.mass;
    if (!(spring > 1 && spring < 1000) || !(bump >= 0 && bump < 1000)) {
      return std::nullopt;
    }
    ride += std::sqrt(spring / share[axle]) / 2;
    damping += bump / std::sqrt(spring * share[axle]) / 2;
  }
  const float by_ride = std::clamp(std::log(kStiffestRide / ride) / std::log(kStiffestRide / kSoftestRide),
                                   0.0f, 1.0f);
  const float by_damping =
      std::clamp((kMostDamped - damping) / (kMostDamped - kLeastDamped), 0.0f, 1.0f);
  return Softness{0.85f * by_ride + 0.15f * by_damping, kRideHz * ride};
}

float BrainFilterFactor(float softness, float amount) {
  return std::clamp(softness * std::clamp(amount, 0.0f, kSuspensionMax), 0.0f, 1.0f);
}

std::optional<Spring> BrainFilter(float factor) {
  if (!(factor >= 0.02f)) {
    return std::nullopt;
  }
  constexpr float kFrom = 20.0f, kTo = 1.2f;
  const float hz = kFrom * std::pow(kTo / kFrom, std::clamp(factor, 0.0f, 1.0f));
  const float omega = kTwoPi * hz;
  return Spring{omega * omega, 0.7f};
}

float SpringHz(float k) { return k > 0 ? std::sqrt(k) / kTwoPi : 0.0f; }

float HorizonFollow(float seconds, float sluggishness) {
  const float tau = 0.15f * std::clamp(sluggishness, kSluggishnessMin, kSluggishnessMax);
  return seconds <= 0 ? 0.0f : 1.0f - std::exp(-seconds / tau);
}

Layer Apply(const Layer& file, const Settings& settings, float filter_factor) {
  const Source source = Classify(file);
  if (!settings.enabled || !file.enabled || source == Source::kOther) {
    return file;
  }
  Layer layer = file;
  const GroupSettings& group = settings.group[size_t(settings.source_group[size_t(source)])];
  const float scale = settings.master * settings.source[size_t(source)] * group.strength;
  std::array<float, 3> axes = group.rotation;
  if (!IsRotationOutput(file.output)) {
    const auto& t = group.translation;
    const int direction = ForeAftDirection(file);
    axes = {t[0], t[1], direction > 0 ? t[2] : direction < 0 ? t[3] : (t[2] + t[3]) / 2};
  }
  for (size_t i = 0; i < 3; ++i) {
    layer.param[i] = file.param[i] * scale * axes[i];
  }
  // A spring's response time goes with 1 / sqrt(stiffness): sluggishness s takes stiffness / s^2.
  const bool has_spring = file.sprung || IsImpulseOutput(file.output);
  if (has_spring) {
    const float s = std::clamp(group.sluggishness, kSluggishnessMin, kSluggishnessMax);
    layer.spring_k = file.spring_k / (s * s);
  }
  // The brain's suspension filter: a layer without a spring gets the filter's; one with its own
  // keeps the softer of the two. The muscles' layers are never filtered.
  if (settings.source_group[size_t(source)] == Group::kBrain) {
    if (const auto filter = BrainFilter(filter_factor)) {
      if (!has_spring) {
        layer.sprung = true;
        layer.spring_k = filter->k;
        layer.spring_d = filter->d;
      } else if (filter->k < layer.spring_k) {
        layer.spring_k = filter->k;
      }
    }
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
    for (int i = 0; i < 4; ++i) {
      text += fmt::format("{}_{} = {:.3f}\n", name, kTranslationKeys[i], group.translation[i]);
    }
    for (int i = 0; i < 3; ++i) {
      text += fmt::format("{}_{} = {:.3f}\n", name, kRotationKeys[i], group.rotation[i]);
    }
  }
  text += fmt::format(
      "horizon = {:.3f}\nsuspension_smoothing = {:.3f}\nbump_low_speed = {:.3f}\n"
      "bump_high_speed = {:.3f}\n",
      s.horizon, s.suspension, s.bump_low_speed, s.bump_high_speed);
  return text;
}

std::optional<Settings> Parse(std::string_view text, const Settings& base) {
  Settings s = base;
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
    } else if (key == "suspension_smoothing") {  // "suspension" meant a fixed spring before
      set(s.suspension, 0, kSuspensionMax);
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
        // Axes may be negative, to turn a direction around.
        for (int i = 0; i < 4; ++i) {
          if (field == kTranslationKeys[i]) set(group.translation[i], -kMultiplierMax, kMultiplierMax);
        }
        for (int i = 0; i < 3; ++i) {
          if (field == kRotationKeys[i]) set(group.rotation[i], -kMultiplierMax, kMultiplierMax);
        }
        // Before fore and aft were apart, one setting did both.
        if (field == "fore_aft") {
          set(group.translation[2], -kMultiplierMax, kMultiplierMax);
          set(group.translation[3], -kMultiplierMax, kMultiplierMax);
        }
      }
      // Before the groups had their own axes, one set applied to all: keep it for both.
      for (int i = 0; i < 4; ++i) {
        if (key == kTranslationKeys[i] || (key == "fore_aft" && i >= 2)) {
          for (GroupSettings& group : s.group) set(group.translation[i], -kMultiplierMax, kMultiplierMax);
        }
      }
      for (int i = 0; i < 3; ++i) {
        if (key == kRotationKeys[i]) {
          for (GroupSettings& group : s.group) set(group.rotation[i], -kMultiplierMax, kMultiplierMax);
        }
      }
    }
  }
  return any ? std::optional<Settings>(s) : std::nullopt;
}

namespace {
constexpr std::array<const char*, kViewCount> kViewKeys{"chase", "chase2", "cockpit", "hood",
                                                       "bumper"};
constexpr std::array<const char*, kViewCount> kViewLabels{"Chase", "Chase (near)", "Cockpit",
                                                         "Hood", "Bumper"};
}  // namespace

const char* ViewKey(View view) { return kViewKeys[size_t(view)]; }
const char* ViewLabel(View view) { return kViewLabels[size_t(view)]; }

Settings CockpitDefaults() {
  Settings s;  // the launcher install's cockpit as tuned (head_motion.ini, 2026-12-09)
  s.source[size_t(Source::kAcceleration)] = 0.52f;
  s.source[size_t(Source::kBraking)] = 0.54f;
  s.source[size_t(Source::kCornering)] = 1.0f;
  s.source[size_t(Source::kBody)] = 4.0f;
  s.source[size_t(Source::kSurfaceBumps)] = 2.55f;
  s.source[size_t(Source::kRoadBumpiness)] = 0.90f;
  s.source[size_t(Source::kSpeedShake)] = 1.13f;
  s.source[size_t(Source::kSlip)] = 2.56f;
  s.source[size_t(Source::kCollisions)] = 3.01f;
  GroupSettings& muscle = s.group[size_t(Group::kMuscle)];
  muscle = {1.04f, 1.48f, {-0.49f, 1.65f, 1.5f, 5.0f}, {3.0f, 2.01f, 1.04f}};
  GroupSettings& brain = s.group[size_t(Group::kBrain)];
  brain = {1.82f, 0.51f, {3.0f, 0.58f, 1.99f, 1.99f}, {0.13f, 0.24f, 0.57f}};
  s.horizon = 0.65f;
  s.suspension = 2.0f;  // the brain smoothed at twice the car's softness
  s.bump_low_speed = 0.65f;
  s.bump_high_speed = 0.68f;
  return s;
}

Settings NeutralSettings() {
  Settings s;
  for (GroupSettings& group : s.group) group.sluggishness = 1.0f;
  return s;
}

Settings OutsideViewDefaults() {
  Settings s = CockpitDefaults();  // as the cockpit, with the head swaying further
  GroupSettings& muscle = s.group[size_t(Group::kMuscle)];
  muscle.translation = {-1.75f, 1.65f, 5.0f, 5.0f};
  return s;
}

ViewSettings DefaultViewSettings() {
  ViewSettings views;
  views.fill(OutsideViewDefaults());  // the chase, hood and bumper views as tuned
  views[size_t(View::kCockpit)] = CockpitDefaults();
  return views;
}

std::string SerializeViews(const ViewSettings& views) {
  std::string text;
  for (int v = 0; v < kViewCount; ++v) {
    const std::string body = Serialize(views[v]);
    size_t start = 0;
    while (start < body.size()) {
      const size_t end = body.find('\n', start);
      text += fmt::format("{}.{}\n", kViewKeys[v], body.substr(start, end - start));
      start = end == std::string_view::npos ? body.size() : end + 1;
    }
  }
  return text;
}

std::optional<ViewSettings> ParseViews(std::string_view text) {
  // Each view's lines, without their prefix; lines without a known prefix are the cockpit's.
  std::array<std::string, kViewCount> lines;
  while (!text.empty()) {
    const size_t end = text.find('\n');
    std::string_view line = text.substr(0, end);
    text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
    int view = int(View::kCockpit);
    const size_t dot = line.find('.');
    const size_t equals = line.find('=');
    if (dot != std::string_view::npos && (equals == std::string_view::npos || dot < equals)) {
      std::string_view prefix = line.substr(0, dot);
      while (!prefix.empty() && (prefix.front() == ' ' || prefix.front() == '\t')) {
        prefix.remove_prefix(1);
      }
      for (int v = 0; v < kViewCount; ++v) {
        if (prefix == kViewKeys[v]) {
          view = v;
          line = line.substr(dot + 1);
          break;
        }
      }
    }
    lines[view] += line;
    lines[view] += '\n';
  }
  ViewSettings views = DefaultViewSettings();
  bool any = false;
  for (int v = 0; v < kViewCount; ++v) {
    if (const auto parsed = Parse(lines[v], views[v])) {
      views[v] = *parsed;
      any = true;
    }
  }
  return any ? std::optional<ViewSettings>(views) : std::nullopt;
}

std::string SerializeGlobalEnabled(bool enabled) {
  return fmt::format("global.enabled = {}\n", enabled ? 1 : 0);
}

bool ParseGlobalEnabled(std::string_view text) {
  constexpr std::string_view kKey = "global.enabled";
  bool enabled = true;
  while (!text.empty()) {
    const size_t end = text.find('\n');
    std::string_view line = text.substr(0, end);
    text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
    while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.remove_prefix(1);
    if (!line.starts_with(kKey)) continue;
    const size_t equals = line.find('=');
    if (equals == std::string_view::npos) continue;
    std::string_view value = line.substr(equals + 1);
    while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) value.remove_prefix(1);
    enabled = !value.starts_with('0');
  }
  return enabled;
}

namespace {

// The value of `name="..."` in a tag, if there.
std::optional<std::string_view> Attribute(std::string_view tag, std::string_view name) {
  size_t at = 0;
  while ((at = tag.find(name, at)) != std::string_view::npos) {
    const bool starts = at > 0 && (tag[at - 1] == ' ' || tag[at - 1] == '\t' ||
                                   tag[at - 1] == '\n' || tag[at - 1] == '\r');
    const size_t quote = at + name.size();
    if (starts && tag.substr(quote, 2) == "=\"") {
      const size_t end = tag.find('"', quote + 2);
      if (end == std::string_view::npos) return std::nullopt;
      return tag.substr(quote + 2, end - quote - 2);
    }
    at = quote;
  }
  return std::nullopt;
}

float FloatAttribute(std::string_view tag, std::string_view name, float fallback = 0) {
  const auto text = Attribute(tag, name);
  if (!text) return fallback;
  float value = fallback;
  const auto [ptr, error] = std::from_chars(text->data(), text->data() + text->size(), value);
  return error == std::errc{} ? value : fallback;
}

template <size_t N>
uint32_t EnumAttribute(std::string_view tag, std::string_view name,
                       const std::array<const char*, N>& names) {
  const auto text = Attribute(tag, name);
  for (size_t i = 0; text && i < N; ++i) {
    if (*text == names[i]) return uint32_t(i);
  }
  return 0;
}

constexpr std::array<const char*, kMappingCount> kMappingNames{"ConstantOne", "Linear", "Abs",
                                                               "ThreePoint", "FivePoint"};
// The file's section of each view (View's order).
constexpr std::array<const char*, kViewCount> kSectionNames{"FollowCam", "FollowCam2", "DriverCam",
                                                           "Hood", "BumperHigh"};

}  // namespace

VanillaLayers ParseCameraPhysics(std::string_view xml) {
  VanillaLayers views;
  for (int v = 0; v < kViewCount; ++v) {
    const std::string open = fmt::format("<{} ", kSectionNames[v]);
    const std::string close = fmt::format("</{}>", kSectionNames[v]);
    const size_t start = xml.find(open);
    if (start == std::string_view::npos) continue;
    const size_t end = xml.find(close, start);
    if (end == std::string_view::npos) continue;
    std::string_view body = xml.substr(start, end - start);
    size_t at = 0;
    while ((at = body.find("<Layer ", at)) != std::string_view::npos) {
      const size_t tag_end = body.find("/>", at);
      if (tag_end == std::string_view::npos) break;
      const std::string_view tag = body.substr(at, tag_end - at);
      Layer layer;
      layer.enabled = FloatAttribute(tag, "Enabled", 1) != 0;
      layer.input = EnumAttribute(tag, "InputType", kInputNames);
      layer.noise = EnumAttribute(tag, "NoiseType", kNoiseNames);
      layer.output = EnumAttribute(tag, "OutputType", kOutputNames);
      layer.mapping = EnumAttribute(tag, "InputToParamMapping", kMappingNames);
      for (int i = 0; i < 5; ++i) {
        layer.curve_out[i] = FloatAttribute(tag, fmt::format("InputToParamCurveOutput{}", i));
      }
      layer.param = {FloatAttribute(tag, "Param.x"), FloatAttribute(tag, "Param.y"),
                     FloatAttribute(tag, "Param.z"), FloatAttribute(tag, "Param.w")};
      layer.sprung = FloatAttribute(tag, "Sprung") != 0;
      layer.spring_k = FloatAttribute(tag, "SpringK");
      layer.spring_d = FloatAttribute(tag, "SpringDPercent");
      views[v].push_back(layer);
      at = tag_end + 2;
    }
  }
  return views;
}

Layer Vanilla(const Layer& file, const Layer* original) {
  Layer layer = file;
  if (!original) {
    layer.enabled = false;  // the tuned file's own
    return layer;
  }
  if (original->input != file.input || original->output != file.output ||
      original->noise != file.noise || original->mapping != file.mapping) {
    return layer;  // not the same layer: leave the installed file's
  }
  layer.enabled = original->enabled;
  layer.param = original->param;
  for (int i = 0; i < CurvePoints(*original); ++i) {
    layer.curve_out[i] = original->curve_out[i];
  }
  layer.sprung = original->sprung;
  // The game reads a spring only for sprung layers and impulses; others keep what memory holds.
  if (original->sprung || IsImpulseOutput(original->output)) {
    layer.spring_k = original->spring_k;
    layer.spring_d = original->spring_d;
  }
  return layer;
}

}  // namespace fm4_static_recomp::headmotion
