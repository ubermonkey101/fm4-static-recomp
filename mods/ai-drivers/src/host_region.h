// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
//
// Where host memory can be read, for the AI drivers mod's sweeps of guest memory. Works like
// VirtualQuery on Windows: a query at any address answers with the region holding it, and an
// unmapped gap counts as one unreadable region, so a sweep steps over it to the next mapping.
// On Linux that comes from /proc/self/maps, read at most once a second per thread: reading it
// costs about a millisecond on a Steam Deck (the kernel writes out every mapping), and the AI
// mod's camera and name searches ask several times a game frame (13 ms a frame on the Deck when
// each query read it).
#pragma once

#include <cstdint>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <algorithm>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <vector>
#endif

struct HostRegion {
  uintptr_t end = 0;      // first host address past the region
  bool readable = false;  // committed and readable throughout
};

// The region holding address. False only when the address cannot be asked about: nothing at
// or past it is mapped on Linux, or VirtualQuery failed on Windows.
inline bool QueryHostRegion(const void* address, HostRegion& out) {
#if defined(_WIN32)
  MEMORY_BASIC_INFORMATION info;
  if (!VirtualQuery(address, &info, sizeof(info))) {
    return false;
  }
  out.end = reinterpret_cast<uintptr_t>(info.BaseAddress) + info.RegionSize;
  out.readable = info.State == MEM_COMMIT && !(info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) &&
                 (info.Protect & 0xEE);
  return true;
#else
  struct Mapping {
    uintptr_t start, end;
    bool readable;
  };
  struct Cache {
    std::vector<Mapping> mappings;  // in address order, as the kernel lists them
    std::chrono::steady_clock::time_point read_at{};
    bool valid = false;
  };
  thread_local Cache cache;
  const auto now = std::chrono::steady_clock::now();
  if (!cache.valid || now - cache.read_at > std::chrono::seconds(1)) {
    FILE* maps = std::fopen("/proc/self/maps", "r");
    if (!maps) {
      return false;
    }
    cache.mappings.clear();
    char line[4096];  // PATH_MAX: a whole line, so a path never reads as a mapping
    while (std::fgets(line, sizeof(line), maps)) {
      uintptr_t start = 0, end = 0;
      char perms[5] = {};
      if (std::sscanf(line, "%" SCNxPTR "-%" SCNxPTR " %4s", &start, &end, perms) == 3) {
        cache.mappings.push_back({start, end, perms[0] == 'r'});
      }
    }
    std::fclose(maps);
    cache.read_at = now;
    cache.valid = true;
  }
  // The first mapping ending past the address either holds it or starts after it, leaving a gap.
  const uintptr_t at = reinterpret_cast<uintptr_t>(address);
  const auto it = std::upper_bound(cache.mappings.begin(), cache.mappings.end(), at,
                                   [](uintptr_t a, const Mapping& m) { return a < m.end; });
  if (it == cache.mappings.end()) {
    return false;
  }
  if (it->start > at) {
    out.end = it->start;
    out.readable = false;
  } else {
    out.end = it->end;
    out.readable = it->readable;
  }
  return true;
#endif
}
