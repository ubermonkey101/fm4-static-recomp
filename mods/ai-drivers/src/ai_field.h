// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
// A living field: grudges between AI drivers, fair fights, and radio chatter. Plain classes with
// no game or UI references, covered by tests/ai_reactions_test.cpp.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "ai_pressure.h"
#include "ai_reactions_logic.h"

namespace fm4_static_recomp::aireactions {

// --- Grudges between AI drivers, and fair fights --------------------------------------------

enum class FieldMoment : uint8_t {
  kHardHit,    // `other` hit `car` hard
  kPayback,    // `car` passed `other`, who had wronged it
  kFairFight,  // `car` and `other` raced close for a long time without touching
};
std::string_view FieldMomentName(FieldMoment moment);

struct FieldEvent {
  double time = 0;
  int car = -1;
  int other = -1;
  FieldMoment moment = FieldMoment::kHardHit;
  float grudge = 0;  // `car`'s grudge against `other`, before a payback cleared it
};

struct FieldOptions {
  float medium_closing = 2.0f;   // m/s
  float hard_closing = 5.0f;
  float hard_intensity = 50.0f;
  float incident_shared = 0.6f;  // blame this shared is nobody's fault
  double grudge_fade_seconds = 90.0;  // a point fades after this long
  float pass_margin = 0.002f;    // laps: a pass counts once this far ahead
  double fair_fight_seconds = 15.0;
  double fight_gap = 1.5;        // apart this long, the fight is over
  double shown_gap = 30.0;       // at most one big moment on screen in this long
  double gesture_gap = 6.0;      // at most one gesture in this long
};

class Field {
 public:
  using Options = FieldOptions;
  Field() : Field(Options{}) {}
  explicit Field(Options options) : options_(options) {}

  void Reset(size_t car_count);
  // A contact between two cars. AI against AI builds grudges; any contact spoils a fair fight.
  std::vector<FieldEvent> OnContact(const Contact& contact);
  // Each frame: paybacks and fair fights. `progress`: each car's laps plus lap fraction.
  std::vector<FieldEvent> Update(double time, const Proximity& proximity,
                                 const std::vector<double>& progress);

  // `car`'s grudge against `other` (whole points, faded).
  float Grudge(size_t car, size_t other, double time) const;

  // The stricter gates for what reaches the screen.
  bool AdmitShown(double time);
  bool AdmitGesture(double time);

 private:
  struct Pair {
    float grudge = 0;
    double last_wrong = -1e9;
    double last_contact = -1e9;
    int side = 0;  // +1: car ahead of other
  };
  struct Spell {
    int other = -1;
    double since = 0;
    double last = -1e9;
  };
  Pair& At(size_t car, size_t other) { return pairs_[car * count_ + other]; }
  const Pair& At(size_t car, size_t other) const { return pairs_[car * count_ + other]; }
  float Faded(const Pair& pair, double time) const;
  void EndSpell(size_t car, std::vector<FieldEvent>& events);

  Options options_;
  size_t count_ = 0;
  std::vector<Pair> pairs_;
  std::vector<Spell> spells_;
  double last_shown_ = -1e9;
  double last_gesture_ = -1e9;
};

// The words for a big moment between AI drivers; `other` is the other driver's label.
std::string FieldLine(FieldMoment moment, std::string_view other, std::mt19937& random);

// --- Radio chatter --------------------------------------------------------------------------

enum class RadioTopic : uint8_t {
  kTyres, kFuel, kCatching, kHounded, kTired, kGood,
  // Phase E: chatter any time, and the race as it stands.
  kTeam, kCar, kFans, kBanter, kStrategy, kLeading, kLast, kStressed, kRival,
};
std::string_view RadioTopicName(RadioTopic topic);
// The lines' situation (assets/ai-lines.txt): radio.<name>.
std::string_view RadioSituation(RadioTopic topic);

// What a driver might talk about.
struct RadioContext {
  double progress = 0;      // laps plus lap fraction
  float fatigue = 0;
  bool catching = false;    // close behind someone
  bool hounded = false;     // someone close behind
  bool near_player = false;
  int position = 0;         // 1 is leading; 0: unknown
  int car_count = 0;
  float stress = 0;
  bool rival = false;       // a rival of the player's
  bool talks = true;        // one of those who chat
};

struct RadioCall {
  int car = -1;
  RadioTopic topic = RadioTopic::kGood;
  std::string text;
};

struct RadioOptions {
  double min_gap = 45.0;
  double max_gap = 90.0;
  double first = 25.0;  // after the start
};

class Radio {
 public:
  using Options = RadioOptions;
  Radio() : Radio(Options{}) {}
  explicit Radio(Options options, uint32_t seed = 0);

  void Reset(double time);
  // When a line is due: a driver who talks says something in character, one near the player first.
  std::optional<RadioCall> Update(double time, const std::vector<RadioContext>& cars);
  // The topics `context` allows.
  static std::vector<RadioTopic> Topics(const RadioContext& context);

 private:
  Options options_;
  std::mt19937 random_;
  double next_ = 0;
};

}  // namespace fm4_static_recomp::aireactions
