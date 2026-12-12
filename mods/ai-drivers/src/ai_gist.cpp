// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "ai_gist.h"

#include <algorithm>
#include <cctype>
#include <format>

namespace fm4_static_recomp::aireactions {

std::string DriverGist(const DriverPlan& d) {
  std::string out;
  const auto add = [&](const char* words) { out += (out.empty() ? "" : ", ") + std::string(words); };
  if (d.heat > 0) {
    add(d.heat >= 2 ? "out to get you" : "holding a grudge");
  }
  if (d.garage_gap > 0) {
    add(d.garage_gap >= 3 ? "much better car" : "better car");
  }
  if (std::abs(d.hot) > 0.003f) {
    add(d.hot > 0 ? "on form" : "off form");
  }
  if (d.studied > 0.01f) {
    add("knows your driving");
  }
  if (out.empty()) {
    return "As usual";
  }
  out[0] = char(std::toupper(static_cast<unsigned char>(out[0])));
  return out;
}

std::string FieldGist(const RacePlan& plan, const SeasonTuning& tuning) {
  std::string out;
  if (plan.momentum > 0) {
    out = plan.momentum == 1   ? "The field is taking you seriously and pushes a little harder."
          : plan.momentum == 2 ? "The field is pushing harder against you, and nobody waits for you."
                               : "Everyone is out to stop you: the field is at its hardest.";
  } else if (plan.momentum < 0) {
    out = plan.momentum == -1 ? "The field is relaxing a little against you."
                              : "The field has written you off and is taking it easy.";
  }
  if (plan.field_level > 0) {
    const double grown = double(plan.field_level) / std::max(1, tuning.field_levels);
    out += std::format("{}Everyone is {} faster than when the season began.", out.empty() ? "" : " ",
                       grown < 0.34 ? "a little" : grown < 0.67 ? "clearly" : "much");
  }
  return out.empty() ? "Nobody knows you yet, so the whole field races as usual." : out;
}

std::string EstimateGist(const FinishEstimate& e) {
  return e.races == 0  ? "There are no past races to go by yet, so the estimate is a plain guess."
         : e.races < 3 ? std::format("The estimate is rough: only {} past race{} to go by.", e.races,
                                     e.races == 1 ? "" : "s")
                       : std::format("The estimate comes from your {} past races and how you did "
                                     "against these drivers.", e.races);
}

std::string NameList(const std::vector<std::string>& names, size_t most) {
  std::string out;
  // One more than fits is named rather than counted.
  const size_t shown = names.size() <= most + 1 ? names.size() : most;
  for (size_t i = 0; i < shown; ++i) {
    out += (i == 0 ? "" : i + 1 == names.size() ? " and " : ", ") + names[i];
  }
  if (shown < names.size()) {
    out += std::format(" and {} others", names.size() - shown);
  }
  return out;
}

std::vector<ChangeGist> GistOf(const std::vector<SeasonChange>& changes) {
  std::vector<ChangeGist> out;
  for (const SeasonChange& change : changes) {
    if (std::ranges::find(out, change.situation, &ChangeGist::situation) != out.end()) {
      continue;
    }
    std::vector<std::string> names;
    bool bad = false;
    for (const SeasonChange& other : changes) {
      if (other.situation == change.situation) {
        names.push_back(other.label);
        bad |= other.bad;
      }
    }
    const std::string who = NameList(names);
    const bool one = names.size() == 1;
    const std::string& s = change.situation;
    std::string text;
    if (s == "grudge.up") {
      text = std::format("{} {} a bigger grudge and will race you harder.", who, one ? "holds" : "hold");
    } else if (s == "grudge.down") {
      text = std::format("{} {} cooled off towards you.", who, one ? "has" : "have");
    } else if (s == "grudge.fade") {
      text = std::format("{} {} let an old grudge go.", who, one ? "has" : "have");
    } else if (s == "studied") {
      text = std::format("{} {} your driving and will be a little quicker.", who,
                         one ? "is studying" : "are studying");
    } else if (s == "field.up") {
      text = "The whole field gets a little faster.";
    } else if (s == "momentum.up") {
      text = "You beat the odds, so everyone will push harder against you.";
    } else if (s == "momentum.down") {
      text = "You finished below the odds, so the field will take you less seriously.";
    } else if (s == "momentum.settle") {
      text = "You finished about where they had you, and the fuss dies down.";
    } else if (s == "garage.up") {
      text = std::format("{} {} upgraded.{}", who, one ? "has" : "have",
                         bad ? " Upgrade your car to keep up." : " Your car still keeps up.");
    } else if (s == "garage.ahead") {
      text = "The strongest teams keep adding parts until you upgrade too.";
    } else {
      text = change.text;
    }
    out.push_back({s, change.label, change.n, std::move(text)});
  }
  return out;
}

}  // namespace fm4_static_recomp::aireactions
