// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "head_motion.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <utility>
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

std::string SiteText(Site site) {
  std::string text;
  for (int i = 0; i < SiteHops(site); ++i) {
    text += fmt::format("0x{:X}>", SiteSlot(site, i));
  }
  return text + fmt::format("0x{:X}", SiteOffset(site));
}

std::optional<Site> ParseSite(std::string_view text) {
  auto number = [](std::string_view part) -> std::optional<uint32_t> {
    int base = 10;
    if (part.starts_with("0x") || part.starts_with("0X")) {
      part.remove_prefix(2);
      base = 16;
    }
    uint32_t value = 0;
    const auto [end, error] = std::from_chars(part.data(), part.data() + part.size(), value, base);
    if (part.empty() || error != std::errc{} || end != part.data() + part.size() || value % 4 ||
        value >= 0x10000) {
      return std::nullopt;
    }
    return value;
  };
  std::array<uint32_t, 3> values{};
  int count = 0;
  while (true) {
    const size_t arrow = text.find('>');
    if (count == 3) return std::nullopt;
    const auto value = number(text.substr(0, arrow));
    if (!value) return std::nullopt;
    values[count++] = *value;
    if (arrow == std::string_view::npos) break;
    text = text.substr(arrow + 1);
  }
  switch (count) {
    case 1: return MakeSite(values[0]);
    case 2: return MakeSite(values[0], values[1]);
    default: return MakeSite(values[0], values[1], values[2]);
  }
}

std::string AttitudeSourceText(const AttitudeSource& s) {
  std::string rows;
  for (int row = 0; row < 3; ++row) {
    for (int axis = 0; axis < 3; ++axis) {
      if (s.axis_row[axis] == row) {
        const char c = "ruf"[axis];
        rows += s.axis_sign[axis] < 0 ? char(std::toupper(c)) : c;
      }
    }
  }
  return fmt::format("{}:{}:{}:{}:{}", s.from_car ? "car" : "cam", SiteText(s.site), rows,
                     int(s.pitch_sign), int(s.roll_sign));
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
  const auto site = ParseSite(parts[1]);
  if (!site) {
    return std::nullopt;
  }
  source.site = *site;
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

Spring SoftSuspension(float amount) {
  constexpr float kFrom = 20.0f, kTo = 1.5f, kTwoPi = 6.2831853f;
  const float hz = kFrom * std::pow(kTo / kFrom, std::clamp(amount, 0.0f, 1.0f));
  const float omega = kTwoPi * hz;
  return {omega * omega, 0.7f};
}

float HorizonFollow(float seconds, float sluggishness) {
  const float tau = 0.15f * std::clamp(sluggishness, kSluggishnessMin, kSluggishnessMax);
  return seconds <= 0 ? 0.0f : 1.0f - std::exp(-seconds / tau);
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
  } else if (settings.source_group[size_t(source)] == Group::kBrain && settings.suspension > 0) {
    const Spring spring = SoftSuspension(settings.suspension);
    layer.sprung = true;
    layer.spring_k = spring.k;
    layer.spring_d = spring.d;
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
  text += fmt::format(
      "horizon = {:.3f}\nsuspension = {:.3f}\nbump_low_speed = {:.3f}\nbump_high_speed = {:.3f}\n",
      s.horizon, s.suspension, s.bump_low_speed, s.bump_high_speed);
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
    } else if (key == "suspension") {
      set(s.suspension, 0, 1);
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

namespace {

float Dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float Sign(float value) { return value < 0 ? -1.0f : 1.0f; }

// How long the calibrator watches before it decides.
constexpr int kMovingSamples = 60;          // about 2 s of driving at 30 samples a second
constexpr float kDistance = 20.0f;          // metres
constexpr float kUpright = 0.85f;           // the up row's |y|
constexpr float kUprightShare = 0.95f;      // of the samples
constexpr float kForwardAlignment = 0.85f;  // mean |dot| of the forward row with the travel
constexpr float kMinStep = 0.1f;            // metres between samples that count as travel
// The view's tilt against the wiggle: it must follow it, about one to one.
constexpr double kMinCorrelation = 0.4;
constexpr double kMinSlope = 0.4, kMaxSlope = 2.5;
constexpr int kMinResponses = 20;           // samples per axis

}  // namespace

void HorizonCalibrator::Fit::Add(double tilt, double wiggle) {
  ++n;
  t += tilt;
  d += wiggle;
  td += tilt * wiggle;
  tt += tilt * tilt;
  dd += wiggle * wiggle;
}

double HorizonCalibrator::Fit::Slope() const {
  const double cov = td - t * d / n, var = dd - d * d / n;
  return n > 1 && var > 0 ? cov / var : 0.0;
}

double HorizonCalibrator::Fit::Correlation() const {
  const double cov = td - t * d / n, vd = dd - d * d / n, vt = tt - t * t / n;
  return n > 1 && vd > 0 && vt > 0 ? cov / std::sqrt(vd * vt) : 0.0;
}

void HorizonCalibrator::AddView(const std::vector<RotationBlock>& blocks) {
  if (stage_ != Stage::kFindingView) {
    return;
  }
  for (const RotationBlock& block : blocks) {
    auto it = std::find_if(tracks_.begin(), tracks_.end(),
                           [&](const auto& entry) { return entry.first == block.site; });
    if (it == tracks_.end()) {
      tracks_.emplace_back(block.site, Track{});
      it = tracks_.end() - 1;
    }
    Track& track = it->second;
    ++track.frames;
    int up = 0;
    for (int r = 1; r < 3; ++r) {
      if (std::abs(block.rows[r][1]) > std::abs(block.rows[up][1])) up = r;
    }
    if (std::abs(block.rows[up][1]) > kUpright) {
      ++track.up_votes[up];
      track.up_sign[up] += Sign(block.rows[up][1]);
    }
    if (track.seen && block.has_position && track.last.has_position) {
      Vec3 d{block.position[0] - track.last.position[0], block.position[1] - track.last.position[1],
             block.position[2] - track.last.position[2]};
      const float distance = std::sqrt(Dot(d, d));
      // Moving (not the head's jitter at a standstill), and not a jump to a new place. The
      // travel's direction counts by its length, so slow, shaky samples weigh little.
      if (distance > kMinStep && distance < 10.0f) {
        ++track.moving;
        track.distance += distance;
        for (int r = 0; r < 3; ++r) {
          const float along = Dot(d, block.rows[r]);  // = cos * distance
          track.along[r] += along;
          track.along_abs[r] += std::abs(along);
        }
      }
    }
    track.last = block;
    track.seen = true;
  }
  PickView();
}

void HorizonCalibrator::PickView() {
  float best_distance = 0;
  for (const auto& [site, track] : tracks_) {
    if (track.moving < kMovingSamples || track.distance < kDistance ||
        track.distance <= best_distance) {
      continue;
    }
    int up = 0;
    for (int r = 1; r < 3; ++r) {
      if (track.up_votes[r] > track.up_votes[up]) up = r;
    }
    if (track.up_votes[up] < kUprightShare * track.frames) {
      continue;
    }
    int forward = -1;
    float forward_alignment = 0;
    for (int r = 0; r < 3; ++r) {
      const float alignment = track.along_abs[r] / track.distance;
      if (r != up && alignment > forward_alignment) {
        forward = r;
        forward_alignment = alignment;
      }
    }
    if (forward < 0 || forward_alignment < kForwardAlignment) {
      continue;
    }
    AttitudeSource source;
    source.from_car = false;
    source.site = site;
    source.axis_row = {3 - up - forward, up, forward};
    source.axis_sign = {1.0f, Sign(track.up_sign[up]), Sign(track.along[forward])};
    view_ = source;
    best_distance = track.distance;
  }
  if (view_) {
    stage_ = Stage::kLearningSigns;
    tracks_.clear();
  }
}

Attitude HorizonCalibrator::Wiggle(float seconds) const {
  if (stage_ != Stage::kLearningSigns || seconds < 0 || seconds >= 2 * kWiggleEach) {
    return {};
  }
  const float phase = std::fmod(seconds, kWigglePeriod) / kWigglePeriod;
  const float value = phase < 0.5f ? kWiggle : -kWiggle;
  return seconds < kWiggleEach ? Attitude{value, 0} : Attitude{0, value};
}

void HorizonCalibrator::AddResponse(const RotationBlock& view, const Attitude& head_sums,
                                    float seconds) {
  if (stage_ != Stage::kLearningSigns || !view_ || view.site != view_->site) {
    return;
  }
  if (seconds >= kLearningEnd) {
    Decide();
    return;
  }
  const Attitude tilt = AttitudeFromStoredRows(*view_, view.rows);
  if (last_) {
    const auto& [last_tilt, last_sums] = *last_;
    pitch_.Add(tilt.pitch - last_tilt.pitch, head_sums.pitch - last_sums.pitch);
    roll_.Add(tilt.roll - last_tilt.roll, head_sums.roll - last_sums.roll);
  }
  last_ = std::pair{tilt, head_sums};
}

void HorizonCalibrator::Decide() {
  ++attempts_;
  auto check = [](const Fit& fit, const char* axis) -> std::string {
    if (fit.n < kMinResponses) return fmt::format("{}: {} samples", axis, fit.n);
    const double slope = std::abs(fit.Slope()), correlation = std::abs(fit.Correlation());
    if (correlation < kMinCorrelation || slope < kMinSlope || slope > kMaxSlope) {
      return fmt::format("{}: slope {:.2f} correlation {:.2f}", axis, fit.Slope(),
                         fit.Correlation());
    }
    return {};
  };
  const std::string pitch = check(pitch_, "pitch"), roll = check(roll_, "roll");
  if (pitch.empty() && roll.empty()) {
    AttitudeSource source = *view_;
    source.pitch_sign = Sign(float(pitch_.Slope()));
    source.roll_sign = Sign(float(roll_.Slope()));
    result_ = source;
    stage_ = Stage::kReady;
    last_failure_ = fmt::format("pitch slope {:.2f} correlation {:.2f}, roll slope {:.2f} "
                                "correlation {:.2f}",
                                pitch_.Slope(), pitch_.Correlation(), roll_.Slope(),
                                roll_.Correlation());
    return;
  }
  last_failure_ = pitch.empty() ? roll : roll.empty() ? pitch : pitch + ", " + roll;
  pitch_ = {};
  roll_ = {};
  last_.reset();
  restart_clock_ = true;
}

bool HorizonCalibrator::ShouldRestartClock() {
  return std::exchange(restart_clock_, false);
}

std::string HorizonCalibrator::Describe() const {
  switch (stage_) {
    case Stage::kFindingView:
    {
      // The candidate that travelled furthest, and how it measures up.
      const Track* best = nullptr;
      Site best_site = 0;
      for (const auto& [site, track] : tracks_) {
        if (!best || track.distance > best->distance) {
          best = &track;
          best_site = site;
        }
      }
      if (!best || best->moving == 0) {
        return fmt::format("finding the view's matrix among {} rotations (drive)", tracks_.size());
      }
      int up = 0;
      for (int r = 1; r < 3; ++r) {
        if (best->up_votes[r] > best->up_votes[up]) up = r;
      }
      float forward = 0;
      for (int r = 0; r < 3; ++r) {
        if (r != up) forward = std::max(forward, best->along_abs[r] / best->distance);
      }
      return fmt::format("finding the view's matrix among {} rotations (drive); furthest: {} "
                         "{:.0f} m in {} steps, upright {:.0f} %, forward {:.2f}",
                         tracks_.size(), SiteText(best_site), best->distance, best->moving,
                         100.0f * best->up_votes[up] / std::max(1, best->frames), forward);
    }
    case Stage::kLearningSigns:
      return fmt::format("view matrix at cam {}; learning the head's signs (attempt {}{}{})",
                         SiteText(view_->site), attempts_ + 1,
                         last_failure_.empty() ? "" : "; last: ", last_failure_);
    case Stage::kReady:
      return fmt::format("{} ({})", AttitudeSourceText(*result_), last_failure_);
  }
  return {};
}

}  // namespace fm4_static_recomp::headmotion
