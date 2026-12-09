// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "ai_racecraft.h"

#include <algorithm>

namespace fm4_static_recomp::aireactions {

std::string_view CraftName(Craft craft) {
  switch (craft) {
    case Craft::kNone:
      return "racing";
    case Craft::kYield:
      return "yielding (blue flag)";
    case Craft::kHoldLine:
      return "holding the line (blue flag)";
    case Craft::kDefend:
      return "defending";
  }
  return "?";
}

DriveSettings SettingsFor(Craft craft) {
  DriveSettings settings;
  switch (craft) {
    case Craft::kYield:
      settings.pace = 0.85f;
      settings.aggression = 0.0f;
      settings.clearance = 3.0f;
      break;
    case Craft::kHoldLine:
      settings.aggression = 1.0f;
      settings.clearance = 0.0f;
      break;
    case Craft::kDefend:
      // Until a steering lever is found (PLAN-ai-drivers.md, R3): racing harder, less room.
      settings.aggression = 1.0f;
      settings.clearance = 0.3f;
      break;
    case Craft::kNone:
      break;
  }
  return settings;
}

DriveSettings PackSettings(float reputation) {
  DriveSettings settings;
  if (reputation <= -40.0f) {
    settings.aggression = 1.0f;
    settings.clearance = 0.3f;
  } else if (reputation <= -20.0f) {
    settings.aggression = 0.8f;
  } else if (reputation >= 40.0f) {
    settings.clearance = 2.5f;
  } else if (reputation >= 20.0f) {
    settings.clearance = 1.5f;
  }
  return settings;
}

Racecraft::Racecraft(Options options, uint32_t seed)
    : options_(options), random_(seed ? seed : std::random_device{}()) {}

void Racecraft::Reset(size_t car_count) { cars_.assign(car_count, State{}); }

bool Racecraft::Yields(const Personality& personality) {
  return personality.temperament != Temperament::kHothead &&
         personality.temperament != Temperament::kSulker;
}

float Racecraft::DefendChance(const Personality& personality, bool fired_up, bool by_player,
                              float reputation) {
  float chance = 0.3f + 0.5f * personality.confidence;
  if (personality.flares) {
    chance += 0.15f;
  }
  if (fired_up) {
    chance += 0.3f;
  }
  // The brave block more.
  if (personality.confidence >= 0.75f) {
    chance += 0.2f;
  }
  if (by_player) {
    // A dirty player gets the door shut; a clean one gets a fair chance.
    if (reputation < 0.0f) {
      chance += -reputation / 100.0f * 0.3f;
    } else if (reputation >= 40.0f) {
      chance -= 0.2f;
    }
  }
  return std::clamp(chance, 0.0f, 0.95f);
}

std::vector<CraftEvent> Racecraft::Update(double time, const Proximity& proximity,
                                          const std::vector<double>& progress,
                                          const std::vector<Personality>& personalities,
                                          const std::vector<bool>& fired_up, float reputation,
                                          float k) {
  if (cars_.size() != personalities.size()) {
    Reset(personalities.size());
  }
  std::vector<CraftEvent> events;
  for (size_t car = 1; car < cars_.size() && car < progress.size(); ++car) {
    State& state = cars_[car];
    if (time < state.until) {
      continue;
    }
    const int by = proximity.PressedBy(car);
    if (by < 0 || proximity.Alongside(car)) {
      continue;
    }
    // Being lapped by the player.
    if (by == 0 && progress[0] - progress[car] >= options_.lapped_gap) {
      if (time >= state.next_blue) {
        state.next_blue = time + options_.blue_again;
        state.craft = Yields(personalities[car]) ? Craft::kYield : Craft::kHoldLine;
        state.until = time + options_.blue_seconds;
        events.push_back({time, int(car), 0, state.craft});
      }
      continue;
    }
    // Lapping cars are not fought for position.
    if (size_t(by) < progress.size() && progress[size_t(by)] - progress[car] >= options_.lapped_gap) {
      continue;
    }
    if (time < state.next_defend || proximity.PressedSeconds(car, time) < options_.defend_after) {
      continue;
    }
    state.next_defend = time + options_.defend_cooldown;
    const bool fired = car < fired_up.size() && fired_up[car];
    const float chance = std::clamp(
        DefendChance(personalities[car], fired, by == 0, reputation) * std::max(0.0f, k), 0.0f,
        0.97f);
    if (std::uniform_real_distribution<float>(0.0f, 1.0f)(random_) < chance) {
      state.craft = Craft::kDefend;
      // The brave hold the door longer: up to half as long again.
      state.until = time + options_.defend_seconds * (1.0 + 0.5 * personalities[car].confidence);
      events.push_back({time, int(car), by, Craft::kDefend});
    }
  }
  return events;
}

Craft Racecraft::Current(size_t car, double time) const {
  return car < cars_.size() && time < cars_[car].until ? cars_[car].craft : Craft::kNone;
}

}  // namespace fm4_static_recomp::aireactions
