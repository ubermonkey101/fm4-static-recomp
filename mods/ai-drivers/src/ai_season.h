// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
// The career season: ratings, points, grudges, what the field learned, momentum, garages and
// bounties, and what they do to each driver in the next race. Plain classes with no game or UI
// references, covered by tests/ai_season_test.cpp. Drivers go by the game's own name for them
// (ai_names.h OriginalName), the player by "".
#pragma once

#include <cstdint>
#include <map>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fm4_static_recomp::aireactions {

// Every number the season uses; the F3 CAREER section's sliders.
struct SeasonTuning {
  // Rival grudges, per level of heat (0 to 3).
  float grudge_aggression = 0.1f;
  float grudge_room = 0.1f;       // metres less to the car beside
  float grudge_catch_up = 1.15f;  // the rubber band's boost, per level (compounding)
  float grudge_skill = 0.01f;
  // The AI that learns.
  int field_levels = 30;
  float field_skill = 0.003f;   // every driver, per level
  float studied_step = 0.005f;  // a driver the player beat
  float studied_cap = 0.04f;
  float studied_fade = 0.20f;  // lost per race without meeting the player
  // Momentum (-3 to +3) and form.
  float momentum_up = 0.015f;    // the field's skill, per step above 0
  float momentum_down = 0.010f;  // and per step below
  float form_skill = 0.01f;      // a driver at the top or bottom of its form
  // Rival car upgrades.
  int garage_races = 4;          // a team's own pace: a step every this many races
  int garage_patience = 3;       // races without a player upgrade before rivals pull ahead
  int garage_lead = 4;           // until this many steps ahead of the player
  float garage_torque = 0.04f;   // per step ahead of the player
  float garage_skill = 0.005f;
  // Bounties.
  float bounty_share = 0.10f;   // the base bounty, as a share of first prize
  float bounty_floor = 0.5f;    // of the base, at least
  float bounty_most = 10.0f;    // times the base, before a grudge: one first prize
  float bounty_grudge = 0.25f;  // more per level of heat
  float bounty_rival = 1.5f;    // times this when the target is a rival
  float bounty_friend = 0.5f;   // and times this when it is a friend
  // The money. A race's usual pay is the game's own winnings; finishing alone pays a share of it,
  // and beating the target the rest (and more from 2nd up).
  float finish_share = 1.0f / 3.0f;  // of the game's winnings, for finishing
  float second_pay = 1.05f;          // the usual pay times this, the target beaten from 2nd
  float first_pay = 1.10f;           // and from 1st
  float rival_bonus = 0.10f;         // of the usual pay, on top when the target is a rival
  float friend_pay = 0.5f;           // the target's part, when it is a friend
  float usual_winnings = 2.6f;       // the usual pay before the race, in first prizes (an estimate)
  // The caps on everything above together.
  float skill_cap = 1.15f;
  float torque_cap = 2.5f;
};

constexpr int kMaxHeat = 3;
constexpr int kMaxMomentum = 3;
constexpr int kQuickRivals = 3;  // in a Quick Race
// Championship points by finishing place, 0 from 11th on.
int PointsFor(int place);
// "1st", "2nd", "11th".
std::string Ordinal(int n);
// "4,900 CR", as the game writes it
std::string Credits(int64_t amount);

struct SeasonRacer {
  double rating = 1500;
  int points = 0, wins = 0, podiums = 0, starts = 0;
  int garage = 0;         // upgrade steps
  int last_place = 0;     // in their last race; 0: none yet
  std::vector<int> form;  // the last 5 races, the latest last: places better than expected
  bool operator==(const SeasonRacer&) const = default;
};
struct SeasonDriver : SeasonRacer {
  int id = 0;         // AIPlayers.Id, 0 if not known
  int heat = 0;       // the grudge, 0 to 3
  int untouched = 0;  // races without trouble or a loss to the player
  float studied = 0;  // extra skill from races the player beat them in
  bool operator==(const SeasonDriver&) const = default;
};

// One AI driver of the next race, in the game's own order (strongest rank first).
struct FieldEntry {
  std::string name;   // the key
  std::string label;  // shown to the player
  int id = 0;
  bool rival = false, friendly = false;  // the player's, from earlier races
  int beaten = 0, lost = 0;  // earlier races the player finished ahead of them, and behind
};

// Races from before the season's log (the drivers' memory of the player).
struct PastRaces {
  int races = 0;
  double behind = 0.5;  // the share of opponents who finished ahead of the player
};

// Where the player may finish.
struct FinishEstimate {
  int place = 0;         // the likeliest; 0: none
  int low = 0, high = 0;  // the likely range
  int races = 0;         // past races it rests on
};

// What the season does to one driver for one race, and what beating them is worth.
struct DriverPlan {
  std::string name, label;
  int id = 0;
  int expected = 0;  // expected finishing place
  double rating = 1500;
  int points = 0;
  int grid = 0;  // start place, 1 is the front; 0: not known
  std::vector<int> form;
  int heat = 0;
  int garage = 0, garage_gap = 0;
  // Shares of skill (+0.01 is +1%), each with its source.
  float learning = 0, studied = 0, momentum = 0, hot = 0, grudge = 0, upgrades = 0;
  float skill = 1;  // all of them together, capped
  float skill_uncapped = 1;
  bool skill_capped = false;
  float torque = 1;
  bool torque_capped = false;
  float aggression = 0;    // added
  float room = 0;          // metres taken off
  float catch_up = 1;      // the rubber band's boost times this
  float bounty_strength = 1;  // the base bounty times this for how strong they are,
  float bounty_grudge = 1;    // this for the grudge
  float bounty_bond = 1;      // and this for a rival or a friend
  float bounty_times = 1;     // all three together
  int bounty = 0;          // CR, about: what beating them from 3rd would add
  bool suggested = false;
  bool target = false;
  bool rival = false;     // the player's rival, and friend: from earlier races, or in a Quick
  bool friendly = false;  // Race by chance
};

struct RacePlan {
  bool quick = false;  // a Quick Race: rivals and a friend by chance, no season and no credits
  int event = 0, race = 0, laps = 0;
  int prize = 0;
  int base_bounty = 0, win_bonus = 0;
  int field_level = 0, momentum = 0;
  float field_skill = 0, momentum_skill = 0;
  FinishEstimate estimate;
  int player_expected = 0, player_grid = 0, player_points = 0, player_garage = 0;
  int player_standing = 0;  // in the championship
  double player_rating = 1500;
  int cars = 0;
  std::vector<DriverPlan> drivers;  // the field's order

  const DriverPlan* Find(std::string_view name) const;
  const DriverPlan* Target() const;  // the one opponent to beat
  // Makes a driver the target, in place of the one before; false when it already is.
  bool PickTarget(size_t driver);
};

// How one car finished, in finishing order.
struct FinishEntry {
  std::string name;  // "": the player
  double gap = 0;    // seconds behind the player, - ahead
  int wrongs = 0;    // the player's rams and dirty passes on it
};

// One thing that changed, for the results card: a career-lines.txt situation and the numbers.
struct SeasonChange {
  std::string situation;
  std::string label;  // the driver's, for {name}
  int n = 0;          // for {n}
  std::string text;
  bool bad = false;  // for the player
};
struct BountyResult {
  std::string name, label;
  bool hit = false;
  int credits = 0;  // paid, 0 for a miss
  int place = 0;
  bool rival = false, friendly = false;
  float bond_times = 1;  // what that did to the bounty
  float strength = 1;    // how strong they were, against what was expected of the player
};
// What a career race pays, from the game's winnings for it.
struct RaceMoney {
  int finish = 0;  // for finishing
  int target = 0;  // for beating the target
  int rival = 0;   // on top, the target a rival
  int total() const { return finish + target + rival; }
};
struct RaceOutcome;
RaceMoney PayFor(int64_t winnings, const RaceOutcome& out, const SeasonTuning& tuning);

struct RaceOutcome {
  int place = 0, cars = 0, expected = 0;
  int points = 0;
  int standing_before = 0, standing_after = 0;
  std::vector<BountyResult> bounties;  // the target's
  int win_bonus = 0;
  int credits = 0;  // everything together
  std::vector<SeasonChange> changes;
  struct Row {
    std::string label;  // "": the player
    int points = 0, gained = 0;
  };
  std::vector<Row> finish;  // in finishing order
};

// Something a race changed that a driver can bring up in a later one: ai-lines.txt's news.<kind>.
struct SeasonNews {
  std::string kind;
  std::string name;  // whose; "": the player's, for anyone
  int race = 0;
  bool operator==(const SeasonNews&) const = default;
};

// One race in the log.
struct RaceLogEntry {
  int event = 0, race = 0;
  std::vector<std::string> finish;  // names, "" the player
  std::vector<std::string> grid;
  struct Target {
    std::string name;
    bool hit = false;
    int credits = 0;
    bool operator==(const Target&) const = default;
  };
  std::vector<Target> targets;
  struct Modifier {
    std::string name;
    float skill = 1, torque = 1;
    bool operator==(const Modifier&) const = default;
  };
  std::vector<Modifier> modifiers;
  bool operator==(const RaceLogEntry&) const = default;
};

struct StandingRow {
  std::string name;  // "": the player
  const SeasonRacer* racer = nullptr;
  const SeasonDriver* driver = nullptr;  // null: the player
};

class Season {
 public:
  static constexpr int kVersion = 1;
  static constexpr size_t kLogRaces = 20;

  // The file's text; broken lines are skipped. A newer version's file gives readable() false:
  // it is left alone.
  static Season Parse(std::string_view text);
  std::string Serialize() const;
  bool readable() const { return version <= kVersion; }

  // The next race: what every driver gets, with a suggested target picked.
  RacePlan Plan(const std::vector<FieldEntry>& field, const SeasonTuning& tuning, int event,
                int race, int laps, int prize, const PastRaces& past = {}) const;
  // Where the player may finish against `field`: the share of opponents ahead of them in past
  // races (the latest count most), the ratings, and the races against each of these drivers.
  FinishEstimate Estimate(const std::vector<FieldEntry>& field, const PastRaces& past = {}) const;
  // The start order, the front first: `order` is the game's, "" the player. The championship's
  // leader starts on pole; drivers with no points keep the game's order.
  std::vector<std::string> GridOrder(const std::vector<std::string>& order) const;
  // A race's results into the season.
  RaceOutcome Finish(const RacePlan& plan, const std::vector<FinishEntry>& order,
                     const SeasonTuning& tuning);
  // The race was paid: what the target brought.
  void Book(const RaceMoney& money);
  // The player bought upgrades.
  void PlayerUpgraded(int steps);

  std::vector<StandingRow> Standings() const;
  int StandingOf(std::string_view name) const;

  int version = kVersion;
  int races = 0;
  int field_level = 0;
  int momentum = 0;
  int since_upgrade = 0;    // races since the player's last upgrade
  int64_t bounty_bank = 0;  // CR earned from bounties and win bonuses
  SeasonRacer player;
  std::map<int, double> car_pi;  // the player's cars by garage row: PI when last upgraded
  std::map<std::string, SeasonDriver, std::less<>> drivers;
  // What a driver has to say about the last races, the most important; "" for nothing. "": of the
  // player's own run.
  std::string NewsFor(std::string_view name) const;
  void AddNews(const std::string& kind, const std::string& name);
  std::vector<SeasonNews> news;
  std::vector<RaceLogEntry> log;  // the latest last

 private:
  const SeasonDriver* Find(std::string_view name) const;
};

// A driver's upgrade steps ahead of the player, and the skill and torque they give.
void SetGarageGap(DriverPlan& d, int gap, const SeasonTuning& tuning);
// Performance index: the game's raw number (0 to 1, the car's +0x3278) per upgrade step, the
// top of the class a car is in, the number the menus show, and the steps that fit under a cap.
inline constexpr float kPiPerStep = 0.012f;
float ClassCapPi(float pi);
int DisplayPi(float pi);
int StepsUnderCap(float pi, float cap);

// A Quick Race: three drivers at random are the player's rivals and one more is their friend (a
// small field has fewer rivals); the target is one of the rivals until the player picks. Nobody's
// driving changes but by those roles.
RacePlan QuickPlan(const std::vector<FieldEntry>& field, int laps, std::mt19937& random);
// Its result: the place and whether the target was beaten; no points and no credits.
RaceOutcome QuickFinish(const RacePlan& plan, const std::vector<FinishEntry>& order);

// What a level of heat does, as the cards list it.
std::string GrudgeEffect(int heat, const SeasonTuning& tuning);
std::string MomentumEffect(int momentum, const SeasonTuning& tuning);
// "HOT", "EVEN" or "COLD"
std::string_view MomentumLabel(int momentum);
// The last 3 results, -1 to 1.
float FormOf(const std::vector<int>& form);

}  // namespace fm4_static_recomp::aireactions
