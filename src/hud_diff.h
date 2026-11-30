// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace fm4_static_recomp {

// fm4_debug_hud_diff: finds where FM4 keeps its HUD options. Guest memory is copied when the
// race's HUD options screen opens and compared when it closes; the bytes that changed between
// two small values (an option's index or a flag) are logged. Changing one option per visit,
// then changing it back, then visiting without a change, leaves the option's bytes as the
// ones that changed in the first two visits and not in the third.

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

// Copies the committed, readable guest memory at the screen's opening.
void HudDiffOpen();
// Compares with the copy and logs the candidates.
void HudDiffClose();

}  // namespace fm4_static_recomp
