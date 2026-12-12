// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>

// The lens effects mod (mods/lens-effects): barrel distortion, horizontal streaks from bright
// pixels, a glow and a dirty lens, drawn by the ShiftGlue SDK's presenter on the scene without the HUD
// (linux/patches/sdk-0001-lens-effects.patch). The game's fm4_lens_* options, in percent, are
// mapped onto the SDK's present_lens_* settings here.
namespace fm4_static_recomp::lens {

// Whether the SDK this build uses draws lens effects (its present_lens_* settings exist).
bool Available();

// Whether the mod is on (fm4_lens_effects).
bool Enabled();

// Maps the fm4_lens_* options onto the SDK's settings; call once the command line is parsed and
// after any change. While the picture is distorted, the upscalers' mirror pasting
// (present_upscaler_mirrors) is turned off so the mirrors bend with the cabin around them; it
// comes back as it was otherwise.
void Apply();

// Once per main loop iteration on the game thread: how hard the mount shakes, from the player's
// car. `driving`: on track under the player's control (no shake otherwise).
void Tick(const uint8_t* base, double step_seconds, bool driving);

// The F3 section: the settings as sliders, saved as the MODS page saves them, and a view of what
// streaks.
void DrawDebugSection();

// The launcher's settings file (launcher.toml in the config folder), where the F3 section's changes
// are kept. Without one (a game started without the launcher) they last for the session.
void SetLauncherFile(const std::filesystem::path& path);

// Writes changes not saved yet; Tick does so half a second after the last one. Call at shutdown.
void SaveChanges();

// Pure, for tests: the launcher's key for an option ("fm4_lens_glow": "mod_lens_effects_glow"), and
// launcher.toml's text with these options' values (as the game writes them), all else as it was.
std::string LauncherKey(std::string_view option);
std::string WithOptions(std::string launcher_toml, const std::map<std::string, std::string>& options);

// Pure mapping, for tests: the SDK's value for an option's percent.
struct SdkValues {
  double distortion = 0.0;
  double fringe = 0.0;
  double overscan = 1.0;
  double streaks = 0.0;
  double streak_length = 0.6;
  double streak_threshold = 0.85;
  double ghosts = 0.0;
  double glow = 0.0;
  double glow_size = 0.3;
  double glow_falloff = 0.5;
  double dirt = 0.0;
  double dirt_amount = 1.0;
  double dirt_size = 1.0;
  double sharpen = 0.0;
  double contrast = 0.0;
  double vignette = 0.0;
  double shake = 0.0;
};
struct Options {
  bool enabled = true;
  double distortion_percent = 50.0;
  double fringe_percent = 25.0;
  bool sharp = true;
  double streaks_percent = 100.0;
  double streak_length_percent = 60.0;
  double streak_threshold_percent = 85.0;
  double ghosts_percent = 0.0;
  double glow_percent = 50.0;
  double glow_size_percent = 30.0;
  double glow_falloff_percent = 50.0;
  double dirt_percent = 50.0;
  double dirt_amount_percent = 100.0;
  double dirt_size_percent = 100.0;
  double sharpen_percent = 40.0;
  double contrast_percent = 25.0;
  double vignette_percent = 30.0;
  double shake_percent = 50.0;
};
SdkValues ToSdk(const Options& options);

// How hard the mount shakes, 0 to 1: a little with speed, and a kick from sudden vertical movement
// of the car's body (kerbs, bumps, landings) that dies away. Pure, for tests.
struct ShakeState {
  bool started = false;
  float vertical = 0;  // the last tick's vertical speed, m/s
  float slow = 0;      // the vertical acceleration of hills and weight transfer, m/s^2
  float kick = 0;
};
float ShakeLevel(ShakeState& state, float speed, float vertical_speed, float seconds);

}  // namespace fm4_static_recomp::lens
