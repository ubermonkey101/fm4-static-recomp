// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "lens_effects.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <format>
#include <mutex>

#include <imgui.h>

#include "car_radar_game.h"
#include "config/host_config.h"
#include <rex/cvar.h>
#include <rex/logging.h>

REXCVAR_DEFINE_BOOL(fm4_lens_effects, true, "Forza Motorsport 4",
                    "Lens effects mod: barrel distortion and horizontal streaks from bright pixels "
                    "(false: the picture as the game draws it)");
REXCVAR_DEFINE_DOUBLE(fm4_lens_distortion, 50.0, "Forza Motorsport 4",
                      "Lens effects mod: an action camera's fisheye, 0 (off) to 100 %");
REXCVAR_DEFINE_DOUBLE(fm4_lens_fringe, 25.0, "Forza Motorsport 4",
                      "Lens effects mod: colour fringe towards the edges, 0 to 100 %");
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
REXCVAR_DEFINE_DOUBLE(fm4_lens_glow_size, 30.0, "Forza Motorsport 4",
                      "Lens effects mod: how far the glow spreads, 0 to 100 %");
REXCVAR_DEFINE_DOUBLE(fm4_lens_glow_falloff, 50.0, "Forza Motorsport 4",
                      "Lens effects mod: how fast the glow fades, 0 (wide) to 100 % (tight)");
REXCVAR_DEFINE_DOUBLE(fm4_lens_dirt, 50.0, "Forza Motorsport 4",
                      "Lens effects mod: how strongly bright pixels light up dirt, 0 to 200 %");
REXCVAR_DEFINE_DOUBLE(fm4_lens_dirt_amount, 100.0, "Forza Motorsport 4",
                      "Lens effects mod: how much dirt is on the lens, 0 to 200 %");
REXCVAR_DEFINE_DOUBLE(fm4_lens_dirt_size, 100.0, "Forza Motorsport 4",
                      "Lens effects mod: how large the dust on the lens is, 50 to 200 %");
REXCVAR_DEFINE_DOUBLE(fm4_lens_sharpen, 40.0, "Forza Motorsport 4",
                      "Lens effects mod: action camera sharpening, 0 to 100 %");
REXCVAR_DEFINE_DOUBLE(fm4_lens_contrast, 25.0, "Forza Motorsport 4",
                      "Lens effects mod: action camera contrast and colour, 0 to 100 %");
REXCVAR_DEFINE_DOUBLE(fm4_lens_vignette, 30.0, "Forza Motorsport 4",
                      "Lens effects mod: darker corners, 0 to 100 %");
REXCVAR_DEFINE_DOUBLE(fm4_lens_shake, 50.0, "Forza Motorsport 4",
                      "Lens effects mod: mount shake, growing with speed and over kerbs, 0 to 100 %");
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

// The F3 section's changes on their way to launcher.toml: made on the UI thread, written on the
// game's.
struct Unsaved {
  std::mutex mutex;
  std::filesystem::path file;
  std::map<std::string, std::string> options;
  std::chrono::steady_clock::time_point changed;
  int failures = 0;
};

Unsaved& GetUnsaved() {
  static Unsaved unsaved;
  return unsaved;
}

// Sets an option from the F3 section, to be saved.
void Change(const char* option, const std::string& value) {
  rex::cvar::SetFlagByName(option, value);
  Unsaved& unsaved = GetUnsaved();
  const std::lock_guard lock(unsaved.mutex);
  unsaved.options[option] = value;
  unsaved.changed = std::chrono::steady_clock::now();
  unsaved.failures = 0;
}

// Read anew each time: the launcher writes the file too. One never made is not made here, as the
// launcher takes a data folder with one for an install.
void SaveLocked(Unsaved& unsaved) {
  if (unsaved.options.empty()) {
    return;
  }
  const auto text = unsaved.file.empty() ? std::nullopt : config::ReadFile(unsaved.file);
  if (text && !text->empty() &&
      config::WriteAtomically(unsaved.file, WithOptions(*text, unsaved.options))) {
    for (const auto& [option, value] : unsaved.options) {
      REXLOG_INFO("Lens effects: saved {} = {}", LauncherKey(option), value);
    }
    unsaved.options.clear();
    return;
  }
  // The launcher may hold the file for a moment.
  unsaved.changed = std::chrono::steady_clock::now();
  if (++unsaved.failures == 5) {
    REXLOG_WARN("Lens effects: cannot save to {}; the changes last until the game closes",
                unsaved.file.string());
  }
}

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
  options.glow_size_percent = REXCVAR_GET(fm4_lens_glow_size);
  options.glow_falloff_percent = REXCVAR_GET(fm4_lens_glow_falloff);
  options.dirt_percent = REXCVAR_GET(fm4_lens_dirt);
  options.dirt_amount_percent = REXCVAR_GET(fm4_lens_dirt_amount);
  options.dirt_size_percent = REXCVAR_GET(fm4_lens_dirt_size);
  options.sharpen_percent = REXCVAR_GET(fm4_lens_sharpen);
  options.contrast_percent = REXCVAR_GET(fm4_lens_contrast);
  options.vignette_percent = REXCVAR_GET(fm4_lens_vignette);
  options.shake_percent = REXCVAR_GET(fm4_lens_shake);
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
  rex::cvar::SetFlagByName("present_lens_glow_size", Number(values.glow_size));
  rex::cvar::SetFlagByName("present_lens_glow_falloff", Number(values.glow_falloff));
  rex::cvar::SetFlagByName("present_lens_dirt", Number(values.dirt));
  rex::cvar::SetFlagByName("present_lens_dirt_amount", Number(values.dirt_amount));
  rex::cvar::SetFlagByName("present_lens_dirt_size", Number(values.dirt_size));
  rex::cvar::SetFlagByName("present_lens_sharpen", Number(values.sharpen));
  rex::cvar::SetFlagByName("present_lens_contrast", Number(values.contrast));
  rex::cvar::SetFlagByName("present_lens_vignette", Number(values.vignette));
  rex::cvar::SetFlagByName("present_lens_shake", Number(values.shake));
  // The shake needs the player's car, which the radar mod keeps track of.
  carradar::KeepPlayerTracked(Enabled());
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
                "{:.2f} (length {:.2f}, threshold {:.2f}), glow {:.2f} (size {:.2f}, falloff {:.2f}), "
                "dirt {:.2f} (amount {:.2f}, size {:.2f}), ghosts {:.2f}, sharpen {:.2f}, contrast {:.2f}, "
                "vignette {:.2f}, shake {:.2f}",
                values.distortion, values.fringe, values.overscan, values.streaks,
                values.streak_length, values.streak_threshold, values.glow, values.glow_size,
                values.glow_falloff, values.dirt, values.dirt_amount, values.dirt_size,
                values.ghosts, values.sharpen, values.contrast, values.vignette, values.shake);
  }
}

void SetLauncherFile(const std::filesystem::path& path) {
  Unsaved& unsaved = GetUnsaved();
  const std::lock_guard lock(unsaved.mutex);
  unsaved.file = path;
}

void SaveChanges() {
  Unsaved& unsaved = GetUnsaved();
  const std::lock_guard lock(unsaved.mutex);
  SaveLocked(unsaved);
}

void Tick(const uint8_t* base, double step_seconds, bool driving) {
  {
    Unsaved& unsaved = GetUnsaved();
    const std::lock_guard lock(unsaved.mutex);
    if (!unsaved.options.empty() && unsaved.failures < 5 &&
        std::chrono::steady_clock::now() - unsaved.changed > std::chrono::milliseconds(500)) {
      SaveLocked(unsaved);
    }
  }
  static ShakeState shake;
  static float sent = 0;
  static bool logged = false;
  float level = 0;
  if (driving && Enabled() && REXCVAR_GET(fm4_lens_shake) > 0.0) {
    if (const auto car = carradar::Player(base)) {
      const carradar::Vec3 &v = car->velocity, &up = car->up;
      const float speed = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
      const float kick_before = shake.kick;
      level = ShakeLevel(shake, speed, v.x * up.x + v.y * up.y + v.z * up.z, float(step_seconds));
      if (!logged && shake.kick > 0.3f && shake.kick > kick_before) {
        logged = true;
        REXLOG_INFO("Lens effects: the mount shakes (kick {:.2f} at {:.0f} m/s)", shake.kick, speed);
      }
    }
  } else {
    shake = {};
  }
  // The presenter smooths between values.
  if (std::abs(level - sent) > 0.02f || (level == 0 && sent != 0)) {
    sent = level;
    rex::cvar::SetFlagByName("present_lens_shake_level", Number(level));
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
  ImGui::SeparatorText("Settings (saved, as on the launcher's MODS page)");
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
      {"Glow size", "fm4_lens_glow_size", 0, 100, "%.0f %%"},
      {"Glow falloff", "fm4_lens_glow_falloff", 0, 100, "%.0f %%"},
      {"Ghosts", "fm4_lens_ghosts", 0, 100, "%.0f %%"},
  };
  static constexpr Slider kDirtSliders[] = {
      {"Dirt", "fm4_lens_dirt", 0, 200, "%.0f %%"},
      {"Dirt amount", "fm4_lens_dirt_amount", 0, 200, "%.0f %%"},
      {"Dirt size", "fm4_lens_dirt_size", 50, 200, "%.0f %%"},
  };
  static constexpr Slider kCameraSliders[] = {
      {"Shake", "fm4_lens_shake", 0, 100, "%.0f %%"},
      {"Dark corners", "fm4_lens_vignette", 0, 100, "%.0f %%"},
      {"Sharpening", "fm4_lens_sharpen", 0, 100, "%.0f %%"},
      {"Contrast", "fm4_lens_contrast", 0, 100, "%.0f %%"},
  };
  const auto draw_slider = [&changed](const Slider& slider) {
    float value = std::strtof(rex::cvar::GetFlagByName(slider.name).c_str(), nullptr);
    ImGui::SetNextItemWidth(200.0f);
    if (ImGui::SliderFloat(slider.label, &value, slider.low, slider.high, slider.format)) {
      // Whole percents, as shown.
      Change(slider.name, std::format("{:.0f}", std::clamp(value, slider.low, slider.high)));
      changed = true;
    }
  };
  for (const Slider& slider : kSliders) {
    draw_slider(slider);
  }
  bool sharp = REXCVAR_GET(fm4_lens_sharp);
  if (ImGui::Checkbox("Sharp distortion (upscale larger than the screen)", &sharp)) {
    Change("fm4_lens_sharp", sharp ? "true" : "false");
    changed = true;
  }
  bool bright = rex::cvar::GetFlagByName("present_lens_view") == "bright";
  if (ImGui::Checkbox("Show only what streaks (to tune the threshold)", &bright)) {
    rex::cvar::SetFlagByName("present_lens_view", bright ? "bright" : "scene");
  }
  ImGui::SeparatorText("Dirty lens (bright pixels light up the dirt)");
  for (const Slider& slider : kDirtSliders) {
    draw_slider(slider);
  }
  ImGui::SeparatorText("Action camera");
  for (const Slider& slider : kCameraSliders) {
    draw_slider(slider);
  }
  if (changed) {
    Apply();
  }
  {
    Unsaved& unsaved = GetUnsaved();
    const std::lock_guard lock(unsaved.mutex);
    ImGui::TextDisabled(unsaved.options.empty() ? "Saved."
                        : unsaved.failures < 5  ? "Saving..."
                                                : "Not saved: these last until the game closes.");
  }
}

}  // namespace fm4_static_recomp::lens
