// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <cstdint>
#include <optional>

// The look around mod's logic (no game code): the right stick turns the current camera about its
// own pivot, in proportion to how far it is pushed, instead of the game's fixed look directions.
namespace fm4_static_recomp::lookaround {

inline constexpr float kPi = 3.14159265f;

// Radial dead zone of the right stick, as a share of full travel (XInput's own is 0.265).
inline constexpr float kDeadZone = 0.24f;
// How far across (after the dead zone) the stick must be to pick a side to turn to when it is
// pulled straight down; nearer the middle the last side is kept, so down does not flicker.
inline constexpr float kSideThreshold = 0.12f;

// The stick, -1..1 each way, y up (XInput's).
struct Stick {
  float x = 0;
  float y = 0;
};
Stick StickFromXInput(int16_t x, int16_t y);

// Maps the stick to a look yaw in radians, 0 ahead, positive to the stick's right, up to pi
// (straight back). The direction pushed sets where the full turn goes (right: 90 degrees, down:
// 180), and how far it is pushed sets how much of that turn is taken, so a half push right looks
// 45 degrees right. Pulled straight down it turns over the side last pushed (right at first).
class StickLook {
 public:
  // nullopt while the stick is inside the dead zone.
  std::optional<float> Yaw(Stick stick);
  int side() const { return side_; }

 private:
  int side_ = 1;
};

// The cockpit's stick: a third of the way round the stick turns toward the driver's window, the
// other two thirds toward the cabin. Up looks ahead and the turn follows the stick's direction one
// for one (as far as it is pushed, as StickLook): toward the window up to 120 degrees, toward the
// cabin through 90 (across the cabin) and 180 (straight down: looking back over the cabin side)
// on to 240, where it meets the window's third and the look comes round to the window side.
// `interior` is +1 when the cabin is to the driver's right (a left-hand-drive car), -1 to the
// left. The yaw is in the car's terms (positive right), from -240 to 240 degrees.
inline constexpr float kWindowSpan = 2 * kPi / 3;
std::optional<float> CockpitYaw(Stick stick, int interior);
// A look yaw (any turn) in the cabin's terms: positive toward the cabin, from -120 degrees
// (toward the window) round through 180 to 240 (past straight back over the cabin side).
float InteriorYaw(float yaw, int interior);
// The cockpit head's lean for a look yaw: toward the cabin looking back over it (none at 90
// degrees, all of it from 180 on), toward the window looking out of it past 90 degrees. Metres
// across in the car's terms (positive right).
float CockpitLean(float yaw, int interior, float full_lean);
// The cabin's side from where the driver's eye sits across the car (metres, positive right):
// a driver on the left has the cabin to the right. `last` while the eye is too near the middle
// to say (a centre seat, a bumper camera).
int InteriorSide(float eye_x, int last);

// How much quicker than the game's own spring the look turns: its smoothing cut by 75%.
inline constexpr float kQuickness = 4.0f;

// How far the head leans toward the side it looks over, 0..1: none up to a side look (90
// degrees), rising evenly to all of it looking straight back (180).
float LeanAmount(float yaw);
// The head's sideways shift in metres for a look yaw and the full lean: toward the yaw's side
// (positive yaw, to the right: positive).
float LeanOffset(float yaw, float full_lean);

// The game's fixed look directions (0, 45, 90, 135 and 180 degrees each way): the cockpit and
// bumper cameras move the eye outside the car once their look settles on 90, 135 or 180.
bool IsFixedLookAngle(float yaw);

// The shortest signed turn from `from` to `to`, in -pi..pi.
float WrappedDelta(float from, float to);

}  // namespace fm4_static_recomp::lookaround
