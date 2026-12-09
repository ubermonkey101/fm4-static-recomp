// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "hud_mod_events.h"

namespace fm4_static_recomp::hudmod {

uint32_t UiEventHash(std::string_view name) {
  // The game's loop adds each character after multiplying, the terminating zero included,
  // and stops after 100 characters.
  uint32_t hash = 0;
  size_t i = 0;
  for (; i < name.size() && i < 100; ++i) {
    hash = hash * 0x1003Fu + uint32_t(int32_t(int8_t(name[i])));
  }
  if (i < 100) {
    hash *= 0x1003Fu;
  }
  return hash & 0x7FFFFFFFu;
}

}  // namespace fm4_static_recomp::hudmod
