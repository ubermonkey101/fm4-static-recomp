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

void CollectPointers(uint32_t address, std::span<const uint8_t> bytes,
                     std::vector<GuestPointer>& out) {
  const size_t skip = (4 - (address & 3)) & 3;
  for (size_t i = skip; i + 4 <= bytes.size(); i += 4) {
    const uint32_t word = uint32_t(bytes[i]) << 24 | uint32_t(bytes[i + 1]) << 16 |
                          uint32_t(bytes[i + 2]) << 8 | uint32_t(bytes[i + 3]);
    if (word >= kPointerLow && word < kPointerEnd) {
      out.push_back({word, uint32_t(address + i)});
    }
  }
}

std::vector<GuestPointer> PointersInto(const std::vector<GuestPointer>& sorted, uint32_t low,
                                       uint32_t high, size_t limit) {
  std::vector<GuestPointer> found;
  auto it = std::lower_bound(sorted.begin(), sorted.end(), low,
                             [](const GuestPointer& p, uint32_t v) { return p.value < v; });
  for (; it != sorted.end() && it->value <= high && found.size() < limit; ++it) {
    found.push_back(*it);
  }
  return found;
}

void NarrowToggles(std::map<uint32_t, HudToggle>& candidates,
                   const std::vector<HudDiffChange>& changes, bool first_visit) {
  if (first_visit) {
    candidates.clear();
    for (const HudDiffChange& change : changes) {
      candidates[change.address] = {change.before, change.after};
    }
    return;
  }
  std::map<uint32_t, HudToggle> kept;
  for (const HudDiffChange& change : changes) {
    const auto it = candidates.find(change.address);
    if (it != candidates.end() && change.before == it->second.after &&
        change.after == it->second.before) {
      kept[change.address] = {change.before, change.after};
    }
  }
  candidates = std::move(kept);
}

}  // namespace fm4_static_recomp
