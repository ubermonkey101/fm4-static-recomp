// BSD 3-Clause License: see LICENSE in the repository root.
// The AI reactions mod's phase E: stress (and the focus and shaking it off that come from it),
// charging at the player, the stronger rubber band and the race's rivals. Plain logic, no game
// memory: src/ai_reactions.cpp feeds it and applies what it decides.
#pragma once

#include <cstdint>
#include <random>
#include <vector>

#include "ai_pressure.h"
#include "ai_reactions_logic.h"

namespace fm4_static_recomp::aireactions {

// --- Stress ---------------------------------------------------------------------------------

struct StressOptions {
  float pressed = 0.035f;       // per second, someone close behind or alongside
  float by_player = 0.02f;      // per second on top, when it is the player
  float per_contact = 0.2f;
  float tired = 0.01f;          // per second at full fatigue
  float decay = 0.025f;         // per second, free and clear
  float moderate = 0.4f;        // stressed enough to shake it off
  float calm = 0.2f;            // stress back down to this after moderate: focus
  double focus_seconds = 10.0;
  double focus_cooldown = 25.0;
  double shake_min = 20.0;      // a stressed driver shakes it off after 20 to 60 s
  double shake_max = 60.0;
  float shake_drop = 0.67f;     // of the stress, gone
  double boost_seconds = 8.0;   // the small boost after shaking it off
};

enum class StressEventKind : uint8_t { kFocus, kShakeItOff };

struct StressEvent {
  double time = 0;
  int car = -1;
  StressEventKind kind = StressEventKind::kFocus;
  float before = 0;  // stress before (shake) or its peak (focus)
  float after = 0;
};

class Stress {
 public:
  using Options = StressOptions;
  Stress() : Stress(Options{}) {}
  explicit Stress(Options options, uint32_t seed = 0);

  void Reset(size_t car_count);
  std::vector<StressEvent> Update(double time, double dt, const Proximity& proximity,
                                  const Fatigue& fatigue);
  void OnContact(int car);
  float Level(size_t car) const { return car < cars_.size() ? cars_[car].level : 0.0f; }
  void SetLevel(size_t car, float level);
  // The boost after shaking it off.
  bool Boosted(size_t car, double time) const;
  double FocusSeconds() const { return options_.focus_seconds; }
  // When a scheduled shake-off is due (0: none), for tests and the debug view.
  double ShakeAt(size_t car) const { return car < cars_.size() ? cars_[car].shake_at : 0.0; }

 private:
  struct State {
    float level = 0;
    float peak = 0;  // the highest since the last calm
    double shake_at = 0;
    double boost_until = -1e9;
    double next_focus = 0;
  };
  Options options_;
  std::mt19937 random_;
  std::vector<State> cars_;
};

// The boost after shaking it off.
DriveSettings ShakeItOffSettings();

// --- How far apart in time ------------------------------------------------------------------

// The gap between cars in seconds, from the race order's progress and the player's laps per
// second (smoothed).
class GapClock {
 public:
  void Reset() { rate_ = 0; last_progress_ = -1; }
  void Update(double dt, double player_progress);
  // Positive: `car_progress` behind the player by that many seconds; negative: ahead.
  double Gap(double player_progress, double car_progress) const;
  double Rate() const { return rate_; }

 private:
  double rate_ = 0;  // laps per second
  double last_progress_ = -1;
};

// --- Coming for you -------------------------------------------------------------------------

struct ChargeOptions {
  double min_gap = 1.2;        // seconds of clear road behind the player
  double max_gap = 6.0;        // too far back to bother
  double check_seconds = 8.0;  // per car, between chances
  double effect_seconds = 10.0;
  double cooldown = 30.0;
  float torque = 1.3f;
  float rival_torque = 1.6f;
};

struct ChargeEvent {
  double time = 0;
  int car = -1;
  double gap = 0;  // seconds behind the player
};

class Charge {
 public:
  using Options = ChargeOptions;
  Charge() : Charge(Options{}) {}
  explicit Charge(Options options, uint32_t seed = 0);

  void Reset(size_t car_count);
  // `behind`: the car right behind the player in the race order (-1: none), `gap` its gap in
  // seconds; nobody is between them by definition.
  std::vector<ChargeEvent> Update(double time, int behind, double gap,
                                  const std::vector<Personality>& personalities,
                                  const Fatigue& fatigue);
  bool Active(size_t car, double time) const;
  static float Chance(const Personality& personality, float fatigue);

 private:
  struct State {
    double next = 0;
    double until = -1e9;
  };
  Options options_;
  std::mt19937 random_;
  std::vector<State> cars_;
};

DriveSettings ChargeSettings(bool rival);

// --- Rubber band ----------------------------------------------------------------------------

// With the player in the top 3, the cars behind get torque by their gap (up to x1.8 at 10 s);
// with the player further back, the cars ahead of them ease off (pace down to x0.9 at 10 s),
// rivals excepted. Stepped so the settings do not change every frame. `gap`: seconds behind
// the player (negative: ahead).
DriveSettings RubberBand(int player_position, double gap, bool rival);

// --- Rivals ---------------------------------------------------------------------------------

// At most two a race.
class RaceRivals {
 public:
  static constexpr size_t kMax = 2;
  void Reset() { cars_.clear(); }
  bool Add(int car);  // false when full or already one
  bool Is(int car) const;
  const std::vector<int>& Cars() const { return cars_; }

 private:
  std::vector<int> cars_;
};

// A rival's changes, `k` times as strong: pace and torque away from 1, room for fear.
DriveSettings Magnify(const DriveSettings& settings, float k);

}  // namespace fm4_static_recomp::aireactions
