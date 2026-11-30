// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "hud_mod_events.h"

#include <array>

namespace fm4_static_recomp::hudmod {

namespace {

constexpr std::string_view kEvents[] = {
    "SHOW", "SHOWN", "HIDE", "HIDDEN", "HIDE_TIMERS", "SB_MODE_TIME", "SHOWTOTALTIME", "SHOWLIST",
    "HIDETARGET", "BLURRED", "FOCUS", "SHOW_MAIN", "HIDE_MAIN", "HIDE_PLACE",
    "HIDE_SPLIT_TIMES", "HIDE_MINI_SCOREBOARD", "HIDE_MIRROR", "SB_LINES_1", "SB_LINES_2",
    "SB_LINES_3", "SB_LINES_4", "SB_LINES_5", "SB_SCORING", "SB_PENALTY", "SB_DRIFTING",
    "SB_BANK", "SB_LOSE", "SB_ICON_ON_1", "SB_ICON_ON_2", "SB_ICON_ON_3", "SB_ICON_ON_4",
    "SB_ICON_ON_5", "SB_ICON_ON_END", "SHOW_SPLIT", "SHOW_CAR_AHEAD", "SHOW_CAR_BEHIND",
    "SHOW_PLAYER_MESSAGE", "HIDE_PLAYER_FLAG", "SHOW_HEADTRACKING", "HIDE_HEADTRACKING",
    "HIDDEN_HEADTRACKING", "SHOW_TUTORIAL", "TUTORIAL_COMPLETE", "SHOW_SYNC_TEXT", "SPLITSCREEN",
    "GAUGE_ANALOG_ON", "GAUGE_DIGITAL_ON", "ABS_ON", "ABS_OFF", "ABS_HIDDEN", "STM_ON",
    "STM_OFF", "STM_HIDDEN", "TCS_ON", "TCS_OFF", "TCS_HIDDEN", "SHIFT_LIGHT_ON",
    "SHIFT_LIGHT_OFF", "WRONG_WAY_ON", "WRONG_WAY_OFF", "PITTING_ON", "PITTING_OFF",
    "HIDE_ENDCON_FINAL", "SHOW_END_OF_RACE_COUNTDOWN", "HIDE_END_OF_RACE_COUNTDOWN",
    "SHOW_END_OF_RACE_TEXT", "COUNTDOWN_START", "COUNTDOWN_THREE", "COUNTDOWN_TWO",
    "COUNTDOWN_ONE", "SCORING_ONE", "SCORING_TWO", "SCORING_THREE", "SCORING_FOUR",
    "PLAYER_STATUS_IT", "PLAYER_STATUS_LAST", "MULLIGAN_ON", "HAND_OF_GOD", "HIT", "BANK",
    "SHOW_WARNING", "HIDE_WARNING", "GATE_PASSED", "GATE_FAILED", "SHOW_ARROW", "HIDE_ARROW",
    "SHOW_0_FEATS", "SHOW_1_FEATS", "SHOW_2_FEATS", "SHOW_3_FEATS",
};

}  // namespace

std::span<const std::string_view> HudSceneEvents() { return kEvents; }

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

std::string_view UiEventName(uint32_t hash) {
  static const auto hashes = [] {
    std::array<uint32_t, std::size(kEvents)> out{};
    for (size_t i = 0; i < std::size(kEvents); ++i) {
      out[i] = UiEventHash(kEvents[i]);
    }
    return out;
  }();
  for (size_t i = 0; i < hashes.size(); ++i) {
    if (hashes[i] == hash) {
      return kEvents[i];
    }
  }
  return {};
}

}  // namespace fm4_static_recomp::hudmod
