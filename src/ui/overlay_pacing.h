// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <mutex>
#include <string>

#include <rex/cvar.h>
#include <rex/logging.h>

// While any mod overlay is on screen, the presenter paints on the UI thread on top of the game's
// frames; without the game's "present each frame once" mode that is at the display's rate, more
// presents than game frames and unevenly spaced, so the picture stutters (the double drawing
// seen on the Steam Deck). Each overlay holds the mode while it is shown; the first turns it on
// and the last puts back what it was.
namespace fm4_static_recomp::overlaypacing {

inline constexpr const char* kSourcePresentation = "pinyon_shift_fh1_source_presentation";

struct State {
  std::mutex mutex;
  int holders = 0;
  std::string saved;
};

inline State& GetState() {
  static State state;
  return state;
}

// Returns the mode's value before the first holder turned it on.
inline std::string Hold(const char* who) {
  State& state = GetState();
  const std::lock_guard lock(state.mutex);
  if (state.holders++ == 0) {
    state.saved = rex::cvar::GetFlagByName(kSourcePresentation);
    if (!rex::cvar::SetFlagByName(kSourcePresentation, "true")) {
      REXLOG_WARN("{}: cannot set {}", who, kSourcePresentation);
    }
  }
  return state.saved;
}

inline void Release() {
  State& state = GetState();
  const std::lock_guard lock(state.mutex);
  if (state.holders > 0 && --state.holders == 0) {
    rex::cvar::SetFlagByName(kSourcePresentation, state.saved.empty() ? "false" : state.saved);
  }
}

}  // namespace fm4_static_recomp::overlaypacing
