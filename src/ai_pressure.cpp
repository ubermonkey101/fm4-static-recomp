// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "ai_pressure.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace fm4_static_recomp::aireactions {

namespace {

uint32_t Seed(uint32_t seed) { return seed ? seed : std::random_device{}(); }

float Speed2d(const Vec3& v) { return std::sqrt(v.x * v.x + v.z * v.z); }

}  // namespace

// --- Proximity ------------------------------------------------------------------------------

void Proximity::Reset(size_t car_count) { cars_.assign(car_count, State{}); }

void Proximity::Note(Spell& spell, int other, double time, double gap, bool alongside) {
  if (other == spell.other && time - spell.last_seen <= gap) {
    spell.last_seen = time;
    spell.alongside = alongside;
    return;
  }
  spell = {other, time, time, alongside};
}

void Proximity::Update(double time, const std::vector<CarState>& cars) {
  if (cars_.size() != cars.size()) {
    Reset(cars.size());
  }
  now_ = time;
  const size_t n = cars.size();
  std::vector<int> presser(n, -1), chased(n, -1);
  std::vector<float> presser_distance(n, 1e9f), chased_distance(n, 1e9f);
  std::vector<bool> presser_alongside(n, false);
  for (size_t a = 0; a < n; ++a) {
    const float speed = Speed2d(cars[a].velocity);
    if (speed < options_.min_speed) {
      continue;
    }
    const float fx = cars[a].velocity.x / speed, fz = cars[a].velocity.z / speed;
    for (size_t b = 0; b < n; ++b) {
      if (b == a || Speed2d(cars[b].velocity) < options_.min_speed) {
        continue;
      }
      const float rx = cars[b].position.x - cars[a].position.x;
      const float rz = cars[b].position.z - cars[a].position.z;
      const float along = rx * fx + rz * fz;
      const float side = std::fabs(rx * fz - rz * fx);
      const float distance = std::sqrt(rx * rx + rz * rz);
      const bool behind =
          along <= -2.0f && along >= -options_.behind_distance && side <= options_.behind_lateral;
      const bool alongside = std::fabs(along) <= options_.alongside_length &&
                             side <= options_.alongside_lateral && side >= 1.0f;
      if ((behind || alongside) && distance < presser_distance[a]) {
        presser[a] = int(b);
        presser_distance[a] = distance;
        presser_alongside[a] = alongside;
      }
      if (behind && distance < chased_distance[b]) {
        chased[b] = int(a);
        chased_distance[b] = distance;
      }
    }
  }
  for (size_t i = 0; i < n; ++i) {
    if (presser[i] >= 0) {
      Note(cars_[i].pressed, presser[i], time, options_.gap_seconds, presser_alongside[i]);
    }
    if (chased[i] >= 0) {
      Note(cars_[i].chasing, chased[i], time, options_.gap_seconds, false);
    }
  }
}

int Proximity::PressedBy(size_t car) const {
  if (car >= cars_.size() || now_ - cars_[car].pressed.last_seen > options_.gap_seconds) {
    return -1;
  }
  return cars_[car].pressed.other;
}

bool Proximity::Alongside(size_t car) const {
  return PressedBy(car) >= 0 && cars_[car].pressed.alongside;
}

double Proximity::PressedSeconds(size_t car, double time) const {
  return PressedBy(car) >= 0 ? time - cars_[car].pressed.since : 0.0;
}

int Proximity::Chasing(size_t car) const {
  if (car >= cars_.size() || now_ - cars_[car].chasing.last_seen > options_.gap_seconds) {
    return -1;
  }
  return cars_[car].chasing.other;
}

double Proximity::ChasingSeconds(size_t car, double time) const {
  return Chasing(car) >= 0 ? time - cars_[car].chasing.since : 0.0;
}

// --- Player skill ---------------------------------------------------------------------------

void PlayerSkill::Update(double time, const std::vector<double>& progress) {
  if (progress.size() < 2) {
    return;
  }
  if (!samples_.empty() && time - samples_.back().first < 0.5) {
    return;
  }
  if (!samples_.empty() && samples_.front().second.size() != progress.size()) {
    samples_.clear();
  }
  samples_.emplace_back(time, progress);
  while (samples_.size() > 2 && time - samples_[1].first >= options_.window) {
    samples_.pop_front();
  }
  const auto& [then, old] = samples_.front();
  const double span = time - then;
  if (span < options_.min_window) {
    return;
  }
  std::vector<double> rates;
  for (size_t i = 1; i < progress.size(); ++i) {
    rates.push_back((progress[i] - old[i]) / span);
  }
  std::nth_element(rates.begin(), rates.begin() + rates.size() / 2, rates.end());
  const double median = rates[rates.size() / 2];
  if (median <= 1e-6) {
    return;
  }
  const double ratio = (progress[0] - old[0]) / span / median;
  skill_ = float(std::clamp((ratio - 0.9) / 0.2, 0.0, 1.0));
}

// --- Fatigue --------------------------------------------------------------------------------

Fatigue::Fatigue(Options options, uint32_t seed) : options_(options), random_(Seed(seed)) {}

void Fatigue::Reset(size_t car_count) {
  cars_.assign(car_count, State{});
  newly_sloppy_.clear();
}

void Fatigue::SetLevel(size_t car, float level) {
  if (car < cars_.size()) {
    cars_[car].level = std::clamp(level, 0.0f, 1.0f);
  }
}

void Fatigue::OnContact(int car) {
  if (car > 0 && size_t(car) < cars_.size()) {
    SetLevel(size_t(car), cars_[size_t(car)].level + options_.per_contact);
  }
}

void Fatigue::Update(double time, double dt, const Proximity& proximity) {
  for (size_t car = 1; car < cars_.size(); ++car) {
    State& state = cars_[car];
    float change = options_.per_second;
    if (proximity.PressedBy(car) >= 0) {
      change += options_.under_pressure;
    } else if (proximity.Chasing(car) < 0) {
      change -= options_.recovery;
    }
    state.level = std::clamp(state.level + change * float(dt), 0.0f, 1.0f);
    if (state.level < options_.sloppy_from || time < state.next_check) {
      continue;
    }
    state.next_check = time + options_.sloppy_check;
    const float chance =
        0.2f + 0.8f * (state.level - options_.sloppy_from) / (1.0f - options_.sloppy_from);
    if (std::uniform_real_distribution<float>(0.0f, 1.0f)(random_) < chance) {
      state.sloppy_until = time + options_.sloppy_seconds;
      newly_sloppy_.push_back(int(car));
    }
  }
}

bool Fatigue::Sloppy(size_t car, double time) const {
  return car < cars_.size() && time < cars_[car].sloppy_until;
}

// --- Nerves ---------------------------------------------------------------------------------

std::string_view NerveName(Nerve nerve) {
  switch (nerve) {
    case Nerve::kNone:
      return "steady";
    case Nerve::kFocus:
      return "focused";
    case Nerve::kFear:
      return "rattled";
    case Nerve::kBackDown:
      return "backing down";
    case Nerve::kLockIn:
      return "locked in";
  }
  return "?";
}

DriveSettings SettingsFor(Nerve nerve) {
  DriveSettings settings;
  switch (nerve) {
    case Nerve::kFocus:
      settings.aggression = 1.0f;
      settings.torque = 1.5f;
      break;
    case Nerve::kLockIn:
      // A short burst of speed (SPIKE-ai-emotes.md, R1: torque x2 is about +4% pace).
      settings.aggression = 1.0f;
      settings.torque = 2.0f;
      break;
    case Nerve::kFear:
      settings.pace = 0.92f;
      settings.clearance = 1.5f;
      break;
    case Nerve::kBackDown:
      settings.pace = 0.85f;
      settings.aggression = 0.0f;
      settings.clearance = 3.0f;
      break;
    case Nerve::kNone:
      break;
  }
  return settings;
}

DriveSettings SloppySettings() {
  DriveSettings settings;
  settings.pace = 0.92f;
  settings.aggression = 1.0f;
  settings.clearance = 0.0f;
  return settings;
}

Nerves::Nerves(Options options, uint32_t seed) : options_(options), random_(Seed(seed)) {}

void Nerves::Reset(size_t car_count) { cars_.assign(car_count, State{}); }

std::array<float, 4> Nerves::Weights(const Personality& personality, float fatigue,
                                     bool by_player, float skill, float reputation) {
  const float confidence = personality.confidence * (1.0f - 0.5f * fatigue);
  const float focus = confidence * (1.0f - fatigue);
  float fear = (1.0f - confidence) * 0.6f + fatigue * 0.5f;
  float back_down = 0.0f;
  if (by_player) {
    fear += skill * 0.4f;
    // A dirty driver behind is frightening.
    if (reputation < 0.0f) {
      fear += -reputation / 100.0f * 0.4f;
    }
  }
  if (confidence < 0.65f) {
    back_down = (0.65f - confidence) * 2.5f * (by_player ? 0.6f + skill : 0.7f);
    // A clean driver behind gets let through.
    if (by_player && reputation >= 40.0f) {
      back_down += 0.3f;
    }
  }
  // A clearly faster player behind: anyone may wave them by now and then.
  if (by_player && skill > 0.6f) {
    back_down += 0.1f;
  }
  return {focus, fear, 0.6f, back_down};
}

std::vector<NerveEvent> Nerves::Update(double time, const Proximity& proximity,
                                       const Fatigue& fatigue,
                                       const std::vector<Personality>& personalities, float skill,
                                       float reputation, float k) {
  if (cars_.size() != personalities.size()) {
    Reset(personalities.size());
  }
  std::vector<NerveEvent> events;
  for (size_t car = 1; car < cars_.size(); ++car) {
    State& state = cars_[car];
    if (time < state.next) {
      continue;
    }
    const Personality& personality = personalities[car];
    const float tired = fatigue.Level(car);
    const int by = proximity.PressedBy(car);
    if (by >= 0 && proximity.PressedSeconds(car, time) >= options_.pressure_seconds) {
      auto weights = Weights(personality, tired, by == 0, skill, reputation);
      for (const size_t answer : {size_t(0), size_t(1), size_t(3)}) {
        weights[answer] *= std::max(0.0f, k);
      }
      std::discrete_distribution<int> pick(weights.begin(), weights.end());
      constexpr Nerve kAnswers[] = {Nerve::kFocus, Nerve::kFear, Nerve::kNone, Nerve::kBackDown};
      const Nerve nerve = kAnswers[pick(random_)];
      state.next = time + options_.cooldown;
      if (nerve != Nerve::kNone) {
        state.nerve = nerve;
        state.until = time + options_.effect_seconds;
        events.push_back({time, int(car), by, nerve});
      }
      continue;
    }
    const int ahead = proximity.Chasing(car);
    if (ahead >= 0 && proximity.ChasingSeconds(car, time) >= options_.chase_seconds) {
      state.next = time + options_.cooldown;
      const float chance = personality.confidence * (1.0f - tired) * 0.5f;
      if (std::uniform_real_distribution<float>(0.0f, 1.0f)(random_) < chance) {
        state.nerve = Nerve::kLockIn;
        state.until = time + options_.effect_seconds;
        events.push_back({time, int(car), ahead, Nerve::kLockIn});
      }
    }
  }
  return events;
}

void Nerves::Set(size_t car, Nerve nerve, double until) {
  if (car < cars_.size()) {
    cars_[car].nerve = nerve;
    cars_[car].until = until;
  }
}

Nerve Nerves::Current(size_t car, double time) const {
  return car < cars_.size() && time < cars_[car].until ? cars_[car].nerve : Nerve::kNone;
}

}  // namespace fm4_static_recomp::aireactions
