// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "hud_toggle.h"

namespace fm4_static_recomp {

HudTimersToggle::Action HudTimersToggle::Update(bool driving, bool button_held, bool key_pressed) {
  const bool pressed = button_held && !was_held_;
  was_held_ = button_held;
  if (!driving || !(pressed || key_pressed)) {
    return Action::kNone;
  }
  shown_ = !shown_;
  return shown_ ? Action::kShow : Action::kHide;
}

}  // namespace fm4_static_recomp
