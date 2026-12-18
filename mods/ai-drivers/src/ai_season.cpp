// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "ai_season.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <format>
#include <iterator>
#include <numeric>
#include <tuple>
#include <type_traits>

namespace fm4_static_recomp::aireactions {
namespace {

constexpr double kEloK = 16.0;
constexpr size_t kFormRaces = 5;

template <typename T>
T Number(std::string_view text, T fallback = T{}) {
  T value{};
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (error != std::errc{} || end != text.data() + text.size()) {
    return fallback;
  }
  if constexpr (std::is_floating_point_v<T>) {
    return std::isfinite(value) ? value : fallback;
  } else {
    return value;
  }
}

std::vector<std::string_view> Split(std::string_view text, char by) {
  std::vector<std::string_view> out;
  while (true) {
    const size_t at = text.find(by);
    out.push_back(text.substr(0, at));
    if (at == std::string_view::npos) {
      return out;
    }
    text.remove_prefix(at + 1);
  }
}

std::string Join(const std::vector<std::string>& parts, char by) {
  std::string out;
  for (size_t i = 0; i < parts.size(); ++i) {
    if (i) {
      out += by;
    }
    out += parts[i];
  }
  return out;
}

std::string Percent(float share) { return std::format("{:+.1f}%", share * 100); }

// The player in the log's lists.
std::string LogName(const std::string& name) { return name.empty() ? "YOU" : name; }
std::string FromLog(std::string_view name) {
  return name == "YOU" ? std::string() : std::string(name);
}

void ReadRacer(SeasonRacer& racer, std::string_view key, std::string_view value) {
  if (key == "rating") {
    racer.rating = std::clamp(Number(value, 1500.0), 0.0, 5000.0);
  } else if (key == "points") {
    racer.points = std::max(0, Number<int>(value));
  } else if (key == "wins") {
    racer.wins = std::max(0, Number<int>(value));
  } else if (key == "podiums") {
    racer.podiums = std::max(0, Number<int>(value));
  } else if (key == "starts") {
    racer.starts = std::max(0, Number<int>(value));
  } else if (key == "garage") {
    racer.garage = std::clamp(Number<int>(value), 0, 10000);
  } else if (key == "last") {
    racer.last_place = std::max(0, Number<int>(value));
  } else if (key == "form" && !value.empty()) {
    for (const std::string_view part : Split(value, ',')) {
      racer.form.push_back(std::clamp(Number<int>(part), -64, 64));
    }
    if (racer.form.size() > kFormRaces) {
      racer.form.erase(racer.form.begin(), racer.form.end() - kFormRaces);
    }
  }
}

std::string WriteRacer(const SeasonRacer& racer) {
  std::vector<std::string> form;
  for (const int places : racer.form) {
    form.push_back(std::to_string(places));
  }
  return std::format(
      "rating={:.2f}|points={}|wins={}|podiums={}|starts={}|garage={}|last={}|form={}",
      racer.rating, racer.points, racer.wins, racer.podiums, racer.starts, racer.garage,
      racer.last_place, Join(form, ','));
}

void Race(SeasonRacer& racer, int place, int expected) {
  ++racer.starts;
  racer.points += PointsFor(place);
  racer.wins += place == 1;
  racer.podiums += place <= 3;
  racer.last_place = place;
  racer.form.push_back(expected - place);
  if (racer.form.size() > kFormRaces) {
    racer.form.erase(racer.form.begin());
  }
}

int RoundCredits(double amount) { return int(std::lround(std::max(0.0, amount) / 10.0)) * 10; }

}  // namespace

int PointsFor(int place) {
  static constexpr int kPoints[] = {25, 18, 15, 12, 10, 8, 6, 4, 2, 1};
  return place >= 1 && place <= int(std::size(kPoints)) ? kPoints[place - 1] : 0;
}

std::string Ordinal(int n) {
  const int tens = n % 100;
  const char* suffix = "th";
  if (tens < 11 || tens > 13) {
    suffix = n % 10 == 1 ? "st" : n % 10 == 2 ? "nd" : n % 10 == 3 ? "rd" : "th";
  }
  return std::to_string(n) + suffix;
}

std::string Credits(int64_t amount) {
  std::string digits = std::to_string(amount < 0 ? -amount : amount);
  for (int at = int(digits.size()) - 3; at > 0; at -= 3) {
    digits.insert(size_t(at), ",");
  }
  return (amount < 0 ? "-" : "") + digits + " CR";
}

std::string_view MomentumLabel(int momentum) {
  return momentum > 0 ? "HOT" : momentum < 0 ? "COLD" : "EVEN";
}

float FormOf(const std::vector<int>& form) {
  if (form.empty()) {
    return 0.0f;
  }
  const size_t count = std::min<size_t>(3, form.size());
  const int sum = std::accumulate(form.end() - ptrdiff_t(count), form.end(), 0);
  // Three places better or worse than expected, on average, is all the way.
  return std::clamp(float(sum) / float(count) / 3.0f, -1.0f, 1.0f);
}

std::string GrudgeEffect(int heat, const SeasonTuning& t) {
  if (heat <= 0) {
    return "no effect";
  }
  return std::format("aggression +{:.2g}, room -{:.2g} m, catch-up x{:.2f}, skill {}",
                     t.grudge_aggression * heat, t.grudge_room * heat,
                     std::pow(t.grudge_catch_up, float(heat)), Percent(t.grudge_skill * heat));
}

std::string MomentumEffect(int momentum, const SeasonTuning& t) {
  if (momentum == 0) {
    return "no effect";
  }
  if (momentum > 0) {
    return std::format("field {} skill{}", Percent(t.momentum_up * momentum),
                       momentum >= 2 ? ", no easing off when you're far back" : "");
  }
  return std::format("field {} skill, cars ahead ease off sooner",
                     Percent(t.momentum_down * momentum));
}

// --- The plan ---

const DriverPlan* RacePlan::Find(std::string_view name) const {
  const auto it = std::ranges::find(drivers, name, &DriverPlan::name);
  return it == drivers.end() ? nullptr : &*it;
}

const DriverPlan* RacePlan::Target() const {
  const auto it = std::ranges::find(drivers, true, &DriverPlan::target);
  return it == drivers.end() ? nullptr : &*it;
}

bool RacePlan::PickTarget(size_t driver) {
  if (driver >= drivers.size() || drivers[driver].target) {
    return false;
  }
  for (size_t i = 0; i < drivers.size(); ++i) {
    drivers[i].target = i == driver;
  }
  return true;
}

void SetGarageGap(DriverPlan& d, int gap, const SeasonTuning& t) {
  d.garage_gap = std::max(0, gap);
  d.upgrades = t.garage_skill * float(d.garage_gap);
  d.skill_uncapped = (1 + d.learning) * (1 + d.studied) * (1 + d.momentum) * (1 + d.hot) *
                     (1 + d.grudge) * (1 + d.upgrades);
  d.skill_capped = d.skill_uncapped > t.skill_cap + 1e-5f;
  d.skill = std::min(d.skill_uncapped, t.skill_cap);
  const float torque = 1 + t.garage_torque * float(d.garage_gap);
  d.torque_capped = torque > t.torque_cap + 1e-5f;
  d.torque = std::min(torque, t.torque_cap);
}

float ClassCapPi(float pi) {
  // CarClasses.MaxPerformanceIndex, F to R1, then U.
  static constexpr float kCaps[] = {0.157f, 0.2224f, 0.282493f, 0.347f, 0.4177f,
                                    0.53f,  0.6233f,  0.7245f,   0.796f, 0.938f};
  for (const float cap : kCaps) {
    if (pi <= cap + 1e-5f) {
      return cap;
    }
  }
  return 1.0f;
}

int DisplayPi(float pi) {
  // The class boundaries as raw and shown numbers (CarClasses), shown linearly between them.
  static constexpr std::pair<float, float> kPoints[] = {
      {0.0f, 100.0f},     {0.157f, 200.0f},   {0.2224f, 275.0f}, {0.282493f, 350.0f},
      {0.347f, 425.0f},   {0.4177f, 500.0f},  {0.53f, 600.0f},   {0.6233f, 700.0f},
      {0.7245f, 800.0f},  {0.796f, 875.0f},   {0.938f, 998.0f},  {1.0f, 999.0f}};
  if (pi <= 0) {
    return 100;
  }
  for (size_t i = 1; i < std::size(kPoints); ++i) {
    const auto [x1, y1] = kPoints[i];
    if (pi <= x1) {
      const auto [x0, y0] = kPoints[i - 1];
      return int(std::lround(y0 + (y1 - y0) * (pi - x0) / (x1 - x0)));
    }
  }
  return 999;
}

int StepsUnderCap(float pi, float cap) {
  if (pi <= 0 || cap <= pi) {
    return 0;
  }
  return int(std::floor((cap - pi) / kPiPerStep + 1e-4f));
}

RacePlan QuickPlan(const std::vector<FieldEntry>& field, int laps, std::mt19937& random) {
  RacePlan plan;
  plan.quick = true;
  plan.laps = laps;
  plan.cars = int(field.size()) + 1;
  for (const FieldEntry& entry : field) {
    DriverPlan d;
    d.name = entry.name;
    d.label = entry.label.empty() ? entry.name : entry.label;
    d.id = entry.id;
    plan.drivers.push_back(std::move(d));
  }
  std::vector<size_t> drawn(field.size());
  std::iota(drawn.begin(), drawn.end(), size_t(0));
  std::shuffle(drawn.begin(), drawn.end(), random);
  // Two opponents or more: the last one drawn is the friend.
  if (drawn.size() >= 2) {
    plan.drivers[drawn.back()].friendly = true;
    drawn.pop_back();
  }
  for (size_t i = 0; i < drawn.size() && i < size_t(kQuickRivals); ++i) {
    plan.drivers[drawn[i]].rival = true;
  }
  return plan;
}

RaceOutcome QuickFinish(const RacePlan& plan, const std::vector<FinishEntry>& order) {
  RaceOutcome out;
  out.cars = int(order.size());
  const auto place = [&](std::string_view name) {
    return int(std::ranges::find(order, name, &FinishEntry::name) - order.begin()) + 1;
  };
  out.place = place("");
  out.expected = plan.player_expected;
  for (const DriverPlan& d : plan.drivers) {
    if (d.target) {
      const int at = place(d.name);
      out.bounties.push_back({d.name, d.label, out.place < at, 0, at, d.rival, d.friendly});
    }
  }
  return out;
}

const SeasonDriver* Season::Find(std::string_view name) const {
  const auto it = drivers.find(name);
  return it == drivers.end() ? nullptr : &it->second;
}

FinishEstimate Season::Estimate(const std::vector<FieldEntry>& field, const PastRaces& past) const {
  // The share of opponents who finish ahead of the player, whoever they are: half a race of
  // "the middle" to start with, the season's log, and the races from before it.
  double weight = 0.5, share = 0.25, recent = 1.0;
  std::map<std::string, std::pair<int, int>, std::less<>> met;  // the log's: beaten, lost to
  for (auto race = log.rbegin(); race != log.rend(); ++race) {
    const auto player_at = std::ranges::find(race->finish, "");
    if (player_at == race->finish.end() || race->finish.size() < 2) {
      continue;
    }
    share += recent * double(player_at - race->finish.begin()) / double(race->finish.size() - 1);
    weight += recent;
    recent *= 0.85;
    for (auto car = race->finish.begin(); car != race->finish.end(); ++car) {
      if (car != player_at) {
        ++(car > player_at ? met[*car].first : met[*car].second);
      }
    }
  }
  if (const int older = past.races - races; older > 0) {
    const double counts = 0.5 * std::min(older, 4);
    share += counts * std::clamp(past.behind, 0.0, 1.0);
    weight += counts;
  }
  const double behind = std::clamp(share / weight, 0.02, 0.98);
  double usual = 1500;  // the drivers' average rating
  if (!drivers.empty()) {
    usual = 0;
    for (const auto& [name, driver] : drivers) {
      usual += driver.rating / double(drivers.size());
    }
  }
  const double by_place = std::log(behind / (1 - behind));
  const double per_point = std::log(10.0) / 400.0;
  double place = 1, variance = 0;
  for (const FieldEntry& entry : field) {
    const SeasonDriver* driver = Find(entry.name);
    const double rating = driver ? driver->rating : 1500.0;
    // As likely as by results and as likely as by ratings, half each once there are ratings.
    double odds = by_place + (rating - usual) * per_point;
    if (races > 0) {
      odds = 0.5 * (odds + (rating - player.rating) * per_point);
    }
    double beaten = entry.beaten, lost = entry.lost;
    if (const auto it = met.find(entry.name);
        it != met.end() && it->second.first + it->second.second > beaten + lost) {
      beaten = it->second.first;
      lost = it->second.second;
    }
    if (const double meetings = beaten + lost; meetings > 8) {
      beaten *= 8 / meetings;
      lost *= 8 / meetings;
    }
    const double ahead = (2 / (1 + std::exp(-odds)) + lost) / (2 + beaten + lost);
    place += ahead;
    variance += ahead * (1 - ahead);
  }
  const int cars = int(field.size()) + 1;
  FinishEstimate out;
  out.races = std::max(races, past.races);
  // Half places go to the better one.
  out.place = std::clamp(int(std::ceil(place - 0.5)), 1, cars);
  const double reach = 0.8 * std::sqrt(variance) * (1 + 1 / std::sqrt(1.0 + out.races));
  out.low = std::clamp(int(std::lround(place - reach)), 1, out.place);
  out.high = std::clamp(int(std::lround(place + reach)), out.place, cars);
  return out;
}

RacePlan Season::Plan(const std::vector<FieldEntry>& field, const SeasonTuning& t, int event,
                      int race, int laps, int prize, const PastRaces& past) const {
  RacePlan plan;
  plan.event = event;
  plan.race = race;
  plan.laps = laps;
  plan.prize = prize;
  plan.base_bounty = RoundCredits(prize * double(t.bounty_share));
  plan.field_level = std::clamp(field_level, 0, std::max(0, t.field_levels));
  plan.field_skill = t.field_skill * float(plan.field_level);
  plan.momentum = std::clamp(momentum, -kMaxMomentum, kMaxMomentum);
  plan.momentum_skill =
      float(plan.momentum) * (plan.momentum > 0 ? t.momentum_up : t.momentum_down);
  plan.player_points = player.points;
  plan.player_garage = player.garage;
  plan.player_rating = player.rating;
  plan.player_standing = StandingOf("");
  plan.cars = int(field.size()) + 1;

  // Expected places: the player's from their past races, the others round it by rating, equals
  // in the game's order.
  std::vector<size_t> by_rating(field.size());
  std::iota(by_rating.begin(), by_rating.end(), size_t(0));
  const auto rating = [&](size_t i) {
    const SeasonDriver* driver = Find(field[i].name);
    return driver ? driver->rating : 1500.0;
  };
  std::ranges::stable_sort(by_rating, [&](size_t a, size_t b) { return rating(a) > rating(b); });
  plan.estimate = Estimate(field, past);
  plan.player_expected = plan.estimate.place;

  for (size_t i = 0; i < field.size(); ++i) {
    static const SeasonDriver kNew;
    const SeasonDriver* found = Find(field[i].name);
    const SeasonDriver& driver = found ? *found : kNew;
    DriverPlan d;
    d.name = field[i].name;
    d.label = field[i].label.empty() ? field[i].name : field[i].label;
    d.id = field[i].id;
    d.rival = field[i].rival;
    d.friendly = field[i].friendly && !field[i].rival;
    d.rating = driver.rating;
    d.points = driver.points;
    d.form = driver.form;
    d.heat = std::clamp(driver.heat, 0, kMaxHeat);
    d.garage = driver.garage;
    d.garage_gap = std::max(0, driver.garage - player.garage);
    const int place = int(std::ranges::find(by_rating, i) - by_rating.begin()) + 1;
    d.expected = place + (place >= plan.player_expected ? 1 : 0);

    d.learning = plan.field_skill;
    d.studied = std::clamp(driver.studied, 0.0f, t.studied_cap);
    d.momentum = plan.momentum_skill;
    d.hot = FormOf(driver.form) * t.form_skill;
    d.grudge = t.grudge_skill * float(d.heat);
    SetGarageGap(d, d.garage_gap, t);
    d.aggression = t.grudge_aggression * float(d.heat);
    d.room = t.grudge_room * float(d.heat);
    d.catch_up = std::pow(t.grudge_catch_up, float(d.heat));

    const double ahead = plan.player_expected - d.expected;  // places they should finish ahead
    // Each place they should finish ahead of the player is worth 12 % more, each one behind 12 % less:
    // around the usual pay over a field, and no more than 1.6 times it.
    d.bounty_strength = float(std::clamp(1.0 + 0.12 * ahead, double(t.bounty_floor), 1.6));
    d.bounty_grudge = 1 + t.bounty_grudge * float(d.heat);
    d.bounty_bond = d.rival ? t.bounty_rival : d.friendly ? t.bounty_friend : 1.0f;
    d.bounty_times = d.bounty_strength * d.bounty_grudge * d.bounty_bond;
    // What beating them from 3rd adds to finishing: the rest of the usual pay.
    const double usual = prize * double(t.usual_winnings);
    d.bounty = RoundCredits(usual * (1.0 - t.finish_share) * double(d.bounty_strength) *
                                (d.friendly ? double(t.friend_pay) : 1.0) +
                            (d.rival ? usual * t.rival_bonus : 0.0));
    plan.drivers.push_back(std::move(d));
  }

  return plan;
}

std::vector<std::string> Season::GridOrder(const std::vector<std::string>& order) const {
  struct Slot {
    std::string name;
    int points = 0, last = 0;
  };
  std::vector<Slot> slots;
  for (const std::string& name : order) {
    const SeasonRacer* racer = name.empty() ? &player : Find(name);
    slots.push_back({name, racer ? racer->points : 0, racer ? racer->last_place : 0});
  }
  std::ranges::stable_sort(slots, [](const Slot& a, const Slot& b) {
    if (a.points != b.points) {
      return a.points > b.points;
    }
    // Level on points: the better last result starts further forward. No points: the game's order.
    return a.points > 0 && a.last > 0 && (b.last == 0 || a.last < b.last);
  });
  std::vector<std::string> out;
  for (Slot& slot : slots) {
    out.push_back(std::move(slot.name));
  }
  return out;
}

std::vector<StandingRow> Season::Standings() const {
  std::vector<StandingRow> rows{{"", &player, nullptr}};
  for (const auto& [name, driver] : drivers) {
    rows.push_back({name, &driver, &driver});
  }
  std::ranges::stable_sort(rows, [](const StandingRow& a, const StandingRow& b) {
    return std::make_tuple(a.racer->points, a.racer->wins, a.racer->podiums, a.racer->rating) >
           std::make_tuple(b.racer->points, b.racer->wins, b.racer->podiums, b.racer->rating);
  });
  return rows;
}

int Season::StandingOf(std::string_view name) const {
  const auto rows = Standings();
  const auto it = std::ranges::find(rows, name, &StandingRow::name);
  return it == rows.end() ? 0 : int(it - rows.begin()) + 1;
}

RaceMoney PayFor(int64_t winnings, const RaceOutcome& out, const SeasonTuning& t) {
  RaceMoney money;
  const double usual = double(std::max<int64_t>(0, winnings));
  money.finish = RoundCredits(usual * t.finish_share);
  if (out.bounties.empty() || !out.bounties.front().hit) {
    return money;
  }
  const BountyResult& target = out.bounties.front();
  const double times = out.place == 1 ? t.first_pay : out.place == 2 ? t.second_pay : 1.0f;
  double rest = std::max(0.0, usual * times - money.finish);
  // A stronger target pays more, a weaker one less.
  rest *= std::clamp(double(target.strength), double(t.bounty_floor), 1.6);
  if (target.friendly) {
    rest *= t.friend_pay;
  }
  money.target = RoundCredits(rest);
  money.rival = target.rival ? RoundCredits(usual * t.rival_bonus) : 0;
  return money;
}

void Season::Book(const RaceMoney& money) {
  bounty_bank += money.target + money.rival;
  if (!log.empty() && !log.back().targets.empty()) {
    log.back().targets.front().credits = money.target + money.rival;
  }
}

void Season::PlayerUpgraded(int steps) {
  if (steps > 0) {
    player.garage += steps;
    since_upgrade = 0;
  }
}

// --- The news ---

std::string Season::NewsFor(std::string_view name) const {
  // The most important first.
  static constexpr std::string_view kKinds[] = {
      "rival", "friend", "over", "unfriend", "grudge", "beaten", "survived",
      "upgrade", "cooled", "studied", "hot", "cold"};
  for (const std::string_view kind : kKinds) {
    for (const SeasonNews& item : news) {
      if (item.kind == kind && item.name == name) {
        return item.kind;
      }
    }
  }
  return {};
}

void Season::AddNews(const std::string& kind, const std::string& name) {
  news.push_back({kind, name, races});
}

// --- The finish ---

RaceOutcome Season::Finish(const RacePlan& plan, const std::vector<FinishEntry>& order,
                           const SeasonTuning& t) {
  RaceOutcome out;
  out.cars = int(order.size());
  out.expected = plan.player_expected;
  out.standing_before = StandingOf("");
  std::map<std::string, int, std::less<>> places;
  for (size_t i = 0; i < order.size(); ++i) {
    places[order[i].name] = int(i) + 1;
  }
  const auto player_at = places.find("");
  if (player_at == places.end()) {
    return out;
  }
  out.place = player_at->second;
  out.points = PointsFor(out.place);
  const auto label = [&](const std::string& name) {
    const DriverPlan* d = plan.Find(name);
    return d ? d->label : name;
  };
  for (const FinishEntry& entry : order) {
    out.finish.push_back({entry.name.empty() ? std::string() : label(entry.name), 0,
                          PointsFor(places[entry.name])});
  }

  // The bounty, at the value the briefing showed.
  for (const DriverPlan& d : plan.drivers) {
    if (!d.target) {
      continue;
    }
    const auto at = places.find(d.name);
    BountyResult bounty{d.name, d.label, false, 0, at == places.end() ? 0 : at->second,
                        d.rival, d.friendly, d.bounty_bond, d.bounty_strength};
    bounty.hit = at != places.end() && out.place < at->second;
    out.bounties.push_back(std::move(bounty));
  }
  // Ratings: every pair, from the ratings before the race.
  std::vector<double> before, after;
  for (const FinishEntry& entry : order) {
    before.push_back(entry.name.empty() ? player.rating : drivers[entry.name].rating);
  }
  for (size_t i = 0; i < order.size(); ++i) {
    double rating = before[i];
    for (size_t j = 0; j < order.size(); ++j) {
      if (i != j) {
        const double expected = 1.0 / (1.0 + std::pow(10.0, (before[j] - before[i]) / 400.0));
        rating += kEloK * ((i < j ? 1.0 : 0.0) - expected);
      }
    }
    after.push_back(rating);
  }

  ++races;
  // The drivers of this race had their chance to bring the last news up; the others' gets old.
  std::erase_if(news, [&](const SeasonNews& item) {
    return places.contains(item.name) || races - item.race > 3;
  });
  for (const BountyResult& bounty : out.bounties) {
    AddNews(bounty.hit ? "beaten" : "survived", bounty.name);
  }
  // The player's momentum, against what was expected of them.
  const int better = plan.player_expected - out.place;
  const int momentum_before = momentum;
  if (better >= 2) {
    momentum = std::min(kMaxMomentum, momentum + 1);
  } else if (better <= -2) {
    momentum = std::max(-kMaxMomentum, momentum - 1);
  } else {
    momentum -= (momentum > 0) - (momentum < 0);
  }
  if (momentum != momentum_before) {
    const std::string why =
        std::abs(better) < 2
            ? std::string("a result close to expectations")
            : std::format("{} places {} than expected", std::abs(better),
                          better > 0 ? "better" : "worse");
    out.changes.push_back(
        {std::abs(better) < 2 ? "momentum.settle" : better > 0 ? "momentum.up" : "momentum.down",
         "", std::abs(better),
         std::format("Momentum {:+d} to {:+d} ({}): {}", momentum_before, momentum, why,
                     MomentumEffect(momentum, t)),
         momentum > momentum_before});
  }
  if (momentum != 0) {
    AddNews(momentum > 0 ? "hot" : "cold", "");
  }

  // Each driver.
  for (size_t i = 0; i < order.size(); ++i) {
    const FinishEntry& entry = order[i];
    const int place = int(i) + 1;
    if (entry.name.empty()) {
      player.rating = after[i];
      Race(player, place, plan.player_expected);
      continue;
    }
    SeasonDriver& driver = drivers[entry.name];
    const DriverPlan* d = plan.Find(entry.name);
    driver.rating = after[i];
    Race(driver, place, d ? d->expected : place);
    if (d && d->id) {
      driver.id = d->id;
    }
    // The grudge.
    const bool player_beat = out.place < place;
    const bool one_ahead = place + 1 == out.place;
    const bool close_ahead = place < out.place && -entry.gap < 1.0;
    int change = 0;
    std::string why;
    if (one_ahead || close_ahead) {
      ++change;
      why = -entry.gap < 1.0 ? std::format("finished {:.1f} s ahead of you", std::max(0.0, -entry.gap))
                             : std::string("finished one place ahead of you");
    }
    if (entry.wrongs > 0) {
      ++change;
      why += (why.empty() ? "" : ", ") +
             (entry.wrongs == 1 ? std::string("you hit them or passed dirty")
                                : std::format("{} hits or dirty passes by you", entry.wrongs));
    }
    if (player_beat) {
      --change;
      why += std::string(why.empty() ? "" : ", but ") + "you beat them";
    }
    const int heat = driver.heat;
    driver.heat = std::clamp(heat + std::clamp(change, -1, 1), 0, kMaxHeat);
    driver.untouched = change != 0 ? 0 : driver.untouched + 1;
    if (driver.heat != heat) {
      AddNews(driver.heat > heat ? "grudge" : "cooled", entry.name);
      out.changes.push_back({driver.heat > heat ? "grudge.up" : "grudge.down", label(entry.name),
                             driver.heat,
                             std::format("{} grudge {} to {} ({}): {}", label(entry.name), heat,
                                         driver.heat, why, GrudgeEffect(driver.heat, t)),
                             driver.heat > heat});
    }
    // What they learned from a loss to the player.
    if (player_beat && driver.studied < t.studied_cap) {
      const float studied = driver.studied;
      driver.studied = std::min(t.studied_cap, driver.studied + t.studied_step);
      AddNews("studied", entry.name);
      out.changes.push_back({"studied", label(entry.name), 0,
                             std::format("{} studied you: skill {} to {}", label(entry.name),
                                         Percent(studied), Percent(driver.studied)),
                             true});
    }
  }

  // Everyone else: grudges cool and lessons fade.
  for (auto& [name, driver] : drivers) {
    if (!places.contains(name)) {
      driver.studied *= 1.0f - std::clamp(t.studied_fade, 0.0f, 1.0f);
      if (driver.studied < 0.0005f) {
        driver.studied = 0;
      }
      ++driver.untouched;
    }
    if (driver.heat > 0 && driver.untouched >= 3) {
      --driver.heat;
      driver.untouched = 0;
      out.changes.push_back({"grudge.fade", label(name), driver.heat,
                             std::format("{} grudge {} to {} (3 races without trouble): {}",
                                         label(name), driver.heat + 1, driver.heat,
                                         GrudgeEffect(driver.heat, t)),
                             false});
    }
  }

  // The whole field learns.
  if (field_level < t.field_levels) {
    ++field_level;
    out.changes.push_back({"field.up", "", field_level,
                           std::format("Field level {} to {}: every driver {} skill (now {})",
                                       field_level - 1, field_level, Percent(t.field_skill),
                                       Percent(t.field_skill * float(field_level))),
                           true});
  }

  // The garages: each team at its own pace, and the strongest pulling ahead of a player who
  // has stopped upgrading.
  ++since_upgrade;
  std::map<std::string, int, std::less<>> upgraded;
  for (const FinishEntry& entry : order) {
    if (!entry.name.empty() && t.garage_races > 0 &&
        drivers[entry.name].starts % t.garage_races == 0) {
      ++drivers[entry.name].garage;
      ++upgraded[entry.name];
    }
  }
  bool pulling = false;
  if (since_upgrade >= t.garage_patience) {
    std::vector<std::pair<double, std::string>> strongest;
    for (const FinishEntry& entry : order) {
      if (!entry.name.empty()) {
        strongest.emplace_back(-drivers[entry.name].rating, entry.name);
      }
    }
    std::ranges::sort(strongest);
    strongest.resize(std::min<size_t>(3, strongest.size()));
    for (const auto& [rating, name] : strongest) {
      if (drivers[name].garage < player.garage + t.garage_lead) {
        ++drivers[name].garage;
        ++upgraded[name];
        pulling = true;
      }
    }
  }
  for (const auto& [name, steps] : upgraded) {
    AddNews("upgrade", name);
    const int garage = drivers[name].garage;
    const int gap = std::max(0, garage - player.garage);
    out.changes.push_back(
        {"garage.up", label(name), garage,
         std::format("{} garage +{} (you +{}): {}", label(name), garage, player.garage,
                     gap ? std::format("{} torque, {} skill", Percent(t.garage_torque * gap),
                                       Percent(t.garage_skill * gap))
                         : std::string("no gain on you")),
         gap > 0});
  }
  if (pulling) {
    out.changes.push_back({"garage.ahead", "", since_upgrade,
                           std::format("No upgrade from you in {} races: the 3 strongest gain a "
                                       "step a race until they lead you by {}",
                                       since_upgrade, t.garage_lead),
                           true});
  }

  for (size_t i = 0; i < order.size(); ++i) {
    out.finish[i].points = order[i].name.empty() ? player.points : drivers[order[i].name].points;
  }
  out.standing_after = StandingOf("");

  // The log.
  RaceLogEntry entry;
  entry.event = plan.event;
  entry.race = plan.race;
  for (const FinishEntry& car : order) {
    entry.finish.push_back(car.name);
  }
  if (plan.player_grid > 0) {
    std::vector<std::pair<int, std::string>> grid{{plan.player_grid, ""}};
    for (const DriverPlan& d : plan.drivers) {
      grid.emplace_back(d.grid, d.name);
    }
    std::ranges::sort(grid);
    for (auto& [place, name] : grid) {
      entry.grid.push_back(std::move(name));
    }
  }
  for (const BountyResult& bounty : out.bounties) {
    entry.targets.push_back({bounty.name, bounty.hit, bounty.credits});
  }
  for (const DriverPlan& d : plan.drivers) {
    entry.modifiers.push_back({d.name, d.skill, d.torque});
  }
  log.push_back(std::move(entry));
  if (log.size() > kLogRaces) {
    log.erase(log.begin(), log.end() - kLogRaces);
  }
  return out;
}

// --- The file ---

std::string Season::Serialize() const {
  std::string out =
      "# The career season of the AI drivers mod: written after each career race.\n";
  out += std::format("version|{}\n", kVersion);
  out += std::format("season|races={}|field_level={}|momentum={}|since_upgrade={}|bounty_bank={}\n",
                     races, field_level, momentum, since_upgrade, bounty_bank);
  out += "player|" + WriteRacer(player) + "\n";
  for (const auto& [id, pi] : car_pi) {
    out += std::format("car|id={}|pi={:.4f}\n", id, pi);
  }
  for (const auto& [name, driver] : drivers) {
    out += std::format("driver|name={}|id={}|{}|heat={}|untouched={}|studied={:.4f}\n", name,
                       driver.id, WriteRacer(driver), driver.heat, driver.untouched,
                       driver.studied);
  }
  for (const SeasonNews& item : news) {
    out += std::format("news|kind={}|name={}|race={}\n", item.kind, item.name, item.race);
  }
  for (const RaceLogEntry& race : log) {
    const auto names = [](const std::vector<std::string>& list) {
      std::vector<std::string> written;
      for (const std::string& name : list) {
        written.push_back(LogName(name));
      }
      return Join(written, ',');
    };
    std::vector<std::string> targets, modifiers;
    for (const auto& target : race.targets) {
      targets.push_back(std::format("{}:{}:{}", target.name, target.hit ? 1 : 0, target.credits));
    }
    for (const auto& modifier : race.modifiers) {
      modifiers.push_back(
          std::format("{}:{:.4f}:{:.3f}", modifier.name, modifier.skill, modifier.torque));
    }
    out += std::format("race|event={}|race={}|finish={}|grid={}|targets={}|modifiers={}\n",
                       race.event, race.race, names(race.finish), names(race.grid),
                       Join(targets, ','), Join(modifiers, ','));
  }
  return out;
}

Season Season::Parse(std::string_view text) {
  Season season;
  while (!text.empty()) {
    const size_t end = text.find('\n');
    std::string_view line = text.substr(0, end);
    text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
    if (!line.empty() && line.back() == '\r') {
      line.remove_suffix(1);
    }
    if (line.empty() || line.front() == '#') {
      continue;
    }
    const std::vector<std::string_view> parts = Split(line, '|');
    if (parts[0] == "version" && parts.size() > 1) {
      season.version = Number<int>(parts[1], kVersion);
      continue;
    }
    std::vector<std::pair<std::string_view, std::string_view>> fields;
    for (size_t i = 1; i < parts.size(); ++i) {
      if (const size_t at = parts[i].find('='); at != std::string_view::npos) {
        fields.emplace_back(parts[i].substr(0, at), parts[i].substr(at + 1));
      }
    }
    if (parts[0] == "season") {
      for (const auto& [key, value] : fields) {
        if (key == "races") {
          season.races = std::max(0, Number<int>(value));
        } else if (key == "field_level") {
          season.field_level = std::clamp(Number<int>(value), 0, 1000);
        } else if (key == "momentum") {
          season.momentum = std::clamp(Number<int>(value), -kMaxMomentum, kMaxMomentum);
        } else if (key == "since_upgrade") {
          season.since_upgrade = std::max(0, Number<int>(value));
        } else if (key == "bounty_bank") {
          season.bounty_bank = std::max<int64_t>(0, Number<int64_t>(value));
        }
      }
    } else if (parts[0] == "player") {
      season.player = SeasonRacer{};
      for (const auto& [key, value] : fields) {
        ReadRacer(season.player, key, value);
      }
    } else if (parts[0] == "car") {
      int id = 0;
      float pi = 0;
      for (const auto& [key, value] : fields) {
        if (key == "id") {
          id = Number<int>(value);
        } else if (key == "pi") {
          pi = Number<float>(value);
        }
      }
      if (id > 0 && pi > 0 && pi < 10) {
        season.car_pi[id] = pi;
      }
    } else if (parts[0] == "driver") {
      std::string name;
      SeasonDriver driver;
      for (const auto& [key, value] : fields) {
        if (key == "name") {
          name = value;
        } else if (key == "id") {
          driver.id = Number<int>(value);
        } else if (key == "heat") {
          driver.heat = std::clamp(Number<int>(value), 0, kMaxHeat);
        } else if (key == "untouched") {
          driver.untouched = std::max(0, Number<int>(value));
        } else if (key == "studied") {
          driver.studied = std::clamp(Number<float>(value), 0.0f, 1.0f);
        } else {
          ReadRacer(driver, key, value);
        }
      }
      if (!name.empty()) {
        season.drivers[name] = std::move(driver);
      }
    } else if (parts[0] == "news") {
      SeasonNews item;
      for (const auto& [key, value] : fields) {
        if (key == "kind") {
          item.kind = value;
        } else if (key == "name") {
          item.name = value;
        } else if (key == "race") {
          item.race = Number<int>(value);
        }
      }
      if (!item.kind.empty()) {
        season.news.push_back(std::move(item));
      }
    } else if (parts[0] == "race") {
      RaceLogEntry race;
      for (const auto& [key, value] : fields) {
        if (value.empty()) {
          continue;
        }
        if (key == "event") {
          race.event = Number<int>(value);
        } else if (key == "race") {
          race.race = Number<int>(value);
        } else if (key == "finish" || key == "grid") {
          for (const std::string_view name : Split(value, ',')) {
            (key == "finish" ? race.finish : race.grid).push_back(FromLog(name));
          }
        } else if (key == "targets" || key == "modifiers") {
          for (const std::string_view item : Split(value, ',')) {
            const auto bits = Split(item, ':');
            if (bits.size() != 3) {
              continue;
            }
            if (key == "targets") {
              race.targets.push_back({std::string(bits[0]), bits[1] == "1", Number<int>(bits[2])});
            } else {
              race.modifiers.push_back(
                  {std::string(bits[0]), Number(bits[1], 1.0f), Number(bits[2], 1.0f)});
            }
          }
        }
      }
      season.log.push_back(std::move(race));
    }
  }
  if (season.log.size() > kLogRaces) {
    season.log.erase(season.log.begin(), season.log.end() - kLogRaces);
  }
  return season;
}

}  // namespace fm4_static_recomp::aireactions
