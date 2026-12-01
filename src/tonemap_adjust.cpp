// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "tonemap_adjust.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>

namespace fm4_static_recomp {

float ExposureOffsetStops(int32_t tenths) {
  return float(std::clamp(tenths, -kExposureOffsetLimitTenths, kExposureOffsetLimitTenths)) /
         10.0f;
}

namespace {

std::string_view Trim(std::string_view text) {
  while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
    text.remove_prefix(1);
  }
  while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) {
    text.remove_suffix(1);
  }
  return text;
}

std::optional<TonemapOverride> ParseEntry(std::string_view entry) {
  const size_t equals = entry.find('=');
  if (equals == std::string_view::npos) {
    return std::nullopt;
  }
  const std::string_view index_text = Trim(entry.substr(0, equals));
  const std::string_view value_text = Trim(entry.substr(equals + 1));
  size_t index = 0;
  const auto index_end = index_text.data() + index_text.size();
  const auto [index_at, index_error] = std::from_chars(index_text.data(), index_end, index);
  if (index_text.empty() || index_error != std::errc() || index_at != index_end ||
      index >= kTonemapBlockFloats) {
    return std::nullopt;
  }
  float value = 0.0f;
  const auto value_end = value_text.data() + value_text.size();
  const auto [value_at, value_error] = std::from_chars(value_text.data(), value_end, value);
  if (value_text.empty() || value_error != std::errc() || value_at != value_end ||
      !std::isfinite(value)) {
    return std::nullopt;
  }
  return TonemapOverride{index, value};
}

}  // namespace

std::optional<std::vector<TonemapOverride>> ParseTonemapOverrides(std::string_view text) {
  std::vector<TonemapOverride> overrides;
  if (Trim(text).empty()) {
    return overrides;
  }
  size_t at = 0;
  while (at <= text.size()) {
    size_t end = text.find(',', at);
    if (end == std::string_view::npos) {
      end = text.size();
    }
    const std::optional<TonemapOverride> entry = ParseEntry(text.substr(at, end - at));
    if (!entry) {
      return std::nullopt;
    }
    overrides.push_back(*entry);
    at = end + 1;
  }
  return overrides;
}

bool AdjustTonemapBlock(TonemapBlock& block, float exposure_offset_stops,
                        std::span<const TonemapOverride> overrides) {
  const TonemapBlock before = block;
  if (exposure_offset_stops != 0.0f) {
    for (size_t i = 0; i < kAdaptiveExposureCount; ++i) {
      block[kAdaptiveExposureFirst + i] += exposure_offset_stops;
    }
  }
  for (const TonemapOverride& entry : overrides) {
    block[entry.index] = entry.value;
  }
  return block != before;
}

std::string FormatTonemapBlock(const TonemapBlock& block) {
  static constexpr const char* kNames[] = {"filmicParams1", "filmicParams2", "luminanceKeys",
                                           "adaptiveExposure", "weightRange"};
  std::string text;
  char line[96];
  for (size_t vector = 0; vector < 5; ++vector) {
    const float* const v = &block[vector * 4];
    std::snprintf(line, sizeof(line), "%s%s [%zu-%zu] (%.6g, %.6g, %.6g, %.6g)",
                  vector ? ", " : "", kNames[vector], vector * 4, vector * 4 + 3, v[0], v[1],
                  v[2], v[3]);
    text += line;
  }
  return text;
}

}  // namespace fm4_static_recomp
