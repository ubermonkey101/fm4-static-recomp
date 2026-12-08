// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

#include "ai_reactions_logic.h"

struct ImGuiIO;
namespace rex::ui {
class ImGuiDialog;
class ImGuiDrawer;
class ImmediateDrawer;
}  // namespace rex::ui

// The AI reactions mod (--fm4_ai_reactions, Rev 1; SPIKE-ai-emotes.md phase 1): AI drivers
// answer the player's rams and passes with an emoji line in a corner of the screen.
namespace fm4_static_recomp::aireactions {

bool Enabled();

// --- From the game hooks (src/game_hooks.cpp) ---
// The CAICar constructor has finished (any thread).
void NoteAiCar(uint32_t ai_car);
// A car's physics update: its CCarDynamics (car stepping threads).
void NoteCar(uint32_t dynamics);
// CCollisionAudio's collision sound: the two collision interfaces (CCarDynamics+0x960; 0 for
// the world) and the impact strength (the audio thread).
void NoteCollision(uint32_t a, uint32_t b, float intensity);
// Once per main loop iteration on the game thread.
void Tick(const uint8_t* base, double step_seconds);

// --- The overlay (src/ai_reactions_overlay.cpp, UI thread) ---
// The app shows the overlay when this is called with true and removes it with false, so the
// UI thread presents on its own only while lines are on screen. Called on the game thread.
void SetOverlayHost(std::function<void(bool show)> host);
// The lines to draw now.
std::vector<FeedLine> VisibleLines();
// Adds the feed's font to ImGui's atlas, before its first frame.
void SetupOverlayFonts(ImGuiIO& io);
std::unique_ptr<rex::ui::ImGuiDialog> CreateOverlay(rex::ui::ImGuiDrawer* imgui_drawer,
                                                    rex::ui::ImmediateDrawer* immediate_drawer);

}  // namespace fm4_static_recomp::aireactions
