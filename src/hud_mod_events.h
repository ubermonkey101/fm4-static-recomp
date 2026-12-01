// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <cstdint>
#include <string_view>

namespace fm4_static_recomp::hudmod {

// The game's UI event name hash (Rev 1 0x822A27C0): h = h * 0x1003F + c over at most 100
// characters (signed) and the terminating zero, the top bit cleared.
uint32_t UiEventHash(std::string_view name);

}  // namespace fm4_static_recomp::hudmod
