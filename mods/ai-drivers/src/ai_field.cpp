// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "ai_field.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <span>

namespace fm4_static_recomp::aireactions {

namespace {

template <size_t N>
std::string_view PickFrom(const std::string_view (&lines)[N], std::mt19937& random) {
  return lines[std::uniform_int_distribution<size_t>(0, N - 1)(random)];
}

constexpr std::string_view kHardHitLines[] = {
    "{}, are you blind?!", "Watch it, {}!", "{} just punted me!", "Really, {}?!",
    "{}, that's going in my book."};
constexpr std::string_view kPaybackLines[] = {
    "Payback, {}!", "Remember me, {}?", "That's for earlier, {}.", "See you, {}!",
    "Bye, {}. Told you."};

constexpr std::string_view kTyresLines[] = {
    "Tyres are going off.", "Losing grip at the rear.", "Fronts are cooked.",
    "Rears are sliding everywhere."};
constexpr std::string_view kFuelLines[] = {
    "Fuel's fine, pushing.", "Saving a bit of fuel.", "Fuel looks good to the end.",
    "Need to lift and coast a bit."};
constexpr std::string_view kCatchingLines[] = {
    "Closing on the car ahead.", "I can catch them.", "Gap's coming down.",
    "Right on their gearbox."};
constexpr std::string_view kHoundedLines[] = {
    "Someone's all over me.", "Got company behind.", "They're in my mirrors.",
    "Keep telling me the gap."};
constexpr std::string_view kTiredLines[] = {
    "Arms are burning.", "Getting tired here.", "Need to focus...", "Long race, this."};
constexpr std::string_view kGoodLines[] = {
    "Car feels good.", "Balance is nice today.", "Copy, all good.", "Brakes feel strong.",
    "Happy with the car."};

}  // namespace

std::string_view FieldMomentName(FieldMoment moment) {
  switch (moment) {
    case FieldMoment::kHardHit:
      return "hard hit";
    case FieldMoment::kPayback:
      return "payback";
    case FieldMoment::kFairFight:
      return "fair fight";
  }
  return "?";
}

std::string FieldLine(FieldMoment moment, std::string_view other, std::mt19937& random) {
  std::string_view line;
  switch (moment) {
    case FieldMoment::kHardHit:
      line = PickFrom(kHardHitLines, random);
      break;
    case FieldMoment::kPayback:
      line = PickFrom(kPaybackLines, random);
      break;
    case FieldMoment::kFairFight:
      return "Good fight.";
  }
  return std::vformat(line, std::make_format_args(other));
}

void Field::Reset(size_t car_count) {
  count_ = car_count;
  pairs_.assign(car_count * car_count, Pair{});
  spells_.assign(car_count, Spell{});
  last_shown_ = -1e9;
  last_gesture_ = -1e9;
}

float Field::Faded(const Pair& pair, double time) const {
  const double faded = std::floor((time - pair.last_wrong) / options_.grudge_fade_seconds);
  return std::max(0.0f, pair.grudge - float(std::max(0.0, faded)));
}

float Field::Grudge(size_t car, size_t other, double time) const {
  return car < count_ && other < count_ ? Faded(At(car, other), time) : 0.0f;
}

std::vector<FieldEvent> Field::OnContact(const Contact& contact) {
  std::vector<FieldEvent> events;
  if (contact.a < 0 || contact.b < 0 || size_t(contact.a) >= count_ ||
      size_t(contact.b) >= count_) {
    return events;
  }
  At(size_t(contact.a), size_t(contact.b)).last_contact = contact.end;
  At(size_t(contact.b), size_t(contact.a)).last_contact = contact.end;
  // The player's contacts belong to the Director.
  if (contact.a == 0 || contact.b == 0 || contact.shared >= options_.incident_shared ||
      (contact.aggressor != contact.a && contact.aggressor != contact.b)) {
    return events;
  }
  const int offender = contact.aggressor;
  const int victim = offender == contact.a ? contact.b : contact.a;
  const bool hard = contact.closing_speed >= options_.hard_closing ||
                    contact.peak_intensity >= options_.hard_intensity;
  const float amount = hard ? 2.0f : contact.closing_speed >= options_.medium_closing ? 1.0f : 0.0f;
  if (amount == 0.0f) {
    return events;
  }
  Pair& pair = At(size_t(victim), size_t(offender));
  pair.grudge = Faded(pair, contact.end) + amount;
  pair.last_wrong = contact.end;
  if (hard) {
    events.push_back({contact.end, victim, offender, FieldMoment::kHardHit, pair.grudge});
  }
  return events;
}

void Field::EndSpell(size_t car, std::vector<FieldEvent>& events) {
  Spell& spell = spells_[car];
  if (spell.other >= 0 && spell.last - spell.since >= options_.fair_fight_seconds &&
      At(car, size_t(spell.other)).last_contact < spell.since) {
    events.push_back({spell.last, int(car), spell.other, FieldMoment::kFairFight, 0.0f});
  }
  spell = Spell{};
}

std::vector<FieldEvent> Field::Update(double time, const Proximity& proximity,
                                      const std::vector<double>& progress) {
  std::vector<FieldEvent> events;
  if (progress.size() != count_) {
    Reset(progress.size());
  }
  // Paybacks: a wronged driver gets past the one who wronged it.
  for (size_t car = 1; car < count_; ++car) {
    for (size_t other = 1; other < count_; ++other) {
      if (other == car) {
        continue;
      }
      Pair& pair = At(car, other);
      const double gap = progress[car] - progress[other];
      const int side = gap > options_.pass_margin ? 1 : gap < -options_.pass_margin ? -1 : 0;
      if (side == 0) {
        continue;
      }
      const int before = pair.side;
      pair.side = side;
      const float grudge = Faded(pair, time);
      if (before == -1 && side == 1 && grudge >= 1.0f && std::fabs(gap) < 0.5) {
        events.push_back({time, int(car), int(other), FieldMoment::kPayback, grudge});
        pair.grudge = 0;
      }
    }
  }
  // Fair fights: one car close behind or alongside another for a long time, no contact.
  for (size_t car = 0; car < count_; ++car) {
    Spell& spell = spells_[car];
    const int by = proximity.PressedBy(car);
    if (by >= 0 && by == spell.other) {
      spell.last = time;
      continue;
    }
    if (spell.other >= 0 && (by >= 0 || time - spell.last > options_.fight_gap)) {
      EndSpell(car, events);
    }
    if (by >= 0) {
      spell = {by, time, time};
    }
  }
  return events;
}

bool Field::AdmitShown(double time) {
  if (time - last_shown_ < options_.shown_gap) {
    return false;
  }
  last_shown_ = time;
  return true;
}

bool Field::AdmitGesture(double time) {
  if (time - last_gesture_ < options_.gesture_gap) {
    return false;
  }
  last_gesture_ = time;
  return true;
}

// --- Radio ----------------------------------------------------------------------------------

std::string_view RadioTopicName(RadioTopic topic) {
  switch (topic) {
    case RadioTopic::kTyres:
      return "tyres";
    case RadioTopic::kFuel:
      return "fuel";
    case RadioTopic::kCatching:
      return "catching";
    case RadioTopic::kHounded:
      return "hounded";
    case RadioTopic::kTired:
      return "tired";
    case RadioTopic::kGood:
      return "all good";
    case RadioTopic::kTeam:
      return "team";
    case RadioTopic::kCar:
      return "car";
    case RadioTopic::kFans:
      return "fans";
    case RadioTopic::kBanter:
      return "banter";
    case RadioTopic::kStrategy:
      return "strategy";
    case RadioTopic::kLeading:
      return "leading";
    case RadioTopic::kLast:
      return "last";
    case RadioTopic::kStressed:
      return "stressed";
    case RadioTopic::kRival:
      return "rival";
  }
  return "?";
}

std::string_view RadioSituation(RadioTopic topic) {
  switch (topic) {
    case RadioTopic::kTyres: return "radio.tyres";
    case RadioTopic::kFuel: return "radio.fuel";
    case RadioTopic::kCatching: return "radio.catching";
    case RadioTopic::kHounded: return "radio.hounded";
    case RadioTopic::kTired: return "radio.tired";
    case RadioTopic::kGood: return "radio.good";
    case RadioTopic::kTeam: return "radio.team";
    case RadioTopic::kCar: return "radio.car";
    case RadioTopic::kFans: return "radio.fans";
    case RadioTopic::kBanter: return "radio.banter";
    case RadioTopic::kStrategy: return "radio.strategy";
    case RadioTopic::kLeading: return "radio.leading";
    case RadioTopic::kLast: return "radio.last";
    case RadioTopic::kStressed: return "radio.stressed";
    case RadioTopic::kRival: return "radio.rival";
  }
  return "radio.good";
}

Radio::Radio(Options options, uint32_t seed)
    : options_(options), random_(seed ? seed : std::random_device{}()) {}

void Radio::Reset(double time) { next_ = time + options_.first; }

std::vector<RadioTopic> Radio::Topics(const RadioContext& context) {
  std::vector<RadioTopic> topics;
  if (context.catching) {
    topics.push_back(RadioTopic::kCatching);
  }
  if (context.hounded) {
    topics.push_back(RadioTopic::kHounded);
  }
  if (context.fatigue >= 0.5f) {
    topics.push_back(RadioTopic::kTired);
  }
  if (context.progress >= 1.0) {
    topics.push_back(RadioTopic::kTyres);
    topics.push_back(RadioTopic::kFuel);
  }
  if (context.position == 1) {
    topics.push_back(RadioTopic::kLeading);
  }
  if (context.car_count > 1 && context.position == context.car_count) {
    topics.push_back(RadioTopic::kLast);
  }
  if (context.stress >= 0.5f) {
    topics.push_back(RadioTopic::kStressed);
  }
  if (context.rival) {
    topics.push_back(RadioTopic::kRival);
  }
  if (topics.empty()) {
    topics.push_back(RadioTopic::kGood);
  }
  // What the race gives counts twice; chatter about anything fills in.
  const size_t situational = topics.size();
  for (size_t i = 0; i < situational; ++i) {
    topics.push_back(topics[i]);
  }
  for (const RadioTopic chatter : {RadioTopic::kTeam, RadioTopic::kCar, RadioTopic::kFans,
                                   RadioTopic::kBanter, RadioTopic::kStrategy}) {
    topics.push_back(chatter);
  }
  return topics;
}

std::optional<RadioCall> Radio::Update(double time, const std::vector<RadioContext>& cars) {
  if (time < next_) {
    return std::nullopt;
  }
  next_ = time + std::uniform_real_distribution<double>(options_.min_gap, options_.max_gap)(random_);
  std::vector<int> near;
  for (size_t car = 1; car < cars.size(); ++car) {
    if (cars[car].near_player && cars[car].talks) {
      near.push_back(int(car));
    }
  }
  if (near.empty()) {
    // Nobody near the player: anyone in the field who talks.
    for (size_t car = 1; car < cars.size(); ++car) {
      if (cars[car].talks) {
        near.push_back(int(car));
      }
    }
  }
  if (near.empty()) {
    return std::nullopt;
  }
  const int car = near[std::uniform_int_distribution<size_t>(0, near.size() - 1)(random_)];
  const auto topics = Topics(cars[size_t(car)]);
  const RadioTopic topic = topics[std::uniform_int_distribution<size_t>(0, topics.size() - 1)(random_)];
  std::string_view line;
  switch (topic) {
    case RadioTopic::kTyres:
      line = PickFrom(kTyresLines, random_);
      break;
    case RadioTopic::kFuel:
      line = PickFrom(kFuelLines, random_);
      break;
    case RadioTopic::kCatching:
      line = PickFrom(kCatchingLines, random_);
      break;
    case RadioTopic::kHounded:
      line = PickFrom(kHoundedLines, random_);
      break;
    case RadioTopic::kTired:
      line = PickFrom(kTiredLines, random_);
      break;
    case RadioTopic::kGood:
      line = PickFrom(kGoodLines, random_);
      break;
    default:
      line = "Radio check.";  // the lines file has the words (radio.<topic>)
      break;
  }
  return RadioCall{car, topic, std::string(line)};
}

}  // namespace fm4_static_recomp::aireactions
