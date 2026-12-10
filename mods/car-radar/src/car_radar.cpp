// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "car_radar.h"

#include <algorithm>
#include <cmath>

namespace fm4_static_recomp::carradar {
namespace {

float Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

Vec3 Sub(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }

float SmoothStep(float edge0, float edge1, float x) {
  const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
  return t * t * (3 - 2 * t);
}

}  // namespace

std::optional<Blip> Relative(const Pose& player, const Pose& other, float range) {
  const Vec3 d = Sub(other.position, player.position);
  if (std::abs(Dot(d, player.up)) > kOtherLevel) {
    return std::nullopt;
  }
  Blip blip;
  blip.x = Dot(d, player.right);
  blip.y = Dot(d, player.forward);
  blip.distance = std::sqrt(blip.x * blip.x + blip.y * blip.y);
  if (!(blip.distance < range)) {  // also drops NaN
    return std::nullopt;
  }
  const float hx = Dot(other.forward, player.right);
  const float hy = Dot(other.forward, player.forward);
  const float length = std::sqrt(hx * hx + hy * hy);
  if (length > 1e-3f) {
    blip.heading_x = hx / length;
    blip.heading_y = hy / length;
  }
  blip.alpha = DistanceFade(blip.distance, range);
  // Measured between the cars' edges, roughly: nose to tail ahead or behind, side to side
  // alongside.
  const float gap = std::max({std::abs(blip.x) - kCarWidth, std::abs(blip.y) - kCarLength, 0.0f});
  blip.closeness = 1 - std::clamp(gap / std::max(range * 0.5f, 1.0f), 0.0f, 1.0f);
  return blip;
}

float DistanceFade(float distance, float range) {
  return 1 - SmoothStep(range * 0.7f, range, distance);
}

bool CarsWantRadar(float nearest, float range, bool shown) {
  return nearest < range * (shown ? kKeepFraction : kShowFraction);  // also false for NaN
}

SideWarning SideWarnings(const std::vector<Blip>& cars) {
  SideWarning warning;
  for (const Blip& car : cars) {
    // The bodies overlap along the car (with a little lead so it lights as a nose arrives).
    const float overlap = kCarLength + 0.5f - std::abs(car.y);
    if (overlap <= 0) {
      continue;
    }
    const float across = std::abs(car.x);
    if (across < kCarWidth * 0.5f || across > kCarWidth + 3.5f) {
      continue;  // right behind or ahead (not alongside), or more than a lane and a half away
    }
    const float near = 1 - std::clamp((across - kCarWidth) / 3.5f, 0.0f, 1.0f);
    const float level = near * std::clamp(overlap / 1.5f, 0.0f, 1.0f);
    float& side = car.x < 0 ? warning.left : warning.right;
    side = std::max(side, level);
  }
  return warning;
}

const char* CameraViewName(CameraView view) {
  switch (view) {
    case CameraView::kInCar:
      return "in-car";
    case CameraView::kExternal:
      return "outside";
    case CameraView::kUnknown:
      break;
  }
  return "unknown";
}

bool ViewAllowed(CameraView view, bool external_views) {
  switch (view) {
    case CameraView::kInCar:
      return true;
    case CameraView::kExternal:
      return external_views;
    case CameraView::kUnknown:
      break;
  }
  return false;
}

float Fader::Update(bool shown, float seconds) {
  seconds = std::clamp(seconds, 0.0f, 0.1f);
  value_ = shown ? std::min(1.0f, value_ + seconds / 0.2f) : std::max(0.0f, value_ - seconds / 0.5f);
  return value_;
}

}  // namespace fm4_static_recomp::carradar
