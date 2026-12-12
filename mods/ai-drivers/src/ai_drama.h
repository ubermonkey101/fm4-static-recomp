// BSD 3-Clause License: see LICENSE in the repository root.
// The AI reactions mod's phase E: stress (and the focus and shaking it off that come from it),
// charging at the player, the stronger rubber band and the race's rivals. Plain logic, no game
// memory: src/ai_reactions.cpp feeds it and applies what it decides.
#pragma once

#include <cstdint>
#include <optional>
#include <random>
#include <vector>

#include "ai_pressure.h"
#include "ai_reactions_logic.h"

namespace fm4_static_recomp::aireactions {

// --- Stress ---------------------------------------------------------------------------------

struct StressOptions {
  float pressed = 0.06f;        // per second, someone close behind or alongside
  float by_player = 0.04f;      // per second on top, when it is the player
  float per_contact = 0.3f;
  float tired = 0.015f;         // per second at full fatigue
  float decay = 0.02f;          // per second, free and clear
  float high = 0.6f;            // stressed out: the driver says so
  double high_cooldown = 30.0;
  float moderate = 0.4f;        // stressed enough to shake it off
  float calm = 0.2f;            // stress back down to this after moderate: focus
  double focus_seconds = 10.0;
  double focus_cooldown = 25.0;
  double shake_min = 20.0;      // a stressed driver shakes it off after 20 to 60 s
  double shake_max = 60.0;
  float shake_drop = 0.67f;     // of the stress, gone
  double boost_seconds = 8.0;   // the small boost after shaking it off
};

enum class StressEventKind : uint8_t { kFocus, kShakeItOff, kHigh };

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
  // `k`: the debug view's intensity, on how fast stress builds.
  std::vector<StressEvent> Update(double time, double dt, const Proximity& proximity,
                                  const Fatigue& fatigue, float k = 1.0f);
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
    double next_high = 0;
    bool high = false;
  };
  Options options_;
  std::mt19937 random_;
  std::vector<State> cars_;
};

// The boost after shaking it off.
DriveSettings ShakeItOffSettings();

// --- Brake-point mistakes -------------------------------------------------------------------

// A stressed driver gets a braking point wrong: too late (it runs wide, steered off its line
// through the steering hook) or too early (a moment of lower pace). The more stressed, the more
// often; checked when the car starts braking for a corner.
struct MistakeOptions {
  float min_stress = 0.25f;     // calmer than this: no mistakes
  float chance = 0.45f;         // per braking point at full stress
  double cooldown = 10.0;       // per car
  float brake_on = 0.45f;       // brake output: braking for a corner
  float brake_off = 0.1f;       // and off again (armed for the next one)
  double wide_delay = 0.3;      // after the braking point, the car starts to run wide
  double wide_seconds = 1.6;
  float wide_offset = 3.0f;     // metres to the outside
  double early_seconds = 0.8;
  float early_pace = 0.85f;
};

enum class MistakeKind : uint8_t { kNone, kLate, kEarly };

struct MistakeEvent {
  double time = 0;
  int car = -1;
  MistakeKind kind = MistakeKind::kNone;
  float stress = 0;
  float chance = 0;
};

class Mistakes {
 public:
  using Options = MistakeOptions;
  Mistakes() : Mistakes(Options{}) {}
  explicit Mistakes(Options options, uint32_t seed = 0);

  void Reset(size_t car_count);
  // Each frame for an AI car. `brake`: its brake output (0 to 1); `yaw_rate`: radians a second,
  // positive turning left; `k`: the chance's factor (the debug view's intensity, sloppiness).
  std::optional<MistakeEvent> Update(double time, size_t car, float brake, float yaw_rate,
                                     float stress, float k = 1.0f);
  // Metres left (+) of the line for a car running wide now.
  float Wide(size_t car, double time) const;
  bool Early(size_t car, double time) const;
  const Options& options() const { return options_; }
  void SetOptions(const Options& options) { options_ = options; }
  static float Chance(float stress, const Options& options);
  DriveSettings EarlySettings() const;

 private:
  struct State {
    bool armed = true;
    double next = 0;
    MistakeKind kind = MistakeKind::kNone;
    double start = -1e9;  // of the mistake
    float side = 0;       // a late one: +1 runs wide to the left, -1 to the right
    float yaw = 0;        // the yaw rate seen since the braking point, smoothed
  };
  Options options_;
  std::mt19937 random_;
  std::vector<State> cars_;
};

// --- Learning corners from the player -------------------------------------------------------

// The player takes a corner faster than a driver close behind them: the driver learns, its pace
// rising a little each time (more for quick learners), up to a cap. Corners are stretches of the
// lap (by lap fraction) where the car turns.
struct LearningOptions {
  int stretches = 400;          // the lap split into this many stretches
  float turning = 0.12f;        // yaw rate (radians a second): in a corner
  float faster = 1.03f;         // the player this much faster through the stretch
  double within = 6.0;          // seconds after the player went through
  float behind = 90.0f;         // metres behind the player at most
  float step = 0.016f;          // pace gained per lesson, for an average learner
  float most = 0.09f;           // pace gained at most in a race
  double lesson_cooldown = 5.0; // per car: one lesson a corner
};

struct LearnEvent {
  double time = 0;
  int car = -1;
  float player_speed = 0, speed = 0;  // m/s through the stretch
  float gain = 0;                     // the car's total so far
};

class CornerLearning {
 public:
  using Options = LearningOptions;
  CornerLearning() : CornerLearning(Options{}) {}
  explicit CornerLearning(Options options, uint32_t seed = 0);

  // `personalities` give each driver how quickly it learns (and some chance in it).
  void Reset(const std::vector<Personality>& personalities);
  void Player(double time, float lap_fraction, float speed, float yaw_rate);
  // `behind`: metres behind the player (negative: ahead of them); `k`: the debug view's intensity.
  std::optional<LearnEvent> Car(double time, size_t car, float lap_fraction, float speed,
                                float yaw_rate, float behind, float k = 1.0f);
  float Gain(size_t car) const { return car < cars_.size() ? cars_[car].gain : 0.0f; }
  float Rate(size_t car) const { return car < cars_.size() ? cars_[car].rate : 1.0f; }

 private:
  struct Stretch {
    double time = -1e9;
    float speed = 0;
  };
  struct State {
    float gain = 0;
    float rate = 1;
    double next = 0;
  };
  int StretchOf(float lap_fraction) const;
  Options options_;
  std::mt19937 random_;
  std::vector<Stretch> player_;
  std::vector<State> cars_;
};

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
  double effect_seconds = 12.0;
  double cooldown = 30.0;
  float torque = 1.7f;
  float rival_torque = 2.1f;
  float pace = 1.05f;
  float rival_pace = 1.08f;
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

// Every car behind the player gets torque and pace by its gap (from 0.3 s, up to torque x2.5
// and pace x1.08 at 4 s). With slow_field and the player outside the top 3 and 3 s or more
// behind a car, that car eases off (pace down to x0.85 at 10 s), rivals excepted. Stepped so the
// settings do not change every frame. `gap`: seconds behind the player (negative: ahead).
// The rubber band's numbers (the AI difficulty section of F3 sets them; these are the defaults).
struct BandOptions {
  double start_gap = 0.3;    // seconds behind the player where the boost starts
  double full_gap = 4.0;     // and where it is at full strength
  float max_torque = 2.5f;   // the boost at full strength
  float max_pace = 1.08f;
  bool slow_field = true;    // the cars ahead of a player far down the order ease off
  double slow_from = 3.0;    // seconds the player is behind such a car where it starts
  double slow_full = 10.0;   // and where it is at its slowest
  float slow_pace = 0.85f;   // its slowest pace
};
DriveSettings RubberBand(int player_position, double gap, bool rival, const BandOptions& options);
DriveSettings RubberBand(int player_position, double gap, bool rival, bool slow_field = true);

// --- Rivals ---------------------------------------------------------------------------------

// At most two a race. A driver earns the spot with action against the player: passes clean or
// dirty, contact, and time spent close. Points fade, so a driver with more going on can take
// the spot from the quieter of the two.
struct RivalryOptions {
  float threshold = 4.0f;        // points to become a rival
  float takeover_margin = 1.5f;  // over the quieter rival's points, to take its place
  float fade = 0.012f;           // points a second, everyone
  float clean_pass = 1.0f;       // passing or being passed by the player
  float dirty_pass = 1.6f;
  float contact = 0.6f;
  float close = 0.07f;           // a second within close_metres of the player
  float close_metres = 15.0f;
  float remembered = 4.5f;       // a rival from earlier races starts with this
};

struct RivalChange {
  int car = -1;
  int replaced = -1;  // the rival it took over from, or -1
  float points = 0;
};

class RaceRivals {
 public:
  using Options = RivalryOptions;
  static constexpr size_t kMax = 2;
  RaceRivals() : RaceRivals(Options{}) {}
  explicit RaceRivals(Options options) : options_(options) {}

  // `most`: how many at once; `takeover`: a full house can change (a Quick Race's rivals stay).
  void Reset(size_t most = kMax, bool takeover = true) {
    cars_.clear();
    points_.clear();
    most_ = most;
    takeover_ = takeover;
  }
  // Makes `car` a rival now if there is room; its points rise to the threshold either way.
  bool Add(int car);  // false when full or already one
  // Points for something that happened. A car over the threshold becomes a rival, or takes the
  // place of the quieter one; that change is returned.
  std::optional<RivalChange> Note(int car, float points);
  // Each frame: points fade.
  void Fade(double dt);
  bool Is(int car) const;
  float Points(int car) const;
  const std::vector<int>& Cars() const { return cars_; }
  const Options& options() const { return options_; }

 private:
  Options options_;
  std::vector<int> cars_;
  std::vector<float> points_;  // by car
  size_t most_ = kMax;
  bool takeover_ = true;
  float& PointsOf(int car);
};

// A rival's changes, `k` times as strong: pace and torque away from 1, room for fear.
DriveSettings Magnify(const DriveSettings& settings, float k);

// A rival of the player's is a threat: well behind them it gets a torque boost by the gap (up to
// x1.9 at 8 s), and close to the player it races them hard (full aggression, little room).
// `gap`: seconds behind the player (negative: ahead); `near`: within 30 m of the player.
DriveSettings RivalSettings(double gap, bool near);

// --- Friends: the opposite of rivals ---------------------------------------------------------
// A driver whose racing with the player reaches the rivalry threshold becomes a rival or a
// friend, at random, the odds set by its temperament, how the racing went and the player's
// reputation. A friend compliments the player and is likely to let them by.
struct FriendOptions {
  float tone_step = 0.08f;   // per point of tone (clean +1, dirty -1) on the chance
  float reputation = 0.2f;   // at reputation +100 (and -0.2 at -100)
  float yield_chance = 0.75f;   // a friend lets the player by, per chase
  double yield_seconds = 12.0;  // a chase's decision lasts this long
  double compliment_min = 35.0, compliment_max = 70.0;  // seconds between compliments
  float remembered = 4.5f;   // a friend from earlier races starts with this many points
};
// The chance a new bond is a friendship.
float FriendChance(const Personality& personality, float tone, float reputation,
                   const FriendOptions& options = {});
// The chance a friend lets the player by when they close in.
float FriendYieldChance(const Personality& personality, const FriendOptions& options = {});
// A friend letting the player by: lifts and gives room.
DriveSettings FriendYieldSettings();

class RaceFriends {
 public:
  static constexpr size_t kMax = 2;
  void Reset() { cars_.clear(); }
  bool Add(int car);  // false when full or already one
  void Remove(int car);
  bool Is(int car) const;
  bool Full() const { return cars_.size() >= kMax; }
  const std::vector<int>& Cars() const { return cars_; }

 private:
  std::vector<int> cars_;
};

}  // namespace fm4_static_recomp::aireactions
