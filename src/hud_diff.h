// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <cstdint>
#include <map>
#include <span>
#include <vector>

namespace fm4_static_recomp {

// fm4_debug_hud_diff: finds where FM4 keeps a HUD option. Guest memory is copied when the
// race's HUD options screen opens and compared when it closes. Toggling the same option on
// every visit leaves its byte as one of the few that changed between two small values (an
// option's index or a flag) on every visit, back and forth.

// The largest old or new value a candidate byte may hold.
inline constexpr uint8_t kHudDiffMaxValue = 0x0F;

struct HudDiffChange {
  uint32_t address;
  uint8_t before;
  uint8_t after;
};

// The bytes of a region at guest `address` that changed from `before` to `after` with both
// values at most kHudDiffMaxValue, at most `limit` of them.
std::vector<HudDiffChange> DiffSmallBytes(uint32_t address, std::span<const uint8_t> before,
                                          std::span<const uint8_t> after, size_t limit);

// The bytes that toggled on every visit so far: changed from `before` to `after` on this
// visit, and back on the one before. Visit 1 keeps every change; each later visit keeps the
// candidates that changed again, from the previous visit's `after` to its `before`.
struct HudToggle {
  uint8_t before;
  uint8_t after;
};
void NarrowToggles(std::map<uint32_t, HudToggle>& candidates,
                   const std::vector<HudDiffChange>& changes, bool first_visit);

// The 4-byte aligned big-endian words of a region at guest `address` whose value is in
// [low, high]: pointers into an object that holds a candidate. Returns their guest addresses.
std::vector<uint32_t> FindPointersInto(uint32_t address, std::span<const uint8_t> bytes,
                                       uint32_t low, uint32_t high, size_t limit);

// Copies the committed, readable guest memory at the screen's opening.
void HudDiffOpen();
// Compares with the copy and logs the candidates.
void HudDiffClose();

}  // namespace fm4_static_recomp
