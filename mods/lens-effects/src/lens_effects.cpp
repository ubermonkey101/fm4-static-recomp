// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "lens_effects.h"

#include <algorithm>
#include <cstdlib>
#include <format>
#include <mutex>

#include <imgui.h>
#include <rex/cvar.h>
#include <rex/logging.h>

REXCVAR_DEFINE_BOOL(fm4_lens_effects, true, "Forza Motorsport 4",
                    "Lens effects mod: barrel distortion and horizontal streaks from bright pixels "
                    "(false: the picture as the game draws it)");
REXCVAR_DEFINE_DOUBLE(fm4_lens_distortion, 30.0, "Forza Motorsport 4",
                      "Lens effects mod: barrel distortion, 0 (off) to 100 %");
REXCVAR_DEFINE_DOUBLE(fm4_lens_fringe, 0.0, "Forza Motorsport 4",
                      "Lens effects mod: colour fringe towards the edges with the distortion, 0 to "
                      "100 %");
REXCVAR_DEFINE_BOOL(fm4_lens_sharp, true, "Forza Motorsport 4",
                    "Lens effects mod: with DLSS or FSR 2, 3 or 4, upscale larger than the screen "
                    "while distorting so the magnified centre stays sharp (false: faster)");
REXCVAR_DEFINE_DOUBLE(fm4_lens_streaks, 100.0, "Forza Motorsport 4",
                      "Lens effects mod: intensity of the horizontal streaks from bright pixels, 0 "
                      "(off) to 200 %");
REXCVAR_DEFINE_DOUBLE(fm4_lens_streak_length, 60.0, "Forza Motorsport 4",
                      "Lens effects mod: how far the streaks reach, 10 to 100 % of the screen width");
REXCVAR_DEFINE_DOUBLE(fm4_lens_streak_threshold, 85.0, "Forza Motorsport 4",
                      "Lens effects mod: how bright a pixel must be to streak, 50 to 100 %");
REXCVAR_DEFINE_DOUBLE(fm4_lens_glow, 50.0, "Forza Motorsport 4",
                      "Lens effects mod: a soft glow around the bright pixels, 0 (off) to 200 %");
REXCVAR_DEFINE_DOUBLE(fm4_lens_ghosts, 0.0, "Forza Motorsport 4",
                      "Lens effects mod: ghosts of the bright pixels mirrored through the centre, 0 "
                      "(off) to 100 %");

namespace fm4_static_recomp::lens {
namespace {

constexpr const char* kMirrors = "present_upscaler_mirrors";

struct State {
  std::mutex mutex;
  bool mirrors_saved = false;
  std::string mirrors;
  bool logged = false;
};

State& GetState() {
  static State state;
  return state;
}

std::string Number(double value) { return std::format("{:.4f}", value); }

Options CurrentOptions() {
  Options options;
  options.enabled = REXCVAR_GET(fm4_lens_effects);
  options.distortion_percent = REXCVAR_GET(fm4_lens_distortion);
  options.fringe_percent = REXCVAR_GET(fm4_lens_fringe);
  options.sharp = REXCVAR_GET(fm4_lens_sharp);
  options.streaks_percent = REXCVAR_GET(fm4_lens_streaks);
  options.streak_length_percent = REXCVAR_GET(fm4_lens_streak_length);
  options.streak_threshold_percent = REXCVAR_GET(fm4_lens_streak_threshold);
  options.ghosts_percent = REXCVAR_GET(fm4_lens_ghosts);
  options.glow_percent = REXCVAR_GET(fm4_lens_glow);
  return options;
}

}  // namespace

bool Available() { return !rex::cvar::GetFlagByName("present_lens_distortion").empty(); }

bool Enabled() { return REXCVAR_GET(fm4_lens_effects); }

void Apply() {
  State& state = GetState();
  const std::lock_guard lock(state.mutex);
  if (!Available()) {
    if (!state.logged) {
      state.logged = true;
      REXLOG_WARN("Lens effects: this build's SDK has no lens effects (present_lens_*); the "
                  "fm4_lens_* options do nothing");
    }
    return;
  }
  const SdkValues values = ToSdk(CurrentOptions());
  rex::cvar::SetFlagByName("present_lens_distortion", Number(values.distortion));
  rex::cvar::SetFlagByName("present_lens_fringe", Number(values.fringe));
  rex::cvar::SetFlagByName("present_lens_overscan", Number(values.overscan));
  rex::cvar::SetFlagByName("present_lens_streaks", Number(values.streaks));
  rex::cvar::SetFlagByName("present_lens_streak_length", Number(values.streak_length));
  rex::cvar::SetFlagByName("present_lens_streak_threshold", Number(values.streak_threshold));
  rex::cvar::SetFlagByName("present_lens_ghosts", Number(values.ghosts));
  rex::cvar::SetFlagByName("present_lens_glow", Number(values.glow));
  // The upscalers paste the mirrors back undistorted, like the HUD: off while distorting.
  if (!state.mirrors_saved) {
    state.mirrors = rex::cvar::GetFlagByName(kMirrors);
    state.mirrors_saved = true;
  }
  if (values.distortion > 0.0) {
    rex::cvar::SetFlagByName(kMirrors, "false");
  } else if (!state.mirrors.empty()) {
    rex::cvar::SetFlagByName(kMirrors, state.mirrors);
  }
  if (!state.logged) {
    state.logged = true;
    REXLOG_INFO("Lens effects: distortion {:.2f}, fringe {:.2f}, overscan up to {:.2f}, streaks "
                "{:.2f} (length {:.2f}, threshold {:.2f}), glow {:.2f}, ghosts {:.2f}",
                values.distortion, values.fringe, values.overscan, values.streaks,
                values.streak_length, values.streak_threshold, values.glow, values.ghosts);
  }
}

void DrawDebugSection() {
  if (!Available()) {
    ImGui::TextWrapped("This build's ShiftGlue SDK has no lens effects: build it with "
                       "linux/patches/sdk-0001-lens-effects.patch applied.");
    return;
  }
  ImGui::TextWrapped("Drawn on the scene without the HUD, in races and replays; after the upscaler "
                     "with DLSS or FSR 2, 3 or 4.");
  ImGui::SeparatorText("Settings (this session; the MODS page keeps them)");
  bool changed = false;
  struct Slider {
    const char* label;
    const char* name;
    float low, high;
    const char* format;
  };
  static constexpr Slider kSliders[] = {
      {"Distortion", "fm4_lens_distortion", 0, 100, "%.0f %%"},
      {"Colour fringe", "fm4_lens_fringe", 0, 100, "%.0f %%"},
      {"Streaks", "fm4_lens_streaks", 0, 200, "%.0f %%"},
      {"Streak length", "fm4_lens_streak_length", 10, 100, "%.0f %%"},
      {"Streak threshold", "fm4_lens_streak_threshold", 50, 100, "%.0f %%"},
      {"Glow", "fm4_lens_glow", 0, 200, "%.0f %%"},
      {"Ghosts", "fm4_lens_ghosts", 0, 100, "%.0f %%"},
  };
  for (const Slider& slider : kSliders) {
    float value = std::strtof(rex::cvar::GetFlagByName(slider.name).c_str(), nullptr);
    ImGui::SetNextItemWidth(200.0f);
    if (ImGui::SliderFloat(slider.label, &value, slider.low, slider.high, slider.format)) {
      rex::cvar::SetFlagByName(slider.name, std::format("{:.1f}", value));
      changed = true;
    }
  }
  bool sharp = REXCVAR_GET(fm4_lens_sharp);
  if (ImGui::Checkbox("Sharp distortion (upscale larger than the screen)", &sharp)) {
    rex::cvar::SetFlagByName("fm4_lens_sharp", sharp ? "true" : "false");
    changed = true;
  }
  bool bright = rex::cvar::GetFlagByName("present_lens_view") == "bright";
  if (ImGui::Checkbox("Show only what streaks (to tune the threshold)", &bright)) {
    rex::cvar::SetFlagByName("present_lens_view", bright ? "bright" : "scene");
  }
  if (changed) {
    Apply();
  }
}

}  // namespace fm4_static_recomp::lens
