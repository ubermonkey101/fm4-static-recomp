// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include "ui/hostui/ui_archive.h"

namespace fm4_static_recomp {
inline constexpr size_t kSavedItemSceneBytes = 118524;

inline bool WidenSavedItemMask(std::span<uint8_t> scene) {
  if (scene.size() != kSavedItemSceneBytes || hostui::Crc32(scene) != 0xe0deeccc) return false;
  // 833_i_view_saved's LIST_SM_BG has a recessed 220-unit opening. Only its outer columns
  // need to reach 32:9, even if the cached scene was loaded at a narrower aspect.
  for (const int vertex : {0, 1, 2, 3, 4, 7, 8, 11, 12, 13, 14, 15}) {
    scene[0x1cc10 + vertex * 32 + 1] = 0xa0;  // Big-endian float: +/-640 to +/-1280.
  }
  return true;
}
}  // namespace fm4_static_recomp
