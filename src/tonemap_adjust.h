// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace fm4_static_recomp {

// The tonemap block: the 20 floats the game hands its tonemap constant setter (Rev 1
// sub_822C01E0) each frame, built from the track's TrackSettings.xml (filmicTone,
// ToneMapAdaptiveExposure or ToneMapCockpitExposure) and the camera. The setter writes
//   filmicParams1                <- floats 0-3
//   filmicParams2                <- floats 4-7
//   tonemapAdaptiveLuminanceKeys <- floats 8-11 (the luminance keys, Key_* / 100)
//   tonemapAdaptiveExposure      <- floats 12-15 (the exposure at each key, in stops)
//   tonemapWeightRange           <- floats 16-19
// and filmicParamsE from floats 2-6 (Hable's B, C, D, E, F: C*B, D*E, D*F, E/F).
inline constexpr size_t kTonemapBlockFloats = 20;
inline constexpr uint32_t kTonemapBlockBytes = kTonemapBlockFloats * 4;
using TonemapBlock = std::array<float, kTonemapBlockFloats>;

inline constexpr size_t kAdaptiveExposureFirst = 12;
inline constexpr size_t kAdaptiveExposureCount = 4;

// fm4_exposure_offset is in tenths of a stop, within +-3 stops.
inline constexpr int32_t kExposureOffsetLimitTenths = 30;
float ExposureOffsetStops(int32_t tenths);

// fm4_tonemap_override (diagnostics): one float of the block replaced, after the offsets.
struct TonemapOverride {
  size_t index;
  float value;
};

// "" is no override. Entries are separated by ',', each <index>=<value> with the index
// 0-19. One bad entry rejects the whole text.
std::optional<std::vector<TonemapOverride>> ParseTonemapOverrides(std::string_view text);

// Adds the exposure offset (stops) to the auto-exposure's exposure at every luminance key, so
// the game's own adaptation lands that many stops brighter or darker; then applies the
// overrides. Returns whether anything changed.
bool AdjustTonemapBlock(TonemapBlock& block, float exposure_offset_stops,
                        std::span<const TonemapOverride> overrides);

// The block for the log: its five vectors in the setter's order, named.
std::string FormatTonemapBlock(const TonemapBlock& block);

}  // namespace fm4_static_recomp
