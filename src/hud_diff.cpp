// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "hud_diff.h"

#include <algorithm>

namespace fm4_static_recomp {

namespace {

// The region of `snapshot` holding `address`, or null.
const GuestRegion* RegionAt(const GuestSnapshot& snapshot, uint32_t address) {
  auto it = std::upper_bound(snapshot.begin(), snapshot.end(), address,
                             [](uint32_t a, const GuestRegion& r) { return a < r.address; });
  if (it == snapshot.begin()) {
    return nullptr;
  }
  --it;
  return address - it->address < it->bytes.size() ? &*it : nullptr;
}

}  // namespace

ChangeMask ChangedBytes(const GuestSnapshot& before, const GuestSnapshot& after) {
  ChangeMask mask;
  for (const GuestRegion& region : after) {
    std::vector<bool>& flags = mask[region.address];
    flags.assign(region.bytes.size(), true);
    for (size_t i = 0; i < region.bytes.size();) {
      const uint32_t address = region.address + uint32_t(i);
      const GuestRegion* const old = RegionAt(before, address);
      if (!old) {
        ++i;
        continue;
      }
      const size_t offset = address - old->address;
      const size_t count = std::min(region.bytes.size() - i, old->bytes.size() - offset);
      for (size_t k = 0; k < count; ++k) {
        flags[i + k] = region.bytes[i + k] != old->bytes[offset + k];
      }
      i += count;
    }
  }
  return mask;
}

std::vector<ByteRun> EventChanges(const GuestSnapshot& before, const GuestSnapshot& after,
                                  const ChangeMask& noise, size_t limit) {
  std::vector<ByteRun> runs;
  for (const GuestRegion& region : before) {
    const auto noisy = noise.find(region.address);
    for (size_t i = 0; i < region.bytes.size(); ++i) {
      const uint32_t address = region.address + uint32_t(i);
      if (noisy == noise.end() || i >= noisy->second.size() || noisy->second[i]) {
        continue;
      }
      const GuestRegion* const now = RegionAt(after, address);
      if (!now) {
        continue;
      }
      const uint8_t value = now->bytes[address - now->address];
      if (value == region.bytes[i]) {
        continue;
      }
      if (!runs.empty() && runs.back().address + runs.back().before.size() == address) {
        runs.back().before.push_back(region.bytes[i]);
        runs.back().after.push_back(value);
        continue;
      }
      if (runs.size() == limit) {
        return runs;
      }
      runs.push_back({address, {region.bytes[i]}, {value}});
    }
  }
  return runs;
}

void DropUnsettled(std::vector<ByteRun>& runs, const GuestSnapshot& later) {
  std::erase_if(runs, [&](const ByteRun& run) {
    for (size_t i = 0; i < run.after.size(); ++i) {
      const uint32_t address = run.address + uint32_t(i);
      const GuestRegion* const region = RegionAt(later, address);
      if (!region || region->bytes[address - region->address] != run.after[i]) {
        return true;
      }
    }
    return false;
  });
}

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
