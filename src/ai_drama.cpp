// BSD 3-Clause License: see LICENSE in the repository root.
#include "ai_drama.h"

#include <algorithm>
#include <cmath>

namespace fm4_static_recomp::aireactions {

namespace {
uint32_t Seed(uint32_t seed) { return seed ? seed : std::random_device{}(); }
float Unit(std::mt19937& random) { return std::uniform_real_distribution<float>(0.0f, 1.0f)(random); }
}  // namespace

// --- Stress ---

Stress::Stress(Options options, uint32_t seed) : options_(options), random_(Seed(seed)) {}

void Stress::Reset(size_t car_count) { cars_.assign(car_count, State{}); }

void Stress::SetLevel(size_t car, float level) {
  if (car < cars_.size()) {
    cars_[car].level = std::clamp(level, 0.0f, 1.0f);
    cars_[car].peak = std::max(cars_[car].peak, cars_[car].level);
  }
}

void Stress::OnContact(int car) {
  if (car > 0 && size_t(car) < cars_.size()) {
    SetLevel(size_t(car), cars_[size_t(car)].level + options_.per_contact);
  }
}

bool Stress::Boosted(size_t car, double time) const {
  return car < cars_.size() && time < cars_[car].boost_until;
}

std::vector<StressEvent> Stress::Update(double time, double dt, const Proximity& proximity,
                                        const Fatigue& fatigue) {
  std::vector<StressEvent> events;
  for (size_t car = 1; car < cars_.size(); ++car) {
    State& state = cars_[car];
    const int by = proximity.PressedBy(car);
    float change = fatigue.Level(car) * options_.tired;
    if (by >= 0) {
      change += options_.pressed + (by == 0 ? options_.by_player : 0.0f);
    } else {
      change -= options_.decay;
    }
    state.level = std::clamp(state.level + change * float(dt), 0.0f, 1.0f);
    state.peak = std::max(state.peak, state.level);
    // Over the worst of it: the driver settles and focuses.
    if (state.peak >= options_.moderate && state.level <= options_.calm) {
      if (time >= state.next_focus) {
        state.next_focus = time + options_.focus_cooldown;
        events.push_back({time, int(car), StressEventKind::kFocus, state.peak, state.level});
      }
      state.peak = state.level;
    }
    // Stressed: a moment, some time from now, to shake it off.
    if (state.level >= options_.moderate && state.shake_at == 0) {
      state.shake_at =
          time + std::uniform_real_distribution<double>(options_.shake_min, options_.shake_max)(random_);
    }
    if (state.shake_at != 0 && time >= state.shake_at) {
      state.shake_at = 0;
      if (state.level >= options_.moderate) {
        const float before = state.level;
        state.level *= 1.0f - options_.shake_drop;
        state.peak = state.level;  // shaken off, not settled: no focus from it
        state.boost_until = time + options_.boost_seconds;
        events.push_back({time, int(car), StressEventKind::kShakeItOff, before, state.level});
      }
    }
  }
  return events;
}

DriveSettings ShakeItOffSettings() {
  DriveSettings settings;
  settings.torque = 1.15f;
  return settings;
}

// --- Gaps ---

void GapClock::Update(double dt, double player_progress) {
  if (last_progress_ >= 0 && dt > 0) {
    const double rate = (player_progress - last_progress_) / dt;
    if (rate > 0 && rate < 0.1) {  // a lap in 10 s or more: a real reading
      constexpr double kTau = 5.0;
      const double k = rate_ == 0 ? 1.0 : std::min(1.0, dt / kTau);
      rate_ += (rate - rate_) * k;
    }
  }
  last_progress_ = player_progress;
}

double GapClock::Gap(double player_progress, double car_progress) const {
  return rate_ > 1e-5 ? (player_progress - car_progress) / rate_ : 0.0;
}

// --- Coming for you ---

Charge::Charge(Options options, uint32_t seed) : options_(options), random_(Seed(seed)) {}

void Charge::Reset(size_t car_count) { cars_.assign(car_count, State{}); }

bool Charge::Active(size_t car, double time) const {
  return car < cars_.size() && time < cars_[car].until;
}

float Charge::Chance(const Personality& personality, float fatigue) {
  return std::clamp((0.25f + 0.5f * personality.confidence) * (1.0f - 0.6f * fatigue), 0.0f, 0.9f);
}

std::vector<ChargeEvent> Charge::Update(double time, int behind, double gap,
                                        const std::vector<Personality>& personalities,
                                        const Fatigue& fatigue) {
  std::vector<ChargeEvent> events;
  if (behind <= 0 || size_t(behind) >= cars_.size() || gap < options_.min_gap ||
      gap > options_.max_gap) {
    return events;
  }
  State& state = cars_[size_t(behind)];
  if (time < state.next) {
    return events;
  }
  state.next = time + options_.check_seconds;
  const Personality personality =
      size_t(behind) < personalities.size() ? personalities[size_t(behind)] : Personality{};
  if (Unit(random_) < Chance(personality, fatigue.Level(size_t(behind)))) {
    state.until = time + options_.effect_seconds;
    state.next = time + options_.cooldown;
    events.push_back({time, behind, gap});
  }
  return events;
}

DriveSettings ChargeSettings(bool rival) {
  DriveSettings settings;
  settings.torque = rival ? ChargeOptions{}.rival_torque : ChargeOptions{}.torque;
  return settings;
}

// --- Rubber band ---

DriveSettings RubberBand(int player_position, double gap, bool rival) {
  DriveSettings settings;
  const auto share = [](double seconds) { return std::clamp((seconds - 1.0) / 9.0, 0.0, 1.0); };
  if (player_position >= 1 && player_position <= 3 && gap > 0) {
    // Steps of 0.1.
    settings.torque = 1.0f + std::round(float(share(gap)) * 8.0f) / 10.0f;
  } else if (player_position > 3 && gap < 0 && !rival) {
    // Steps of 0.02.
    settings.pace = 1.0f - std::round(float(share(-gap)) * 5.0f) * 0.02f;
  }
  return settings;
}

// --- Rivals ---

bool RaceRivals::Add(int car) {
  if (car <= 0 || cars_.size() >= kMax || Is(car)) {
    return false;
  }
  cars_.push_back(car);
  return true;
}

bool RaceRivals::Is(int car) const {
  return std::find(cars_.begin(), cars_.end(), car) != cars_.end();
}

DriveSettings Magnify(const DriveSettings& settings, float k) {
  DriveSettings out = settings;
  out.pace = std::clamp(1.0f + (settings.pace - 1.0f) * k, 0.5f, 1.2f);
  out.torque = std::clamp(1.0f + (settings.torque - 1.0f) * k, 0.5f, 2.5f);
  if (settings.clearance && *settings.clearance > 1.0f) {
    out.clearance = *settings.clearance * k;
  }
  return out;
}

}  // namespace fm4_static_recomp::aireactions
