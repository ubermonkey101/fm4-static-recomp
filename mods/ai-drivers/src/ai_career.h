// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
// The career season in the game (--fm4_ai_career, Rev 1): which race and drivers come next from
// the game's own SQL, the start grid, the briefing with its target picker, the bounty in the
// race's payout, and what the cards and tags show. The rules are ai_season.h's. Nothing here
// runs per frame: the work is at the grid, at the finish and when a picker button is pressed.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ai_drama.h"
#include "ai_paddock.h"
#include "ai_reactions_logic.h"
#include "ai_season.h"

namespace fm4_static_recomp::aicareer {

using aireactions::BandOptions;
using aireactions::DriverPlan;
using aireactions::FinishEntry;

bool Enabled();
// Where the season is kept (career-season.txt). Set once at start-up.
void SetSeasonFile(const std::filesystem::path& path);

// --- From the game hooks (src/game_hooks.cpp) ---
// An SQL statement the game prepares (any thread): the race, its drivers, upgrades bought.
void NoteSql(const uint8_t* base, uint32_t sql);
// The start grid's slots are written ([begin, end): 12-byte entries): the season's order.
// `quick`: a Quick Race: its briefing with rivals and a friend by chance, outside the season.
void AssignGrid(uint8_t* base, uint32_t begin, uint32_t end, bool quick);
// A Quick Race's grid is written before its drivers have names: once they do, every car's original
// name ("" the player) and start place.
bool QuickWaits();
// The laps the race set up last runs, the extra one included; 0: not known.
int RunLaps();
// Whether lapped races run one lap longer (fm4_ai_extra_lap).
bool ExtraLap();
// A career race's lap query (the Races table, by id or by track and event) with its laps one more,
// as a number in the place of the column name; the text keeps its length. Whether it changed.
bool LengthenRaceQuery(char* sql, size_t length);
void QuickField(const std::vector<std::pair<std::string, int>>& grid);
// The race's menu scenes (pre-race, post-race, pause) come and go.
void SceneCreated(uint32_t scene);
void SceneDestroyed(uint32_t scene);
// The pre-race menu's own BRIEFING button: whether the menu being built has one, and what A on it
// opens, beside the menu. The debrief needs none: it is up with the post-race menu.
bool HasBriefing();
void OpenBriefing();
// How long the race menus have been idle (they fade away after 8 and 15 s): not at all while the
// briefing is open, or the debrief up.
double MenuIdle(double idle_seconds);
// The finished race's own winnings, before they are paid.
void NoteWinnings(uint32_t amount);
// The race's results object (the winnings at +0x54): the season's money goes into its rows.
void NoteResults(uint8_t* base, uint32_t results);
// The earnings screen's row labels for the season's money, while it is up: DIFFICULTY becomes
// the target's line and RACE FEATS the rival bonus.
// Play Career's RIVALS (online Rivals mode) is the OTHER DRIVERS page instead.
bool OtherDriversPage();
// GO RACE's menu came up (its RIVALS label was asked for): the pad is followed on it.
void GoRaceMenuShown();
std::optional<std::u16string> EarningsLabel(uint16_t key, std::u16string_view text);
// After XInputGetState: an open briefing has the whole pad.
void PadRead(uint8_t* base, uint32_t state, uint32_t result);

// --- From the AI drivers (ai_reactions.cpp, the game thread) ---
// Once a tick: tells the scenes apart.
void Tick(const uint8_t* base);
// A race with a plan is being run (from its grid to its payout).
bool Active();
// The last grid was a Quick Race's (a restart of one included).
bool Quick();
// The race's laps, 0 when not known.
int Laps();
// The game built a start grid since the last call: a new race, or a restart.
bool TakeNewGrid();
// The post-race menu is up.
bool PostRace();
// What the plan does to a driver, by the game's name; nothing in a race without one.
std::optional<DriverPlan> PlanFor(std::string_view name);
// Momentum's part in easing off when the player is far back.
BandOptions AdjustBand(BandOptions band);
// The player set off: the start banner.
void SetOff(double wall_seconds);
// The player took the flag: the cars in finishing order.
bool WantsFinish();
void Finish(std::vector<FinishEntry> order);
// The race is booked: the season is written; returns `amount` with the bounties added.
uint32_t Payout(uint32_t amount);
// The race's cars are gone.
void RaceOver();
// Rivalries and friendships that began or ended with the race, with a new one's own words: told
// at the flag, and in the debrief.
struct BondNotice {
  aireactions::Bond bond;
  aireactions::SpokenLine line;
};
void TellBonds(std::vector<BondNotice> notices, double wall_seconds);
// What an earlier race gave a driver to talk about (by the game's name; "": of the player's run):
// the rest of an ai-lines.txt situation news.<kind>, or "".
std::string NewsFor(std::string_view name);
// A driver's name as the player sees it, by the game's.
std::string Label(std::string_view name);

// --- The overlay (the UI thread) ---
struct CardCell {
  float x = 0;  // a share of the card's width
  std::string text;
  uint32_t color = 0xEEEEEE;
  std::vector<std::string> icons;  // Twemoji, before the text: a rival's or a friend's, no others
  bool right = false;              // the text ends at x
  bool pill = false;               // a filled tag in the color, the text dark
  std::string label;               // kStats: small, over the text
  std::string button;              // kPrompts: A, B, U (D-pad up and down), L or R
};
struct CardRow {
  enum class Kind { kTitle, kFlavor, kHeader, kText, kTable, kStats, kGap, kPrompts };
  Kind kind = Kind::kText;
  std::vector<CardCell> cells;
  bool selected = false;
  uint32_t tint = 0;  // a band behind the row, and a bar by the driver; 0: none
};
struct Card {
  // Shares of the screen; the card is as tall as its rows, at most `h`.
  float x = 0, y = 0, w = 0, h = 0;
  float alpha = 1;
  bool plain = false;  // words only, centred: no panel
  std::vector<CardRow> rows;
};
bool Showing(double wall_seconds);
std::vector<Card> VisibleCards(double wall_seconds);
// The CAREER section of the F3 overlay: the standings, the receipt and the sliders.
void DrawSection();

}  // namespace fm4_static_recomp::aicareer
