// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
//
// Where host memory can be read, for the AI drivers mod's sweeps of guest memory. Works like
// VirtualQuery on Windows: a query at any address answers with the region holding it, and an
// unmapped gap counts as one unreadable region, so a sweep steps over it to the next mapping.
// On Linux that comes from /proc/self/maps.
#pragma once

#include <cstdint>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cinttypes>
#include <cstdio>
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
  const uintptr_t at = reinterpret_cast<uintptr_t>(address);
  FILE* maps = std::fopen("/proc/self/maps", "r");
  if (!maps) {
    return false;
  }
  // The kernel lists mappings in address order: the first one ending past the address either
  // holds it or starts after it, leaving a gap.
  bool found = false;
  char line[4096];  // PATH_MAX: a whole line, so a path never reads as a mapping
  while (std::fgets(line, sizeof(line), maps)) {
    uintptr_t start = 0, end = 0;
    char perms[5] = {};
    if (std::sscanf(line, "%" SCNxPTR "-%" SCNxPTR " %4s", &start, &end, perms) != 3) {
      continue;
    }
    if (end <= at) {
      continue;
    }
    if (start > at) {
      out.end = start;
      out.readable = false;
    } else {
      out.end = end;
      out.readable = perms[0] == 'r';
    }
    found = true;
    break;
  }
  std::fclose(maps);
  return found;
#endif
}
