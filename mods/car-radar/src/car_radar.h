// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <optional>
#include <string>
#include <vector>

// The car radar mod's logic (no game code): where the cars near the player sit in the player's
// own frame, how strongly the radar shows, and which side a car is alongside on. The radar is
// seen from above with the player's nose up; x runs to the player's right, y along the nose.
namespace fm4_static_recomp::carradar {

struct Vec3 {
  float x = 0, y = 0, z = 0;
};

// A car in the world: its position and the rows of its orientation (unit vectors).
struct Pose {
  Vec3 position;
  Vec3 right, up, forward;
};

// The size the radar draws every car at (metres): a typical FM4 road or race car.
constexpr float kCarLength = 4.4f;
constexpr float kCarWidth = 1.9f;
// A car this far above or below the player is on another level (a bridge, a crossover).
constexpr float kOtherLevel = 5.0f;

// Another car seen from the player.
struct Blip {
  float x = 0, y = 0;                  // metres: right of the player, ahead of the player
  float heading_x = 0, heading_y = 1;  // its nose, in the same frame (unit)
  float distance = 0;                  // metres, flat
  float alpha = 1;                     // its own fade toward the edge of the range
  float closeness = 0;                 // 0 at the range's edge .. 1 touching (for its colour)
  // The career season's marks (AI drivers mod): the grudge's flames, a bounty target, and
  // upgrade steps ahead of the player.
  int heat = 0;
  bool target = false;
  int upgrades = 0;
  bool friendly = false;  // the player's friend this race
  bool rival = false;     // a rival of the player's
  std::string name;       // of a friend or a rival, beside its car
};

// The player's car and the others, as the radar shows them; nullopt for a car that is on another
// level or outside the range.
std::optional<Blip> Relative(const Pose& player, const Pose& other, float range);

// 1 inside 70 % of the range, easing to 0 at its edge.
float DistanceFade(float distance, float range);

// Whether a car is close enough to bring the radar up: one inside 70 % of the range shows it,
// and it stays up until the nearest is past 80 % (so a car sitting at the edge doesn't flicker
// it). Cars further out are still drawn while it's up.
constexpr float kShowFraction = 0.7f;
constexpr float kKeepFraction = 0.8f;
bool CarsWantRadar(float nearest, float range, bool shown);

// How strongly a car alongside is on each side: 0 none .. 1 door to door. A car counts once its
// body overlaps the player's along the car and it is no more than a lane and a half across.
struct SideWarning {
  float left = 0, right = 0;
};
SideWarning SideWarnings(const std::vector<Blip>& cars);

// The camera the game is looking through.
enum class CameraView { kUnknown, kInCar, kExternal };
const char* CameraViewName(CameraView view);
// In-car (cockpit, hood, bumper) always; chase and other outside views only with the setting on.
bool ViewAllowed(CameraView view, bool external_views);

// The radar's own fade: in over 0.2 s, out over 0.5 s, so it never pops.
class Fader {
 public:
  float Update(bool shown, float seconds);
  float value() const { return value_; }

 private:
  float value_ = 0;
};

}  // namespace fm4_static_recomp::carradar
