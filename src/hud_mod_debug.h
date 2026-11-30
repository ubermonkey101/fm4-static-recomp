// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace rex::ui {
class ImGuiDialog;
class ImGuiDrawer;
}  // namespace rex::ui

namespace fm4_static_recomp::hudmod {

// The HUD mod's debug window (F9, Rev 1): sends the race HUD scene's events to the HUD or one
// of its components, forces Lap time and position, re-runs the HUD components' setup and logs
// the UI events the game sends, to find how to show the lap time and position panel again
// mid-race. The window queues requests; the game thread runs them (TakeRequests).

enum class Target : int { kHud = 0, kTimers = 1, kMinimap = 2 };

struct Request {
  // kBindNode binds the HUD scene node named `event` (Rev 1 0x8299A810); the node requests
  // act on the last bound node: kReadNode logs its object's fields, kSetNodeProperty sets the
  // scene property named `event` (such as "opacity") to `fvalue` (Rev 1 0x822FECC0).
  // kDiffEvent copies guest memory, sends `event` to `target` and logs the bytes it changed
  // (over about four seconds); kRestoreDiff writes back their old values (`value`: the largest
  // run to restore, 0 for all), kReapplyDiff the new ones.
  enum class Kind {
    kEvent,
    kRerunSetup,
    kBindNode,
    kReadNode,
    kSetNodeProperty,
    kDiffEvent,
    kRestoreDiff,
    kReapplyDiff,
    // Binds the node named `node`, then sets its property `event` to `fvalue`.
    kSetNamedNodeProperty,
    // Removes the race HUD screen and creates it again, as pausing and resuming do.
    kRebuildHudScreen,
  } kind = Kind::kEvent;
  Target target = Target::kHud;
  std::string event;
  uint32_t value = 0;
  float fvalue = 0.0f;
  std::string node;
};

// The HUD's components' setup (Rev 1 0x82645130) as last seen: the HUD and its arguments.
struct HudState {
  uint32_t hud = 0;
  uint32_t setup_r4 = 0;
  uint32_t setup_r5 = 0;
};

void SetHudState(const HudState& state);
HudState GetHudState();

// Requests queued by the window, taken once by the game thread.
std::vector<Request> TakeRequests();
// What the game thread did, shown in the window and logged.
void NoteResult(std::string text);

// The UI events the game sends (Rev 1 0x822B1D58: scene, name hash), while the window's log
// switch is on.
bool EventLogEnabled();
void NoteGameEvent(uint32_t scene, uint32_t hash);

std::unique_ptr<rex::ui::ImGuiDialog> CreateHudModDialog(rex::ui::ImGuiDrawer* drawer);

}  // namespace fm4_static_recomp::hudmod
