// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

#include "ai_drama.h"
#include "ai_paddock.h"
#include "ai_reactions_logic.h"
#include "ai_season.h"

namespace rex::ui {
class ImGuiDialog;
class ImGuiDrawer;
class ImmediateDrawer;
}  // namespace rex::ui

// The AI reactions mod (--fm4_ai_reactions, Rev 1; SPIKE-ai-emotes.md phase 1): AI drivers
// answer the player's rams and passes with an emoji line in a corner of the screen and, from
// phase 2, the same emoji over the car that said it.
namespace fm4_static_recomp::aireactions {

bool Enabled();
// The AI drivers go by their one-word names (ai_names.h): the string lookup swaps them in.
bool CustomNames();
// The lap count race setup gave the next race (game thread); 0: unknown.
void SetRaceLaps(int laps);
// The next race is a Quick Race (race setup gave it a lap count).
bool QuickRaceNext();
// The name of the driver a CPlayer is for, as the player sees it; empty when it has none yet.
std::string PlayerName(const uint8_t* base, uint32_t player);
// What the career season shows of a car, for the radar; nothing outside a career race
// (the game thread).
struct CareerMark {
  int heat = 0;        // the grudge, 0 to 3
  bool target = false;
  int upgrades = 0;    // steps ahead of the player's garage
  bool friendly = false;  // the player's friend this race
  bool rival = false;     // a rival of the player's this race
  std::string name;       // of a friend or a rival
};
std::optional<CareerMark> CareerMarkFor(uint32_t dynamics);

// --- From the game hooks (src/game_hooks.cpp) ---
// The CAICar constructor has finished (any thread).
void NoteAiCar(uint32_t ai_car);
// An AI driver's race config is in place (sub_82A98AD8): its CMetaAIDriver (any thread).
void NoteAiDriver(uint32_t meta);
// A car's physics update: its CCarDynamics (car stepping threads).
void NoteCar(uint32_t dynamics);
// CCollisionAudio's collision sound: the two collision interfaces (CCarDynamics+0x960; 0 for
// the world) and the impact strength (the audio thread).
void NoteCollision(uint32_t a, uint32_t b, float intensity);
// Once per main loop iteration on the game thread. `call` runs a guest function with one
// argument (the phase 3 behaviour re-blends a driver's passing values with it).
// Calls a guest function with r3 = `argument`, r4 = 0 and f1 = `f1`.
using GuestCall = std::function<uint32_t(uint32_t address, uint32_t argument, double f1)>;
void Tick(uint8_t* base, double step_seconds, const GuestCall& call);
// E6 steering: at 0x822F8660 (the AI follower's steering, its line's target point just copied to
// the stack at r1 + 144); moves the point for a car that is blocking or moving aside.
void SteerTarget(uint8_t* base, uint32_t r1, uint32_t point, uint32_t follower);

// Where the drivers' memory between races and the player's reputation are kept
// (ai-drivers.txt). Set once at start-up; without it nothing is remembered.
void SetMemoryFile(const std::filesystem::path& path);

// --- The overlay (src/ai_reactions_overlay.cpp, UI thread) ---
// The app shows the overlay when this is called with true and removes it with false, so the
// UI thread presents on its own only while lines are on screen. Called on the game thread.
void SetOverlayHost(std::function<void(bool show)> host);
// How many game frames have been presented so far (the overlay paces its paints by it).
void SetGuestFrameCounter(std::function<uint64_t()> counter);
uint64_t GuestFrames();
// The lines to draw now.
std::vector<FeedLine> VisibleLines();
// What to draw over the cars now, the furthest first.
struct FloatingEmote {
  bool marker = false;  // --fm4_ai_reactions_markers: the race position, no emoji
  Emoji emoji = Emoji::kAngry;
  int position = 0;
  Placement placement;
  float alpha = 1.0f;
  float scale = 1.0f;
  std::string emoji_code;     // the Twemoji code point; empty: `emoji`'s
  bool grey = false;          // between AI drivers: grey and smaller
  std::string name;           // the driver's: in the bubble, or beside the mark
  bool rival_marker = false;  // a rival of the player's this race: a small mark all race
  std::string text;           // the words; a bubble always has some
  uint32_t color = 0;         // the car's colour, 0xRRGGBB
  bool rival = false;         // said by a rival: the bubble gets the rival's flare
  bool friendly = false;      // said by a friend: the bubble gets the friend's look
  bool friend_marker = false; // a friend of the player's this race: a small mark all race
  // The career season's: icons only.
  bool name_label = false;     // only the name: the driver right ahead or behind
  bool target_marker = false;  // a bounty target: a reticle all race
  int heat = 0;                // the grudge's flames
  bool target = false;
  bool upgraded = false;       // a better car than the player's: a wrench
};
std::vector<FloatingEmote> FloatingEmotes();
// The overlay's drawing time, for the log's perf lines.
void NoteOverlayDraw(double milliseconds);
// What the drivers remember of the player, as of the last finished race (any thread): the briefing's
// rivals and friends, and the races before the season.
Paddock PastMemory();
// The behaviour intensity sliders, in the F3 overlay's AI section (any thread).
Intensity GetIntensity();
void SetIntensity(const Intensity& intensity);
// The reputation meter, when it is on screen.
struct ReputationShown {
  float score = 0;
  float change = 0;
  float alpha = 1;
};
std::optional<ReputationShown> VisibleReputation();

// The debug view (the "]" key, or its box in the F3 overlay's AI section): every AI driver's
// state, as a table and a tag over each car.
void ToggleDebug();
bool DebugOn();
// The AI section of the F3 overlay (mod_debug_menu.h), UI thread: the debug view's switch and
// the behaviour intensity sliders.
void DrawDebugSection();
struct DebugShown {
  std::string header;
  std::vector<DebugCar> cars;                     // in race order
  std::vector<std::optional<Placement>> places;   // by entry in `cars`: over the car, if seen
};
std::optional<DebugShown> VisibleDebug();

// --- The AI difficulty section of the F3 overlay (UI thread) ---
// Its numbers come from cvars (fm4_ai_skill_*, fm4_ai_torque_cap, fm4_ai_band_*,
// fm4_ai_mistake_*); these read them, clamped, as the game thread uses them.
BandOptions CurrentBand();
MistakeOptions CurrentMistakes();
// Every AI driver's difficulty state, refreshed four times a second.
struct DifficultyCar {
  int position = 0;
  std::string name;
  double gap = 0;             // seconds behind the player (- ahead)
  float band_pace = 1, band_torque = 1;  // the rubber band's
  bool rival = false;
  bool linked = false;        // its driver found (otherwise nothing below)
  float pace = 1, torque = 1; // all the mod's settings combined
  float game_skill[4] = {};   // the game's braking min/max, cornering min/max
  float held_braking = 0, held_cornering = 0;
  float live_torque = 1;      // the car's torque factor now
  float max_perf = 0;         // metres behind the player from which the game gives max skill
  uint32_t skill_resets = 0, torque_resets = 0;
  std::optional<DriverPlan> career;  // the season's part, with its sources
};
struct DifficultyShown {
  bool racing = false;
  int player_position = 0;
  std::vector<DifficultyCar> cars;  // in race order
};
std::optional<DifficultyShown> VisibleDifficulty();
void DrawDifficultySection();
// `fonts_zip` is the disc's Media/UI/Fonts.zip: the feed is written in the game's own fonts,
// or in ImGui's if they cannot be read.
std::unique_ptr<rex::ui::ImGuiDialog> CreateOverlay(rex::ui::ImGuiDrawer* imgui_drawer,
                                                    rex::ui::ImmediateDrawer* immediate_drawer,
                                                    const std::filesystem::path& fonts_zip);

}  // namespace fm4_static_recomp::aireactions
