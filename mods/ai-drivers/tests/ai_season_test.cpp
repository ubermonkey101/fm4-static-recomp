#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "ai_lines.h"
#include "ai_season.h"

using namespace fm4_static_recomp::aireactions;

namespace {

const std::vector<FieldEntry> kField = {{"M.Rossi", "Maestro", 13}, {"P.Muller", "Salty", 14},
                                        {"J.Evans", "Titan", 15},   {"M.Weber", "Jitters", 16},
                                        {"G.Esposito", "Biscuit", 17}, {"S.Johansson", "Riot", 18},
                                        {"J.Russo", "Rage", 19}};

// The field in its order with the player at `place`, every car `seconds` apart.
std::vector<FinishEntry> Order(int place, double seconds = 2.0) {
  std::vector<FinishEntry> order;
  for (const FieldEntry& entry : kField) {
    order.push_back({entry.name, 0, 0});
  }
  order.insert(order.begin() + (place - 1), FinishEntry{"", 0, 0});
  for (size_t i = 0; i < order.size(); ++i) {
    order[i].gap = (double(i) - (place - 1)) * seconds;
  }
  return order;
}

RacePlan Plan(const Season& season, const SeasonTuning& tuning = {}) {
  return season.Plan(kField, tuning, 72, 2930, 3, 4900);
}

const SeasonChange* Change(const RaceOutcome& outcome, const std::string& situation,
                           const std::string& label = {}) {
  for (const SeasonChange& change : outcome.changes) {
    if (change.situation == situation && (label.empty() || change.label == label)) {
      return &change;
    }
  }
  return nullptr;
}

bool Near(double a, double b, double by = 1e-3) { return std::fabs(a - b) < by; }

}  // namespace

TEST_CASE("A new season is neutral, with the player expected mid-field", "[ai_season]") {
  const Season season;
  const RacePlan plan = Plan(season);
  REQUIRE(plan.cars == 8);
  REQUIRE(plan.player_expected == 4);
  std::set<int> places{plan.player_expected};
  for (const DriverPlan& d : plan.drivers) {
    REQUIRE(d.skill == 1.0f);
    REQUIRE(d.torque == 1.0f);
    REQUIRE(d.catch_up == 1.0f);
    REQUIRE(places.insert(d.expected).second);
  }
  REQUIRE(places.size() == 8);
  REQUIRE(*places.rbegin() == 8);
}

TEST_CASE("Three targets are suggested and can be swapped", "[ai_season]") {
  const Season season;
  RacePlan plan = Plan(season);
  REQUIRE(plan.Targets() == 3);
  // One level (P3), one ahead (P1), one behind (P6), for a player expected P4.
  REQUIRE(plan.drivers[0].target);
  REQUIRE(plan.drivers[2].target);
  REQUIRE(plan.drivers[4].target);
  REQUIRE_FALSE(plan.ToggleTarget(1));  // three already
  REQUIRE(plan.ToggleTarget(0));
  REQUIRE(plan.ToggleTarget(1));
  REQUIRE(plan.Targets() == 3);
  REQUIRE_FALSE(plan.ToggleTarget(99));
}

TEST_CASE("A bounty doubles for every two places ahead, and has a floor", "[ai_season]") {
  Season season;
  const SeasonTuning tuning;
  RacePlan plan = Plan(season);
  REQUIRE(plan.base_bounty == 490);
  REQUIRE(Near(plan.drivers[1].bounty_times, 2.0));  // P2 to the player's P4
  REQUIRE(plan.drivers[1].bounty == 980);
  REQUIRE(Near(plan.drivers[6].bounty_times, 0.5));  // P8: the floor
  season.drivers["P.Muller"].heat = 2;
  plan = Plan(season);
  REQUIRE(Near(plan.drivers[1].bounty_times, 3.0));  // +25% a level
  // A championship's 12 cars with the player expected last: one first prize at most.
  std::vector<FieldEntry> field;
  for (int i = 0; i < 11; ++i) {
    field.push_back({std::string("X.") + char('A' + i), "X", 100 + i});
    season.drivers[field.back().name].rating = 1900 - 10 * i;
  }
  season.player.rating = 1000;
  plan = season.Plan(field, tuning, 605, 2797, 2, 5000);
  REQUIRE(Near(plan.drivers[0].bounty_times, 10.0));
  REQUIRE(plan.drivers[0].bounty == 5000);
}

TEST_CASE("A Quick Race has three rivals and a friend at random, and pays nothing", "[ai_season]") {
  std::mt19937 random(7);
  std::set<std::string> rivals, friends;
  for (int race = 0; race < 200; ++race) {
    RacePlan plan = QuickPlan(kField, 3, random);
    REQUIRE(plan.quick);
    REQUIRE(plan.Targets() == 3);
    REQUIRE(std::ranges::count_if(plan.drivers, &DriverPlan::friendly) == 1);
    for (size_t i = 0; i < plan.drivers.size(); ++i) {
      const DriverPlan& d = plan.drivers[i];
      REQUIRE_FALSE((d.target && d.friendly));
      REQUIRE(d.skill == 1.0f);
      REQUIRE(d.torque == 1.0f);
      if (d.target) {
        rivals.insert(d.name);
      }
      if (d.friendly) {
        friends.insert(d.name);
        REQUIRE_FALSE(plan.ToggleTarget(i));
      }
    }
  }
  REQUIRE(rivals.size() == kField.size());  // anyone can be drawn for either
  REQUIRE(friends.size() == kField.size());

  // Small fields: the friend is kept, with fewer rivals; one opponent is a rival.
  const auto small_field = [&](size_t n) {
    return QuickPlan({kField.begin(), kField.begin() + long(n)}, 3, random);
  };
  REQUIRE(small_field(3).Targets() == 2);
  REQUIRE(small_field(1).Targets() == 1);
  REQUIRE(std::ranges::count_if(small_field(1).drivers, &DriverPlan::friendly) == 0);
  REQUIRE(small_field(0).drivers.empty());

  const RacePlan plan = QuickPlan(kField, 3, random);
  const RaceOutcome won = QuickFinish(plan, Order(1));
  REQUIRE(won.place == 1);
  REQUIRE(won.credits == 0);
  REQUIRE(won.bounties.size() == 3);
  for (const BountyResult& rival : won.bounties) {
    REQUIRE(rival.hit);
    REQUIRE(rival.credits == 0);
  }
  for (const BountyResult& rival : QuickFinish(plan, Order(int(kField.size()) + 1)).bounties) {
    REQUIRE_FALSE(rival.hit);
  }
}

TEST_CASE("Beating every target pays a sweep, and a win its bonus", "[ai_season]") {
  Season season;
  const SeasonTuning tuning;
  const RacePlan plan = Plan(season);
  Season won = season;
  const RaceOutcome first = won.Finish(plan, Order(1), tuning);
  int bounties = 0;
  for (const BountyResult& bounty : first.bounties) {
    REQUIRE(bounty.hit);
    bounties += bounty.credits;
  }
  REQUIRE(first.sweep == plan.SweepBonus(tuning));
  REQUIRE(std::abs(first.sweep - bounties / 2) <= 10);
  REQUIRE(first.win_bonus == 490);
  REQUIRE(first.credits == bounties + first.sweep + first.win_bonus);
  REQUIRE(won.bounty_bank == first.credits);

  Season lost = season;
  const RaceOutcome last = lost.Finish(plan, Order(8), tuning);
  REQUIRE(last.credits == 0);
  REQUIRE(last.bounties.size() == 3);
  REQUIRE_FALSE(last.bounties[0].hit);
}

TEST_CASE("Ratings follow the finish and stay balanced", "[ai_season]") {
  Season season;
  const RaceOutcome outcome = season.Finish(Plan(season), Order(1), {});
  REQUIRE(outcome.points == 25);
  REQUIRE(Near(season.player.rating, 1500 + 7 * 8.0));
  REQUIRE(Near(season.drivers["J.Russo"].rating, 1500 - 7 * 8.0));
  double sum = season.player.rating;
  for (const auto& [name, driver] : season.drivers) {
    sum += driver.rating;
  }
  REQUIRE(Near(sum, 8 * 1500.0));
  // A player rated above everyone is expected to win.
  REQUIRE(Plan(season).player_expected == 1);
}

TEST_CASE("Grudges rise when beaten closely or hit, and cool off", "[ai_season]") {
  Season season;
  const SeasonTuning tuning;
  // P4, the car ahead by a place.
  RaceOutcome outcome = season.Finish(Plan(season), Order(4), tuning);
  REQUIRE(season.drivers["J.Evans"].heat == 1);
  REQUIRE(season.drivers["P.Muller"].heat == 0);
  REQUIRE(season.drivers["M.Weber"].heat == 0);
  const SeasonChange* change = Change(outcome, "grudge.up", "Titan");
  REQUIRE(change);
  REQUIRE(change->text.find("Titan grudge 0 to 1") == 0);
  REQUIRE(change->text.find("aggression +0.1, room -0.1 m, catch-up x1.15, skill +1.0%") !=
          std::string::npos);

  // Under a second ahead counts two places up too; a hit counts for anyone.
  auto order = Order(4, 0.4);
  order[7].wrongs = 2;  // J.Russo, behind: the hit and the loss cancel out
  order[0].wrongs = 1;  // M.Rossi
  season.Finish(Plan(season), order, tuning);
  REQUIRE(season.drivers["J.Evans"].heat == 2);
  REQUIRE(season.drivers["P.Muller"].heat == 1);
  REQUIRE(season.drivers["M.Rossi"].heat == 1);
  REQUIRE(season.drivers["J.Russo"].heat == 0);

  // Capped at 3.
  for (int i = 0; i < 4; ++i) {
    season.Finish(Plan(season), Order(4), tuning);
  }
  REQUIRE(season.drivers["J.Evans"].heat == 3);
  // Three races without trouble took the others' away.
  REQUIRE(season.drivers["P.Muller"].heat == 0);

  const RacePlan plan = Plan(season);
  const DriverPlan* titan = plan.Find("J.Evans");
  REQUIRE(Near(titan->aggression, 0.3));
  REQUIRE(Near(titan->room, 0.3));
  REQUIRE(Near(titan->catch_up, 1.15 * 1.15 * 1.15));
  REQUIRE(Near(titan->grudge, 0.03));

  // Beaten, it drops by one.
  outcome = season.Finish(plan, Order(1), tuning);
  REQUIRE(season.drivers["J.Evans"].heat == 2);
  REQUIRE(Change(outcome, "grudge.down", "Titan"));
}

TEST_CASE("The field learns, and the beaten study the player", "[ai_season]") {
  Season season;
  const SeasonTuning tuning;
  season.Finish(Plan(season), Order(1), tuning);
  REQUIRE(season.field_level == 1);
  REQUIRE(Near(season.drivers["M.Rossi"].studied, 0.005));
  REQUIRE(Near(Plan(season).drivers[0].learning, 0.003));
  for (int i = 0; i < 40; ++i) {
    season.Finish(Plan(season), Order(1), tuning);
  }
  REQUIRE(season.field_level == 30);
  REQUIRE(Near(season.drivers["M.Rossi"].studied, 0.04));
  const RacePlan plan = Plan(season);
  REQUIRE(Near(plan.field_skill, 0.09));
  // Everything together stops at the cap, and says so.
  REQUIRE(plan.drivers[0].skill_capped);
  REQUIRE(plan.drivers[0].skill == tuning.skill_cap);
  REQUIRE(plan.drivers[0].skill_uncapped > tuning.skill_cap);

  // A race against other drivers: the lesson fades by a fifth.
  const std::vector<FieldEntry> others = {{"K.Kato", "Sterling", 28}, {"J.Kim", "Surly", 29}};
  season.Finish(season.Plan(others, tuning, 1, 1, 2, 1000),
                {{"", 0, 0}, {"K.Kato", 1, 0}, {"J.Kim", 2, 0}}, tuning);
  REQUIRE(Near(season.drivers["M.Rossi"].studied, 0.032));
}

TEST_CASE("Momentum moves two places from the expected finish, else settles", "[ai_season]") {
  Season season;
  const SeasonTuning tuning;
  RaceOutcome outcome = season.Finish(Plan(season), Order(1), tuning);  // expected P4
  REQUIRE(season.momentum == 1);
  REQUIRE(Change(outcome, "momentum.up"));
  REQUIRE(Near(Plan(season).momentum_skill, 0.015));
  outcome = season.Finish(Plan(season), Order(1), tuning);  // expected P1 now
  REQUIRE(season.momentum == 0);
  REQUIRE(Change(outcome, "momentum.settle"));
  for (int i = 0; i < 2; ++i) {
    season.Finish(Plan(season), Order(8), tuning);
  }
  REQUIRE(season.momentum == -2);
  REQUIRE(Near(Plan(season).momentum_skill, -0.02));
  REQUIRE(MomentumEffect(2, tuning) == "field +3.0% skill, no easing off when you're far back");
  REQUIRE(MomentumLabel(-1) == "COLD");
}

TEST_CASE("Form is the last three results against expectation", "[ai_season]") {
  REQUIRE(FormOf({}) == 0.0f);
  REQUIRE(FormOf({-9, -9, 3, 3, 3}) == 1.0f);
  REQUIRE(FormOf({-5, -5, -5}) == -1.0f);
  REQUIRE(Near(FormOf({1, 1, 1}), 1.0 / 3));
}

TEST_CASE("Teams upgrade, and pull ahead of a player who doesn't", "[ai_season]") {
  Season season;
  const SeasonTuning tuning;
  RaceOutcome outcome;
  for (int i = 0; i < 2; ++i) {
    outcome = season.Finish(Plan(season), Order(8), tuning);
  }
  REQUIRE(season.drivers["M.Rossi"].garage == 0);
  REQUIRE_FALSE(Change(outcome, "garage.up"));
  outcome = season.Finish(Plan(season), Order(8), tuning);  // the third: the top three
  REQUIRE(season.drivers["M.Rossi"].garage == 1);
  REQUIRE(season.drivers["J.Evans"].garage == 1);
  REQUIRE(season.drivers["M.Weber"].garage == 0);
  REQUIRE(Change(outcome, "garage.ahead"));
  REQUIRE(Change(outcome, "garage.up", "Maestro"));
  season.Finish(Plan(season), Order(8), tuning);  // the fourth: every team's own step too
  REQUIRE(season.drivers["M.Rossi"].garage == 3);
  REQUIRE(season.drivers["J.Russo"].garage == 1);
  const RacePlan plan = Plan(season);
  REQUIRE(plan.drivers[0].garage_gap == 3);
  REQUIRE(Near(plan.drivers[0].torque, 1.12));
  REQUIRE(Near(plan.drivers[0].upgrades, 0.015));
  // An upgrade by the player closes the gap and stops the pulling ahead.
  season.PlayerUpgraded(2);
  REQUIRE(Plan(season).drivers[0].garage_gap == 1);
  outcome = season.Finish(Plan(season), Order(8), tuning);
  REQUIRE_FALSE(Change(outcome, "garage.ahead"));
  REQUIRE(season.drivers["M.Rossi"].garage == 3);
}

TEST_CASE("The grid is the championship upside down", "[ai_season]") {
  Season season;
  const std::vector<std::string> game = {"M.Rossi", "P.Muller", "", "J.Evans"};
  REQUIRE(season.GridOrder(game) == game);  // no points yet: the game's
  season.player.points = 30;
  season.drivers["P.Muller"].points = 10;
  season.drivers["P.Muller"].last_place = 2;
  season.drivers["M.Rossi"].points = 10;
  season.drivers["M.Rossi"].last_place = 5;
  // Evans has none; level on points, the worse last result goes first; the leader is last.
  REQUIRE(season.GridOrder(game) ==
          std::vector<std::string>{"J.Evans", "M.Rossi", "P.Muller", ""});
}

TEST_CASE("The season file reads back what it wrote", "[ai_season]") {
  Season season;
  const SeasonTuning tuning;
  for (int i = 0; i < 23; ++i) {
    RacePlan plan = Plan(season);
    plan.player_grid = 8;
    for (size_t d = 0; d < plan.drivers.size(); ++d) {
      plan.drivers[d].grid = int(d) + 1;
    }
    season.Finish(plan, Order(1 + i % 8), tuning);
  }
  REQUIRE(season.log.size() == Season::kLogRaces);
  season.car_pi[10] = 0.5277;
  const std::string text = season.Serialize();
  const Season read = Season::Parse(text);
  REQUIRE(read.readable());
  REQUIRE(read.races == 23);
  REQUIRE(read.momentum == season.momentum);
  REQUIRE(read.bounty_bank == season.bounty_bank);
  REQUIRE(read.player.points == season.player.points);
  REQUIRE(read.player.form == season.player.form);
  REQUIRE(read.drivers.size() == 7);
  REQUIRE(read.drivers.at("J.Evans").heat == season.drivers["J.Evans"].heat);
  REQUIRE(read.drivers.at("J.Evans").id == 15);
  REQUIRE(read.log.size() == season.log.size());
  REQUIRE(read.log.back().finish == season.log.back().finish);
  REQUIRE(read.log.back().grid.back().empty());
  REQUIRE(read.log.back().targets == season.log.back().targets);
  REQUIRE(read.Serialize() == text);
  REQUIRE(read.car_pi.at(10) > 0.527);

  // Broken lines are skipped; a newer file is left alone.
  const Season odd = Season::Parse("junk\r\nseason|races=x|momentum=99\nplayer|rating=nan\n"
                                   "driver|points=3\ndriver|name=A|heat=7\n");
  REQUIRE(odd.races == 0);
  REQUIRE(odd.momentum == 3);
  REQUIRE(odd.player.rating == 1500);
  REQUIRE(odd.drivers.size() == 1);
  REQUIRE(odd.drivers.at("A").heat == 3);
  REQUIRE_FALSE(Season::Parse("version|2\n").readable());
}

TEST_CASE("Season wording", "[ai_season]") {
  REQUIRE(Ordinal(1) == "1st");
  REQUIRE(Ordinal(12) == "12th");
  REQUIRE(Ordinal(22) == "22nd");
  REQUIRE(Credits(4900) == "CR 4,900");
  REQUIRE(Credits(1234567) == "CR 1,234,567");
  REQUIRE(Credits(90) == "CR 90");
  REQUIRE(PointsFor(1) == 25);
  REQUIRE(PointsFor(11) == 0);
}

TEST_CASE("The career lines read cleanly and cover every situation", "[ai_season]") {
  const std::filesystem::path mod =
      std::filesystem::path(__FILE__).parent_path().parent_path();
  std::ifstream file(mod / "assets/career-lines.txt", std::ios::binary);
  REQUIRE(file);
  std::stringstream text;
  text << file.rdbuf();
  std::vector<std::string> problems;
  const LineBook book = LineBook::Parse(text.str(), &problems);
  for (const std::string& problem : problems) {
    UNSCOPED_INFO(problem);
  }
  REQUIRE(problems.empty());
  for (const char* situation :
       {"briefing.first", "briefing.hot", "briefing.cold", "briefing.even", "briefing.feud",
        "grid.back", "grid.front", "grid.middle", "target.ahead", "target.level", "target.behind",
        "target.feud", "start.hot", "start.cold", "start.even", "result.win", "result.podium",
        "result.good", "result.expected", "result.poor", "bounty.sweep", "bounty.some",
        "bounty.none", "grudge.up", "grudge.down", "grudge.fade", "studied", "field.up",
        "momentum.up", "momentum.down", "momentum.settle", "garage.up", "garage.ahead",
        "standings.lead", "standings.chase", "quick.briefing", "quick.friend", "quick.rival",
        "quick.other", "quick.sweep", "quick.some", "quick.none",
        "bond.rivalover", "bond.friendover"}) {
    INFO(situation);
    const auto* lines = book.Find(situation, Voice::kAny);
    REQUIRE(lines);
    REQUIRE(lines->size() >= 3);
    for (const LineEntry& line : *lines) {
      REQUIRE_FALSE(line.text.empty());
    }
  }
  for (const std::string& emoji : book.Emoji()) {
    INFO(emoji);
    REQUIRE(std::filesystem::exists(mod / "assets/twemoji" / (emoji + ".png")));
  }
}
