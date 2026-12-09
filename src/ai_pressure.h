// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
// Pressure on the AI drivers: who is close behind or alongside whom, how strong the player is,
// how tired each driver gets, and how their nerves answer. Plain classes with no game or UI
// references, covered by tests/ai_reactions_test.cpp.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <random>
#include <utility>
#include <vector>

#include "ai_reactions_logic.h"

namespace fm4_static_recomp::aireactions {

// --- Who is pressing whom -------------------------------------------------------------------

struct ProximityOptions {
  float behind_distance = 14.0f;     // metres behind, along the leading car's travel
  float behind_lateral = 3.0f;       // metres to the side, still "behind"
  float alongside_length = 5.0f;     // metres ahead or behind, still "alongside"
  float alongside_lateral = 4.5f;    // metres to the side, still "alongside"
  float min_speed = 8.0f;            // m/s: slower than this is not racing
  double gap_seconds = 0.6;          // a gap this short does not end the pressure
};

class Proximity {
 public:
  using Options = ProximityOptions;

  Proximity() : Proximity(Options{}) {}
  explicit Proximity(Options options) : options_(options) {}

  void Reset(size_t car_count);
  // Each frame.
  void Update(double time, const std::vector<CarState>& cars);

  // The car pressing `car` (close behind it or alongside), or -1.
  int PressedBy(size_t car) const;
  bool Alongside(size_t car) const;
  // How long `car` has been under pressure from the same car.
  double PressedSeconds(size_t car, double time) const;
  // The car `car` is close behind, or -1; and for how long.
  int Chasing(size_t car) const;
  double ChasingSeconds(size_t car, double time) const;

 private:
  struct Spell {
    int other = -1;
    double since = 0;
    double last_seen = -1e9;
    bool alongside = false;
  };
  struct State {
    Spell pressed;
    Spell chasing;
  };
  static void Note(Spell& spell, int other, double time, double gap, bool alongside);

  Options options_;
  std::vector<State> cars_;
  double now_ = 0;
};

// --- How strong the player is ---------------------------------------------------------------

// From the player's pace against the field's over the last minute: 0 when 10% slower than the
// middle of the field, 1 when 10% faster, 0.5 until known.
class PlayerSkill {
 public:
  struct Options {
    double window = 60.0;
    double min_window = 15.0;
  };
  PlayerSkill() : PlayerSkill(Options{}) {}
  explicit PlayerSkill(Options options) : options_(options) {}

  void Reset() { samples_.clear(); }
  // `progress`: each car's laps plus lap fraction, the player's first.
  void Update(double time, const std::vector<double>& progress);
  float Skill() const { return skill_; }

 private:
  Options options_;
  std::deque<std::pair<double, std::vector<double>>> samples_;
  float skill_ = 0.5f;
};

// --- Fatigue --------------------------------------------------------------------------------

struct FatigueOptions {
  float per_second = 0.0015f;           // just racing
  float under_pressure = 0.007f;        // per second, pressed by someone
  float per_contact = 0.08f;
  float recovery = 0.004f;              // per second, free and clear
  float sloppy_from = 0.7f;             // tired enough for mistakes
  double sloppy_seconds = 3.0;
  double sloppy_check = 15.0;           // seconds between chances of a mistake
};

class Fatigue {
 public:
  using Options = FatigueOptions;
  Fatigue() : Fatigue(Options{}) {}
  explicit Fatigue(Options options, uint32_t seed = 0);

  void Reset(size_t car_count);
  void Update(double time, double dt, const Proximity& proximity);
  void OnContact(int car);
  float Level(size_t car) const { return car < cars_.size() ? cars_[car].level : 0.0f; }
  void SetLevel(size_t car, float level);
  // A tired driver's moment of sloppiness: true while it lasts. Starts on its own.
  bool Sloppy(size_t car, double time) const;
  // Cars that turned sloppy in the last Update.
  std::vector<int> TakeNewlySloppy() { return std::exchange(newly_sloppy_, {}); }

 private:
  struct State {
    float level = 0;
    double next_check = 0;
    double sloppy_until = -1e9;
  };
  Options options_;
  std::mt19937 random_;
  std::vector<State> cars_;
  std::vector<int> newly_sloppy_;
};

// --- Nerves ---------------------------------------------------------------------------------

enum class Nerve : uint8_t {
  kNone,
  kFocus,     // under pressure, raises their game
  kFear,      // under pressure, prone to mistakes
  kBackDown,  // under pressure, unconfident: lets the other car through
  kLockIn,    // chasing a car, raises their game
};
std::string_view NerveName(Nerve nerve);
DriveSettings SettingsFor(Nerve nerve);
// A tired driver's moment of sloppiness: racing into others, no room left.
DriveSettings SloppySettings();

// What happened to a driver's nerves.
struct NerveEvent {
  double time = 0;
  int car = -1;
  int by = -1;  // the car pressing it, or the car it chases
  Nerve nerve = Nerve::kNone;
};

struct NervesOptions {
  double pressure_seconds = 2.5;  // pressed this long before the nerves answer
  double chase_seconds = 4.0;     // chasing this long before locking in can happen
  double effect_seconds = 8.0;
  double cooldown = 10.0;         // after an answer, per car
};

class Nerves {
 public:
  using Options = NervesOptions;
  Nerves() : Nerves(Options{}) {}
  explicit Nerves(Options options, uint32_t seed = 0);

  void Reset(size_t car_count);
  // Each frame. `reputation` is the player's (-100 to 100), `skill` theirs (0 to 1).
  // `k`: the debug view's intensity, on the chance of any answer but "nothing".
  std::vector<NerveEvent> Update(double time, const Proximity& proximity, const Fatigue& fatigue,
                                 const std::vector<Personality>& personalities, float skill,
                                 float reputation, float k = 1.0f);
  Nerve Current(size_t car, double time) const;
  // A nerve from elsewhere (focus once stress settles), until `until`.
  void Set(size_t car, Nerve nerve, double until);

  // The weights of each answer to pressure, for tests and the log: focus, fear, nothing, back
  // down.
  static std::array<float, 4> Weights(const Personality& personality, float fatigue,
                                      bool by_player, float skill, float reputation);

 private:
  struct State {
    Nerve nerve = Nerve::kNone;
    double until = -1e9;
    double next = 0;  // no new answer before this
  };
  Options options_;
  std::mt19937 random_;
  std::vector<State> cars_;
};

}  // namespace fm4_static_recomp::aireactions
