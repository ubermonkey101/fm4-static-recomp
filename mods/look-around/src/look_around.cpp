// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "look_around.h"

#include <algorithm>
#include <cmath>

namespace fm4_static_recomp::lookaround {

Stick StickFromXInput(int16_t x, int16_t y) {
  return {std::max(-1.0f, x / 32767.0f), std::max(-1.0f, y / 32767.0f)};
}

std::optional<float> StickLook::Yaw(Stick stick) {
  const float length = std::hypot(stick.x, stick.y);
  if (length <= kDeadZone) {
    return std::nullopt;
  }
  const float amount = std::min(1.0f, (length - kDeadZone) / (1.0f - kDeadZone));
  // Across, as a share of the push past the dead zone.
  const float across = stick.x / length * amount;
  if (std::abs(across) >= kSideThreshold) {
    side_ = across > 0 ? 1 : -1;
  }
  // 0 for up, pi/2 for right or left, pi for down.
  const float direction = std::atan2(std::abs(stick.x), stick.y);
  return float(side_) * direction * amount;
}

std::optional<float> CockpitYaw(Stick stick, int interior) {
  const float length = std::hypot(stick.x, stick.y);
  if (length <= kDeadZone) {
    return std::nullopt;
  }
  const float amount = std::min(1.0f, (length - kDeadZone) / (1.0f - kDeadZone));
  const float side = interior < 0 ? -1.0f : 1.0f;
  // The stick's direction in the cabin's terms: 0 up, positive round toward the cabin.
  float direction = std::atan2(stick.x * side, stick.y);
  if (direction < -kWindowSpan) {
    direction += 2.0f * kPi;
  }
  return side * direction * amount;
}

float InteriorYaw(float yaw, int interior) {
  float inward = WrappedDelta(0.0f, yaw * (interior < 0 ? -1.0f : 1.0f));
  if (inward < -kWindowSpan) {
    inward += 2.0f * kPi;
  }
  return inward;
}

float CockpitLean(float yaw, int interior, float full_lean) {
  const float inward = InteriorYaw(yaw, interior);
  const float amount = std::clamp((std::abs(inward) - kPi / 2) / (kPi / 2), 0.0f, 1.0f);
  const float toward = inward < 0 ? -1.0f : 1.0f;  // +1 toward the cabin
  return (interior < 0 ? -1.0f : 1.0f) * toward * amount * full_lean;
}

int InteriorSide(float eye_x, int last) {
  if (std::abs(eye_x) < 0.1f) {
    return last;
  }
  return eye_x < 0 ? 1 : -1;
}

float LeanAmount(float yaw) {
  return std::clamp((std::abs(yaw) - kPi / 2) / (kPi / 2), 0.0f, 1.0f);
}

float LeanOffset(float yaw, float full_lean) {
  return (yaw < 0 ? -1.0f : 1.0f) * LeanAmount(yaw) * full_lean;
}

float WrappedDelta(float from, float to) {
  float delta = std::fmod(to - from, 2.0f * kPi);
  if (delta > kPi) delta -= 2.0f * kPi;
  if (delta < -kPi) delta += 2.0f * kPi;
  return delta;
}

bool IsFixedLookAngle(float yaw) {
  for (int eighth = -4; eighth <= 4; ++eighth) {
    if (std::abs(WrappedDelta(yaw, eighth * kPi / 4)) < 1e-3f) {
      return true;
    }
  }
  return false;
}

}  // namespace fm4_static_recomp::lookaround
