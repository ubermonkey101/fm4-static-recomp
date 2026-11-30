// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <cstdint>
#include <span>
#include <string_view>

namespace fm4_static_recomp::hudmod {

// The event names of the race HUD scene (Media\UI.zip scenes\ui4\947_hud.bgf), for the HUD
// mod's debug window: the events it can send, and the names of the ones the game sends.
std::span<const std::string_view> HudSceneEvents();

// The game's UI event name hash (Rev 1 0x822A27C0): h = h * 0x1003F + c over at most 100
// characters (signed) and the terminating zero, the top bit cleared.
uint32_t UiEventHash(std::string_view name);

// The HUD scene event with this hash, or empty.
std::string_view UiEventName(uint32_t hash);

}  // namespace fm4_static_recomp::hudmod
