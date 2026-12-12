// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
// The career season's numbers in plain words, for the cards (ai_career.cpp); the numbers
// themselves are in the F3 overlay. Plain code, tests/ai_season_test.cpp.
#pragma once

#include <string>
#include <vector>

#include "ai_season.h"

namespace fm4_static_recomp::aireactions {

// How a driver comes into the race: "Out to get you, better car"; "As usual".
std::string DriverGist(const DriverPlan& driver);
// What the player's momentum and the field's level do to everyone.
std::string FieldGist(const RacePlan& plan, const SeasonTuning& tuning);
// What the finish estimate rests on.
std::string EstimateGist(const FinishEstimate& estimate);
// "Maestro, Rage, Duke and 4 others"
std::string NameList(const std::vector<std::string>& names, size_t most = 4);

// A race's changes of one kind together.
struct ChangeGist {
  std::string situation;  // career-lines.txt's
  std::string label;      // the first driver's, for the line over it
  int n = 0;
  std::string text;
};
std::vector<ChangeGist> GistOf(const std::vector<SeasonChange>& changes);

}  // namespace fm4_static_recomp::aireactions
