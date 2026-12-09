// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <cstdint>

namespace fm4_static_recomp {

// The HUD mod's Lap time and position toggle: hidden while driving until the toggle input (the
// right stick's click, or a key) shows it; the next press hides it again. The choice lasts for
// the session. Plain logic: the game hooks act on what Update returns.
class HudTimersToggle {
 public:
  enum class Action { kNone, kHide, kShow };

  // One frame: whether the player is driving, whether the pad's toggle button is held, and
  // whether the toggle key was pressed since the last frame. A press counts while driving only,
  // on the button going down (holding it does not repeat, nor does entering a race with it held).
  Action Update(bool driving, bool button_held, bool key_pressed);

  bool shown() const { return shown_; }
  // The Options/Timers value the HUD's setup should read: 1 shows the panel, 0 hides it.
  uint32_t SetupValue() const { return shown_ ? 1u : 0u; }

 private:
  bool shown_ = false;
  bool was_held_ = false;
};

}  // namespace fm4_static_recomp
