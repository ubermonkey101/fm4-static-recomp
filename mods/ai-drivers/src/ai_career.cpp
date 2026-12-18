// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "ai_career.h"
#include "quick_race_laps.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cctype>
#include <charconv>
#include <chrono>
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

#include "ai_gist.h"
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
REXCVAR_DEFINE_BOOL(fm4_ai_other_drivers, true, "Forza Motorsport 4",
                    "Play Career: GO RACE's RIVALS is the OTHER DRIVERS page (the season's drivers)");
REXCVAR_DEFINE_INT32(fm4_ai_spike_pi_steps, 0, "Forza Motorsport 4",
                     "Diagnostics: every car shows this many upgrade steps more PI");
REXCVAR_DEFINE_BOOL(fm4_ai_extra_lap, true, "Forza Motorsport 4",
                    "Every lapped race, career or Quick Race, runs one lap longer (Rev 1)");
REXCVAR_DEFINE_BOOL(fm4_ai_career_grid, true, "Forza Motorsport 4",
                    "Career season: the grid is the championship's order (the leader starts on "
                    "pole, the player included)");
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
FM4_SEASON_NUMBER(finish_share, 33.3, "what finishing alone pays, in percent of the game's winnings");
FM4_SEASON_NUMBER(second_pay, 105, "beating the target from 2nd pays this percent of the winnings");
FM4_SEASON_NUMBER(first_pay, 110, "beating the target from 1st pays this percent of the winnings");
FM4_SEASON_NUMBER(rival_bonus, 10.0, "on top for a rival target, in percent of the winnings");
FM4_SEASON_NUMBER(friend_pay, 50, "what a friend target adds, in percent of the usual");
FM4_SEASON_NUMBER(usual_winnings, 2.6, "the winnings estimate before a race, in first prizes");
FM4_SEASON_NUMBER(bounty_floor, 0.5, "an easy target below the podium pays at least this share");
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
constexpr uint32_t kSettingsTrack = 0x4;
constexpr uint32_t kGridSlot = 0x30C8;
constexpr uint32_t kPlayerPi = 0x3278;  // the car's performance index, raw (0 to 1)
// The race's car list the menus show (sub_824A2BB8 fills it from CPlayer: class at +0x3274, PI,
// names): its pointer, then entries from +784 to +788, each with its CPlayer at +16 and the
// copied record at +20 {class, PI, ...}.
constexpr uint32_t kCarListPointer = 0x82DC3844;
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

void SetFloat(uint8_t* base, uint32_t address, float value) {
  const uint32_t word = std::byteswap(std::bit_cast<uint32_t>(value));
  std::memcpy(base + address, &word, 4);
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
    {"Money", "For finishing", FM4_SEASON_SLIDER(finish_share), 0, 100, "%.0f%%", 0.01f,
     &SeasonTuning::finish_share},
    {nullptr, "Target beaten, 2nd", FM4_SEASON_SLIDER(second_pay), 100, 150, "%.0f%%", 0.01f,
     &SeasonTuning::second_pay},
    {nullptr, "Target beaten, 1st", FM4_SEASON_SLIDER(first_pay), 100, 150, "%.0f%%", 0.01f,
     &SeasonTuning::first_pay},
    {nullptr, "Rival target bonus", FM4_SEASON_SLIDER(rival_bonus), 0, 50, "+%.0f%%", 0.01f,
     &SeasonTuning::rival_bonus},
    {nullptr, "Friend target adds", FM4_SEASON_SLIDER(friend_pay), 0, 100, "%.0f%%", 0.01f,
     &SeasonTuning::friend_pay},
    {nullptr, "Winnings estimate", FM4_SEASON_SLIDER(usual_winnings), 1, 5, "x%.1f prize", 1,
     &SeasonTuning::usual_winnings},
    {nullptr, "Easy target, at least", FM4_SEASON_SLIDER(bounty_floor), 0, 1, "x%.2f", 1,
     &SeasonTuning::bounty_floor},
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
int g_next_laps = 0;  // as the game sets the race up, before the extra lap: World Tour shortens
std::atomic<int> g_run_laps{0};  // as the race runs them
bool g_drawn = false;              // the grid used g_next_ids: the next draw starts a new list
std::vector<int> g_next_ids;       // AIPlayers.Id in the order the game marked them used
int g_parts = 0;                   // parts bought since the car's row was last written
std::set<int> g_new_cars;          // garage rows made this session: their parts came with them

Phase g_phase = Phase::kNone;
std::atomic<bool> g_active{false};
std::atomic<bool> g_new_grid{false};
std::atomic<bool> g_quick{false};  // the last grid was a Quick Race's
// The race's results object, and the earnings screen's lines for the season's money.
uint8_t* g_results_base = nullptr;
uint32_t g_results = 0;
std::string g_earnings_target;  // "Target beaten: NAME", empty when the rows are the game's
std::chrono::steady_clock::time_point g_earnings_until;
constexpr uint16_t kDifficultyKey = 0x98;  // InGame's IDS_Difficulty
constexpr uint16_t kFeatsKey = 0x5507;     // InGame's IDS_RaceFeats
// The results object's rows: the place's pay, damage, race feats, the total, difficulty.
constexpr uint32_t kResultPlace = 0x48, kResultDamage = 0x4C, kResultFeats = 0x50,
                   kResultTotal = 0x54, kResultDifficulty = 0x70;
std::atomic<bool> g_quick_waits{false};  // and its briefing waits for the drivers' names
bool g_briefed = false;  // the briefing came up by itself on this race's pre-race menu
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
constexpr size_t kNoPick = size_t(-1);
size_t g_picker = kNoPick;            // in g_listed; none until up or down
bool g_step_down = false;             // the menu's cursor goes to the button below BRIEFING
int g_step_reads = 0;
std::vector<size_t> g_listed;         // drivers, in start order
std::map<size_t, SpokenLine> g_about;  // what the paddock says of a driver, once picked
SpokenLine g_briefing_line, g_odds_line, g_result_line;
uint16_t g_pad_previous = 0;

std::optional<Card> g_briefing, g_banner;
double g_banner_at = -1e9;
std::vector<Card> g_debrief;  // built when it is first opened after a finish
std::optional<uint32_t> g_winnings;  // the race's own, once the game has them
std::vector<CardRow> g_bond_rows;  // rivalries and friendships the race began or ended

// What the menu's own BRIEFING or DEBRIEF button opened. It has the pad until it closes, and
// until the button that closed it is let go.
enum class Panel { kNone, kBriefing, kDrivers };
// The OTHER DRIVERS page (Play Career's GO RACE, in place of RIVALS): the menu it is on, the item
// the pad is on (0 WORLD TOUR, 1 EVENT LIST, 2 OTHER DRIVERS), and the page's first row.
bool g_gorace_menu = false;
int g_gorace_item = 0;
uint16_t g_menu_previous = 0;
size_t g_drivers_scroll = 0;
std::optional<Card> g_drivers_page;
constexpr size_t kDriversShown = 14;
Panel g_panel = Panel::kNone;
enum class PanelPad { kOff, kOpen, kClosing };
std::atomic<PanelPad> g_panel_pad{PanelPad::kOff};
std::atomic<double> g_panel_seen{-1e9};  // when a panel was last open (HostSeconds)
std::optional<Card> g_notice;  // a rivalry or a friendship began or ended
double g_notice_at = -1e9;
constexpr double kNoticeSeconds = 12.0;
constexpr double kBannerSeconds = 6.0;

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

// The game's menu colours; red and green are a rival's and a friend's.
constexpr uint32_t kWhite = 0xF4F4F4, kGray = 0xB8B8B8, kDim = 0x8E8E8E, kKhaki = 0x9E926C,
                   kRed = 0xFF6A55, kGreen = 0x7BDC8C;

using Kind = CardRow::Kind;

CardRow Line(Kind kind, std::string text, uint32_t color = kWhite,
             std::vector<std::string> icons = {}) {
  return {kind, {{0.0f, std::move(text), color, std::move(icons)}}};
}
// Words only: on the cards an emoji means a rival or a friend.
CardRow Flavor(const SpokenLine& line) { return Line(Kind::kFlavor, line.text, kWhite); }
CardRow Gist(std::string text) { return Line(Kind::kText, std::move(text), kGray); }
CardCell Stat(float x, const char* label, std::string value, uint32_t color = kWhite,
              std::vector<std::string> icons = {}) {
  CardCell cell{x, std::move(value), color, std::move(icons)};
  cell.label = label;
  return cell;
}
struct Prompt {
  const char* button;
  const char* words;
};
CardRow Prompts(std::initializer_list<Prompt> prompts) {
  CardRow row{Kind::kPrompts, {}};
  for (const Prompt& prompt : prompts) {
    CardCell cell{0, prompt.words, kDim};
    cell.button = prompt.button;
    row.cells.push_back(std::move(cell));
  }
  return row;
}
CardRow Title(const char* title, std::string right) {
  CardRow row = Line(Kind::kTitle, title, kWhite);
  row.cells.push_back({1.0f, std::move(right), kKhaki, {}, true});
  return row;
}
CardRow Header(std::initializer_list<std::pair<float, const char*>> columns) {
  CardRow row{Kind::kHeader, {}};
  for (const auto& [x, words] : columns) {
    row.cells.push_back({x, words, kKhaki});
  }
  return row;
}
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
  // Only a rival stands out: the target's mark must not have to compete with a friend's.
  uint32_t color(uint32_t other) const { return rival ? kRed : other; }
  std::string words() const { return rival ? ", your rival" : friendly ? ", your friend" : ""; }
  // RIVAL or FRIEND
  CardCell Tag(float x) const {
    return {x, rival ? "RIVAL" : "FRIEND", color(kGray), icons(), false, true};
  }
};

CardCell TargetTag(float x) { return {x, "TARGET", kWhite, {"1f3af"}, false, true}; }

// A driver's tags on a row of the grid.
void AddTags(CardRow& row, const DriverPlan& d) {
  if (const Bonded bond(d); bond) {
    row.cells.push_back(bond.Tag(0.20f));
    row.tint = bond.rival ? kRed : 0;
  }
  if (d.target) {
    row.cells.push_back(TargetTag(0.30f));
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

// The race at a glance.
CardRow Glance(const RacePlan& plan) {
  const auto& e = plan.estimate;
  CardRow row{Kind::kStats,
              {Stat(0.0f, "START", std::format("{} of {}", Ordinal(plan.player_grid), plan.cars)),
               Stat(0.16f, "ESTIMATED FINISH",
                    e.low == e.high ? Ordinal(e.place)
                                    : std::format("{} ({} to {})", Ordinal(e.place), Ordinal(e.low),
                                                  Ordinal(e.high)))}};
  if (const DriverPlan* const d = plan.Target()) {
    const Bonded bond(*d);
    row.cells.push_back(Stat(0.44f, "TARGET", d->label, bond.color(kWhite), bond.icons()));
    if (!plan.quick) {
      row.cells.push_back(Stat(0.72f, "TARGET ADDS ABOUT", Credits(d->bounty)));
    }
  } else {
    row.cells.push_back(Stat(0.44f, "TARGET", "None yet", kDim));
  }
  return row;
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
  if (!rivals.empty()) {
    const bool one = !rivals.contains(',');
    rows.push_back(Line(Kind::kText,
                        std::format("{}: {}. {} race{} you harder and chase{} you down{}",
                                    one ? "Your rival" : "Your rivals", rivals, one ? "Will" : "They",
                                    "", "", plan.quick ? "." : ", and pay a bonus as your target."),
                        kRed, {"1f5e1"}));
  }
  if (!friends.empty()) {
    rows.push_back(Line(Kind::kText,
                        std::format("Your friend: {}. Often moves over for you{}", friends,
                                    plan.quick ? "." : ", so pays less as your target."),
                        kGray, {"1f91d"}));
  }
}

CardRow PickerPrompts() {
  return Prompts({{"A", "MAKE TARGET"}, {"U", "DRIVER"}, {"B", "BACK"}});
}

void BuildQuickBriefing() {
  Card card{0.278f, 0.045f, 0.695f, 0.91f};
  auto& rows = card.rows;
  const RacePlan& plan = g_plan;
  rows.push_back(Title("RACE BRIEFING", "QUICK RACE"));
  rows.push_back(Flavor(g_briefing_line));
  rows.push_back(Glance(plan));
  AddBonds(rows, plan);
  rows.push_back(Flavor(g_odds_line));
  rows.push_back(Gist(aireactions::EstimateGist(plan.estimate)));
  rows.push_back(Header({{0.0f, "POS"}, {0.08f, "DRIVER"}, {0.42f, "TEMPERAMENT"}}));
  bool you = false;
  const auto player_row = [&] {
    you = true;
    rows.push_back({Kind::kTable, {{0.0f, Ordinal(plan.player_grid), kWhite}, {0.08f, "YOU", kWhite}}});
  };
  for (size_t i = 0; i < g_listed.size(); ++i) {
    const DriverPlan& d = plan.drivers[g_listed[i]];
    if (!you && d.grid > plan.player_grid) {
      player_row();
    }
    const uint32_t color = Bonded(d).color(d.target ? kWhite : kGray);
    std::string temperament(TemperamentName(PersonalityFor(d.name).temperament));
    if (!temperament.empty()) {
      temperament[0] = char(std::toupper(static_cast<unsigned char>(temperament[0])));
    }
    CardRow row{Kind::kTable,
                {{0.0f, Ordinal(d.grid), color},
                 {0.08f, d.label, color},
                 {0.42f, std::move(temperament), color}}};
    AddTags(row, d);
    row.selected = i == g_picker;
    rows.push_back(std::move(row));
  }
  if (!you) {
    player_row();
  }
  rows.push_back(Gap());
  if (g_picker < g_listed.size()) {
    rows.push_back(Flavor(About(g_listed[g_picker])));
  }
  rows.push_back(Gist("Finish ahead of your target. This one is for fun: no credits, and nothing is "
                      "kept."));
  rows.push_back(PickerPrompts());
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
  Card card{0.278f, 0.045f, 0.695f, 0.91f};  // right of the menu
  auto& rows = card.rows;
  const RacePlan& plan = g_plan;
  rows.push_back(Title("RACE BRIEFING", std::format("SEASON RACE {}", g_season.races + 1)));
  rows.push_back(Flavor(g_briefing_line));
  rows.push_back(Gist(aireactions::FieldGist(plan, g_tuning)));
  rows.push_back(Glance(plan));
  rows.push_back(Flavor(g_odds_line));
  rows.push_back(Gist(aireactions::EstimateGist(plan.estimate)));
  AddBonds(rows, plan);
  rows.push_back(Header({{0.0f, "POS"}, {0.08f, "DRIVER"}, {0.42f, "TODAY"}, {0.74f, "EXPECTED"},
                         {0.86f, "PAYS"}}));
  bool you = false;
  const auto player_row = [&] {
    you = true;
    rows.push_back({Kind::kTable, {{0.0f, Ordinal(plan.player_grid), kWhite},
                                   {0.08f, "YOU", kWhite},
                                   {0.74f, Ordinal(plan.player_expected), kWhite}}});
  };
  for (size_t i = 0; i < g_listed.size(); ++i) {
    const DriverPlan& d = plan.drivers[g_listed[i]];
    if (!you && d.grid > plan.player_grid) {
      player_row();
    }
    const uint32_t color = Bonded(d).color(d.target ? kWhite : kGray);
    const std::string today = aireactions::DriverGist(d);
    CardRow row{Kind::kTable,
                {{0.0f, Ordinal(d.grid), color},
                 {0.08f, d.label, color},
                 {0.42f, today, today == "As usual" ? kDim : color},
                 {0.74f, Ordinal(d.expected), color},
                 {0.86f, Credits(d.bounty), d.target ? kWhite : kGray}}};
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
    rows.push_back(Gist(std::format("Finish ahead of {} to add about {}{}. Finishing alone pays "
                                    "about a third of a race's money.",
                                    d.label, Credits(d.bounty),
                                    d.rival      ? ", rival bonus included"
                                    : d.friendly ? ", less than usual because they help you"
                                                 : "")));
  }
  rows.push_back(PickerPrompts());
  g_briefing = std::move(card);
}

std::string_view HitSituation(const BountyResult& bounty) {
  return !bounty.hit       ? "bounty.none"
         : bounty.rival    ? "bounty.rival"
         : bounty.friendly ? "bounty.friend"
                           : "bounty.hit";
}

SpokenLine ResultLine(const RaceOutcome& out) {
  const int better = out.expected - out.place;
  return Say(out.place == 1   ? "result.win"
             : out.place <= 3 ? "result.podium"
             : better >= 2    ? "result.good"
             : better <= -2   ? "result.poor"
                              : "result.expected");
}

// The finish at a glance.
CardRow ResultGlance(const RaceOutcome& out) {
  CardRow row{Kind::kStats,
              {Stat(0.0f, "FINISHED", std::format("{} of {}", Ordinal(out.place), out.cars)),
               Stat(0.24f, "ESTIMATED", Ordinal(out.expected))}};
  if (!out.bounties.empty()) {
    const BountyResult& target = out.bounties.front();
    const Bonded bond(target);
    row.cells.push_back(Stat(0.44f, "TARGET", target.label, bond.color(kWhite), bond.icons()));
    row.cells.push_back(Stat(0.74f, "RESULT", target.hit ? "Beaten" : "Missed"));
  }
  return row;
}

void BuildQuickDebrief() {
  const RaceOutcome& out = g_outcome;
  Card card{0.278f, 0.045f, 0.695f, 0.91f};
  auto& rows = card.rows;
  rows.push_back(Title("DEBRIEF", "QUICK RACE"));
  rows.push_back(Flavor(out.bounties.empty() ? ResultLine(out)
                                             : Say(out.bounties.front().hit ? "quick.hit" : "quick.none",
                                                   out.bounties.front().label)));
  rows.push_back(ResultGlance(out));
  rows.insert(rows.end(), g_bond_rows.begin(), g_bond_rows.end());
  rows.push_back(Header({{0.0f, "POS"}, {0.08f, "DRIVER"}, {0.42f, "AGAINST YOU"}}));
  for (size_t i = 0; i < g_order.size(); ++i) {
    const DriverPlan* d = g_plan.Find(g_order[i].name);
    if (d && (d->target || d->rival || d->friendly)) {
      const uint32_t color = Bonded(*d).color(kWhite);
      CardRow row{Kind::kTable,
                  {{0.0f, Ordinal(int(i) + 1), color},
                   {0.08f, d->label, color},
                   {0.42f, int(i) + 1 < out.place ? "Finished ahead of you" : "You beat them", color}}};
      AddTags(row, *d);
      rows.push_back(std::move(row));
    }
  }
  rows.push_back(Gap());
  rows.push_back(Gist("A Quick Race: no credits, and nothing is kept."));
  g_debrief = {std::move(card)};
}

// The debrief: the winnings on the left, what the race changed on the right.
void BuildDebrief() {
  const RaceOutcome& out = g_outcome;
  const Season& season = g_next;  // it takes over once the race is booked
  Card left{0.278f, 0.045f, 0.3f, 0.91f};
  left.rows.push_back(Title("DEBRIEF", std::format("RACE {}", season.races)));
  left.rows.push_back(Flavor(g_result_line));
  left.rows.push_back({Kind::kStats,
                       {Stat(0.0f, "FINISHED", std::format("{} of {}", Ordinal(out.place), out.cars)),
                        Stat(0.5f, "ESTIMATED", Ordinal(out.expected))}});
  if (g_winnings) {
    // What the race pays, until the game's own earnings screen lists it.
    const RaceMoney paid = PayFor(*g_winnings, out, g_tuning);
    const auto money = [&](std::string what, int64_t credits, uint32_t color = kGray,
                           std::vector<std::string> icons = {}) {
      left.rows.push_back({Kind::kTable, {{0.0f, std::move(what), color, std::move(icons)},
                                          {1.0f, Credits(credits), kWhite, {}, true}}});
    };
    left.rows.push_back(Header({{0.0f, "WINNINGS"}}));
    money("Finishing", paid.finish);
    if (!out.bounties.empty()) {
      const BountyResult& target = out.bounties.front();
      const Bonded bond(target);
      money(std::format("{} {}", target.hit ? "Target beaten:" : "Target missed:", target.label),
            paid.target, bond.color(kGray), bond.icons());
      if (paid.rival) {
        money("Rival bonus", paid.rival, kRed);
      }
    }
  }
  left.rows.push_back(Header({{0.0f, "CHAMPIONSHIP"}}));
  left.rows.push_back(Flavor(Say(out.standing_after == 1   ? "standings.lead"
                                  : out.standing_after <= 5 ? "standings.chase"
                                                            : "standings.far")));
  const bool moved = out.standing_after != out.standing_before && season.races > 1;
  left.rows.push_back({Kind::kStats,
                       {Stat(0.0f, "POSITION",
                             moved ? std::format("{} (was {})", Ordinal(out.standing_after),
                                                 Ordinal(out.standing_before))
                                   : Ordinal(out.standing_after)),
                        Stat(0.5f, "POINTS", std::format("{} (+{})", season.player.points,
                                                         out.points))}});

  Card right{0.586f, 0.045f, 0.387f, 0.91f};
  right.rows.push_back(Title("WHAT CHANGED", "FOR THE NEXT RACE"));
  if (!g_bond_rows.empty()) {
    right.rows.push_back(Header({{0.0f, "RIVALS AND FRIENDS"}}));
    right.rows.insert(right.rows.end(), g_bond_rows.begin(), g_bond_rows.end());
  }
  for (const aireactions::ChangeGist& change : aireactions::GistOf(out.changes)) {
    right.rows.push_back(Flavor(Say(change.situation, change.label, change.n)));
    right.rows.push_back(Gist(change.text));
    right.rows.push_back(Gap());
  }
  if (right.rows.size() == 1) {
    right.rows.push_back(Gist("Nothing this time."));
  }
  g_debrief = {std::move(left), std::move(right)};
}

double HostSeconds() {
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void OpenPanel(Panel panel) {
  g_panel = panel;
  g_panel_seen.store(HostSeconds());
  g_pad_previous = 0xFFFF;  // the press that got here does nothing in it
  g_panel_pad.store(PanelPad::kOpen);
}

void ClosePanel() {
  if (g_panel == Panel::kNone) {
    return;
  }
  REXLOG_INFO("AI career: the {} is closed", g_panel == Panel::kDrivers ? "drivers page" : "briefing");
  g_panel = Panel::kNone;
  g_panel_seen.store(HostSeconds());
  PanelPad open = PanelPad::kOpen;
  g_panel_pad.compare_exchange_strong(open, PanelPad::kClosing);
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
                                g_next_laps > 0 ? RunLaps() : laps, prize, RacesIn(past));
  KeepPicks(plan);
  g_plan = std::move(plan);
}

// A fresh briefing: its words, its list in start order, the picker on the target.
void ListDrivers() {
  Lines().NewRace();
  g_about.clear();
  ClosePanel();
  g_debrief.clear();
  g_winnings.reset();
  g_notice.reset();
  g_banner.reset();
  g_listed.resize(g_plan.drivers.size());
  for (size_t i = 0; i < g_listed.size(); ++i) {
    g_listed[i] = i;
  }
  std::ranges::sort(g_listed, {}, [](size_t i) { return g_plan.drivers[i].grid; });
  g_odds_line = Odds(g_plan);
  g_picker = kNoPick;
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

bool PostRaceCards();
void BuildDriversPage();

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

// The menus' copy of a car's performance index.
void ShowPi(uint8_t* base, uint32_t player, float pi) {
  const uint32_t list = Word(base, kCarListPointer);
  if (!InGuest(list, 792)) {
    return;
  }
  const uint32_t begin = Word(base, list + 784), end = Word(base, list + 788);
  if (end < begin || end - begin > 4 * 64 || !InGuest(begin, end - begin)) {
    return;
  }
  for (uint32_t at = begin; at < end; at += 4) {
    const uint32_t entry = Word(base, at);
    if (InGuest(entry, 28) && Word(base, entry + 16) == player) {
      SetFloat(base, entry + 24, pi);
      return;
    }
  }
}

// The teams' upgrades stay inside the event's class: a car gets only the steps that fit under the
// top of the class the player's car is in, and its performance index shows them.
template <typename Cars>
void CapUpgrades(uint8_t* base, const Cars& cars) {
  float player_pi = 0;
  for (const auto& car : cars) {
    if (car.id == 0) {
      player_pi = Float(base, car.player + kPlayerPi);
    }
  }
  if (!(player_pi > 0.01f && player_pi <= 1.0f)) {
    REXLOG_INFO("AI career: no performance index for your car ({:.3f}); upgrades not capped",
                player_pi);
    return;
  }
  const float cap = ClassCapPi(player_pi);
  for (const auto& car : cars) {
    const auto d = std::ranges::find(g_plan.drivers, car.id, &DriverPlan::id);
    if (car.id == 0 || d == g_plan.drivers.end()) {
      continue;
    }
    const float pi = Float(base, car.player + kPlayerPi);
    if (!(pi > 0.01f && pi <= 1.0f)) {
      continue;
    }
    const int wanted = d->garage_gap;
    const int fits = StepsUnderCap(pi, cap);
    if (wanted > fits) {
      SetGarageGap(*d, fits, g_tuning);
    }
    const float shown = std::min(cap, pi + kPiPerStep * float(d->garage_gap));
    if (d->garage_gap > 0) {
      SetFloat(base, car.player + kPlayerPi, shown);
      ShowPi(base, car.player, shown);
    }
    if (wanted > 0) {
      REXLOG_INFO("AI career: {} PI {} -> {} ({} of {} upgrade steps, class top {})", d->label,
                  DisplayPi(pi), DisplayPi(shown), d->garage_gap, wanted, DisplayPi(cap));
    }
  }
}

void AssignGrid(uint8_t* base, uint32_t begin, uint32_t end, bool quick) {
  g_new_grid.store(true);
  const std::lock_guard lock(g_mutex);
  g_briefed = false;  // a new race, or a restart: its menu opens with the briefing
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
  };
  // A restart of a Quick Race is not set up again: no career event since tells it.
  quick |= g_quick.load() && g_next_event == 0 && g_next_race == 0;
  g_quick.store(quick);
  if (quick) {
    g_next_race = g_next_event = 0;  // a restart of it is no career race either
  }
  g_drawn = true;
  const uint32_t settings = Word(base, begin + 8);
  uint32_t laps =
      InGuest(settings, kSettingsLaps + 4) ? Word(base, settings + kSettingsLaps) : 0;
  // The settings hold the laps as raced, the extra one included (game_hooks.cpp puts it into
  // the lap queries); the prizes go by the distance without it.
  g_run_laps.store(laps <= 200 ? int(laps) : 0);
  const bool longer = ExtraLap() && laps > 1 && laps <= 200 &&
                      !LaplessTrack(int(Word(base, settings + kSettingsTrack)));
  g_next_laps = laps <= 200 ? int(laps) - longer : 0;
  REXLOG_INFO("AI career: the race runs {} laps", g_run_laps.load());
  g_quick_waits.store(quick && QuickEnabled() && end - begin > kEntrySize);
  if (REXCVAR_GET(fm4_ai_spike_pi_steps) > 0) {
    // Diagnostics: every car, the human's too, shows this many upgrade steps more.
    for (uint32_t entry = begin; entry < end; entry += kEntrySize) {
      const uint32_t player = Word(base, entry);
      const float pi = InGuest(player, kPlayerPi + 4) ? Float(base, player + kPlayerPi) : 0;
      if (pi > 0.01f && pi < 1.0f) {
        const float shown = pi + kPiPerStep * float(REXCVAR_GET(fm4_ai_spike_pi_steps));
        SetFloat(base, player + kPlayerPi, shown);
        ShowPi(base, player, shown);
        REXLOG_INFO("AI career: diagnostics: PI {} -> {}", DisplayPi(pi), DisplayPi(shown));
      }
    }
  }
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
  CapUpgrades(base, cars);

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
  BuildBriefing();
}

int RunLaps() { return g_run_laps.load(std::memory_order_relaxed); }

bool ExtraLap() { return REXCVAR_GET(fm4_ai_extra_lap); }

bool LengthenRaceQuery(char* sql, size_t length) {
  if (!ExtraLap()) {
    return false;
  }
  constexpr std::string_view kById = "SELECT TrackId,NumLaps,TimeOfDayIndex FROM Races WHERE Id=";
  constexpr std::string_view kByTrack = "SELECT Id,NumLaps FROM Races WHERE TrackId=";
  const std::string_view text(sql, length);
  const RaceRow* race = nullptr;
  if (text.starts_with(kById)) {
    const int id = std::atoi(sql + kById.size());
    const auto at = std::ranges::find(kRaces, id, &RaceRow::id);
    race = at != std::end(kRaces) ? &*at : nullptr;
  } else if (text.starts_with(kByTrack)) {
    const size_t event_at = text.find("EventId=");
    if (event_at != std::string_view::npos) {
      const int track = std::atoi(sql + kByTrack.size());
      const int event = std::atoi(sql + event_at + 8);
      const auto at = std::ranges::find_if(kRaces, [&](const RaceRow& row) {
        return row.event == event && row.track == track;
      });
      race = at != std::end(kRaces) ? &*at : nullptr;
    }
  }
  const size_t laps_at = text.find("NumLaps");
  if (!race || race->laps == 0 || LaplessTrack(race->track) || laps_at == std::string_view::npos) {
    return false;
  }
  // The column becomes the number, as wide as its name: the statement keeps its length.
  std::string number = std::to_string(race->laps + 1);
  number.resize(7, ' ');
  std::memcpy(sql + laps_at, number.data(), 7);
  return true;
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
  RacePlan plan = QuickPlan(field, RunLaps(), random);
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
  }
}

void SceneDestroyed(uint32_t scene) {
  const std::lock_guard lock(g_mutex);
  g_scenes.erase(scene);
}

void Tick(const uint8_t* base) {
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
  g_prerace = pre;
  g_postrace = post;
  if (g_panel == Panel::kBriefing && !pre) {
    ClosePanel();  // its menu is gone
  }
  // The pre-race menu opens with the briefing up, once a race (B leaves it for the menu).
  if (pre && !g_briefed && g_panel == Panel::kNone && g_phase == Phase::kGrid && g_briefing &&
      !g_quick_waits.load() && REXCVAR_GET(fm4_ai_career_cards)) {
    g_briefed = true;
    g_picker = kNoPick;
    BuildBriefing();
    if (g_briefing) {
      OpenPanel(Panel::kBriefing);
      REXLOG_INFO("AI career: the briefing is open (the pre-race menu came up)");
    }
  }
}

// --- The menus' own BRIEFING and DEBRIEF buttons ---

bool HasBriefing() {
  const std::lock_guard lock(g_mutex);
  // A Quick Race's menu may come before its drivers have names.
  return REXCVAR_GET(fm4_ai_career_cards) &&
         (g_quick_waits.load() || (Active() && g_phase == Phase::kGrid && g_briefing));
}

void OpenBriefing() {
  const std::lock_guard lock(g_mutex);
  if (g_panel != Panel::kNone || g_phase != Phase::kGrid || !g_briefing || g_quick_waits.load()) {
    return;
  }
  g_picker = kNoPick;
  BuildBriefing();
  if (g_briefing) {
    OpenPanel(Panel::kBriefing);
    REXLOG_INFO("AI career: the briefing is open");
  }
}

double MenuIdle(double idle_seconds) {
  {
    const std::lock_guard lock(g_mutex);
    if (PostRaceCards()) {
      return 0.0;  // the menu stays, with the debrief beside it
    }
  }
  return g_panel_pad.load(std::memory_order_relaxed) != PanelPad::kOff
             ? 0.0
             : std::min(idle_seconds, HostSeconds() - g_panel_seen.load(std::memory_order_relaxed));
}

bool OtherDriversPage() { return REXCVAR_GET(fm4_ai_other_drivers) && Enabled(); }

void NoteResults(uint8_t* base, uint32_t results) {
  const std::lock_guard lock(g_mutex);
  g_results_base = base;
  g_results = InGuest(results, 0x80) ? results : 0;
}

std::optional<std::u16string> EarningsLabel(uint16_t key, std::u16string_view text) {
  const std::lock_guard lock(g_mutex);
  if (g_earnings_target.empty() ||
      std::chrono::steady_clock::now() > g_earnings_until || g_phase != Phase::kPaid) {
    return std::nullopt;
  }
  const auto upper = [](std::string s) {
    for (char& c : s) {
      c = char(std::toupper(static_cast<unsigned char>(c)));
    }
    return std::u16string(s.begin(), s.end());
  };
  if (key == kDifficultyKey && text == u"DIFFICULTY") {
    return upper(g_earnings_target);
  }
  if (key == kFeatsKey && text == u"RACE FEATS") {
    return upper("Rival bonus");
  }
  return std::nullopt;
}

void NoteWinnings(uint32_t amount) {
  const std::lock_guard lock(g_mutex);
  if (Active() && g_winnings != amount) {
    REXLOG_INFO("AI career: the race's winnings are {} CR", amount);
    g_winnings = amount;
    g_debrief.clear();
  }
}

void PadRead(uint8_t* base, uint32_t state, uint32_t result) {
  if (result != 0) {
    return;
  }
  if (g_panel_pad.load(std::memory_order_relaxed) == PanelPad::kOff && g_gorace_menu) {
    // GO RACE's menu: the pad's item, and A on OTHER DRIVERS opens the page instead of RIVALS.
    const std::lock_guard lock(g_mutex);
    uint8_t* const pad = base + state;
    constexpr uint16_t kMenuUp = 1, kMenuDown = 2, kMenuA = 0x1000, kMenuB = 0x2000;
    uint16_t buttons = uint16_t(pad[4] << 8 | pad[5]);
    const int16_t stick = int16_t(pad[10] << 8 | pad[11]);
    if (std::abs(int(stick)) > 16000) {
      buttons |= stick > 0 ? kMenuUp : kMenuDown;
    }
    const uint16_t pressed = buttons & ~g_menu_previous;
    g_menu_previous = buttons;
    if (pressed & kMenuUp) {
      g_gorace_item = std::max(0, g_gorace_item - 1);
    }
    if (pressed & kMenuDown) {
      g_gorace_item = std::min(2, g_gorace_item + 1);
    }
    if (pressed & kMenuB) {
      g_gorace_menu = false;
    } else if (pressed & kMenuA) {
      g_gorace_menu = false;
      if (g_gorace_item == 2 && OtherDriversPage()) {
        std::memset(pad + 4, 0, 12);
        g_drivers_scroll = 0;
        BuildDriversPage();
        OpenPanel(Panel::kDrivers);
        REXLOG_INFO("AI career: the drivers page is open");
      }
    }
    return;
  }
  if (g_panel_pad.load(std::memory_order_relaxed) == PanelPad::kOff) {
    // A short press of down, for the menu behind a briefing that picked a target.
    if (g_step_reads > 0) {
      const std::lock_guard lock(g_mutex);
      if (g_step_reads > 0) {
        --g_step_reads;
        base[state + 5] |= 2;
      }
    }
    return;
  }
  const std::lock_guard lock(g_mutex);
  // X_INPUT_STATE: the packet number, then the big-endian buttons, the triggers and the sticks
  // (the left one's y at +10).
  uint8_t* const pad = base + state;
  constexpr uint16_t kUp = 1, kDown = 2, kStart = 0x0010, kA = 0x1000, kB = 0x2000;
  uint16_t buttons = uint16_t(pad[4] << 8 | pad[5]);
  const int16_t stick = int16_t(pad[10] << 8 | pad[11]);
  if (std::abs(int(stick)) > 16000) {
    buttons |= stick > 0 ? kUp : kDown;
  }
  // The menu behind stays as it was: nothing of the pad reaches the game.
  std::memset(pad + 4, 0, 12);
  const uint16_t pressed = buttons & ~g_pad_previous;
  g_pad_previous = buttons;
  if (g_panel_pad.load() == PanelPad::kClosing) {
    if (buttons == 0) {
      if (std::exchange(g_step_down, false)) {
        g_step_reads = 6;
      }
      g_panel_pad.store(PanelPad::kOff);
      g_panel_seen.store(HostSeconds());
    }
    return;
  }
  if (pressed & kB) {
    const bool drivers = g_panel == Panel::kDrivers;
    ClosePanel();
    if (drivers) {
      g_gorace_menu = true;  // back on GO RACE's menu, on OTHER DRIVERS
      g_gorace_item = 2;
    }
    return;
  }
  if (g_panel == Panel::kDrivers) {
    if (pressed & kUp) {
      g_drivers_scroll = g_drivers_scroll > 0 ? g_drivers_scroll - 1 : 0;
    }
    if (pressed & kDown) {
      ++g_drivers_scroll;
    }
    if (pressed & (kUp | kDown)) {
      BuildDriversPage();
    }
    return;
  }
  if (g_listed.empty()) {
    return;
  }
  if (pressed & kUp) {
    g_picker = g_picker == kNoPick || g_picker == 0 ? g_listed.size() - 1 : g_picker - 1;
  }
  if (pressed & kDown) {
    g_picker = g_picker == kNoPick ? 0 : (g_picker + 1) % g_listed.size();
  }
  if ((pressed & kA) && g_picker < g_listed.size()) {
    const DriverPlan& d = g_plan.drivers[g_listed[g_picker]];
    g_plan.PickTarget(g_listed[g_picker]);
    REXLOG_INFO("AI career: {} is the target{}", d.label,
                d.rival ? " (a rival)" : d.friendly ? " (a friend)" : "");
    // Chosen: the briefing closes and the menu moves on to the button below it.
    g_picker = kNoPick;
    BuildBriefing();
    g_step_down = true;
    ClosePanel();
    return;
  }
  if (pressed & (kUp | kDown)) {
    BuildBriefing();
  }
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
  g_banner.reset();
  if (const DriverPlan* const d = g_plan.Target()) {
    Card card{0.0f, 0.22f, 1.0f, 0.1f};
    card.plain = true;
    card.rows.push_back(Line(Kind::kTitle, "Objective: beat " + d->label, kWhite, {"reticle"}));
    g_banner = std::move(card);
    g_banner_at = wall_seconds;
  }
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
  g_bond_rows.clear();
  g_debrief.clear();
  g_result_line = ResultLine(g_outcome);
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
    REXLOG_INFO("AI career:   target {} {}", bounty.label, bounty.hit ? "beaten" : "missed");
  }
  for (const SeasonChange& change : g_outcome.changes) {
    REXLOG_INFO("AI career:   {}", change.text);
  }
}

// The earnings screen shows the season's money: the place's row the finishing pay, DIFFICULTY the
// target's, RACE FEATS the rival bonus, no damage, and the total paid.
void ShowMoney(const RaceMoney& money) {
  g_earnings_target.clear();
  uint8_t* const base = g_results_base;
  if (!base || !g_results || !REXCVAR_GET(fm4_ai_career_cards) ||
      Word(base, g_results + kResultTotal) != g_winnings) {
    return;
  }
  const auto put = [&](uint32_t offset, int value) {
    const uint32_t word = std::byteswap(uint32_t(value));
    std::memcpy(base + g_results + offset, &word, 4);
  };
  put(kResultPlace, money.finish);
  put(kResultDifficulty, money.target);
  put(kResultFeats, money.rival);
  put(kResultDamage, 0);
  put(kResultTotal, money.total());
  const BountyResult* const target = g_outcome.bounties.empty() ? nullptr : &g_outcome.bounties[0];
  g_earnings_target = !target    ? std::string("No target")
                      : target->hit ? "Target beaten: " + target->label
                                    : "Target missed: " + target->label;
  g_earnings_until = std::chrono::steady_clock::now() + std::chrono::minutes(3);
  REXLOG_INFO("AI career: the earnings screen shows {} + {} ({}) + {} = {} CR", money.finish,
              money.target, g_earnings_target, money.rival, money.total());
}

uint32_t Payout(uint32_t amount) {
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
  // The game's own winnings, as the results had them: the rows below are rewritten to the season's.
  const uint32_t winnings = g_winnings.value_or(amount);
  const RaceMoney money = PayFor(winnings, g_outcome, g_tuning);
  g_next.Book(money);
  const uint32_t total = uint32_t(money.total());
  REXLOG_INFO("AI career: race booked: of {} CR winnings, {} CR for finishing + {} CR target + {} "
              "CR rival = {} CR", winnings, money.finish, money.target, money.rival, total);
  ShowMoney(money);
  g_season = std::move(g_next);
  g_next = Season{};
  g_phase = Phase::kPaid;
  g_active.store(false);
  Save();
  return total;
}

std::string Label(std::string_view name) { return LabelOf(name); }

std::string NewsFor(std::string_view name) {
  const std::lock_guard lock(g_mutex);
  Load();
  return g_season.NewsFor(name);
}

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
        effect = rival ? "Races you harder from now on, and pays a bonus as your target"
                       : "Often moves over for you from now on, and pays less as your target";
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
    if (g_phase == Phase::kFinished && !g_plan.quick) {
      // For the next races, once this one is booked.
      g_next.AddNews(rival                                          ? "rival"
                     : notice.bond.kind == BondKind::kNewFriend     ? "friend"
                     : notice.bond.kind == BondKind::kRivalOver     ? "over"
                                                                    : "unfriend",
                     notice.bond.name);
    }
    CardRow heading = Line(Kind::kTable, title, color,
                           notice.bond.kind == BondKind::kNewRival    ? std::vector<std::string>{"1f5e1"}
                           : notice.bond.kind == BondKind::kNewFriend ? std::vector<std::string>{"1f91d"}
                                                                      : std::vector<std::string>{});
    heading.tint = color;
    heading.selected = true;  // a status change stands out
    rows.push_back(std::move(heading));
    rows.push_back(Flavor(line));
    rows.push_back(Gist(effect + "."));
    rows.push_back(Gap());
  }
  if (!REXCVAR_GET(fm4_ai_career_cards)) {
    return;
  }
  g_bond_rows = rows;
  g_debrief.clear();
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

// The notice stays off the post-race menu: the debrief has it there.
bool NoticeAlone() { return !g_postrace; }

// The debrief is up whenever the post-race menu is, until the race is left.
bool PostRaceCards() {
  // Not over the earnings screen that CONTINUE brings up, which shows the money itself.
  return g_postrace && REXCVAR_GET(fm4_ai_career_cards) &&
         (g_phase == Phase::kFinished || (g_phase == Phase::kPaid && g_earnings_target.empty()));
}

// Every driver of the season, by the championship: how they feel about the player, their form,
// and their car against the player's.
void BuildDriversPage() {
  Load();
  const Paddock past = aireactions::PastMemory();
  Card card{0.278f, 0.045f, 0.695f, 0.91f};
  auto& rows = card.rows;
  rows.push_back(Title("OTHER DRIVERS", g_season.races ? std::format("AFTER RACE {}", g_season.races)
                                                       : std::string("NEW SEASON")));
  rows.push_back(Gist("How every driver of the season feels about you, how they are going, and "
                      "how their car compares with yours."));
  rows.push_back(Header({{0.0f, "POS"}, {0.08f, "DRIVER"}, {0.32f, "PTS"}, {0.40f, "TOWARD YOU"},
                         {0.70f, "FORM"}, {0.84f, "CAR"}}));
  const std::vector<StandingRow> standings = g_season.Standings();
  if (g_drivers_scroll + kDriversShown > standings.size()) {
    g_drivers_scroll = standings.size() > kDriversShown ? standings.size() - kDriversShown : 0;
  }
  for (size_t i = g_drivers_scroll; i < standings.size() && i < g_drivers_scroll + kDriversShown;
       ++i) {
    const StandingRow& s = standings[i];
    const std::string pos = s.racer->points > 0 || s.racer->starts > 0 ? Ordinal(int(i) + 1) : "-";
    if (!s.driver) {
      rows.push_back({Kind::kTable, {{0.0f, pos, kWhite},
                                     {0.08f, "YOU", kWhite},
                                     {0.32f, std::to_string(s.racer->points), kWhite},
                                     {0.84f, std::format("+{}", g_season.player.garage), kWhite}}});
      continue;
    }
    const FieldEntry entry = Entry(past, s.name);
    DriverPlan d;
    d.rival = entry.rival;
    d.friendly = entry.friendly && !entry.rival;
    const Bonded bond(d);
    std::string feel = d.rival ? "Rival: races you harder"
                       : d.friendly ? "Friend: often moves over"
                                    : "Neutral";
    if (s.driver->heat > 0) {
      feel = std::format("{}{}Grudge {} of {}", d.rival || d.friendly ? feel : std::string(),
                         d.rival || d.friendly ? ", " : "", s.driver->heat, kMaxHeat);
    }
    const int gap = s.driver->garage - g_season.player.garage;
    const uint32_t color = bond.color(kGray);
    CardRow row{Kind::kTable,
                {{0.0f, pos, color},
                 {0.08f, entry.label, color},
                 {0.32f, std::to_string(s.racer->points), color},
                 {0.40f, feel, s.driver->heat > 0 ? kRed : bond ? color : kDim, bond.icons()},
                 {0.70f, FormText(s.racer->form), kDim},
                 {0.84f, gap > 0 ? std::format("{} ahead", gap) : gap < 0 ? "Behind" : "Even",
                  gap > 0 ? kWhite : kDim}}};
    row.tint = bond.rival ? kRed : 0;
    rows.push_back(std::move(row));
  }
  rows.push_back(Gap());
  rows.push_back(Gist(std::format("{} to {} of {}. Form is places better (+) or worse than expected "
                                  "in the last races; CAR is their upgrades against yours.",
                                  g_drivers_scroll + 1,
                                  std::min(standings.size(), g_drivers_scroll + kDriversShown),
                                  standings.size())));
  rows.push_back(Prompts({{"U", "SCROLL"}, {"B", "BACK"}}));
  g_drivers_page = std::move(card);
}

void GoRaceMenuShown() {
  const std::lock_guard lock(g_mutex);
  // The menu asks for its labels again as the pad moves on it: only the first time is a new menu.
  if (g_panel == Panel::kNone && !g_gorace_menu) {
    g_gorace_menu = true;
    g_gorace_item = 0;
  }
}

std::vector<Card> VisibleCards(double wall_seconds) {
  const std::lock_guard lock(g_mutex);
  if (PostRaceCards()) {
    if (g_debrief.empty()) {
      g_plan.quick ? BuildQuickDebrief() : BuildDebrief();
    }
    return g_debrief;
  }
  std::vector<Card> cards;
  if (g_panel == Panel::kBriefing && g_briefing) {
    cards.push_back(*g_briefing);
  }
  if (g_panel == Panel::kDrivers && g_drivers_page) {
    cards.push_back(*g_drivers_page);
  }
  const auto fading = [&](const std::optional<Card>& card, double at, double seconds) {
    if (const float alpha = card ? FadeAlpha(wall_seconds - at, seconds) : 0.0f; alpha > 0) {
      cards.push_back(*card);
      cards.back().alpha = alpha;
    }
  };
  fading(g_banner, g_banner_at, kBannerSeconds);
  if (NoticeAlone()) {
    fading(g_notice, g_notice_at, kNoticeSeconds);
  }
  return cards;
}

bool Showing(double wall_seconds) {
  const std::lock_guard lock(g_mutex);
  return PostRaceCards() || g_panel != Panel::kNone || (g_banner && wall_seconds - g_banner_at < kBannerSeconds) ||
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
  ImGui::Text("%d races. You are %s with %d points. Target money earned: %s.", g_season.races,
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

  if (!g_plan.quick && !g_plan.drivers.empty() && ImGui::TreeNode("This race in numbers")) {
    ImGui::TextWrapped("Momentum %s %+d: %s. %s.", std::string(MomentumLabel(g_plan.momentum)).c_str(),
                       g_plan.momentum, MomentumEffect(g_plan.momentum, g_tuning).c_str(),
                       FieldText(g_plan).c_str());
    ImGui::TextWrapped("%s", (RivalEffect() + " (rivals).").c_str());
    for (const DriverPlan& d : g_plan.drivers) {
      ImGui::BulletText("%s%s: rating %.0f, expected %s, form %s. %s. Torque x%.2f.%s Target adds "
                        "about %s (strength x%.2f).",
                        d.label.c_str(), d.target ? " (target)" : "", d.rating,
                        Ordinal(d.expected).c_str(), FormText(d.form).c_str(),
                        Receipt(d, g_plan.field_level).c_str(), d.torque,
                        d.heat ? std::format(" Grudge {}: {}.", d.heat, GrudgeEffect(d.heat, g_tuning)).c_str()
                               : "",
                        Credits(d.bounty).c_str(), d.bounty_strength);
      if (d.friendly) {
        ImGui::Text("    %s.", FriendEffect(d.name).c_str());
      }
    }
    ImGui::TreePop();
  }
  if (!g_outcome.changes.empty() && ImGui::TreeNode("The last race's changes in numbers")) {
    for (const SeasonChange& change : g_outcome.changes) {
      ImGui::BulletText("%s", change.text.c_str());
    }
    ImGui::TreePop();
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
