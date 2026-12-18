// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
// What the AI drivers remember between races, and the player's reputation: plain classes with
// no game or UI references, covered by tests/ai_reactions_test.cpp.
#pragma once

#include <map>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "ai_reactions_logic.h"

namespace fm4_static_recomp::aireactions {

// --- Reputation -----------------------------------------------------------------------------

// From -100 (dirty) to +100 (clean). Racing incidents and the AI's own mistakes do not count.
class Reputation {
 public:
  // A ram costs by its closing speed (m/s): the listed cost at 5 m/s, down to half of it for a
  // slow one and up to four times for a very fast one. 0: not known.
  static float Change(Conduct conduct, float closing = 0);
  // CLEAN, FAIR, ROUGH or DIRTY.
  static std::string_view Label(float score);

  float score() const { return score_; }
  void set_score(float score);
  // Returns the change.
  float Apply(Conduct conduct, float closing = 0);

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
  float rivalry = 0;  // a rival of the player's from rival_at on; fades over quiet races
  int races = 0;
  int player_ahead = 0;   // races the player finished ahead of them
  int player_behind = 0;  // races they finished ahead of the player
  bool beaten_last = false;  // the player finished ahead of them last race
  float friendship = 0;  // a friend of the player's from friend_at on; fades over quiet races
  // On the way to one of them: how much racing with the player, in how many races, how clean.
  float closeness = 0;
  int contested = 0;
  float tone = 0;
  bool operator==(const DriverRecord&) const = default;
};

struct PaddockOptions {
  float grudge_carry = 0.6f;
  float respect_carry = 0.8f;
  float rival_at = 2.0f;   // a rival from this rivalry on
  float friend_at = 2.0f;  // a friend from this friendship on (and above the rivalry)
  size_t rivals = 3;       // at most
  size_t friends = 1;
  // One new rivalry or friendship every 2 to 4 finished races, with the driver the player raced
  // the most in two of them or more.
  int bond_races_min = 2;
  int bond_races_max = 4;
  float bond_strength = 4.0f;  // a new one's
  float contest = 1.5f;        // points of racing with the player that make a race count
  float quiet = 0.8f;          // what is left of a rivalry or friendship after a race without
  float apart = 0.95f;         // and after a race the driver was not in
  float weak = 3.0f;           // a rivalry below this gives way to a new one
};

// A rivalry or a friendship that began or ended with a race.
enum class BondKind : uint8_t { kNewRival, kNewFriend, kRivalOver, kFriendOver };
struct Bond {
  BondKind kind = BondKind::kNewRival;
  std::string name;
  std::string replaced;  // the rival a new one takes over from
};

class Paddock {
 public:
  using Options = PaddockOptions;

  // How one driver's race went.
  struct Result {
    std::string name;
    float grudge = 0;   // at the end
    float respect = 0;  // at the end
    bool player_ahead = false;
    float points = 0;          // of racing with the player (RivalryOptions)
    float tone = 0;            // how clean it was: + clean, - dirty
    float friend_chance = 0;   // a friend rather than a rival, should it come to that
    bool friend_lost = false;  // a friend wronged too much this race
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
  // Records a race in which the player drove at least a while. Only a `finished` one counts for
  // rivalries and friendships; those that began or ended are returned.
  std::vector<Bond> Record(const std::vector<Result>& results, bool finished, std::mt19937& random);
  // Keeps the strongest rivals and friend there is room for (older files have more).
  void Trim();
  size_t Rivals() const;
  size_t Friends() const;

  float reputation = 0;
  int races = 0;
  int bond_wait = 0;  // finished races since the last new rivalry or friendship
  int bond_due = 0;   // the next one comes after this many; 0: not drawn yet
  std::map<std::string, DriverRecord> drivers;

 private:
  Options options_;
};

}  // namespace fm4_static_recomp::aireactions
