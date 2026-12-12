// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
// One-word names for the AI drivers that tell you who they are ("Fury" is a hothead, "Sprout" a
// rookie). Plain code with no game or UI references, covered by tests/ai_reactions_test.cpp.
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "ai_reactions_logic.h"

namespace fm4_static_recomp::aireactions {

struct DriverAlias {
  uint16_t key;               // the game's name in its AIPlayers string table
  std::string_view original;  // that name in English ("M.Rossi", "C. Reed")
  std::string_view name;      // the one-word name shown instead
  Temperament temperament;    // what the name says, and what PersonalityFor(original) gives
};
// Every driver has one name of its own, the same in every race, so it stays recognisable.
std::span<const DriverAlias> DriverAliases();

bool IsDriverNameKey(uint16_t key);
// The one-word name for a string the game looked up, if it is an AI driver's name: the key
// alone could also be another table's.
std::optional<std::u16string_view> AliasForText(uint16_t key, std::u16string_view text);
// The game's own name for a one-word one; any other name as it is. Personalities and what
// drivers remember go by this, so both stay as they were with the names on or off.
std::string_view OriginalName(std::string_view name);

}  // namespace fm4_static_recomp::aireactions
