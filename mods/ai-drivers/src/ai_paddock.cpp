// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "ai_paddock.h"

#include <algorithm>
#include <charconv>
#include <format>

namespace fm4_static_recomp::aireactions {

// --- Reputation -----------------------------------------------------------------------------

float Reputation::Change(Conduct conduct) {
  switch (conduct) {
    case Conduct::kCleanPass:
      return 2.0f;
    case Conduct::kRam:
      return -3.0f;
    case Conduct::kHardRam:
      return -6.0f;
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

float Reputation::Apply(Conduct conduct) {
  const float before = score_;
  set_score(score_ + Change(conduct));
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
  return paddock;
}

std::string Paddock::Serialize() const {
  std::string out(kHeader);
  out += std::format("\nreputation|{:.2f}\nraces|{}\n", reputation, races);
  for (const auto& [name, r] : drivers) {
    out += std::format(
        "driver|{}|grudge={:.2f}|respect={:.2f}|rivalry={:.2f}|friendship={:.2f}|races={}|"
        "player_ahead={}|player_behind={}|beaten_last={}\n",
        Clean(name), r.grudge, r.respect, r.rivalry, r.friendship, r.races, r.player_ahead,
        r.player_behind, r.beaten_last ? 1 : 0);
  }
  return out;
}

const DriverRecord* Paddock::Find(const std::string& name) const {
  const auto it = drivers.find(name);
  return it == drivers.end() ? nullptr : &it->second;
}

void Paddock::Record(const std::vector<Result>& results) {
  ++races;
  for (const Result& result : results) {
    if (result.name.empty()) {
      continue;
    }
    DriverRecord& record = drivers[Clean(result.name)];
    record.grudge = std::max(0.0f, result.grudge) * options_.grudge_carry;
    record.respect = std::max(0.0f, result.respect) * options_.respect_carry;
    record.rivalry = record.rivalry * options_.rivalry_carry + float(result.wrongs);
    record.friendship *= options_.friendship_carry;
    if (result.race_rival) {
      // Still a rival next race.
      record.rivalry = std::max(record.rivalry, options_.rival_at + 0.5f);
      record.friendship *= 0.5f;
    }
    if (result.race_friend) {
      // Still a friend next race, unless wronged a lot since.
      record.friendship = std::max(record.friendship, options_.friend_at + 0.5f);
      record.rivalry *= 0.5f;
    }
    ++record.races;
    (result.player_ahead ? record.player_ahead : record.player_behind)++;
    record.beaten_last = result.player_ahead;
  }
}

}  // namespace fm4_static_recomp::aireactions
