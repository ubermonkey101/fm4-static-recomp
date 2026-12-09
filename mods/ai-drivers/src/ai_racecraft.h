// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
// Racecraft for the AI drivers: blue flags when the player laps them, defending a place, and
// the pack's answer to the player's reputation. Plain classes with no game or UI references,
// covered by tests/ai_reactions_test.cpp. The give-back rule lives in the Director, which keeps
// the grudges.
#pragma once

#include <cstddef>
#include <cstdint>
#include <random>
#include <string_view>
#include <vector>

#include "ai_pressure.h"
#include "ai_reactions_logic.h"

namespace fm4_static_recomp::aireactions {

enum class Craft : uint8_t {
  kNone,
  kYield,     // blue flag: lets the lapping car by
  kHoldLine,  // blue flag: makes the lapping car work for it
  kDefend,    // chased hard: shuts the door
};
std::string_view CraftName(Craft craft);
DriveSettings SettingsFor(Craft craft);

// The pack near the player answers their reputation: a dirty player gets raced harder, a clean
// one gets room. Nothing in between.
DriveSettings PackSettings(float reputation);

struct CraftEvent {
  double time = 0;
  int car = -1;
  int against = -1;  // the lapping or chasing car
  Craft craft = Craft::kNone;
};

struct RacecraftOptions {
  double lapped_gap = 0.75;     // laps behind the player, close behind: being lapped
  double blue_seconds = 10.0;
  double blue_again = 40.0;     // no second blue flag for the same car before this
  double defend_after = 1.0;    // chased this long before deciding to defend
  double defend_seconds = 6.0;
  double defend_cooldown = 7.0;
};

class Racecraft {
 public:
  using Options = RacecraftOptions;
  Racecraft() : Racecraft(Options{}) {}
  explicit Racecraft(Options options, uint32_t seed = 0);

  void Reset(size_t car_count);
  // Each frame. `progress`: each car's laps plus lap fraction. `fired_up`: by car. `reputation`:
  // the player's.
  std::vector<CraftEvent> Update(double time, const Proximity& proximity,
                                 const std::vector<double>& progress,
                                 const std::vector<Personality>& personalities,
                                 const std::vector<bool>& fired_up, float reputation,
                                 float k = 1.0f);
  Craft Current(size_t car, double time) const;

  // Blue flags: gentlemen, rookies and veterans yield; hotheads and sulkers hold the line.
  static bool Yields(const Personality& personality);
  // The chance a chased driver defends.
  static float DefendChance(const Personality& personality, bool fired_up, bool by_player,
                            float reputation);

 private:
  struct State {
    Craft craft = Craft::kNone;
    double until = -1e9;
    double next_blue = 0;
    double next_defend = 0;
  };
  Options options_;
  std::mt19937 random_;
  std::vector<State> cars_;
};

}  // namespace fm4_static_recomp::aireactions
