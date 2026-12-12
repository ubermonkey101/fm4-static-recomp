// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "ai_career.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <sstream>
#include <utility>

#include <imgui.h>
#include <rex/cvar.h>
#include <rex/logging.h>

#include "ai_lines.h"
#include "ai_names.h"
#include "ai_reactions.h"
#include "ai_reactions_logic.h"
#include "fm4_career_lines.h"

REXCVAR_DEFINE_BOOL(fm4_ai_career, true, "Forza Motorsport 4",
                    "AI drivers, career season (Rev 1): the career is one long season against "
                    "named drivers who hold grudges, learn and upgrade; bounties on rivals pay "
                    "real credits. Needs the AI drivers mod with its driving changes");
REXCVAR_DEFINE_BOOL(fm4_ai_quick_race, true, "Forza Motorsport 4",
                    "AI drivers, Quick Race (Rev 1): a briefing with three rivals and one friend, "
                    "picked at random, and one target to beat; nothing is kept and nothing is paid");
REXCVAR_DEFINE_BOOL(fm4_ai_career_grid, true, "Forza Motorsport 4",
                    "Career season: the grid is the championship upside down (the leader starts "
                    "last, the player included)");
REXCVAR_DEFINE_BOOL(fm4_ai_career_cards, true, "Forza Motorsport 4",
                    "Career season: show the briefing before a race and the results card after "
                    "it; without them the suggested target is used");

// The season's numbers (SeasonTuning), each also a slider in the F3 CAREER section.
#define FM4_SEASON_NUMBER(name, value, text) \
  REXCVAR_DEFINE_DOUBLE(fm4_ai_season_##name, value, "Forza Motorsport 4", "Career season: " text)
FM4_SEASON_NUMBER(grudge_aggression, 0.1, "aggression added per grudge level");
FM4_SEASON_NUMBER(grudge_room, 0.1, "metres of room taken away per grudge level");
FM4_SEASON_NUMBER(grudge_catch_up, 1.15, "catch-up boost factor per grudge level");
FM4_SEASON_NUMBER(grudge_skill, 1.0, "skill per grudge level, in percent");
FM4_SEASON_NUMBER(field_levels, 30, "the highest field level (one per career race)");
FM4_SEASON_NUMBER(field_skill, 0.3, "skill of every driver per field level, in percent");
FM4_SEASON_NUMBER(studied_step, 0.5, "skill a driver gains by losing to the player, in percent");
FM4_SEASON_NUMBER(studied_cap, 4.0, "the most a driver gains that way, in percent");
FM4_SEASON_NUMBER(studied_fade, 20.0, "how much of that fades per race apart, in percent");
FM4_SEASON_NUMBER(momentum_up, 1.5, "field skill per step of momentum above 0, in percent");
FM4_SEASON_NUMBER(momentum_down, 1.0, "field skill lost per step below 0, in percent");
FM4_SEASON_NUMBER(form_skill, 1.0, "skill of a driver on top form, in percent");
FM4_SEASON_NUMBER(garage_races, 4, "a team upgrades every this many races");
FM4_SEASON_NUMBER(garage_patience, 3, "races without a player upgrade before rivals pull ahead");
FM4_SEASON_NUMBER(garage_lead, 4, "upgrade steps rivals pull ahead by");
FM4_SEASON_NUMBER(garage_torque, 4.0, "torque per upgrade step ahead of the player, in percent");
FM4_SEASON_NUMBER(garage_skill, 0.5, "skill per upgrade step ahead of the player, in percent");
FM4_SEASON_NUMBER(bounty_share, 10.0, "the base bounty, in percent of first prize");
FM4_SEASON_NUMBER(bounty_floor, 0.5, "the smallest bounty, times the base");
FM4_SEASON_NUMBER(bounty_most, 10.0, "the largest bounty before a grudge, times the base");
FM4_SEASON_NUMBER(bounty_grudge, 25.0, "bounty per grudge level, in percent");
FM4_SEASON_NUMBER(bounty_rival, 1.5, "the bounty on a rival, times this");
FM4_SEASON_NUMBER(bounty_friend, 0.5, "the bounty on a friend, times this");
FM4_SEASON_NUMBER(win_share, 10.0, "the win bonus, in percent of first prize");
FM4_SEASON_NUMBER(skill_cap, 1.15, "the most all skill changes together multiply by");
FM4_SEASON_NUMBER(torque_cap, 2.5, "the most the torque changes multiply by");

REXCVAR_DECLARE(bool, fm4_ai_reactions);
REXCVAR_DECLARE(bool, fm4_ai_reactions_behaviour);
REXCVAR_DECLARE(bool, fm4_ai_custom_names);

REXCVAR_DECLARE(double, fm4_ai_torque_cap);

namespace fm4_static_recomp::aicareer {
namespace {

using namespace aireactions;

struct AiPlayerRow {
  uint16_t id, key;
};
struct RaceRow {
  uint16_t id, event, track;
  uint8_t laps;
  uint16_t prize;  // CR / 50
};
#include "ai_career_data.inc"

// Grid entries and CPlayer (SPIKE-ai-emotes.md, S2): the start slot byte.
constexpr uint32_t kEntrySize = 12;
constexpr uint32_t kSettingsLaps = 0x244;  // in the race settings, a grid entry's third word
constexpr uint32_t kGridSlot = 0x30C8;
// The race's menu scenes by vtable (Rev 1, seen at run time): CPreRace and CPostRace.
constexpr uint32_t kPreRaceVtable = 0x82043F3C;
constexpr uint32_t kPostRaceVtable = 0x82044444;

bool InGuest(uint32_t address, uint32_t size) {
  return address >= 0x10000 && address < 0xE0000000u - size;
}

uint32_t Word(const uint8_t* base, uint32_t address) {
  uint32_t value;
  std::memcpy(&value, base + address, 4);
  return std::byteswap(value);
}

float Float(const uint8_t* base, uint32_t address) {
  return std::bit_cast<float>(Word(base, address));
}

// Every season number: its slider and where it goes.
struct Slider {
  const char* group;
  const char* label;
  const char* cvar;
  float low, high;
  const char* format;
  float scale;  // the cvar's value times this is the tuning's
  float SeasonTuning::*number = nullptr;
  int SeasonTuning::*count = nullptr;
};
#define FM4_SEASON_SLIDER(name) "fm4_ai_season_" #name
constexpr Slider kSliders[] = {
    {"Rival grudges (per level)", "Aggression", FM4_SEASON_SLIDER(grudge_aggression), 0, 0.3f,
     "+%.2f", 1, &SeasonTuning::grudge_aggression},
    {nullptr, "Less room", FM4_SEASON_SLIDER(grudge_room), 0, 0.5f, "%.2f m", 1,
     &SeasonTuning::grudge_room},
    {nullptr, "Catch-up", FM4_SEASON_SLIDER(grudge_catch_up), 1, 1.5f, "x%.2f", 1,
     &SeasonTuning::grudge_catch_up},
    {nullptr, "Skill##grudge", FM4_SEASON_SLIDER(grudge_skill), 0, 5, "+%.1f%%", 0.01f,
     &SeasonTuning::grudge_skill},
    {"AI that learns", "Highest field level", FM4_SEASON_SLIDER(field_levels), 0, 60, "%.0f", 1,
     nullptr, &SeasonTuning::field_levels},
    {nullptr, "Skill per level", FM4_SEASON_SLIDER(field_skill), 0, 1, "+%.2f%%", 0.01f,
     &SeasonTuning::field_skill},
    {nullptr, "Studied you, per loss", FM4_SEASON_SLIDER(studied_step), 0, 2, "+%.1f%%", 0.01f,
     &SeasonTuning::studied_step},
    {nullptr, "Studied you, at most", FM4_SEASON_SLIDER(studied_cap), 0, 10, "+%.1f%%", 0.01f,
     &SeasonTuning::studied_cap},
    {nullptr, "Fades per race apart", FM4_SEASON_SLIDER(studied_fade), 0, 100, "%.0f%%", 0.01f,
     &SeasonTuning::studied_fade},
    {"Momentum and form", "Field skill per step up", FM4_SEASON_SLIDER(momentum_up), 0, 5,
     "+%.1f%%", 0.01f, &SeasonTuning::momentum_up},
    {nullptr, "Field skill per step down", FM4_SEASON_SLIDER(momentum_down), 0, 5, "-%.1f%%",
     0.01f, &SeasonTuning::momentum_down},
    {nullptr, "Driver form", FM4_SEASON_SLIDER(form_skill), 0, 5, "+/-%.1f%%", 0.01f,
     &SeasonTuning::form_skill},
    {"Rival car upgrades", "Races per team upgrade", FM4_SEASON_SLIDER(garage_races), 0, 12,
     "%.0f", 1, nullptr, &SeasonTuning::garage_races},
    {nullptr, "Races they wait for you", FM4_SEASON_SLIDER(garage_patience), 1, 12, "%.0f", 1,
     nullptr, &SeasonTuning::garage_patience},
    {nullptr, "Steps they pull ahead by", FM4_SEASON_SLIDER(garage_lead), 0, 12, "%.0f", 1,
     nullptr, &SeasonTuning::garage_lead},
    {nullptr, "Torque per step ahead", FM4_SEASON_SLIDER(garage_torque), 0, 15, "+%.1f%%", 0.01f,
     &SeasonTuning::garage_torque},
    {nullptr, "Skill per step ahead", FM4_SEASON_SLIDER(garage_skill), 0, 3, "+%.1f%%", 0.01f,
     &SeasonTuning::garage_skill},
    {"Bounties", "Base bounty (of first prize)", FM4_SEASON_SLIDER(bounty_share), 0, 50,
     "%.0f%%", 0.01f, &SeasonTuning::bounty_share},
    {nullptr, "Smallest bounty", FM4_SEASON_SLIDER(bounty_floor), 0, 2, "x%.2f", 1,
     &SeasonTuning::bounty_floor},
    {nullptr, "Largest bounty", FM4_SEASON_SLIDER(bounty_most), 1, 50, "x%.0f", 1,
     &SeasonTuning::bounty_most},
    {nullptr, "More per grudge level", FM4_SEASON_SLIDER(bounty_grudge), 0, 100, "+%.0f%%", 0.01f,
     &SeasonTuning::bounty_grudge},
    {nullptr, "On a rival", FM4_SEASON_SLIDER(bounty_rival), 1, 5, "x%.2f", 1,
     &SeasonTuning::bounty_rival},
    {nullptr, "On a friend", FM4_SEASON_SLIDER(bounty_friend), 0, 1, "x%.2f", 1,
     &SeasonTuning::bounty_friend},
    {nullptr, "Win bonus (of first prize)", FM4_SEASON_SLIDER(win_share), 0, 50, "%.0f%%", 0.01f,
     &SeasonTuning::win_share},
    {"Caps on everything together", "Skill cap", FM4_SEASON_SLIDER(skill_cap), 1, 1.4f, "x%.2f",
     1, &SeasonTuning::skill_cap},
    {nullptr, "Torque cap", FM4_SEASON_SLIDER(torque_cap), 1, 3, "x%.1f", 1,
     &SeasonTuning::torque_cap},
};

SeasonTuning Tuning() {
  SeasonTuning tuning;
  for (const Slider& slider : kSliders) {
    const float value = std::clamp(
        std::strtof(rex::cvar::GetFlagByName(slider.cvar).c_str(), nullptr), slider.low,
        slider.high);
    if (slider.number) {
      tuning.*slider.number = value * slider.scale;
    } else {
      tuning.*slider.count = int(std::lround(value));
    }
  }
  return tuning;
}

// --- State ---

enum class Phase {
  kNone,
  kGrid,      // a plan, the player not yet away
  kRacing,
  kFinished,  // the flag: the result waits for the payout
  kPaid,
};

// Everything below is under this: the game thread, the pad reads and the UI thread.
std::recursive_mutex g_mutex;

std::filesystem::path g_path;
bool g_loaded = false;
Season g_season;

// From the game's SQL, for the race being set up.
int g_next_event = 0;  // the event whose race the game sets up, 0 for none
int g_next_race = 0;
int g_next_laps = 0;  // as the race runs them: World Tour shortens its races
bool g_drawn = false;              // the grid used g_next_ids: the next draw starts a new list
std::vector<int> g_next_ids;       // AIPlayers.Id in the order the game marked them used
int g_parts = 0;                   // parts bought since the car's row was last written
std::set<int> g_new_cars;          // garage rows made this session: their parts came with them

Phase g_phase = Phase::kNone;
std::atomic<bool> g_active{false};
std::atomic<bool> g_new_grid{false};
std::atomic<bool> g_quick{false};  // the last grid was a Quick Race's
std::atomic<bool> g_quick_waits{false};  // and its briefing waits for the drivers' names
SeasonTuning g_tuning;  // as of the plan
RacePlan g_plan;
Season g_next;          // the season with the finished race in it
RaceOutcome g_outcome;
std::vector<FinishEntry> g_order;  // the finish, for a Quick Race's card

struct Scene {
  uint32_t vtable = 0;
};
std::map<uint32_t, Scene> g_scenes;
bool g_prerace = false, g_postrace = false;

// The briefing's picker.
bool g_picker_open = true;
size_t g_picker = 0;                  // in g_listed
std::vector<size_t> g_listed;         // drivers, in start order
std::map<size_t, SpokenLine> g_about;  // what the paddock says of a driver, once picked
SpokenLine g_briefing_line, g_grid_line, g_odds_line;
uint16_t g_pad_previous = 0;
// A was pressed on the menu: what it opened (a question, a list) must not be covered. B or the
// next menu brings the card back.
bool g_card_hidden = false;

std::optional<Card> g_briefing, g_results, g_banner, g_paid;
double g_banner_at = -1e9, g_paid_at = -1e9;
std::optional<Card> g_notice;  // a rivalry or a friendship began or ended
double g_notice_at = -1e9;
constexpr double kNoticeSeconds = 12.0;
constexpr double kBannerSeconds = 6.0;
constexpr double kPaidSeconds = 14.0;

// --- Words ---

LinePicker& Lines() {
  static const LineBook book = LineBook::Parse(kCareerLinesText);
  static LinePicker picker(book);
  return picker;
}

SpokenLine Say(std::string_view situation, const std::string& label = {}, int n = 0) {
  Speaker speaker;
  if (!label.empty()) {
    speaker = SpeakerFor(PersonalityFor(OriginalName(label)), false);
  }
  const auto line = Lines().Pick(situation, speaker);
  return line ? SpokenLine{line->emoji, Fill(line->text, label, n)} : SpokenLine{"1f4cb", "..."};
}

std::string Percent(float share) {
  return std::format("{:+.1f}%", std::fabs(share) < 0.0005f ? 0.0f : share * 100);
}

const DriverAlias* AliasOf(int id) {
  const auto row = std::ranges::find(kAiPlayers, id, &AiPlayerRow::id);
  if (row == std::end(kAiPlayers)) {
    return nullptr;
  }
  const auto aliases = DriverAliases();
  const auto alias = std::ranges::find(aliases, row->key, &DriverAlias::key);
  return alias == aliases.end() ? nullptr : &*alias;
}

// The AIPlayers.Id of a driver by either of its names, 0 if it is none of theirs.
int IdOf(std::string_view name) {
  const auto aliases = DriverAliases();
  const auto alias = std::ranges::find(aliases, OriginalName(name), &DriverAlias::original);
  if (name.empty() || alias == aliases.end()) {
    return 0;
  }
  const auto row = std::ranges::find(kAiPlayers, alias->key, &AiPlayerRow::key);
  return row == std::end(kAiPlayers) ? 0 : int(row->id);
}

// A driver's name as the player sees it.
std::string LabelOf(std::string_view name) {
  if (REXCVAR_GET(fm4_ai_custom_names)) {
    const auto aliases = DriverAliases();
    const auto alias = std::ranges::find(aliases, name, &DriverAlias::original);
    if (alias != aliases.end()) {
      return std::string(alias->name);
    }
  }
  return std::string(name);
}

// --- The file ---

void Load() {
  if (g_loaded) {
    return;
  }
  g_loaded = true;
  if (g_path.empty()) {
    return;
  }
  std::ifstream file(g_path, std::ios::binary);
  if (!file) {
    REXLOG_INFO("AI career: no season yet ({}): a new one starts", g_path.string());
    return;
  }
  std::stringstream text;
  text << file.rdbuf();
  g_season = Season::Parse(text.str());
  if (!g_season.readable()) {
    REXLOG_WARN("AI career: {} is from a newer version ({}); the season is off and the file is "
                "left alone",
                g_path.string(), g_season.version);
    return;
  }
  REXLOG_INFO("AI career: season loaded: {} races, field level {}, momentum {:+d}, you {} points "
              "({}), garage +{}, {} drivers, bounties CR {}",
              g_season.races, g_season.field_level, g_season.momentum, g_season.player.points,
              Ordinal(g_season.StandingOf("")), g_season.player.garage, g_season.drivers.size(),
              g_season.bounty_bank);
}

void Save() {
  if (g_path.empty() || !g_season.readable()) {
    return;
  }
  const std::filesystem::path temp = g_path.string() + ".tmp";
  {
    std::ofstream file(temp, std::ios::binary | std::ios::trunc);
    file << g_season.Serialize();
    if (!file) {
      REXLOG_ERROR("AI career: cannot write {}", temp.string());
      return;
    }
  }
  std::error_code error;
  std::filesystem::rename(temp, g_path, error);
  if (error) {
    REXLOG_ERROR("AI career: cannot replace {}: {}", g_path.string(), error.message());
    return;
  }
  REXLOG_INFO("AI career: season saved ({} races, {} drivers)", g_season.races,
              g_season.drivers.size());
}

// --- The cards ---

constexpr uint32_t kWhite = 0xF2F2F2, kDim = 0xA8ACB4, kGold = 0xFAC81E, kRed = 0xFF7A66,
                   kGreen = 0x7BDC8C, kBlue = 0x8CC4FF;

using Kind = CardRow::Kind;

CardRow Line(Kind kind, std::string text, uint32_t color = kWhite,
             std::vector<std::string> icons = {}) {
  return {kind, {{0.0f, std::move(text), color, std::move(icons)}}};
}
// Words only: on the cards an emoji means a rival or a friend.
CardRow Flavor(const SpokenLine& line) { return Line(Kind::kFlavor, line.text, kGold); }
CardRow Gap() { return {Kind::kGap, {}}; }

std::string FormText(const std::vector<int>& form) {
  std::string out;
  for (size_t i = form.size() > 3 ? form.size() - 3 : 0; i < form.size(); ++i) {
    out += std::format("{}{:+d}", out.empty() ? "" : " ", form[i]);
  }
  return out.empty() ? "new" : out;
}

// Where one driver's skill and torque come from.
std::string Receipt(const DriverPlan& d, int field_level) {
  std::string out;
  const auto add = [&](const std::string& source, float share) {
    if (std::fabs(share) > 1e-5f) {
      out += std::format("{}{} {}", out.empty() ? "" : ", ", source, Percent(share));
    }
  };
  add(std::format("field level {}", field_level), d.learning);
  add("studied you", d.studied);
  add("momentum", d.momentum);
  add("form", d.hot);
  add(std::format("grudge {}", d.heat), d.grudge);
  add(std::format("{} upgrades ahead", d.garage_gap), d.upgrades);
  if (out.empty()) {
    return "Driving unchanged: no skill or torque changes";
  }
  return std::format("Skill {}{}{}", Percent(d.skill - 1),
                     " = " + out,
                     d.skill_capped ? std::format(" (capped from {})", Percent(d.skill_uncapped - 1))
                                    : std::string());
}

std::string FieldText(const RacePlan& plan) {
  return plan.field_level == 0
             ? std::string("Field level 0: nobody has learned anything yet, no effect")
             : std::format("Field level {}: every driver {} skill", plan.field_level,
                           Percent(plan.field_skill));
}

// The player's rival or friend: the one thing the cards' icons show, with its colour.
struct Bonded {
  bool rival = false, friendly = false;
  explicit Bonded(const DriverPlan& d) : rival(d.rival), friendly(d.friendly) {}
  explicit Bonded(const BountyResult& b) : rival(b.rival), friendly(b.friendly) {}
  explicit operator bool() const { return rival || friendly; }
  std::vector<std::string> icons() const {
    return rival      ? std::vector<std::string>{"1f5e1"}
           : friendly ? std::vector<std::string>{"1f91d"}
                      : std::vector<std::string>{};
  }
  uint32_t color(uint32_t other) const { return rival ? kRed : friendly ? kGreen : other; }
  std::string words() const { return rival ? ", your rival" : friendly ? ", your friend" : ""; }
  // RIVAL or FRIEND
  CardCell Tag(float x) const {
    return {x, rival ? "RIVAL" : "FRIEND", color(kWhite), icons(), false, true};
  }
};

CardCell TargetTag(float x) { return {x, "TARGET", kGold, {}, false, true}; }

// A driver's tags on a row of the grid.
void AddTags(CardRow& row, const DriverPlan& d) {
  if (const Bonded bond(d); bond) {
    row.cells.push_back(bond.Tag(0.20f));
    row.tint = bond.color(kWhite);
  }
  if (d.target) {
    row.cells.push_back(TargetTag(0.295f));
    row.tint = row.tint ? row.tint : kGold;
  }
}

std::string NamesOf(const RacePlan& plan, bool DriverPlan::*role) {
  std::string out;
  for (const DriverPlan& d : plan.drivers) {
    if (d.*role) {
      out += (out.empty() ? "" : ", ") + d.label;
    }
  }
  return out;
}

CardRow TargetRow(const RacePlan& plan) {
  const DriverPlan* const d = plan.Target();
  if (!d) {
    return Line(Kind::kText, "Nobody to beat today");
  }
  const Bonded bond(*d);
  return Line(Kind::kText,
              std::format("Your target: {}{}. Finish ahead{}", d->label, bond.words(),
                          plan.quick ? std::string(" of them")
                                     : std::format(" for {}", Credits(d->bounty))),
              bond.color(kWhite), bond.icons());
}

CardRow EstimateRow(const RacePlan& plan) {
  const auto& e = plan.estimate;
  return Line(Kind::kTable,
              std::format("Estimated finish: {} of {}{}", Ordinal(e.place), plan.cars,
                          e.low == e.high ? std::string()
                                          : std::format("   (likely {} to {})", Ordinal(e.low),
                                                        Ordinal(e.high))),
              kBlue);
}

// What the estimate rests on.
std::string EstimateSource(const RacePlan& plan) {
  const int races = plan.estimate.races;
  if (races == 0) {
    return "No past career races to go by yet, so this is only the middle of the field";
  }
  const std::string count = std::format("{} past career race{}", races, races == 1 ? "" : "s");
  if (races < 3) {
    return std::format("A rough guess: only {} to go by so far", count);
  }
  return std::format("From {}: where you finished, how often you beat these drivers, and their "
                     "ratings", count);
}

SpokenLine Odds(const RacePlan& plan) {
  const auto& e = plan.estimate;
  return Say(e.races == 0                   ? "odds.unknown"
             : e.place == 1                 ? "odds.win"
             : e.place <= 3                 ? "odds.podium"
             : e.place * 2 <= plan.cars + 1 ? "odds.middle"
                                            : "odds.back");
}

const SpokenLine& About(size_t driver) {
  const auto it = g_about.find(driver);
  if (it != g_about.end()) {
    return it->second;
  }
  const DriverPlan& d = g_plan.drivers[driver];
  if (g_plan.quick) {
    return g_about
        .emplace(driver, Say(d.friendly ? "quick.friend" : d.rival ? "quick.rival" : "quick.other",
                             d.label))
        .first->second;
  }
  const int ahead = g_plan.player_expected - d.expected;
  const char* situation = d.rival       ? "target.rival"
                          : d.friendly  ? "target.friend"
                          : d.heat >= 2 ? "target.feud"
                          : ahead >= 2  ? "target.ahead"
                          : ahead >= -1 ? "target.level"
                                        : "target.behind";
  return g_about.emplace(driver, Say(situation, d.label)).first->second;
}

// What rivals do, as the race will apply it at the F3 sliders now.
std::string RivalEffect() {
  const Intensity k = GetIntensity();
  const float strength = std::max(0.0f, k.rivals * k.boosts);
  const float much = 1.0f + 0.5f * std::max(0.0f, k.rivals);
  const auto torque = [&](double gap) {
    const float boost = (RivalSettings(gap, false).torque - 1.0f) * strength * much;
    return std::min(boost, float(REXCVAR_GET(fm4_ai_torque_cap)) - 1.0f) * 100;
  };
  return std::format("{:+.0f}% torque 1 s behind you, {:+.0f}% at 8 s; they race you hard "
                     "up close; every other boost x{:.1f}",
                     torque(1.01), torque(8.0), much);
}

std::string FriendEffect(const std::string& name) {
  const float chance = std::clamp(
      FriendYieldChance(PersonalityFor(name)) * std::max(0.0f, GetIntensity().friends), 0.0f,
      0.95f);
  return std::format("Moves over {:.0f}% of the times you close in, and slows 7% to do it",
                     chance * 100);
}

// Who the rivals and the friend are, and what that does.
void AddBonds(std::vector<CardRow>& rows, const RacePlan& plan) {
  const std::string rivals = NamesOf(plan, &DriverPlan::rival);
  const std::string friends = NamesOf(plan, &DriverPlan::friendly);
  const auto pays = [&](float times, const char* why) {
    return plan.quick ? std::string()
                      : std::format(". Bounty x{:.2g} as your target ({})", times, why);
  };
  if (!rivals.empty()) {
    rows.push_back(Line(Kind::kText,
                        std::format("{}: {}{}", rivals.contains(',') ? "Rivals" : "Rival", rivals,
                                    pays(g_tuning.bounty_rival, "rival bonus")),
                        kRed, {"1f5e1"}));
    rows.push_back(Line(Kind::kText, RivalEffect()));
  }
  if (!friends.empty()) {
    const auto ally = std::ranges::find(plan.drivers, true, &DriverPlan::friendly);
    rows.push_back(Line(Kind::kText,
                        std::format("Friend: {}{}", friends,
                                    pays(g_tuning.bounty_friend, "they help you")),
                        kGreen, {"1f91d"}));
    rows.push_back(Line(Kind::kText, FriendEffect(ally->name)));
  }
  if (rivals.empty() && friends.empty()) {
    rows.push_back(Line(Kind::kText, "No rivals or friends on this grid. Both come from racing "
                                     "someone closely over a few races", kDim));
  }
}

CardRow PickerHint() {
  return Line(Kind::kHint,
              "D-pad up/down: driver    right: make them your target    left: close, back to the "
              "menu    A: start the race",
              kDim);
}

void BuildQuickBriefing() {
  Card card{0.29f, 0.045f, 0.69f, 0.91f};
  auto& rows = card.rows;
  const RacePlan& plan = g_plan;
  rows.push_back(Line(Kind::kTitle, "RACE BRIEFING", kWhite));
  rows.back().cells.push_back({1.0f, "QUICK RACE", kDim, {}, true});
  rows.push_back(Flavor(g_briefing_line));
  if (!g_picker_open) {
    card.h = 0.24f;
    rows.push_back(TargetRow(plan));
    rows.push_back(EstimateRow(plan));
    rows.push_back(Line(Kind::kHint, "D-pad right: open the briefing and pick your target", kDim));
    g_briefing = std::move(card);
    return;
  }
  AddBonds(rows, plan);
  rows.push_back(Flavor(g_odds_line));
  rows.push_back(EstimateRow(plan));
  rows.push_back(Line(Kind::kText, EstimateSource(plan), kDim));
  rows.push_back(Gap());
  rows.push_back({Kind::kHeader, {{0.0f, "GRID", kDim}, {0.08f, "DRIVER", kDim},
                                  {0.45f, "TEMPERAMENT", kDim}}});
  bool you = false;
  const auto player_row = [&] {
    you = true;
    rows.push_back({Kind::kTable, {{0.0f, std::format("P{}", plan.player_grid), kBlue},
                                   {0.08f, "YOU", kBlue}}});
  };
  for (size_t i = 0; i < g_listed.size(); ++i) {
    const DriverPlan& d = plan.drivers[g_listed[i]];
    if (!you && d.grid > plan.player_grid) {
      player_row();
    }
    const uint32_t color = Bonded(d).color(d.target ? kWhite : 0xC8CCD4);
    CardRow row{Kind::kTable,
                {{0.0f, std::format("P{}", d.grid), color},
                 {0.08f, d.label, color},
                 {0.45f, std::string(TemperamentName(PersonalityFor(d.name).temperament)), color}}};
    AddTags(row, d);
    row.selected = i == g_picker;
    rows.push_back(std::move(row));
  }
  if (!you) {
    player_row();
  }
  rows.push_back(Gap());
  if (g_picker < g_listed.size()) {
    const DriverPlan& d = plan.drivers[g_listed[g_picker]];
    rows.push_back(Flavor(About(g_listed[g_picker])));
    rows.push_back(d.target ? TargetRow(plan)
                            : Line(Kind::kText, std::format("Press right to make {} your target",
                                                            d.label)));
  }
  rows.push_back(Line(Kind::kText, "One target. For fun: no credits, and nothing is kept.", kGold));
  rows.push_back(PickerHint());
  g_briefing = std::move(card);
}

void BuildBriefing() {
  if (!REXCVAR_GET(fm4_ai_career_cards)) {
    g_briefing.reset();
    return;
  }
  if (g_plan.quick) {
    BuildQuickBriefing();
    return;
  }
  Card card{0.29f, 0.045f, 0.69f, 0.91f};  // right of the menu
  auto& rows = card.rows;
  const RacePlan& plan = g_plan;
  rows.push_back(Line(Kind::kTitle, "RACE BRIEFING", kWhite));
  rows.back().cells.push_back({1.0f, std::format("SEASON RACE {}   FIRST PRIZE {}",
                                                 g_season.races + 1, Credits(plan.prize)),
                               kDim, {}, true});
  if (!g_picker_open) {
    card.h = 0.24f;
    rows.push_back(Flavor(g_briefing_line));
    rows.push_back(TargetRow(plan));
    rows.push_back(EstimateRow(plan));
    rows.push_back(Line(Kind::kHint, "D-pad right: open the briefing and pick your target", kDim));
    g_briefing = std::move(card);
    return;
  }
  rows.push_back(Flavor(g_briefing_line));
  rows.push_back(Line(Kind::kText,
                      std::format("Momentum {} {:+d}: {}", MomentumLabel(plan.momentum),
                                  plan.momentum, MomentumEffect(plan.momentum, g_tuning)),
                      plan.momentum > 0 ? kRed : plan.momentum < 0 ? kGreen : kWhite));
  rows.push_back(Line(Kind::kText, FieldText(plan)));
  rows.push_back(Flavor(g_grid_line));
  rows.push_back(Line(
      Kind::kText,
      std::format("You start P{} of {}{}.", plan.player_grid,
                  plan.cars,
                  g_season.races > 0 ? std::format(" ({} in the championship with {} points)",
                                                   Ordinal(plan.player_standing), plan.player_points)
                                     : std::string())));
  rows.push_back(Flavor(g_odds_line));
  rows.push_back(EstimateRow(plan));
  rows.push_back(Line(Kind::kText, EstimateSource(plan), kDim));
  AddBonds(rows, plan);
  rows.push_back(Gap());

  rows.push_back({Kind::kHeader, {{0.0f, "GRID", kDim}, {0.08f, "DRIVER", kDim},
                                  {0.48f, "EXPECTED", kDim, {}, true}, {0.56f, "POINTS", kDim, {}, true},
                                  {0.66f, "FORM", kDim, {}, true}, {0.75f, "SKILL", kDim, {}, true},
                                  {0.85f, "TORQUE", kDim, {}, true}, {1.0f, "BOUNTY", kDim, {}, true}}});
  bool you = false;
  const auto player_row = [&] {
    you = true;
    rows.push_back({Kind::kTable, {{0.0f, std::format("P{}", plan.player_grid), kBlue},
                                   {0.08f, "YOU", kBlue},
                                   {0.48f, Ordinal(plan.player_expected), kBlue, {}, true},
                                   {0.56f, std::to_string(plan.player_points), kBlue, {}, true},
                                   {0.66f, FormText(g_season.player.form), kBlue, {}, true},
                                   {1.0f, std::format("win {}", Credits(plan.win_bonus)), kBlue, {}, true}}});
  };
  for (size_t i = 0; i < g_listed.size(); ++i) {
    const DriverPlan& d = plan.drivers[g_listed[i]];
    if (!you && d.grid > plan.player_grid) {
      player_row();
    }
    const uint32_t color = Bonded(d).color(d.target ? kWhite : 0xC8CCD4);
    const auto share = [&](float factor) { return factor > 1.0005f ? kRed : factor < 0.9995f ? kGreen : kDim; };
    CardRow row{Kind::kTable,
                {{0.0f, std::format("P{}", d.grid), color},
                 {0.08f, d.label, color},
                 {0.48f, Ordinal(d.expected), color, {}, true},
                 {0.56f, std::to_string(d.points), color, {}, true},
                 {0.66f, FormText(d.form), color, {}, true},
                 {0.75f, Percent(d.skill - 1), share(d.skill), {}, true},
                 {0.85f, Percent(d.torque - 1), share(d.torque), {}, true},
                 {1.0f, Credits(d.bounty), d.target ? kGold : kDim, {}, true}}};
    AddTags(row, d);
    row.selected = i == g_picker;
    rows.push_back(std::move(row));
  }
  if (!you) {
    player_row();
  }
  rows.push_back(Gap());

  if (g_picker < g_listed.size()) {
    const DriverPlan& d = plan.drivers[g_listed[g_picker]];
    rows.push_back(Flavor(About(g_listed[g_picker])));
    rows.push_back(Line(Kind::kText,
                        std::format("{} {}: {} = base {} x{:.2g} for how strong they are{}{}",
                                    d.target ? "Your target: beat" : "Press right to target",
                                    d.label, Credits(d.bounty), Credits(plan.base_bounty),
                                    d.bounty_strength,
                                    d.heat ? std::format(" x{:.2f} for grudge {}", d.bounty_grudge,
                                                         d.heat)
                                           : std::string(),
                                    d.rival      ? std::format(" x{:.2g} rival bonus", d.bounty_bond)
                                    : d.friendly ? std::format(" x{:.2g} as your friend", d.bounty_bond)
                                                 : std::string()),
                        d.target ? kGold : kWhite));
    std::string effects = Receipt(d, plan.field_level);
    if (d.garage_gap > 0) {
      effects += std::format(".  Garage +{} (you +{}): {} torque{}", d.garage, plan.player_garage,
                             Percent(d.torque - 1), d.torque_capped ? " (capped)" : "");
    }
    rows.push_back(Line(Kind::kText, std::move(effects)));
    if (d.heat > 0) {
      rows.push_back(Line(Kind::kText, std::format("Grudge {}: {}", d.heat,
                                                   GrudgeEffect(d.heat, g_tuning))));
    }
  }
  rows.push_back(Line(Kind::kText,
                      std::format("One target. Winning the race pays another {}, whoever your target is.",
                                  Credits(plan.win_bonus)),
                      kGold));
  rows.push_back(PickerHint());
  g_briefing = std::move(card);
}

// How it went with the target.
CardRow TargetResult(const BountyResult& bounty, std::string pays) {
  const Bonded bond(bounty);
  CardRow row{Kind::kTable,
              {{0.0f, bounty.label, bond.color(kWhite)},
               TargetTag(0.26f),
               {0.40f, std::format("finished {}", Ordinal(bounty.place)), kWhite},
               {0.80f, std::move(pays), bounty.hit ? kGold : kDim, {}, true}}};
  if (bond) {
    row.cells.push_back(bond.Tag(0.16f));
  }
  return row;
}

std::string_view HitSituation(const BountyResult& bounty) {
  return !bounty.hit       ? "bounty.none"
         : bounty.rival    ? "bounty.rival"
         : bounty.friendly ? "bounty.friend"
                           : "bounty.hit";
}

void BuildQuickResults() {
  const RaceOutcome& out = g_outcome;
  Card card{0.29f, 0.215f, 0.69f, 0.76f};
  auto& rows = card.rows;
  rows.push_back(Line(Kind::kTitle, "QUICK RACE RESULT"));
  rows.back().cells.push_back({1.0f, std::format("{} OF {}   ESTIMATED {}", Ordinal(out.place),
                                                 out.cars, Ordinal(out.expected)),
                               kDim, {}, true});
  rows.push_back(Flavor(Say(out.bounties.empty()       ? (out.place == 1 ? "result.win" : "start.even")
                            : out.bounties.front().hit ? "quick.hit"
                                                       : "quick.none",
                            out.bounties.empty() ? std::string() : out.bounties.front().label)));
  for (const BountyResult& bounty : out.bounties) {
    rows.push_back(TargetResult(bounty, bounty.hit ? "beaten" : "missed"));
  }
  for (size_t i = 0; i < g_order.size(); ++i) {
    if (const DriverPlan* d = g_plan.Find(g_order[i].name);
        d && !d->target && (d->rival || d->friendly)) {
      const Bonded bond(*d);
      rows.push_back({Kind::kTable,
                      {{0.0f, d->label, bond.color(kWhite)},
                       bond.Tag(0.16f),
                       {0.40f, std::format("finished {}, {} you", Ordinal(int(i) + 1),
                                           int(i) + 1 < out.place ? "ahead of" : "behind"),
                        kWhite}}});
    }
  }
  rows.push_back(Line(Kind::kText, "A Quick Race: no credits, and nothing is kept", kDim));
  g_results = std::move(card);
}

void BuildResults() {
  if (!REXCVAR_GET(fm4_ai_career_cards)) {
    g_results.reset();
    return;
  }
  if (g_plan.quick) {
    BuildQuickResults();
    return;
  }
  const RaceOutcome& out = g_outcome;
  Card card{0.29f, 0.215f, 0.69f, 0.76f};  // under the place the menu shows
  auto& rows = card.rows;
  rows.push_back(Line(Kind::kTitle, "SEASON RESULT"));
  rows.back().cells.push_back({1.0f, std::format("{} OF {}   ESTIMATED {}", Ordinal(out.place),
                                                 out.cars, Ordinal(out.expected)),
                               kDim, {}, true});
  const int better = out.expected - out.place;
  rows.push_back(Flavor(Say(out.place == 1   ? "result.win"
                            : out.place <= 3 ? "result.podium"
                            : better >= 2    ? "result.good"
                            : better <= -2   ? "result.poor"
                                             : "result.expected")));
  rows.push_back(Line(Kind::kText,
                      std::format("+{} points, {} in all. Championship: {}{}", out.points,
                                  g_next.player.points, Ordinal(out.standing_after),
                                  out.standing_after == out.standing_before || g_season.races == 0
                                      ? std::string()
                                      : std::format(" (from {})", Ordinal(out.standing_before)))));
  if (!out.bounties.empty()) {
    const BountyResult& bounty = out.bounties.front();
    rows.push_back(Gap());
    rows.push_back(Flavor(Say(HitSituation(bounty), bounty.label)));
    rows.push_back(TargetResult(bounty, bounty.hit ? Credits(bounty.credits) : "no purse"));
    if (bounty.hit && bounty.bond_times != 1.0f) {
      rows.push_back(Line(Kind::kText,
                          std::format("{}: bounty x{:.2g}", bounty.rival ? "Rival bonus" : "A friend",
                                      bounty.bond_times),
                          Bonded(bounty).color(kWhite)));
    }
  }
  if (out.win_bonus) {
    rows.push_back({Kind::kTable, {{0.0f, "Win bonus", kWhite},
                                   {0.80f, Credits(out.win_bonus), kGold, {}, true}}});
  }
  rows.push_back(Line(Kind::kText,
                      out.credits ? std::format("{} goes on top of the race winnings when you "
                                                "press CONTINUE", Credits(out.credits))
                                  : std::string("Counted when you press CONTINUE"),
                      out.credits ? kGold : kDim));
  if (!out.changes.empty()) {
    rows.push_back(Gap());
    rows.push_back({Kind::kHeader, {{0.0f, "FOR THE NEXT RACE", kDim}}});
    // Changes of one kind together, one line from the paddock over them.
    std::vector<std::string> situations;
    for (const SeasonChange& change : out.changes) {
      if (std::ranges::find(situations, change.situation) == situations.end()) {
        situations.push_back(change.situation);
      }
    }
    for (const std::string& situation : situations) {
      const auto first = std::ranges::find(out.changes, situation, &SeasonChange::situation);
      rows.push_back(Flavor(Say(situation, first->label, first->n)));
      if (situation == "studied") {
        std::string list;
        for (const SeasonChange& change : out.changes) {
          if (change.situation == situation) {
            list += std::format("{}{} {}", list.empty() ? "" : ", ", change.label,
                                change.text.substr(change.text.rfind(' ') + 1));
          }
        }
        rows.push_back(Line(Kind::kText, "Studied you, skill now: " + list, kRed));
        continue;
      }
      for (const SeasonChange& change : out.changes) {
        if (change.situation == situation) {
          rows.push_back(Line(Kind::kText, change.text, change.bad ? kRed : kGreen));
        }
      }
    }
  }
  g_results = std::move(card);
}

float FadeAlpha(double age, double seconds) {
  if (age < 0 || age > seconds) {
    return 0.0f;
  }
  return float(std::clamp(std::min(age / 0.25, (seconds - age) / 0.6), 0.0, 1.0));
}

// A restart keeps the target picked, and a Quick Race's rivals and friend. (A Quick Race draws its drivers
// anew, so the same ones mean a restart.)
void KeepPicks(RacePlan& plan) {
  if ((plan.quick || (g_phase != Phase::kNone && g_phase != Phase::kPaid)) &&
      plan.race == g_plan.race && plan.quick == g_plan.quick &&
      std::ranges::equal(plan.drivers, g_plan.drivers, {}, &DriverPlan::name, &DriverPlan::name)) {
    for (size_t i = 0; i < plan.drivers.size(); ++i) {
      plan.drivers[i].target = g_plan.drivers[i].target;
      if (plan.quick) {
        plan.drivers[i].rival = g_plan.drivers[i].rival;
        plan.drivers[i].friendly = g_plan.drivers[i].friendly;
      }
    }
  }
}

// A driver of the field, with what their memory says of the player.
FieldEntry Entry(const Paddock& past, const std::string& name) {
  FieldEntry entry{name, LabelOf(name), IdOf(name)};
  if (const auto* record = past.Find(name)) {
    entry.rival = past.Rival(*record);
    entry.friendly = past.Friend(*record);
    entry.beaten = record->player_ahead;
    entry.lost = record->player_behind;
  }
  return entry;
}

PastRaces RacesIn(const Paddock& past) {
  PastRaces out;
  int ahead = 0, behind = 0;
  for (const auto& [name, record] : past.drivers) {
    ahead += record.player_ahead;
    behind += record.player_behind;
  }
  if (ahead + behind > 0) {
    out.races = past.races;
    out.behind = double(behind) / double(ahead + behind);
  }
  return out;
}

// The next race's plan, from the grid.
void MakePlan(const std::vector<int>& ids) {
  g_tuning = Tuning();
  const Paddock past = aireactions::PastMemory();
  std::vector<FieldEntry> field;
  for (const int id : ids) {
    if (const DriverAlias* alias = AliasOf(id)) {
      const std::string name(alias->original);
      field.push_back(Entry(past, name));
      field.back().id = id;
    }
  }
  const auto race = std::ranges::find(kRaces, g_next_race, &RaceRow::id);
  const bool known = race != std::end(kRaces);
  // A race the table does not have (a modded career): a middling prize, laps not known.
  const int table_laps = known ? race->laps : 0;
  const int laps = g_next_laps > 0 ? g_next_laps : table_laps;
  int prize = known ? race->prize * 50 : 5000;
  if (known && table_laps > 0 && laps != table_laps) {
    // The game's prizes go by the distance.
    prize = std::max(500, int(std::lround(double(prize) * laps / table_laps / 100.0)) * 100);
  }
  RacePlan plan = g_season.Plan(field, g_tuning, known ? race->event : g_next_event, g_next_race,
                                laps, prize, RacesIn(past));
  KeepPicks(plan);
  g_plan = std::move(plan);
}

// A fresh briefing: its words, its list in start order, the picker on the target.
void ListDrivers() {
  Lines().NewRace();
  g_about.clear();
  g_results.reset();
  g_paid.reset();
  g_notice.reset();
  g_banner.reset();
  g_listed.resize(g_plan.drivers.size());
  for (size_t i = 0; i < g_listed.size(); ++i) {
    g_listed[i] = i;
  }
  std::ranges::sort(g_listed, {}, [](size_t i) { return g_plan.drivers[i].grid; });
  g_odds_line = Odds(g_plan);
  g_picker_open = true;
  g_picker = 0;
  for (size_t i = 0; i < g_listed.size(); ++i) {
    if (g_plan.drivers[g_listed[i]].target) {
      g_picker = i;
    }
  }
}

void LogEstimate() {
  REXLOG_INFO("AI career: estimated finish {} (likely {} to {}) of {}, from {} past races",
              Ordinal(g_plan.estimate.place), Ordinal(g_plan.estimate.low),
              Ordinal(g_plan.estimate.high), g_plan.cars, g_plan.estimate.races);
}

void LogPlan(bool by_name, bool same_order, const std::string& list) {
  REXLOG_INFO("AI career: season race {}: event {} race {}, {} laps, first prize {} CR, drivers "
              "from {}; field level {}, momentum {:+d}, expected {}; grid{}{}",
              g_season.races + 1, g_plan.event, g_plan.race, g_plan.laps, g_plan.prize,
              by_name ? "their names" : "the draw", g_plan.field_level, g_plan.momentum,
              Ordinal(g_plan.player_expected), same_order ? " (the game's order):" : ":", list);
  for (const DriverPlan& d : g_plan.drivers) {
    REXLOG_INFO("AI career:   {} (#{}): rating {:.0f}, expected {}, grudge {}, garage +{}; {}; "
                "torque x{:.2f}; bounty {} CR (x{:.2f} x{:.2f} x{:.2f}){}{}",
                d.label, d.id, d.rating, Ordinal(d.expected), d.heat, d.garage,
                Receipt(d, g_plan.field_level), d.torque, d.bounty,
                d.bounty_strength, d.bounty_grudge, d.bounty_bond,
                d.rival ? " (rival)" : d.friendly ? " (friend)" : "", d.target ? " (target)" : "");
  }
  LogEstimate();
}

}  // namespace

bool Enabled() {
  return REXCVAR_GET(fm4_ai_career) && REXCVAR_GET(fm4_ai_reactions) &&
         REXCVAR_GET(fm4_ai_reactions_behaviour);
}

// Quick Races have rivals and a friend.
bool QuickEnabled() {
  return REXCVAR_GET(fm4_ai_quick_race) && REXCVAR_GET(fm4_ai_reactions) &&
         REXCVAR_GET(fm4_ai_reactions_behaviour);
}

bool Quick() { return g_quick.load(std::memory_order_relaxed); }

void SetSeasonFile(const std::filesystem::path& path) { g_path = path; }

// --- The game's SQL ---

void NoteSql(const uint8_t* base, uint32_t sql) {
  if (!InGuest(sql, 1) || !Enabled()) {
    return;
  }
  const char* const text = reinterpret_cast<const char*>(base + sql);
  const auto starts = [&](std::string_view prefix) {
    return std::strncmp(text, prefix.data(), prefix.size()) == 0;
  };
  const auto number = [](const char* at) { return std::atoi(at); };
  // The text after `what`, within the first 512 characters.
  const std::string_view statement(text, strnlen(text, 512));
  const auto after = [&](std::string_view what) -> const char* {
    const size_t at = statement.find(what);
    return at == std::string_view::npos ? nullptr : text + at + what.size();
  };
  if (starts("SELECT TrackId,NumLaps,TimeOfDayIndex FROM Races WHERE Id=")) {
    const std::lock_guard lock(g_mutex);
    g_next_race = number(after("Id="));
    const auto race = std::ranges::find(kRaces, g_next_race, &RaceRow::id);
    g_next_event = race != std::end(kRaces) ? race->event : g_next_event;
  } else if (starts("SELECT TargetClass,PittingProfileId,NumberOfDrivers,CareerTypeId FROM Events "
                    "WHERE Id=")) {
    // Every career race starts with its event; the race follows, by its id (Event List) or by
    // its track (World Tour).
    const std::lock_guard lock(g_mutex);
    g_next_event = number(after("WHERE Id="));
    g_next_race = 0;
  } else if (starts("SELECT Id,NumLaps FROM Races WHERE TrackId=")) {
    const char* const event = after("EventId=");
    const std::lock_guard lock(g_mutex);
    if (event && g_next_event == number(event)) {
      const int track = number(after("TrackId="));
      const auto race = std::ranges::find_if(kRaces, [&](const RaceRow& row) {
        return row.event == g_next_event && row.track == track;
      });
      g_next_race = race != std::end(kRaces) ? race->id : 0;
    }
  } else if (starts("UPDATE AIPlayers SET isUsed = 1 WHERE Id=")) {
    const std::lock_guard lock(g_mutex);
    if (std::exchange(g_drawn, false)) {
      g_next_ids.clear();
    }
    const int id = number(after("Id="));
    if (std::ranges::find(g_next_ids, id) == g_next_ids.end()) {
      g_next_ids.push_back(id);
    }
  } else if (starts("UPDATE AIPlayers SET isUsed = 0")) {
    const std::lock_guard lock(g_mutex);
    g_next_ids.clear();
  } else if (starts("INSERT INTO Profile0_Career_PurchasedParts (")) {
    if (const char* at = after("VALUES (")) {
      const std::lock_guard lock(g_mutex);
      g_parts += !g_new_cars.contains(number(at));
    }
  } else if (starts("INSERT INTO Profile0_Career_Garage ")) {
    if (const char* at = after("VALUES (")) {
      const std::lock_guard lock(g_mutex);
      g_new_cars.insert(number(at));
    }
  } else if (starts("UPDATE Profile0_Career_Garage SET ClassID")) {
    // The car's numbers after a visit to the upgrade shop: one step, or more for a big jump.
    const char* const pi_at = after("PerformanceIndex = ");
    const std::string_view whole(text, strnlen(text, 4096));
    const size_t where = whole.rfind("WHERE Id");
    const std::lock_guard lock(g_mutex);
    const int parts = std::exchange(g_parts, 0);
    if (!pi_at || where == std::string_view::npos) {
      return;
    }
    const double pi = std::strtod(pi_at, nullptr);
    const size_t digit = whole.find_first_of("0123456789", where);
    const int garage = digit == std::string_view::npos ? 0 : number(text + digit);
    Load();
    // A car seen for the first time counts as one step: how far it came is unknown.
    const auto known = g_season.car_pi.find(garage);
    const bool first = known == g_season.car_pi.end();
    const double gain = first ? 0.0 : pi - known->second;
    const bool better = first || gain > 0.0005;
    g_season.car_pi[garage] = pi;
    if (parts <= 0) {
      Save();
      return;
    }
    const int steps = better ? std::clamp(int(std::lround(gain / 0.03)), 1, 3) : 0;
    REXLOG_INFO("AI career: {} parts went on car {} (PI {:.3f}, {:+.3f}): {} upgrade steps", parts,
                garage, pi, gain, steps);
    if (steps > 0) {
      g_season.PlayerUpgraded(steps);
    }
    Save();
  }
}

// --- The grid ---

void AssignGrid(uint8_t* base, uint32_t begin, uint32_t end, bool quick) {
  g_new_grid.store(true);
  const std::lock_guard lock(g_mutex);
  if (end <= begin || !InGuest(begin, end - begin) || end - begin > 64 * kEntrySize ||
      (end - begin) % kEntrySize != 0) {
    return;
  }
  Load();
  const auto off = [&](const char* why) {
    REXLOG_INFO("AI career: this race is not part of the season: {}", why);
    g_phase = Phase::kNone;
    g_active.store(false);
    g_briefing.reset();
    g_results.reset();
  };
  // A restart of a Quick Race is not set up again: no career event since tells it.
  quick |= g_quick.load() && g_next_event == 0 && g_next_race == 0;
  g_quick.store(quick);
  if (quick) {
    g_next_race = g_next_event = 0;  // a restart of it is no career race either
  }
  g_drawn = true;
  const uint32_t settings = Word(base, begin + 8);
  const uint32_t laps =
      InGuest(settings, kSettingsLaps + 4) ? Word(base, settings + kSettingsLaps) : 0;
  g_next_laps = laps <= 200 ? int(laps) : 0;
  g_quick_waits.store(quick && QuickEnabled() && end - begin > kEntrySize);
  const bool solo = std::ranges::find(kSoloEvents, g_next_event) != std::end(kSoloEvents);
  if (!Enabled() || quick || solo || (g_next_event == 0 && g_next_race == 0) ||
      !g_season.readable()) {
    off(quick              ? "a Quick Race"
        : !Enabled()       ? "switched off"
        : solo             ? "a Track Day or 1-on-1 event"
        : g_next_event == 0 && g_next_race == 0 ? "no career race was set up"
                           : "the season file cannot be used");
    return;
  }
  struct Car {
    uint32_t player = 0;
    int id = 0;  // 0: the human
    float key = 0;
    int slot = 0;
  };
  std::vector<Car> cars;
  for (uint32_t entry = begin; entry < end; entry += kEntrySize) {
    Car car;
    car.player = Word(base, entry);
    if (!InGuest(car.player, kGridSlot + 4)) {
      off("a grid entry without its driver");
      return;
    }
    car.key = Float(base, entry + 4);
    car.slot = base[car.player + kGridSlot];
    const std::string name = PlayerName(base, car.player);
    car.id = IdOf(name);
    // The draw as a check: the AI drivers' keys are 1 to N in the order they were drawn.
    const size_t drawn = size_t(std::lround(std::clamp(car.key, 0.0f, 64.0f)));
    const int drawn_id = drawn >= 1 && drawn <= g_next_ids.size() ? g_next_ids[drawn - 1] : 0;
    REXLOG_INFO("AI career: grid entry {:08X} slot {} key {:.1f}: \"{}\" (#{}), drawn #{}",
                car.player, car.slot, car.key, name, car.id, drawn_id);
    cars.push_back(car);
  }
  const auto humans = [&] { return std::ranges::count(cars, 0, &Car::id); };
  const bool by_name = humans() == 1;
  if (!by_name) {
    // The sort key instead: the AI drivers' 1 to N in the order the game drew them, 0 the human.
    for (Car& car : cars) {
      const size_t drawn = size_t(std::lround(std::max(0.0f, car.key)));
      car.id = drawn >= 1 && drawn <= g_next_ids.size() && AliasOf(g_next_ids[drawn - 1])
                   ? g_next_ids[drawn - 1]
                   : 0;
    }
  }
  std::set<int> distinct;
  for (const Car& car : cars) {
    distinct.insert(car.id);
  }
  if (cars.size() < 2 || humans() != 1 || distinct.size() != cars.size()) {
    off("its drivers are not the career's");
    return;
  }
  std::vector<int> ids;
  for (const Car& car : cars) {
    if (car.id) {
      ids.push_back(car.id);
    }
  }
  std::ranges::sort(ids);
  MakePlan(ids);

  // The grid: the championship upside down.
  std::ranges::sort(cars, {}, &Car::slot);
  std::vector<std::string> order;
  std::vector<int> slots;
  for (const Car& car : cars) {
    order.push_back(car.id ? std::string(AliasOf(car.id)->original) : std::string());
    slots.push_back(car.slot);
  }
  const std::vector<std::string> wanted =
      REXCVAR_GET(fm4_ai_career_grid) ? g_season.GridOrder(order) : order;
  std::string list;
  for (size_t i = 0; i < wanted.size(); ++i) {
    const size_t car = size_t(std::ranges::find(order, wanted[i]) - order.begin());
    base[cars[car].player + kGridSlot] = uint8_t(slots[i]);
    const int place = int(i) + 1;
    if (wanted[i].empty()) {
      g_plan.player_grid = place;
      list += std::format(" P{} YOU ({} pts)", place, g_plan.player_points);
      continue;
    }
    const auto driver = std::ranges::find(g_plan.drivers, wanted[i], &DriverPlan::name);
    driver->grid = place;
    list += std::format(" P{} {} ({} pts)", place, driver->label, driver->points);
  }
  g_phase = Phase::kGrid;
  g_active.store(true);
  LogPlan(by_name, wanted == order, list);

  ListDrivers();
  const DriverPlan* worst = nullptr;
  for (const DriverPlan& d : g_plan.drivers) {
    if (d.heat >= 2 && (!worst || d.heat > worst->heat)) {
      worst = &d;
    }
  }
  g_briefing_line = g_season.races == 0    ? Say("briefing.first")
                    : worst                ? Say("briefing.feud", worst->label)
                    : g_plan.momentum > 0  ? Say("briefing.hot")
                    : g_plan.momentum < 0  ? Say("briefing.cold")
                                           : Say("briefing.even");
  g_grid_line = Say(g_plan.player_grid > g_plan.cars - 2 && g_plan.player_points > 0 ? "grid.back"
                    : g_plan.player_grid <= 2 ? "grid.front"
                                              : "grid.middle");
  BuildBriefing();
}

bool QuickWaits() { return g_quick_waits.load(std::memory_order_relaxed); }

void QuickField(const std::vector<std::pair<std::string, int>>& grid) {
  const Paddock past = aireactions::PastMemory();
  const std::lock_guard lock(g_mutex);
  g_quick_waits.store(false);
  std::vector<FieldEntry> field;
  std::map<std::string, int> places;
  int player = 0;
  for (const auto& [name, place] : grid) {
    if (name.empty()) {
      player = place;
    } else if (places.emplace(name, place).second) {
      field.push_back(Entry(past, name));
    }
  }
  if (field.empty()) {
    return;
  }
  std::ranges::sort(field, {}, &FieldEntry::name);
  static std::mt19937 random{std::random_device{}()};
  RacePlan plan = QuickPlan(field, g_next_laps, random);
  KeepPicks(plan);
  g_plan = std::move(plan);
  g_plan.cars = int(grid.size());
  // No part of the season, but its past races tell how it may go.
  Load();
  g_plan.estimate = (g_season.readable() ? g_season : Season{}).Estimate(field, RacesIn(past));
  g_plan.player_expected = g_plan.estimate.place;
  g_plan.player_grid = player;
  std::string roles;
  for (DriverPlan& d : g_plan.drivers) {
    d.grid = places[d.name];
    if (d.rival || d.friendly) {
      roles += std::format(" {} P{} ({}{})", d.label, d.grid, d.rival ? "rival" : "friend",
                           d.target ? ", target" : "");
    }
  }
  REXLOG_INFO("AI career: a Quick Race, {} laps, {} cars, you P{}:{}", g_plan.laps, g_plan.cars,
              player, roles);
  ListDrivers();
  LogEstimate();
  g_briefing_line = Say("quick.briefing");
  BuildBriefing();
  g_phase = Phase::kGrid;
  g_active.store(true);
}

// --- The scenes ---

void SceneCreated(uint32_t scene) {
  if (scene) {
    const std::lock_guard lock(g_mutex);
    g_scenes[scene] = {};
    g_card_hidden = false;
  }
}

void SceneDestroyed(uint32_t scene) {
  const std::lock_guard lock(g_mutex);
  g_scenes.erase(scene);
}

void Tick(const uint8_t* base, double wall_seconds) {
  const std::lock_guard lock(g_mutex);
  // Its vtable is in place once the constructor has finished.
  bool pre = false, post = false;
  for (auto& [address, scene] : g_scenes) {
    if (scene.vtable == 0 && InGuest(address, 4)) {
      scene.vtable = Word(base, address);
      REXLOG_INFO("AI career: race menu scene {:08X} is {:08X}{}", address, scene.vtable,
                  scene.vtable == kPreRaceVtable    ? " (pre-race)"
                  : scene.vtable == kPostRaceVtable ? " (post-race)"
                                                    : "");
    }
    pre |= scene.vtable == kPreRaceVtable;
    post |= scene.vtable == kPostRaceVtable;
  }
  if (g_postrace && !post && g_paid) {
    // Back in the career: the purse's card has had its time.
    g_paid_at = std::min(g_paid_at, wall_seconds - kPaidSeconds + 1.0);
  }
  g_prerace = pre;
  g_postrace = post;
}

// --- The picker ---

void PadRead(uint8_t* base, uint32_t state, uint32_t result, bool menus) {
  if (!g_active.load(std::memory_order_relaxed) || result != 0 || !menus) {
    return;
  }
  const std::lock_guard lock(g_mutex);
  // X_INPUT_STATE: the packet number, then the big-endian buttons (the D-pad is the low 4 bits:
  // up, down, left, right), the triggers, the left stick at +8 to +11.
  uint8_t* const pad = base + state;
  constexpr uint16_t kA = 0x1000, kB = 0x2000;
  const uint16_t buttons = uint16_t(pad[4] << 8 | pad[5]);
  const uint16_t pressed = buttons & ~g_pad_previous;
  g_pad_previous = buttons;
  if ((pressed & kA) && g_phase == Phase::kGrid && g_prerace) {
    // Out of the way of the game's dialogs, but still there: A may only have woken the menu.
    if (std::exchange(g_picker_open, false) && g_briefing) {
      BuildBriefing();
    }
    return;
  }
  if (pressed & kA) {
    g_card_hidden = true;
  } else if (g_card_hidden && ((pressed & kB) || (g_prerace && (pressed & 8)))) {
    g_card_hidden = false;
    return;
  }
  if (g_card_hidden || g_phase != Phase::kGrid || !g_prerace || !g_briefing || g_listed.empty()) {
    return;
  }
  constexpr uint16_t kUp = 1, kDown = 2, kLeft = 4, kRight = 8;
  if (!g_picker_open) {
    if (pressed & kRight) {
      g_picker_open = true;
      REXLOG_INFO("AI career: the briefing is open");
      BuildBriefing();
    }
    pad[5] &= uint8_t(~kRight);
    return;
  }
  if (pressed & kUp) {
    g_picker = (g_picker + g_listed.size() - 1) % g_listed.size();
  }
  if (pressed & kDown) {
    g_picker = (g_picker + 1) % g_listed.size();
  }
  if (pressed & kRight) {
    const DriverPlan& d = g_plan.drivers[g_listed[g_picker]];
    if (g_plan.PickTarget(g_listed[g_picker])) {
      REXLOG_INFO("AI career: {} is the target{}", d.label,
                  d.rival ? " (a rival)" : d.friendly ? " (a friend)" : "");
    }
  }
  if (pressed & kLeft) {
    g_picker_open = false;
    REXLOG_INFO("AI career: the briefing is folded: the D-pad moves the menu");
  }
  if (pressed & 0x0F) {
    BuildBriefing();
  }
  // The menu must not move under the picker, by D-pad or stick.
  pad[5] &= uint8_t(~0x0F);
  std::memset(pad + 8, 0, 4);
}

// --- The race ---

bool Active() { return g_active.load(std::memory_order_relaxed); }

int Laps() {
  const std::lock_guard lock(g_mutex);
  return Active() ? g_plan.laps : 0;
}

bool TakeNewGrid() { return g_new_grid.exchange(false); }

bool PostRace() {
  const std::lock_guard lock(g_mutex);
  return g_postrace;
}

std::optional<DriverPlan> PlanFor(std::string_view name) {
  if (!Active()) {
    return std::nullopt;
  }
  const std::lock_guard lock(g_mutex);
  const DriverPlan* d = g_plan.Find(name);
  return d ? std::optional(*d) : std::nullopt;
}

BandOptions AdjustBand(BandOptions band) {
  if (!Active()) {
    return band;
  }
  const std::lock_guard lock(g_mutex);
  if (g_plan.momentum >= 2) {
    band.slow_field = false;
  } else if (g_plan.momentum < 0) {
    // Half a second sooner for each step down.
    const double sooner = -0.5 * g_plan.momentum;
    band.slow_from = std::max(0.0, band.slow_from - sooner);
    band.slow_full = std::max(1.0, band.slow_full - 2 * sooner);
  }
  return band;
}

void SetOff(double wall_seconds) {
  if (!Active()) {
    return;
  }
  const std::lock_guard lock(g_mutex);
  if (g_phase != Phase::kGrid) {
    return;
  }
  g_phase = Phase::kRacing;
  Card card{0.19f, 0.115f, 0.36f, 0.2f};  // beside the reputation, over the feed
  if (g_plan.quick) {
    card.rows.push_back(Flavor(Say("start.even")));
    card.rows.push_back(TargetRow(g_plan));
    card.rows.push_back(EstimateRow(g_plan));
    if (const std::string rivals = NamesOf(g_plan, &DriverPlan::rival); !rivals.empty()) {
      card.rows.push_back(Line(Kind::kText, "Rivals: " + rivals, kRed, {"1f5e1"}));
    }
    if (const std::string ally = NamesOf(g_plan, &DriverPlan::friendly); !ally.empty()) {
      card.rows.push_back(Line(Kind::kText, "Friend: " + ally, kGreen, {"1f91d"}));
    }
    g_banner = std::move(card);
    g_banner_at = wall_seconds;
    return;
  }
  card.rows.push_back(Flavor(Say(g_plan.momentum > 0   ? "start.hot"
                                 : g_plan.momentum < 0 ? "start.cold"
                                                       : "start.even")));
  card.rows.push_back(Line(Kind::kText,
                           std::format("Momentum {} {:+d}: {}", MomentumLabel(g_plan.momentum),
                                       g_plan.momentum, MomentumEffect(g_plan.momentum, g_tuning))));
  card.rows.push_back(Line(Kind::kText, FieldText(g_plan)));
  card.rows.push_back(TargetRow(g_plan));
  card.rows.push_back(EstimateRow(g_plan));
  g_banner = std::move(card);
  g_banner_at = wall_seconds;
}

bool WantsFinish() {
  const std::lock_guard lock(g_mutex);
  return g_phase == Phase::kRacing;
}

void Finish(std::vector<FinishEntry> order) {
  const std::lock_guard lock(g_mutex);
  if (g_phase != Phase::kRacing) {
    return;
  }
  // A car whose name was not found takes the one left over.
  std::vector<std::string> left;
  for (const DriverPlan& d : g_plan.drivers) {
    if (std::ranges::find(order, d.name, &FinishEntry::name) == order.end()) {
      left.push_back(d.name);
    }
  }
  bool player = false;
  for (FinishEntry& entry : order) {
    if (entry.name == "?" && !g_plan.quick) {
      if (left.empty()) {
        REXLOG_WARN("AI career: a car in the finish is nobody's; the race is not counted");
        return;
      }
      entry.name = left.front();
      left.erase(left.begin());
    }
    player |= entry.name.empty();
  }
  if (!player) {
    return;
  }
  if (g_plan.quick) {
    g_outcome = QuickFinish(g_plan, order);
  } else {
    g_next = g_season;
    g_outcome = g_next.Finish(g_plan, order, g_tuning);
  }
  g_order = order;
  g_phase = Phase::kFinished;
  std::string list;
  for (const FinishEntry& entry : order) {
    list += std::format(" {} ({:+.1f} s{})", entry.name.empty() ? "YOU" : LabelOf(entry.name),
                        entry.gap, entry.wrongs ? std::format(", {} wrongs", entry.wrongs)
                                                : std::string());
  }
  REXLOG_INFO("AI career: finished P{} of {} (expected P{}):{}", g_outcome.place, g_outcome.cars,
              g_outcome.expected, list);
  for (const BountyResult& bounty : g_outcome.bounties) {
    REXLOG_INFO("AI career:   target {} {}: {} CR", bounty.label, bounty.hit ? "beaten" : "missed",
                bounty.credits);
  }
  for (const SeasonChange& change : g_outcome.changes) {
    REXLOG_INFO("AI career:   {}", change.text);
  }
  REXLOG_INFO("AI career:   {} CR on top of the winnings once the race is booked",
              g_outcome.credits);
  BuildResults();
}

uint32_t Payout(uint32_t amount, double wall_seconds) {
  const std::lock_guard lock(g_mutex);
  if (g_phase != Phase::kFinished) {
    return amount;
  }
  if (g_plan.quick) {
    g_phase = Phase::kNone;
    g_active.store(false);
    REXLOG_INFO("AI career: a Quick Race: {} CR from the game, nothing added or kept", amount);
    return amount;
  }
  g_season = std::move(g_next);
  g_next = Season{};
  g_phase = Phase::kPaid;
  g_active.store(false);
  Save();
  const uint32_t total = amount + uint32_t(std::max(0, g_outcome.credits));
  REXLOG_INFO("AI career: race booked: {} CR winnings + {} CR bounties = {} CR", amount,
              g_outcome.credits, total);
  Card card{0.225f, 0.845f, 0.53f, 0.14f};
  if (g_outcome.credits > 0) {
    const bool hit = !g_outcome.bounties.empty() && g_outcome.bounties.front().hit;
    card.rows.push_back(Flavor(hit ? Say(HitSituation(g_outcome.bounties.front()),
                                         g_outcome.bounties.front().label)
                                   : Say("result.win")));
    card.rows.push_back(Line(Kind::kText,
                             std::format("{} paid: {} on top of the race winnings",
                                         hit && g_outcome.win_bonus ? "Bounty and win bonus"
                                         : hit                      ? "Bounty"
                                                                    : "Win bonus",
                                         Credits(g_outcome.credits)),
                             kGold));
  } else {
    card.rows.push_back(Flavor(Say(g_outcome.standing_after == 1 ? "standings.lead"
                                                                 : "standings.chase")));
  }
  card.rows.push_back(Line(Kind::kText, std::format("Championship: {} with {} points",
                                                    Ordinal(g_outcome.standing_after),
                                                    g_season.player.points)));
  if (REXCVAR_GET(fm4_ai_career_cards)) {
    g_paid = std::move(card);
    g_paid_at = wall_seconds;
  }
  return total;
}

std::string Label(std::string_view name) { return LabelOf(name); }

void TellBonds(std::vector<BondNotice> notices, double wall_seconds) {
  if (notices.empty()) {
    return;
  }
  const std::lock_guard lock(g_mutex);
  std::vector<CardRow> rows;
  for (const BondNotice& notice : notices) {
    const std::string name = LabelOf(notice.bond.name);
    const bool rival = notice.bond.kind == BondKind::kNewRival;
    std::string title, effect;
    uint32_t color = kDim;
    SpokenLine line = notice.line;
    switch (notice.bond.kind) {
      case BondKind::kNewRival:
      case BondKind::kNewFriend:
        title = std::format("NEW {}: {}", rival ? "RIVAL" : "FRIEND", name);
        line.text = std::format("{}: \"{}\"", name, line.text);
        effect = std::format("As your target: bounty x{:.2g}. {}",
                             rival ? g_tuning.bounty_rival : g_tuning.bounty_friend,
                             rival ? RivalEffect() : FriendEffect(notice.bond.name));
        if (!notice.bond.replaced.empty()) {
          effect += std::format(". {} is no longer your rival", LabelOf(notice.bond.replaced));
        }
        color = rival ? kRed : kGreen;
        break;
      case BondKind::kRivalOver:
        title = "RIVALRY OVER: " + name;
        line = Say("bond.rivalover", name);
        effect = name + " races you like anyone else again";
        break;
      case BondKind::kFriendOver:
        title = "FRIENDSHIP OVER: " + name;
        line = Say("bond.friendover", name);
        effect = name + " no longer moves over for you";
        break;
    }
    REXLOG_INFO("AI career: {}: {} / {}", title, line.text, effect);
    rows.push_back(Line(Kind::kTable, title, color,
                        notice.bond.kind == BondKind::kNewRival    ? std::vector<std::string>{"1f5e1"}
                        : notice.bond.kind == BondKind::kNewFriend ? std::vector<std::string>{"1f91d"}
                                                                   : std::vector<std::string>{}));
    rows.push_back(Flavor(line));
    rows.push_back(Line(Kind::kText, effect));
  }
  if (!REXCVAR_GET(fm4_ai_career_cards)) {
    return;
  }
  if (g_phase == Phase::kFinished && g_results) {
    // Under the result's title, as well.
    auto& result = g_results->rows;
    result.insert(result.begin() + 1, Gap());
    result.insert(result.begin() + 1, rows.begin(), rows.end());
  }
  Card card{0.19f, 0.115f, 0.5f, 0.45f};
  card.rows = std::move(rows);
  g_notice = std::move(card);
  g_notice_at = wall_seconds;
}

void RaceOver() {
  const std::lock_guard lock(g_mutex);
  // A restart has its new grid already (kGrid); a race left without its payout does not count.
  if (g_phase == Phase::kRacing || g_phase == Phase::kFinished) {
    REXLOG_INFO("AI career: {}", g_plan.quick ? "the Quick Race is over: nothing is kept"
                                              : "the race ended without being booked: the season "
                                                "stays as it was");
    g_phase = Phase::kNone;
    g_active.store(false);
  }
  g_banner.reset();
}

// --- The overlay ---

// The notice has its own card until the result shows it.
bool NoticeAlone() { return !(g_phase == Phase::kFinished && g_postrace && g_results); }

std::vector<Card> VisibleCards(double wall_seconds) {
  const std::lock_guard lock(g_mutex);
  std::vector<Card> cards;
  if (g_phase == Phase::kGrid && g_prerace && g_briefing && !g_card_hidden) {
    cards.push_back(*g_briefing);
  }
  if (g_phase == Phase::kFinished && g_postrace && g_results && !g_card_hidden) {
    cards.push_back(*g_results);
  } else if (g_phase == Phase::kFinished && g_postrace && g_results) {
    Card hint{0.29f, 0.9f, 0.24f, 0.05f};
    hint.rows.push_back(Line(Kind::kHint, g_plan.quick ? "B: back to the race result"
                                                : "B: back to the season result", kDim));
    cards.push_back(std::move(hint));
  }
  const auto fading = [&](const std::optional<Card>& card, double at, double seconds) {
    if (const float alpha = card ? FadeAlpha(wall_seconds - at, seconds) : 0.0f; alpha > 0) {
      cards.push_back(*card);
      cards.back().alpha = alpha;
    }
  };
  fading(g_banner, g_banner_at, kBannerSeconds);
  fading(g_paid, g_paid_at, kPaidSeconds);
  if (NoticeAlone()) {
    fading(g_notice, g_notice_at, kNoticeSeconds);
  }
  return cards;
}

bool Showing(double wall_seconds) {
  const std::lock_guard lock(g_mutex);
  return (g_phase == Phase::kGrid && g_prerace && g_briefing && !g_card_hidden) ||
         (g_phase == Phase::kFinished && g_postrace && g_results) ||
         (g_banner && wall_seconds - g_banner_at < kBannerSeconds) ||
         (g_paid && wall_seconds - g_paid_at < kPaidSeconds) ||
         (g_notice && NoticeAlone() && wall_seconds - g_notice_at < kNoticeSeconds);
}

void DrawSection() {
  const std::lock_guard lock(g_mutex);
  Load();
  if (!g_season.readable()) {
    ImGui::TextUnformatted("career-season.txt is from a newer version: the season is off.");
    return;
  }
  const SeasonTuning tuning = Tuning();
  static const SpokenLine lead = Say("standings.lead"), chase = Say("standings.chase");
  const int standing = g_season.StandingOf("");
  ImGui::TextWrapped("%s", (standing == 1 ? lead : chase).text.c_str());
  const int level = std::min(g_season.field_level, tuning.field_levels);
  ImGui::Text("%d races. You are %s with %d points. Bounties earned: %s.", g_season.races,
              Ordinal(standing).c_str(), g_season.player.points,
              Credits(g_season.bounty_bank).c_str());
  ImGui::Text("Field level %d: every driver %s skill.", level,
              Percent(tuning.field_skill * float(level)).c_str());
  ImGui::Text("Momentum %s %+d: %s.", std::string(MomentumLabel(g_season.momentum)).c_str(),
              g_season.momentum, MomentumEffect(g_season.momentum, tuning).c_str());
  ImGui::Text("Your garage +%d, last upgrade %d races ago.", g_season.player.garage,
              g_season.since_upgrade);

  ImGui::SeparatorText("Standings");
  const Paddock past = aireactions::PastMemory();
  constexpr ImGuiTableFlags kFlags =
      ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit;
  if (ImGui::BeginTable("career_standings", 11, kFlags)) {
    for (const char* header : {"", "Driver", "Points", "Wins", "Podiums", "Races", "Rating", "Form",
                               "Grudge", "Garage", "Studied"}) {
      ImGui::TableSetupColumn(header);
    }
    ImGui::TableHeadersRow();
    int place = 0;
    for (const StandingRow& row : g_season.Standings()) {
      ImGui::TableNextRow();
      const auto cell = [](const std::string& text) {
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(text.c_str());
      };
      cell(std::to_string(++place));
      const aireactions::DriverRecord* const record = row.driver ? past.Find(row.name) : nullptr;
      const bool rival = record && past.Rival(*record), ally = record && past.Friend(*record);
      ImGui::TableNextColumn();
      ImGui::TextColored(rival  ? ImVec4(1.0f, 0.48f, 0.4f, 1.0f)
                         : ally ? ImVec4(0.48f, 0.86f, 0.55f, 1.0f)
                                : ImGui::GetStyleColorVec4(ImGuiCol_Text),
                         "%s%s", row.driver ? LabelOf(row.name).c_str() : "YOU",
                         rival ? " (rival)" : ally ? " (friend)" : "");
      cell(std::to_string(row.racer->points));
      cell(std::to_string(row.racer->wins));
      cell(std::to_string(row.racer->podiums));
      cell(std::to_string(row.racer->starts));
      cell(std::format("{:.0f}", row.racer->rating));
      cell(FormText(row.racer->form));
      cell(row.driver ? std::string(size_t(row.driver->heat), '*') : "");
      cell(std::format("+{}", row.racer->garage));
      cell(row.driver && row.driver->studied > 0 ? Percent(row.driver->studied) : "");
    }
    ImGui::EndTable();
  }

  if (ImGui::TreeNode("Last races")) {
    for (auto race = g_season.log.rbegin(); race != g_season.log.rend(); ++race) {
      std::string list;
      for (size_t i = 0; i < race->finish.size(); ++i) {
        list += std::format("{}{} {}", i ? ", " : "", i + 1,
                            race->finish[i].empty() ? "YOU" : LabelOf(race->finish[i]));
      }
      for (const auto& target : race->targets) {
        list += std::format("{} {} {}", &target == race->targets.data() ? ".  Target:" : ",",
                            LabelOf(target.name), target.hit ? Credits(target.credits) : "missed");
      }
      ImGui::BulletText("Event %d, race %d: %s", race->event, race->race, list.c_str());
    }
    ImGui::TreePop();
  }

  if (ImGui::TreeNode("Numbers (from the next race on)")) {
    for (const Slider& slider : kSliders) {
      if (slider.group) {
        ImGui::SeparatorText(slider.group);
      }
      float value = std::strtof(rex::cvar::GetFlagByName(slider.cvar).c_str(), nullptr);
      ImGui::SetNextItemWidth(200.0f);
      if (ImGui::SliderFloat(slider.label, &value, slider.low, slider.high, slider.format)) {
        rex::cvar::SetFlagByName(slider.cvar, std::format("{}", slider.count ? std::round(value)
                                                                             : value));
      }
      if (ImGui::IsItemDeactivatedAfterEdit()) {
        REXLOG_INFO("AI career: {} = {}", slider.cvar, value);
      }
    }
    if (ImGui::Button("Reset all to the defaults##career")) {
      const SeasonTuning defaults;
      for (const Slider& slider : kSliders) {
        rex::cvar::SetFlagByName(
            slider.cvar, std::format("{:.4g}", slider.number ? defaults.*slider.number / slider.scale
                                                             : float(defaults.*slider.count)));
      }
      REXLOG_INFO("AI career: numbers reset to the defaults");
    }
    ImGui::TreePop();
  }
}

}  // namespace fm4_static_recomp::aicareer
