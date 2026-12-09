// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
// What the AI drivers remember between races, and the player's reputation: plain classes with
// no game or UI references, covered by tests/ai_reactions_test.cpp.
#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ai_reactions_logic.h"

namespace fm4_static_recomp::aireactions {

// --- Reputation -----------------------------------------------------------------------------

// From -100 (dirty) to +100 (clean). Racing incidents and the AI's own mistakes do not count.
class Reputation {
 public:
  static float Change(Conduct conduct);
  // CLEAN, FAIR, ROUGH or DIRTY.
  static std::string_view Label(float score);

  float score() const { return score_; }
  void set_score(float score);
  // Returns the change.
  float Apply(Conduct conduct);

 private:
  float score_ = 0.0f;
};

// When the reputation meter is on screen: for a while at the start, and after each change.
class ReputationMeter {
 public:
  struct Options {
    double start_seconds = 6.0;
    double change_seconds = 4.0;
    double fade_in = 0.25;
    double fade_out = 0.6;
  };
  struct View {
    float score = 0;
    float change = 0;  // the latest change, 0 at the start
    float alpha = 1;
  };

  ReputationMeter() : ReputationMeter(Options{}) {}
  explicit ReputationMeter(Options options) : options_(options) {}

  void Clear() { until_ = shown_ = -1e9; }
  void ShowStart(double now, float score);
  void ShowChange(double now, float score, float change);
  std::optional<View> Visible(double now) const;

 private:
  Options options_;
  double shown_ = -1e9;
  double until_ = -1e9;
  float score_ = 0;
  float change_ = 0;
};

// --- The paddock: what drivers remember between races ---------------------------------------

struct DriverRecord {
  float grudge = 0;   // carried into the next race
  float respect = 0;  // carried into the next race
  float rivalry = 0;  // grows with each wrong, fades each race
  int races = 0;
  int player_ahead = 0;   // races the player finished ahead of them
  int player_behind = 0;  // races they finished ahead of the player
  bool beaten_last = false;  // the player finished ahead of them last race
  float friendship = 0;  // a friend of the player's last race; fades each race
  bool operator==(const DriverRecord&) const = default;
};

struct PaddockOptions {
  float grudge_carry = 0.6f;
  float respect_carry = 0.8f;
  float rivalry_carry = 0.7f;
  float rival_at = 2.0f;  // a rival from this rivalry on
  float friendship_carry = 0.8f;
  float friend_at = 2.0f;  // a friend from this friendship on (and above the rivalry)
};

class Paddock {
 public:
  using Options = PaddockOptions;

  // How one driver's race went.
  struct Result {
    std::string name;
    float grudge = 0;   // at the end
    float respect = 0;  // at the end
    int wrongs = 0;     // rams and dirty passes by the player this race
    bool player_ahead = false;
    bool race_rival = false;  // a rival of the player's at the end of the race
    bool race_friend = false;  // a friend of the player's at the end of the race
  };

  Paddock() : Paddock(Options{}) {}
  explicit Paddock(Options options) : options_(options) {}

  // The file's text; unknown or broken lines are skipped.
  static Paddock Parse(std::string_view text, Options options = {});
  std::string Serialize() const;

  const DriverRecord* Find(const std::string& name) const;
  bool Rival(const DriverRecord& record) const {
    return record.rivalry >= options_.rival_at && !Friend(record);
  }
  bool Friend(const DriverRecord& record) const {
    return record.friendship >= options_.friend_at && record.friendship > record.rivalry;
  }
  // Records a race in which the player drove at least a while.
  void Record(const std::vector<Result>& results);

  float reputation = 0;
  int races = 0;
  std::map<std::string, DriverRecord> drivers;

 private:
  Options options_;
};

}  // namespace fm4_static_recomp::aireactions
