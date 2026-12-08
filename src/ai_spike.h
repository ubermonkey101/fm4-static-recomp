// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <cstdint>

// Research spike for an AI reactions mod (SPIKE-ai-emotes.md): logs and dumps only, behind
// --fm4_ai_spike_log; nothing in the game changes unless a --fm4_ai_spike_* write is asked for.
namespace fm4_static_recomp::aispike {

// A car's physics update (any thread that steps cars): the car object.
void NoteCar(uint32_t car);

// CCollisionAudio's collision sound entry (Rev 1 sub_82937278): its arguments r4 to r10 and the
// ninth at r1+84.
void NoteCollisionAudio(const uint8_t* base, uint32_t r1, const uint32_t (&args)[7]);

// Once per main loop iteration, on the game thread.
void Tick(uint8_t* base, double step_seconds);

}  // namespace fm4_static_recomp::aispike
