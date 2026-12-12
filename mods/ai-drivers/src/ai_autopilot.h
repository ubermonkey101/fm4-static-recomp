// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <cstdint>

// A test autopilot for the career spikes (--fm4_ai_spike_autopilot): drives the player's car
// along the path an AI car drove ahead of it, so a scripted career race reaches its results
// screen. Diagnostics only; nothing runs with the cvar off.
namespace fm4_static_recomp::aiautopilot {

bool Enabled();

// Once per main loop iteration on the game thread, after the car radar's tick.
void Tick(double step_seconds);

// The pad the autopilot holds while driving: false when it holds nothing.
struct PadInput {
  int16_t left_x = 0;
  uint8_t right_trigger = 0, left_trigger = 0;
};
bool Input(PadInput& input);

}  // namespace fm4_static_recomp::aiautopilot
