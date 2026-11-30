// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
// The guest memory copies of fm4_debug_hud_diff (the comparison is in hud_diff.cpp).
#include "hud_diff.h"

#include <algorithm>
#include <chrono>
#include <mutex>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/memory.h>
#include <rex/system/kernel_state.h>

#if defined(_WIN32)
#include <windows.h>
#endif

REXCVAR_DEFINE_BOOL(fm4_debug_hud_diff, false, "Forza Motorsport 4",
                    "Diagnostics: log the guest bytes the race's HUD options screen changes");

namespace fm4_static_recomp {

#if defined(_WIN32)
namespace {

// The guest's virtual heap and the title's image and data: the HUD options live in one of
// them, not in the physical (GPU) ranges from 0xA0000000.
constexpr uint64_t kFirst = 0x40000000;
constexpr uint64_t kEnd = 0xA0000000;
constexpr size_t kLogLimit = 300;

struct Region {
  uint32_t address;
  std::vector<uint8_t> bytes;
};

std::mutex g_mutex;
std::vector<Region> g_regions;
int g_visit = 0;
std::map<uint32_t, HudToggle> g_candidates;

bool Readable(DWORD protect) {
  if (protect & (PAGE_GUARD | PAGE_NOACCESS)) {
    return false;
  }
  return (protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ |
                     PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
}

std::vector<Region> Snapshot() {
  const uint8_t* const membase = rex::system::kernel_state()->memory()->virtual_membase();
  std::vector<Region> regions;
  uint64_t at = kFirst;
  while (at < kEnd) {
    MEMORY_BASIC_INFORMATION info{};
    if (!VirtualQuery(membase + at, &info, sizeof(info))) {
      break;
    }
    const uint64_t start = uint64_t(static_cast<const uint8_t*>(info.BaseAddress) - membase);
    const uint64_t end = std::min<uint64_t>(start + info.RegionSize, kEnd);
    if (info.State == MEM_COMMIT && Readable(info.Protect) && end > at) {
      const uint8_t* const host = membase + at;
      regions.push_back({uint32_t(at), std::vector<uint8_t>(host, host + (end - at))});
    }
    at = end;
  }
  return regions;
}

}  // namespace

void HudDiffOpen() {
  if (!REXCVAR_GET(fm4_debug_hud_diff)) {
    return;
  }
  const auto started = std::chrono::steady_clock::now();
  std::vector<Region> regions = Snapshot();
  size_t bytes = 0;
  for (const Region& region : regions) {
    bytes += region.bytes.size();
  }
  const std::lock_guard lock(g_mutex);
  g_regions = std::move(regions);
  ++g_visit;
  REXLOG_INFO("HUD diff {}: opened, copied {} regions, {} MB in {} ms", g_visit, g_regions.size(),
              bytes >> 20,
              std::chrono::duration_cast<std::chrono::milliseconds>(
                  std::chrono::steady_clock::now() - started)
                  .count());
}

void HudDiffClose() {
  if (!REXCVAR_GET(fm4_debug_hud_diff)) {
    return;
  }
  const std::lock_guard lock(g_mutex);
  if (g_regions.empty()) {
    REXLOG_INFO("HUD diff: closed without a copy from its opening");
    return;
  }
  const std::vector<Region> now = Snapshot();
  std::vector<HudDiffChange> changes;
  for (const Region& old_region : g_regions) {
    for (const Region& new_region : now) {
      // Compare the overlap of the two copies of the same range.
      const uint64_t start = std::max(old_region.address, new_region.address);
      const uint64_t end =
          std::min<uint64_t>(uint64_t(old_region.address) + old_region.bytes.size(),
                             uint64_t(new_region.address) + new_region.bytes.size());
      if (start >= end) {
        continue;
      }
      const auto before = std::span(old_region.bytes).subspan(start - old_region.address,
                                                              end - start);
      const auto after = std::span(new_region.bytes).subspan(start - new_region.address,
                                                             end - start);
      std::vector<HudDiffChange> found =
          DiffSmallBytes(uint32_t(start), before, after, SIZE_MAX);
      changes.insert(changes.end(), found.begin(), found.end());
    }
  }
  NarrowToggles(g_candidates, changes, g_visit == 1);
  REXLOG_INFO("HUD diff {}: closed, {} bytes changed, {} toggled on every visit so far", g_visit,
              changes.size(), g_candidates.size());
  if (g_candidates.size() <= kLogLimit) {
    for (const auto& [address, toggle] : g_candidates) {
      REXLOG_INFO("HUD diff {}: {:08X} {:02X} -> {:02X}", g_visit, address, toggle.before,
                  toggle.after);
    }
  }
  g_regions.clear();
  g_regions.shrink_to_fit();
}
#else
void HudDiffOpen() {}
void HudDiffClose() {}
#endif

}  // namespace fm4_static_recomp
