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
                                        const Fatigue& fatigue, float k) {
  std::vector<StressEvent> events;
  for (size_t car = 1; car < cars_.size(); ++car) {
    State& state = cars_[car];
    const int by = proximity.PressedBy(car);
    float change = fatigue.Level(car) * options_.tired;
    if (by >= 0) {
      change += options_.pressed + (by == 0 ? options_.by_player : 0.0f);
      change *= std::max(0.0f, k);
    } else {
      change = change * std::max(0.0f, k) - options_.decay;
    }
    state.level = std::clamp(state.level + change * float(dt), 0.0f, 1.0f);
    state.peak = std::max(state.peak, state.level);
    // Stressed out: said once, until it eases.
    if (state.level >= options_.high && !state.high) {
      state.high = true;
      if (time >= state.next_high) {
        state.next_high = time + options_.high_cooldown;
        events.push_back({time, int(car), StressEventKind::kHigh, state.level, state.level});
      }
    } else if (state.level < options_.high - 0.15f) {
      state.high = false;
    }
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

// --- Mistakes ---

Mistakes::Mistakes(Options options, uint32_t seed)
    : options_(options), random_(seed ? seed : std::random_device{}()) {}

void Mistakes::Reset(size_t car_count) { cars_.assign(car_count, State{}); }

float Mistakes::Chance(float stress, const Options& options) {
  if (stress <= options.min_stress) {
    return 0.0f;
  }
  const float x = (stress - options.min_stress) / (1.0f - options.min_stress);
  return options.chance * x * x;  // a little stress, rarely; stressed out, often
}

std::optional<MistakeEvent> Mistakes::Update(double time, size_t car, float brake,
                                             float yaw_rate, float stress, float k) {
  if (car >= cars_.size()) {
    cars_.resize(car + 1);
  }
  State& state = cars_[car];
  // A late one: the outside is decided once the car turns in.
  if (state.kind == MistakeKind::kLate && state.side == 0.0f) {
    state.yaw += (yaw_rate - state.yaw) * 0.3f;
    if (time >= state.start + options_.wide_delay) {
      // Turning left, it runs wide to the right; hardly turning: no corner after all.
      state.side = std::fabs(state.yaw) < 0.03f ? 0.0f : state.yaw > 0.0f ? -1.0f : 1.0f;
      if (state.side == 0.0f) {
        state.kind = MistakeKind::kNone;
      }
    }
  }
  if (brake <= options_.brake_off) {
    state.armed = true;
    return std::nullopt;
  }
  if (brake < options_.brake_on || !state.armed) {
    return std::nullopt;
  }
  state.armed = false;
  if (time < state.next) {
    return std::nullopt;
  }
  const float chance = std::clamp(Chance(stress, options_) * std::max(0.0f, k), 0.0f, 0.95f);
  if (chance <= 0.0f || std::uniform_real_distribution<float>(0.0f, 1.0f)(random_) >= chance) {
    return std::nullopt;
  }
  state.next = time + options_.cooldown;
  state.kind = std::uniform_real_distribution<float>(0.0f, 1.0f)(random_) < 0.6f
                   ? MistakeKind::kLate
                   : MistakeKind::kEarly;
  state.start = time;
  state.side = 0.0f;
  state.yaw = yaw_rate;
  return MistakeEvent{time, int(car), state.kind, stress, chance};
}

float Mistakes::Wide(size_t car, double time) const {
  if (car >= cars_.size()) {
    return 0.0f;
  }
  const State& state = cars_[car];
  if (state.kind != MistakeKind::kLate || state.side == 0.0f) {
    return 0.0f;
  }
  const double t = time - state.start - options_.wide_delay;
  if (t < 0.0 || t > options_.wide_seconds) {
    return 0.0f;
  }
  // Out quickly, back more slowly.
  const double in = std::min(1.0, t / 0.35);
  const double out = std::min(1.0, (options_.wide_seconds - t) / 0.6);
  return state.side * options_.wide_offset * float(std::min(in, out));
}

bool Mistakes::Early(size_t car, double time) const {
  return car < cars_.size() && cars_[car].kind == MistakeKind::kEarly &&
         time >= cars_[car].start && time < cars_[car].start + options_.early_seconds;
}

DriveSettings Mistakes::EarlySettings() const {
  DriveSettings settings;
  settings.pace = options_.early_pace;
  return settings;
}

// --- Learning ---

CornerLearning::CornerLearning(Options options, uint32_t seed)
    : options_(options), random_(seed ? seed : std::random_device{}()) {}

void CornerLearning::Reset(const std::vector<Personality>& personalities) {
  player_.assign(size_t(std::max(1, options_.stretches)), Stretch{});
  cars_.assign(personalities.size(), State{});
  std::uniform_real_distribution<float> chance(0.7f, 1.3f);
  for (size_t car = 0; car < cars_.size(); ++car) {
    const Personality& p = personalities[car];
    float rate = 0.7f + 0.6f * p.confidence;
    switch (p.temperament) {
      case Temperament::kVeteran: rate *= 1.25f; break;
      case Temperament::kRookie: rate *= 0.8f; break;
      case Temperament::kSulker: rate *= 0.85f; break;
      default: break;
    }
    cars_[car].rate = rate * chance(random_);
  }
}

int CornerLearning::StretchOf(float lap_fraction) const {
  const float f = lap_fraction - std::floor(lap_fraction);
  return std::clamp(int(f * float(player_.size())), 0, int(player_.size()) - 1);
}

void CornerLearning::Player(double time, float lap_fraction, float speed, float yaw_rate) {
  if (player_.empty() || std::fabs(yaw_rate) < options_.turning) {
    return;
  }
  player_[size_t(StretchOf(lap_fraction))] = {time, speed};
}

std::optional<LearnEvent> CornerLearning::Car(double time, size_t car, float lap_fraction,
                                              float speed, float yaw_rate, float behind,
                                              float k) {
  if (car >= cars_.size() || player_.empty() || std::fabs(yaw_rate) < options_.turning ||
      behind < 0.0f || behind > options_.behind) {
    return std::nullopt;
  }
  State& state = cars_[car];
  const Stretch& player = player_[size_t(StretchOf(lap_fraction))];
  if (time < state.next || time - player.time > options_.within || time < player.time ||
      player.speed < speed * options_.faster || state.gain >= options_.most) {
    return std::nullopt;
  }
  state.next = time + options_.lesson_cooldown;
  state.gain = std::min(options_.most, state.gain + options_.step * state.rate * std::max(0.0f, k));
  return LearnEvent{time, int(car), player.speed, speed, state.gain};
}

DriveSettings RivalSettings(double gap, bool near) {
  DriveSettings settings;
  if (gap > 1.0) {
    // Stepped by half seconds, like the rubber band, so the torque is not reset every frame.
    const double stepped = std::floor(std::min(gap, 8.0) * 2.0) / 2.0;
    settings.torque = 1.2f + float((stepped - 1.0) / 7.0) * 0.7f;
  }
  if (near) {
    settings.aggression = 1.0f;
    settings.clearance = 0.2f;
  }
  return settings;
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
  settings.pace = rival ? ChargeOptions{}.rival_pace : ChargeOptions{}.pace;
  return settings;
}

// --- Rubber band ---

DriveSettings RubberBand(int player_position, double gap, bool rival, const BandOptions& o) {
  DriveSettings settings;
  if (gap > 0) {
    // Any car behind the player: from start_gap back, full at full_gap. Steps of 0.1 torque and
    // 0.01 pace, so the settings do not change every frame.
    const double span = std::max(o.full_gap - o.start_gap, 0.1);
    const float k = float(std::clamp((gap - o.start_gap) / span, 0.0, 1.0));
    settings.torque = 1.0f + std::round(k * std::max(o.max_torque - 1.0f, 0.0f) * 10.0f) / 10.0f;
    settings.pace = 1.0f + std::round(k * std::max(o.max_pace - 1.0f, 0.0f) * 100.0f) / 100.0f;
  } else if (o.slow_field && player_position > 3 && !rival) {
    // The player far back (slow_from s or more behind this car): the cars ahead ease off, down to
    // slow_pace at slow_full s. Steps of 0.03.
    const double span = std::max(o.slow_full - o.slow_from, 0.1);
    const float k = float(std::clamp((-gap - o.slow_from) / span, 0.0, 1.0));
    const float drop = std::clamp(1.0f - o.slow_pace, 0.0f, 0.5f);
    settings.pace = std::max(1.0f - drop, 1.0f - std::round(k * drop / 0.03f) * 0.03f);
  }
  return settings;
}

DriveSettings RubberBand(int player_position, double gap, bool rival, bool slow_field) {
  BandOptions options;
  options.slow_field = slow_field;
  return RubberBand(player_position, gap, rival, options);
}

// --- Rivals ---

float& RaceRivals::PointsOf(int car) {
  if (size_t(car) >= points_.size()) {
    points_.resize(size_t(car) + 1, 0.0f);
  }
  return points_[size_t(car)];
}

float RaceRivals::Points(int car) const {
  return car > 0 && size_t(car) < points_.size() ? points_[size_t(car)] : 0.0f;
}

bool RaceRivals::Add(int car) {
  if (car <= 0) {
    return false;
  }
  float& points = PointsOf(car);
  points = std::max(points, options_.threshold);
  if (cars_.size() >= most_ || Is(car)) {
    return false;
  }
  cars_.push_back(car);
  return true;
}

std::optional<RivalChange> RaceRivals::Note(int car, float points) {
  if (car <= 0) {
    return std::nullopt;
  }
  float& total = PointsOf(car);
  total += points;
  if (Is(car) || total < options_.threshold) {
    return std::nullopt;
  }
  if (cars_.size() < most_) {
    cars_.push_back(car);
    return RivalChange{car, -1, total};
  }
  if (!takeover_) {
    return std::nullopt;
  }
  // Full: the quieter rival gives way to a driver with clearly more going on.
  auto quieter = std::min_element(cars_.begin(), cars_.end(), [&](int a, int b) {
    return Points(a) < Points(b);
  });
  if (total < Points(*quieter) + options_.takeover_margin) {
    return std::nullopt;
  }
  const int replaced = *quieter;
  *quieter = car;
  return RivalChange{car, replaced, total};
}

void RaceRivals::Fade(double dt) {
  for (float& points : points_) {
    points = std::max(0.0f, points - options_.fade * float(dt));
  }
}

bool RaceRivals::Is(int car) const {
  return std::find(cars_.begin(), cars_.end(), car) != cars_.end();
}

float FriendChance(const Personality& personality, float tone, float reputation,
                   const FriendOptions& options) {
  float chance = 0.45f;
  switch (personality.temperament) {
    case Temperament::kGentleman: chance = 0.7f; break;
    case Temperament::kRookie: chance = 0.6f; break;
    case Temperament::kVeteran: chance = 0.5f; break;
    case Temperament::kSulker: chance = 0.25f; break;
    case Temperament::kHothead: chance = 0.2f; break;
    default: break;
  }
  if (personality.plain) {
    chance = 0.45f;
  }
  chance += std::clamp(tone, -5.0f, 5.0f) * options.tone_step;
  chance += std::clamp(reputation, -100.0f, 100.0f) / 100.0f * options.reputation;
  return std::clamp(chance, 0.05f, 0.95f);
}

float FriendYieldChance(const Personality& personality, const FriendOptions& options) {
  float chance = options.yield_chance;
  if (personality.temperament == Temperament::kGentleman) {
    chance += 0.15f;
  } else if (personality.temperament == Temperament::kHothead) {
    chance -= 0.2f;
  }
  return std::clamp(chance, 0.0f, 0.95f);
}

DriveSettings FriendYieldSettings() {
  DriveSettings settings;
  settings.pace = 0.93f;
  settings.aggression = 0.0f;
  settings.clearance = 3.0f;
  return settings;
}

bool RaceFriends::Add(int car) {
  if (car <= 0 || Is(car) || Full()) {
    return false;
  }
  cars_.push_back(car);
  return true;
}

void RaceFriends::Remove(int car) { std::erase(cars_, car); }

bool RaceFriends::Is(int car) const {
  return std::find(cars_.begin(), cars_.end(), car) != cars_.end();
}

DriveSettings Magnify(const DriveSettings& settings, float k) {
  DriveSettings out = settings;
  // Only boosts grow: a rival's slow-downs (sorry, yielding, a mistake) stay as they are.
  out.pace = settings.pace > 1.0f ? std::min(1.0f + (settings.pace - 1.0f) * k, 1.2f) : settings.pace;
  out.torque =
      settings.torque > 1.0f ? std::min(1.0f + (settings.torque - 1.0f) * k, 2.5f) : settings.torque;
  if (settings.clearance && *settings.clearance > 1.0f) {
    out.clearance = *settings.clearance * k;
  }
  return out;
}

}  // namespace fm4_static_recomp::aireactions
