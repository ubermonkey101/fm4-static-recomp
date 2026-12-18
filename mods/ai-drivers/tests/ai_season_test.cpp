#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "ai_gist.h"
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

TEST_CASE("No target until one is picked, and picking another moves it", "[ai_season]") {
  const Season season;
  RacePlan plan = Plan(season);
  const auto targets = [&] { return std::ranges::count_if(plan.drivers, &DriverPlan::target); };
  REQUIRE(targets() == 0);
  REQUIRE_FALSE(plan.Target());
  REQUIRE(plan.PickTarget(0));
  REQUIRE(plan.Target()->name == "M.Rossi");
  REQUIRE(plan.PickTarget(1));
  REQUIRE(targets() == 1);
  REQUIRE_FALSE(plan.PickTarget(1));
  REQUIRE_FALSE(plan.PickTarget(99));
  REQUIRE(targets() == 1);
}

TEST_CASE("A rival pays more and a friend less", "[ai_season]") {
  Season season;
  const SeasonTuning tuning;
  std::vector<FieldEntry> field = kField;
  field[1].rival = true;     // P2
  field[2].friendly = true;  // P3
  RacePlan plan = season.Plan(field, tuning, 72, 2930, 3, 4900);
  REQUIRE(plan.drivers[1].rival);
  REQUIRE(Near(plan.drivers[1].bounty_bond, 1.5));
  REQUIRE(Near(plan.drivers[1].bounty_times, 1.24 * 1.5));  // +12% a place ahead, x1.5
  // Two thirds of 2.6 prizes, +24% for the strength, and 10% of 2.6 prizes for a rival.
  REQUIRE(std::abs(plan.drivers[1].bounty - (4900 * 2.6 * (2.0 / 3.0) * 1.24 + 4900 * 2.6 * 0.1)) <= 20);
  REQUIRE(Near(plan.drivers[2].bounty_bond, 0.5));
  REQUIRE(std::abs(plan.drivers[2].bounty - Plan(season).drivers[2].bounty / 2) <= 10);
  REQUIRE(Near(plan.drivers[3].bounty_bond, 1.0));
  REQUIRE(plan.PickTarget(1));
  Season won = season;
  const RaceOutcome outcome = won.Finish(plan, Order(1), tuning);
  REQUIRE(outcome.bounties.size() == 1);
  REQUIRE(outcome.bounties[0].rival);
  REQUIRE(outcome.bounties[0].hit);
  REQUIRE(PayFor(9000, outcome, tuning).rival == 900);
  // A friend can be the target too.
  REQUIRE(plan.PickTarget(2));
  won = season;
  REQUIRE(won.Finish(plan, Order(1), tuning).bounties[0].friendly);
}

TEST_CASE("The estimated finish follows past races", "[ai_season]") {
  const Season season;
  const SeasonTuning tuning;
  const FinishEstimate fresh = season.Estimate(kField);
  REQUIRE(fresh.races == 0);
  REQUIRE(fresh.place == 4);
  REQUIRE(fresh.low < 4);
  REQUIRE(fresh.high > 5);
  // Races from before the season: the drivers' memory.
  REQUIRE(season.Estimate(kField, {10, 0.1}).place <= 2);
  REQUIRE(season.Estimate(kField, {10, 0.9}).place >= 7);
  // Who usually beats the player counts, whatever the rest did.
  std::vector<FieldEntry> field = kField;
  for (FieldEntry& entry : field) {
    entry.lost = 6;
  }
  REQUIRE(season.Estimate(field).place >= 6);
  Season winner = season, last = season;
  for (int i = 0; i < 8; ++i) {
    winner.Finish(Plan(winner), Order(1), tuning);
    last.Finish(Plan(last), Order(8), tuning);
  }
  const FinishEstimate first = winner.Estimate(kField);
  REQUIRE(first.races == 8);
  REQUIRE(first.place == 1);
  REQUIRE(first.high - first.low < fresh.high - fresh.low);
  REQUIRE(last.Estimate(kField).place == 8);
  // Always inside the field, the range round the place.
  for (int place = 1; place <= 8; ++place) {
    Season steady = season;
    for (int i = 0; i < 6; ++i) {
      steady.Finish(Plan(steady), Order(place), tuning);
    }
    const FinishEstimate e = steady.Estimate(kField);
    INFO("finished " << place << ", estimated " << e.place);
    REQUIRE(e.low >= 1);
    REQUIRE(e.low <= e.place);
    REQUIRE(e.place <= e.high);
    REQUIRE(e.high <= 8);
    REQUIRE(std::abs(e.place - place) <= 1);
  }
  REQUIRE(season.Estimate({}).place == 1);
}

TEST_CASE("A bounty pays 12 % more for every place ahead, and has a floor", "[ai_season]") {
  Season season;
  const SeasonTuning tuning;
  RacePlan plan = Plan(season);
  REQUIRE(plan.base_bounty == 490);
  REQUIRE(Near(plan.drivers[1].bounty_times, 1.24));  // P2 to the player's P4
  REQUIRE(std::abs(plan.drivers[1].bounty - 4900 * 2.6 * (2.0 / 3.0) * 1.24) <= 20);
  REQUIRE(plan.drivers[6].bounty_times <= 0.55);  // P8: about the floor
  season.drivers["P.Muller"].heat = 2;
  plan = Plan(season);
  REQUIRE(Near(plan.drivers[1].bounty_times, 1.24 * 1.5));  // +25% a level
  // A championship's 12 cars with the player expected last: 1.6 times the usual at most.
  std::vector<FieldEntry> field;
  for (int i = 0; i < 11; ++i) {
    field.push_back({std::string("X.") + char('A' + i), "X", 100 + i});
    season.drivers[field.back().name].rating = 1900 - 10 * i;
  }
  season.player.rating = 1000;
  season.races = 1;
  plan = season.Plan(field, tuning, 605, 2797, 2, 5000);
  REQUIRE(Near(plan.drivers[0].bounty_times, 1.6));
}

TEST_CASE("A Quick Race has three rivals and a friend at random, and pays nothing", "[ai_season]") {
  std::mt19937 random(7);
  std::set<std::string> rivals, friends;
  for (int race = 0; race < 200; ++race) {
    RacePlan plan = QuickPlan(kField, 3, random);
    REQUIRE(plan.quick);
    REQUIRE(std::ranges::count_if(plan.drivers, &DriverPlan::target) == 0);
    REQUIRE(std::ranges::count_if(plan.drivers, &DriverPlan::rival) == 3);
    REQUIRE(std::ranges::count_if(plan.drivers, &DriverPlan::friendly) == 1);
    for (const DriverPlan& d : plan.drivers) {
      REQUIRE_FALSE((d.rival && d.friendly));
      REQUIRE(d.skill == 1.0f);
      REQUIRE(d.torque == 1.0f);
      if (d.rival) {
        rivals.insert(d.name);
      }
      if (d.friendly) {
        friends.insert(d.name);
      }
    }
  }
  REQUIRE(rivals.size() == kField.size());  // anyone can be drawn for either
  REQUIRE(friends.size() == kField.size());

  // Small fields: the friend is kept, with fewer rivals; one opponent is a rival.
  const auto small_field = [&](size_t n) {
    return QuickPlan({kField.begin(), kField.begin() + long(n)}, 3, random);
  };
  const RacePlan three = small_field(3), one = small_field(1);
  REQUIRE(std::ranges::count_if(three.drivers, &DriverPlan::rival) == 2);
  REQUIRE(std::ranges::count_if(one.drivers, &DriverPlan::rival) == 1);
  REQUIRE(std::ranges::count_if(small_field(1).drivers, &DriverPlan::friendly) == 0);
  REQUIRE(small_field(0).drivers.empty());

  RacePlan plan = QuickPlan(kField, 3, random);
  REQUIRE(plan.PickTarget(0));
  const RaceOutcome won = QuickFinish(plan, Order(1));
  REQUIRE(won.place == 1);
  REQUIRE(won.credits == 0);
  REQUIRE(won.bounties.size() == 1);
  for (const BountyResult& rival : won.bounties) {
    REQUIRE(rival.hit);
    REQUIRE(rival.credits == 0);
  }
  for (const BountyResult& rival : QuickFinish(plan, Order(int(kField.size()) + 1)).bounties) {
    REQUIRE_FALSE(rival.hit);
  }
}

TEST_CASE("Finishing pays a third, beating the target the rest and more from the front",
          "[ai_season]") {
  const Season season;
  const SeasonTuning tuning;
  RacePlan plan = Plan(season);
  REQUIRE(plan.PickTarget(6));  // the weakest expected
  const auto money = [&](int place, int64_t winnings) {
    Season raced = season;
    return PayFor(winnings, raced.Finish(plan, Order(place), tuning), tuning);
  };
  REQUIRE(money(1, 9000).finish == 3000);
  // The weakest target pays its share (about half) of the rest.
  const double share = plan.drivers[6].bounty_strength;
  REQUIRE(share < 0.6);
  REQUIRE(money(1, 9000).total() == 3000 + int(std::lround(6900 * share / 10.0)) * 10);
  REQUIRE(money(2, 9000).total() == 3000 + int(std::lround(6450 * share / 10.0)) * 10);
  REQUIRE(money(3, 9000).total() == 3000 + int(std::lround(6000 * share / 10.0)) * 10);
  REQUIRE(money(8, 9000).total() == 3000);  // the target finished ahead
  REQUIRE(money(1, 9000).rival == 0);

  Season raced = season;
  const RaceOutcome outcome = raced.Finish(plan, Order(1), tuning);
  REQUIRE(raced.bounty_bank == 0);
  raced.Book(PayFor(9000, outcome, tuning));
  const int paid = int(std::lround(6900 * share / 10.0)) * 10;
  REQUIRE(raced.bounty_bank == paid);
  REQUIRE(raced.log.back().targets.front().credits == paid);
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
  // A player who keeps winning is expected to win.
  REQUIRE(Plan(season).player_expected == 2);
  season.Finish(Plan(season), Order(1), {});
  season.Finish(Plan(season), Order(1), {});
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
  outcome = season.Finish(Plan(season), Order(1), tuning);  // expected P2 now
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

TEST_CASE("The championship leader starts on pole", "[ai_season]") {
  Season season;
  const std::vector<std::string> game = {"M.Rossi", "P.Muller", "", "J.Evans"};
  REQUIRE(season.GridOrder(game) == game);  // no points yet: the game's
  season.player.points = 30;
  season.drivers["P.Muller"].points = 10;
  season.drivers["P.Muller"].last_place = 2;
  season.drivers["M.Rossi"].points = 10;
  season.drivers["M.Rossi"].last_place = 5;
  // The leader first; level on points, the better last result; Evans has none.
  REQUIRE(season.GridOrder(game) ==
          std::vector<std::string>{"", "P.Muller", "M.Rossi", "J.Evans"});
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

TEST_CASE("The season remembers what there is to talk about", "[ai_season]") {
  Season season;
  const SeasonTuning tuning;
  RacePlan plan = Plan(season);
  REQUIRE(plan.PickTarget(2));  // J.Evans, P3
  season.Finish(plan, Order(1), tuning);
  REQUIRE(season.NewsFor("J.Evans") == "beaten");
  REQUIRE(season.NewsFor("M.Rossi") == "studied");
  REQUIRE(season.NewsFor("") == "hot");
  REQUIRE(season.NewsFor("K.Kato").empty());
  season.AddNews("rival", "J.Evans");
  REQUIRE(season.NewsFor("J.Evans") == "rival");
  const Season read = Season::Parse(season.Serialize());
  REQUIRE(read.news == season.news);
  REQUIRE(read.NewsFor("") == "hot");
  // Their next race replaces it.
  season.Finish(Plan(season), Order(8, 5.0), tuning);
  REQUIRE(season.NewsFor("J.Evans") != "rival");
  REQUIRE(season.NewsFor("J.Russo") == "grudge");  // finished one place ahead of the player
  // Away from them, it is old after three more races.
  const std::vector<FieldEntry> others = {{"K.Kato", "Sterling", 28}, {"J.Kim", "Surly", 29}};
  const auto away = [&] {
    season.Finish(season.Plan(others, tuning, 1, 1, 2, 1000),
                  {{"K.Kato", -9, 0}, {"", 0, 0}, {"J.Kim", 2, 0}}, tuning);
  };
  away();
  REQUIRE(season.NewsFor("J.Russo") == "grudge");
  for (int i = 0; i < 3; ++i) {
    away();
  }
  REQUIRE(season.NewsFor("J.Russo").empty());
}

TEST_CASE("The cards say the gist, without numbers", "[ai_season]") {
  DriverPlan d;
  REQUIRE(DriverGist(d) == "As usual");
  d.heat = 2;
  d.garage_gap = 1;
  REQUIRE(DriverGist(d) == "Out to get you, better car");
  d = {};
  d.hot = -0.01f;
  REQUIRE(DriverGist(d) == "Off form");
  REQUIRE(NameList({"A"}) == "A");
  REQUIRE(NameList({"A", "B", "C"}) == "A, B and C");
  REQUIRE(NameList({"A", "B", "C", "D", "E", "F", "G"}) == "A, B, C, D and 3 others");
  REQUIRE(EstimateGist({4, 3, 6, 0}).contains("guess"));
  REQUIRE(EstimateGist({4, 3, 6, 1}).contains("only 1 past race "));

  Season season;
  const SeasonTuning tuning;
  for (int i = 0; i < 12; ++i) {
    const RaceOutcome outcome = season.Finish(Plan(season), Order(1 + (i * 3) % 8, 0.5), tuning);
    const auto gist = GistOf(outcome.changes);
    std::set<std::string> kinds;
    for (const ChangeGist& change : gist) {
      INFO(change.situation << ": " << change.text);
      REQUIRE(kinds.insert(change.situation).second);
      REQUIRE_FALSE(change.text.empty());
      REQUIRE(change.text.find('%') == std::string::npos);
      REQUIRE(change.text.find("x1.") == std::string::npos);
    }
    for (const SeasonChange& change : outcome.changes) {
      REQUIRE(kinds.contains(change.situation));
    }
    REQUIRE(FieldGist(Plan(season), tuning).find('%') == std::string::npos);
  }
}

TEST_CASE("Season wording", "[ai_season]") {
  REQUIRE(Ordinal(1) == "1st");
  REQUIRE(Ordinal(12) == "12th");
  REQUIRE(Ordinal(22) == "22nd");
  REQUIRE(Credits(4900) == "4,900 CR");
  REQUIRE(Credits(1234567) == "1,234,567 CR");
  REQUIRE(Credits(90) == "90 CR");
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
        "target.ahead", "target.level", "target.behind",
        "target.feud", "target.rival", "target.friend", "odds.unknown", "odds.win", "odds.podium",
        "odds.middle", "odds.back", "start.hot", "start.cold", "start.even", "result.win", "result.podium",
        "result.good", "result.expected", "result.poor", "bounty.hit", "bounty.rival", "bounty.friend",
        "bounty.none", "grudge.up", "grudge.down", "grudge.fade", "studied", "field.up",
        "momentum.up", "momentum.down", "momentum.settle", "garage.up", "garage.ahead",
        "standings.lead", "standings.chase", "standings.far", "quick.briefing", "quick.friend", "quick.rival",
        "quick.other", "quick.hit", "quick.none",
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

TEST_CASE("Team upgrades fit under the top of the player's class", "[ai_season]") {
  CHECK(DisplayPi(0.2224f) == 275);
  CHECK(DisplayPi(0.282493f) == 350);
  CHECK(DisplayPi(0.25f) == 309);
  CHECK(ClassCapPi(0.25f) == 0.282493f);
  CHECK(ClassCapPi(0.2824f) == 0.282493f);
  CHECK(ClassCapPi(0.30f) == 0.347f);
  CHECK(StepsUnderCap(0.27f, 0.282493f) == 1);
  CHECK(StepsUnderCap(0.282f, 0.282493f) == 0);
  CHECK(StepsUnderCap(0.23f, 0.282493f) == 4);

  SeasonTuning t;
  DriverPlan d;
  SetGarageGap(d, 3, t);
  CHECK(d.torque > 1.1f);
  SetGarageGap(d, 0, t);
  CHECK(d.garage_gap == 0);
  CHECK(d.torque == 1.0f);
  CHECK(d.upgrades == 0.0f);
}
