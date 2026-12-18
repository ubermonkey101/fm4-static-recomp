// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "ai_paddock.h"

#include <algorithm>
#include <functional>
#include <charconv>
#include <format>

namespace fm4_static_recomp::aireactions {

// --- Reputation -----------------------------------------------------------------------------

float Reputation::Change(Conduct conduct, float closing) {
  const float speed = closing > 0 ? std::clamp(closing / 5.0f, 0.5f, 4.0f) : 1.0f;
  switch (conduct) {
    case Conduct::kCleanPass:
      return 2.0f;
    case Conduct::kRam:
      return -3.0f * speed;
    case Conduct::kHardRam:
      return -6.0f * speed;
    case Conduct::kDirtyPass:
      return -8.0f;
    case Conduct::kGiveBack:
      return 5.0f;
    case Conduct::kFairFight:
      return 3.0f;
  }
  return 0.0f;
}

std::string_view Reputation::Label(float score) {
  if (score >= 40.0f) {
    return "CLEAN";
  }
  if (score >= 0.0f) {
    return "FAIR";
  }
  if (score >= -40.0f) {
    return "ROUGH";
  }
  return "DIRTY";
}

void Reputation::set_score(float score) { score_ = std::clamp(score, -100.0f, 100.0f); }

float Reputation::Apply(Conduct conduct, float closing) {
  const float before = score_;
  set_score(score_ + Change(conduct, closing));
  return score_ - before;
}

void ReputationMeter::ShowStart(double now, float score) {
  shown_ = now;
  until_ = now + options_.start_seconds;
  score_ = score;
  change_ = 0.0f;
}

void ReputationMeter::ShowChange(double now, float score, float change) {
  // Already on screen: no fade in again.
  if (now >= until_) {
    shown_ = now;
  }
  until_ = std::max(until_, now + options_.change_seconds);
  score_ = score;
  change_ = change;
}

std::optional<ReputationMeter::View> ReputationMeter::Visible(double now) const {
  if (now < shown_ || now >= until_) {
    return std::nullopt;
  }
  View view;
  view.score = score_;
  view.change = change_;
  view.alpha = float(std::min({1.0, (now - shown_) / options_.fade_in,
                               (until_ - now) / options_.fade_out}));
  return view;
}

// --- The paddock ----------------------------------------------------------------------------

namespace {

constexpr std::string_view kHeader =
    "# What the AI drivers remember between races (the AI reactions mod). Safe to delete.";

std::vector<std::string_view> SplitFields(std::string_view line) {
  std::vector<std::string_view> fields;
  size_t start = 0;
  while (true) {
    const size_t bar = line.find('|', start);
    fields.push_back(line.substr(start, bar == std::string_view::npos ? bar : bar - start));
    if (bar == std::string_view::npos) {
      return fields;
    }
    start = bar + 1;
  }
}

template <typename T>
bool ParseNumber(std::string_view text, T& value) {
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
  return error == std::errc{} && end == text.data() + text.size();
}

// A name as it can go in a line: no bars or line breaks.
std::string Clean(std::string_view name) {
  std::string out(name);
  std::replace_if(out.begin(), out.end(), [](char c) { return c == '|' || c == '\n' || c == '\r'; },
                  ' ');
  return out;
}

}  // namespace

Paddock Paddock::Parse(std::string_view text, Options options) {
  Paddock paddock(options);
  size_t start = 0;
  while (start < text.size()) {
    size_t end = text.find('\n', start);
    if (end == std::string_view::npos) {
      end = text.size();
    }
    std::string_view line = text.substr(start, end - start);
    start = end + 1;
    if (!line.empty() && line.back() == '\r') {
      line.remove_suffix(1);
    }
    if (line.empty() || line.front() == '#') {
      continue;
    }
    const auto fields = SplitFields(line);
    if (fields[0] == "reputation" && fields.size() == 2) {
      float value = 0;
      if (ParseNumber(fields[1], value)) {
        paddock.reputation = std::clamp(value, -100.0f, 100.0f);
      }
    } else if (fields[0] == "races" && fields.size() == 2) {
      ParseNumber(fields[1], paddock.races);
    } else if (fields[0] == "bonds" && fields.size() == 3) {
      ParseNumber(fields[1], paddock.bond_wait);
      ParseNumber(fields[2], paddock.bond_due);
    } else if (fields[0] == "driver" && fields.size() >= 2 && !fields[1].empty()) {
      DriverRecord record;
      for (size_t i = 2; i < fields.size(); ++i) {
        const size_t equals = fields[i].find('=');
        if (equals == std::string_view::npos) {
          continue;
        }
        const std::string_view key = fields[i].substr(0, equals);
        const std::string_view value = fields[i].substr(equals + 1);
        if (key == "grudge") {
          ParseNumber(value, record.grudge);
        } else if (key == "respect") {
          ParseNumber(value, record.respect);
        } else if (key == "rivalry") {
          ParseNumber(value, record.rivalry);
        } else if (key == "friendship") {
          ParseNumber(value, record.friendship);
        } else if (key == "closeness") {
          ParseNumber(value, record.closeness);
        } else if (key == "contested") {
          ParseNumber(value, record.contested);
        } else if (key == "tone") {
          ParseNumber(value, record.tone);
        } else if (key == "races") {
          ParseNumber(value, record.races);
        } else if (key == "player_ahead") {
          ParseNumber(value, record.player_ahead);
        } else if (key == "player_behind") {
          ParseNumber(value, record.player_behind);
        } else if (key == "beaten_last") {
          record.beaten_last = value == "1";
        }
      }
      paddock.drivers[std::string(fields[1])] = record;
    }
  }
  paddock.Trim();
  return paddock;
}

std::string Paddock::Serialize() const {
  std::string out(kHeader);
  out += std::format("\nreputation|{:.2f}\nraces|{}\nbonds|{}|{}\n", reputation, races, bond_wait,
                     bond_due);
  for (const auto& [name, r] : drivers) {
    out += std::format(
        "driver|{}|grudge={:.2f}|respect={:.2f}|rivalry={:.2f}|friendship={:.2f}|races={}|"
        "player_ahead={}|player_behind={}|beaten_last={}|closeness={:.2f}|contested={}|"
        "tone={:.2f}\n",
        Clean(name), r.grudge, r.respect, r.rivalry, r.friendship, r.races, r.player_ahead,
        r.player_behind, r.beaten_last ? 1 : 0, r.closeness, r.contested, r.tone);
  }
  return out;
}

const DriverRecord* Paddock::Find(const std::string& name) const {
  const auto it = drivers.find(name);
  return it == drivers.end() ? nullptr : &it->second;
}

size_t Paddock::Rivals() const {
  return size_t(std::ranges::count_if(drivers, [&](const auto& d) { return Rival(d.second); }));
}

size_t Paddock::Friends() const {
  return size_t(std::ranges::count_if(drivers, [&](const auto& d) { return Friend(d.second); }));
}

void Paddock::Trim() {
  std::vector<DriverRecord*> rivals, friends;
  for (auto& [name, record] : drivers) {
    if (Friend(record)) {
      friends.push_back(&record);
    } else if (Rival(record)) {
      rivals.push_back(&record);
    }
  }
  std::ranges::stable_sort(rivals, std::greater{}, &DriverRecord::rivalry);
  std::ranges::stable_sort(friends, std::greater{}, &DriverRecord::friendship);
  for (size_t i = options_.rivals; i < rivals.size(); ++i) {
    rivals[i]->rivalry = 0;
  }
  for (size_t i = options_.friends; i < friends.size(); ++i) {
    friends[i]->friendship = friends[i]->rivalry = 0;
  }
}

std::vector<Bond> Paddock::Record(const std::vector<Result>& results, bool finished,
                                  std::mt19937& random) {
  std::vector<Bond> bonds;
  ++races;
  for (const Result& result : results) {
    if (result.name.empty()) {
      continue;
    }
    DriverRecord& record = drivers[Clean(result.name)];
    record.grudge = std::max(0.0f, result.grudge) * options_.grudge_carry;
    record.respect = std::max(0.0f, result.respect) * options_.respect_carry;
    ++record.races;
    (result.player_ahead ? record.player_ahead : record.player_behind)++;
    record.beaten_last = result.player_ahead;
    if (result.friend_lost) {
      if (Friend(record)) {
        bonds.push_back({BondKind::kFriendOver, result.name, {}});
      }
      record.friendship = record.closeness = record.tone = 0;
      record.contested = 0;
    }
    if (!finished) {
      continue;
    }
    const bool contested = result.points >= options_.contest;
    const bool rival = Rival(record);
    if (rival || Friend(record)) {
      float& strength = rival ? record.rivalry : record.friendship;
      strength = contested ? std::max(strength, options_.bond_strength) : strength * options_.quiet;
      if (strength < (rival ? options_.rival_at : options_.friend_at)) {
        strength = 0;
        bonds.push_back({rival ? BondKind::kRivalOver : BondKind::kFriendOver, result.name, {}});
      }
      continue;
    }
    record.closeness = record.closeness * options_.quiet + std::min(result.points, 4.0f);
    record.contested += contested ? 1 : 0;
    record.tone += result.tone;
  }
  if (!finished) {
    return bonds;
  }
  for (auto& [name, record] : drivers) {
    const bool rival = Rival(record);
    if ((!rival && !Friend(record)) ||
        std::ranges::any_of(results, [&](const Result& r) { return Clean(r.name) == name; })) {
      continue;
    }
    float& strength = rival ? record.rivalry : record.friendship;
    strength *= options_.apart;
    if (strength < (rival ? options_.rival_at : options_.friend_at)) {
      strength = 0;
      bonds.push_back({rival ? BondKind::kRivalOver : BondKind::kFriendOver, name, {}});
    }
  }

  // A new rivalry or friendship is due every few races.
  if (bond_due <= 0) {
    bond_due = std::uniform_int_distribution<int>(options_.bond_races_min,
                                                  options_.bond_races_max)(random);
  }
  if (++bond_wait < bond_due) {
    return bonds;
  }
  // The driver the player raced the most, in two races at least (one, when it is taking long).
  const int needed = bond_wait >= options_.bond_races_max ? 1 : 2;
  const Result* best = nullptr;
  DriverRecord* chosen = nullptr;
  for (const Result& result : results) {
    if (result.name.empty() || result.friend_lost) {
      continue;
    }
    DriverRecord& record = drivers[Clean(result.name)];
    if (!Rival(record) && !Friend(record) && record.contested >= needed &&
        (!chosen || record.closeness > chosen->closeness)) {
      best = &result;
      chosen = &record;
    }
  }
  if (!chosen) {
    return bonds;
  }
  const bool friend_room = Friends() < options_.friends;
  const bool liked =
      std::uniform_real_distribution<float>(0.0f, 1.0f)(random) < best->friend_chance;
  Bond bond{BondKind::kNewRival, best->name, {}};
  if (liked && friend_room) {
    bond.kind = BondKind::kNewFriend;
  } else if (Rivals() >= options_.rivals) {
    // No room: the quietest rivalry gives way if it has cooled off, else nothing changes.
    auto weakest = drivers.end();
    for (auto it = drivers.begin(); it != drivers.end(); ++it) {
      if (Rival(it->second) &&
          (weakest == drivers.end() || it->second.rivalry < weakest->second.rivalry)) {
        weakest = it;
      }
    }
    if (weakest->second.rivalry >= options_.weak) {
      return bonds;
    }
    weakest->second.rivalry = 0;
    bond.replaced = weakest->first;
  }
  const bool made_friend = bond.kind == BondKind::kNewFriend;
  chosen->friendship = made_friend ? options_.bond_strength : 0;
  chosen->rivalry = made_friend ? 0 : options_.bond_strength;
  chosen->closeness = chosen->tone = 0;
  chosen->contested = 0;
  bond_wait = bond_due = 0;
  bonds.push_back(std::move(bond));
  return bonds;
}

}  // namespace fm4_static_recomp::aireactions
