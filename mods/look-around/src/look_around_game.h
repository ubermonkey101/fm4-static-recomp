// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <cstdint>

// The look around mod's game side (Rev 1): src/game_hooks.cpp calls these from its hooks, on the
// game thread. Everything it does is logged to the runtime log with "Look around:".
namespace fm4_static_recomp::lookaround {

bool Enabled();  // fm4_look_around

// The cockpit, bumper and hood cameras' update (sub_8268CF90), before it steps the look yaw
// spring at the camera + 0xE4: the stick's yaw replaces the game's look target.
void CockpitLookStep(uint8_t* base, uint32_t camera);

// The same update once that spring has settled: true skips the game's move of the eye to the
// car's side or rear (the external look-back view) at a fixed look angle.
bool SkipFixedLookView(uint8_t* base, uint32_t camera);

// The chase cameras' update, before it steps their look yaw spring at the camera + 0x108.
// `mouse_look` is the mouse's hold look, which keeps the game's own target.
void ChaseLookStep(uint8_t* base, uint32_t camera, bool mouse_look);

// The same update, the eye in car space at `eye` (x across, y up, z along), before the game turns
// it into the world: the cockpit camera's head leans toward the side it looks over.
void LeanEye(uint8_t* base, uint32_t camera, uint32_t eye);

// The cockpit camera's "looking away" (past 45 degrees the game stops drawing the car): true
// answers no, so the interior stays drawn whichever way the head turns.
bool KeepCockpitDrawn(const uint8_t* base, uint32_t camera);

// The angle spring's cut (a gap of 60 degrees or more jumps straight to the target): true keeps
// the look springs easing the whole way.
bool KeepEasing(uint32_t spring);

}  // namespace fm4_static_recomp::lookaround
