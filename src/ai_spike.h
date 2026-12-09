// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <cstdint>
#include <functional>

// Research spike for an AI reactions mod (SPIKE-ai-emotes.md): logs and dumps only, behind
// --fm4_ai_spike_log; nothing in the game changes unless a --fm4_ai_spike_* write is asked for.
namespace fm4_static_recomp::aispike {

// A car's physics update (any thread that steps cars): the car object.
void NoteCar(uint32_t car);

// CCollisionAudio's collision sound entry (Rev 1 sub_82937278): its arguments r4 to r10 and the
// ninth at r1+84.
void NoteCollisionAudio(const uint8_t* base, uint32_t r1, const uint32_t (&args)[7]);

// Calls a guest function with one argument on the game thread (from the main loop hook).
// Calls a guest function with r3 = `argument`, r4 = 0 and f1 = `f1`.
using GuestCall = std::function<uint32_t(uint32_t address, uint32_t argument, double f1)>;

// Once per main loop iteration, on the game thread.
void Tick(uint8_t* base, double step_seconds, const GuestCall& call);
// R3b: at 0x822F8660 (the AI follower's steering, the target point just read from its line).
void SteerTarget(uint8_t* base, uint32_t r1, uint32_t point, uint32_t follower);

}  // namespace fm4_static_recomp::aispike
