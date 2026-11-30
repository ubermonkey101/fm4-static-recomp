// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "hud_diff.h"

#include <algorithm>

namespace fm4_static_recomp {

std::vector<HudDiffChange> DiffSmallBytes(uint32_t address, std::span<const uint8_t> before,
                                          std::span<const uint8_t> after, size_t limit) {
  std::vector<HudDiffChange> changes;
  const size_t size = std::min(before.size(), after.size());
  for (size_t i = 0; i < size && changes.size() < limit; ++i) {
    const uint8_t old_value = before[i];
    const uint8_t new_value = after[i];
    if (old_value != new_value && old_value <= kHudDiffMaxValue && new_value <= kHudDiffMaxValue) {
      changes.push_back({uint32_t(address + i), old_value, new_value});
    }
  }
  return changes;
}

}  // namespace fm4_static_recomp
