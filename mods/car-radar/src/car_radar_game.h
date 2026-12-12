// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <optional>
#include <vector>

#include "car_radar.h"

namespace rex::ui {
class ImGuiDialog;
class ImGuiDrawer;
}  // namespace rex::ui

// The car radar mod (--fm4_car_radar, Rev 1): a radar seen from above that fades in when other
// cars come near the player and shows where they are, with a bar on the side a car is alongside.
// By default only in the in-car views (cockpit, hood, bumper); --fm4_car_radar_external_views
// shows it in the chase views too.
namespace fm4_static_recomp::carradar {

bool Enabled();

// --- From the game hooks (src/game_hooks.cpp) ---
// The CAICar constructor has finished (any thread); every car has one, the player's too.
void NoteAiCar(uint32_t ai_car);
// A car's physics update: its CCarDynamics (car stepping threads).
void NoteCar(uint32_t dynamics);
// A camera's update (game thread): the cockpit, hood and bumper cameras' (sub_8268CF90) and the
// chase cameras' (the look spring step).
void NoteCamera(const uint8_t* base, uint32_t camera, CameraView view);
// Once per main loop iteration on the game thread.
void Tick(const uint8_t* base, double step_seconds, bool driving);

// For the other mods: keep track of the player's car even while the radar is off, and its body's
// velocity (m/s, world) and up direction as of its last physics step; none off track.
void KeepPlayerTracked(bool on);
struct PlayerBody {
  Vec3 velocity, up;
};
std::optional<PlayerBody> Player(const uint8_t* base);

// --- The overlay (car_radar_overlay.cpp, UI thread) ---
// The app shows the overlay while this is called with true (game thread), as for the AI
// reactions' overlay: the UI thread presents on its own only while the radar is on screen.
void SetOverlayHost(std::function<void(bool show)> host);
void SetGuestFrameCounter(std::function<uint64_t()> counter);
uint64_t GuestFrames();

struct RadarShown {
  float alpha = 0;  // the whole radar's
  float range = 20;
  float size = 1;   // the size setting (1 = 100 %)
  std::vector<Blip> cars;
  SideWarning sides;
};
RadarShown Shown();

// The game thread's state, for the F3 section.
struct RadarDebug {
  CameraView view = CameraView::kUnknown;
  uint32_t view_vtable = 0;
  size_t cars = 0;              // within range
  float nearest = 0;
  bool driving = false;         // on track under the player's control (not paused, no replay)
  bool allowed = false;         // the camera is one the radar shows in
  float forward_alignment = 0;  // the car's forward row against its velocity (1 = ahead)
  float speed = 0;
};
RadarDebug DebugNow();
// F3's "show now": the radar shows in any view, with or without cars near.
void SetForceShow(bool on);
bool ForceShow();

// The cars as the last tick saw them (game thread), for the AI drivers' test autopilot
// (mods/ai-drivers/src/ai_autopilot.h): nothing while no race car is found.
struct PilotCar {
  Vec3 position, velocity;
};
struct PilotView {
  Pose player;
  Vec3 velocity;
  std::vector<PilotCar> others;
  bool driving = false;
};
std::optional<PilotView> Pilot();

std::unique_ptr<rex::ui::ImGuiDialog> CreateOverlay(rex::ui::ImGuiDrawer* imgui_drawer);
// The radar's section of the F3 overlay (mod_debug_menu.h), UI thread.
void DrawDebugSection();

}  // namespace fm4_static_recomp::carradar
