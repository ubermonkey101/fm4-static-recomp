// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <cstdint>
#include <string>

// Career meta spikes S1 to S5 (SPIKE-ai-emotes.md, "Career meta spikes"): logs, and test writes
// only when a --fm4_ai_spike_* cvar asks for one. Nothing here runs with its cvars off.
namespace fm4_static_recomp::aicareerspike {

// S1: sqlite3RunParser's entry (Rev 1 sub_82C25478, r4 = the SQL text): every statement the
// game prepares, gamedb and profile alike (--fm4_ai_spike_sql_log).
void NoteSql(const uint8_t* base, uint32_t sql);

// S2/S4: the grid ordering component (Rev 1 sub_824903B0) has written each player's start slot
// (CPlayer +0x30C8); `begin`..`end` is its sorted vector of 12-byte entries {CPlayer, key,
// race settings}. Logs the grid (--fm4_ai_spike_grid_log) and reverses it on request
// (--fm4_ai_spike_grid_reverse).
void NoteGrid(uint8_t* base, uint32_t begin, uint32_t end);

// S3: a finished race's winnings, on their way into the profile's credits (Rev 1 0x8249CE60).
// Returns what to pay: the game's, plus --fm4_ai_spike_credits_bonus.
uint32_t NoteRacePayout(uint32_t amount);

// S5: one of the game's pad reads (X_INPUT_STATE at `state`, `result` the read's; `menus`: not
// driving): with --fm4_ai_spike_pad_grab on in the menus, the D-pad goes to the spike's panel,
// not the game.
void NotePadRead(uint8_t* base, uint32_t state, uint32_t result, bool menus);

// The panel the overlay shows while the pad grab is on (empty: none).
std::string Panel();

}  // namespace fm4_static_recomp::aicareerspike
