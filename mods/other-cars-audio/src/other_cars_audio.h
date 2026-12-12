// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

// The other cars' volume mod (Rev 1): the other cars' sounds (engine, exhaust, tires) can be made
// louder than the game mixes them, so it is easier to hear who is near. The setting is a second
// slider on the game's own AUDIO options page.
namespace fm4_static_recomp::otheraudio {

// The slider, in percent of the game's own volume.
constexpr int kMinPercent = 100;
constexpr int kMaxPercent = 400;
constexpr int kStepPercent = 10;
constexpr int kPagePercent = 50;

// A value within the slider's range, on one of its steps.
int ClampPercent(double percent);
// The percentage in a settings file's text, or nullopt.
std::optional<int> ParseSettings(std::string_view text);
// `text` with the percentage set.
std::string FormatSettings(std::string_view text, int percent);

// The audio page's rows. The game keeps the master volume first, then its four choices; the
// layout with two sliders has its four choice slots first, so the rows are shown as the choices,
// the master volume and the other cars.
enum class Row { kChoice, kMaster, kOtherCars };
constexpr uint32_t kChoiceRows = 4;
constexpr uint32_t kGameItems = kChoiceRows + 1;
constexpr uint32_t kMasterRow = kChoiceRows;
constexpr uint32_t kOtherCarsRow = kChoiceRows + 1;
Row RowAt(uint32_t index);

// --- other_cars_audio_game.cpp ---
// Where the setting is kept; reads it. Call once, before the game starts.
void SetSettingsPath(const std::filesystem::path& path);
int Percent();
void SetPercent(double percent);

// For the string table lookup (any thread): the text of the mod's own string keys as a guest
// address, or 0.
uint32_t OwnText(uint16_t key);
// For the string table lookup of a scene's static text: the key to look up instead while the
// audio page is being built on the two-slider layout.
uint16_t SceneTextKey(const uint8_t* base, uint16_t key);

}  // namespace fm4_static_recomp::otheraudio
