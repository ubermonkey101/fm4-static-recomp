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

FilmicCurve FilmicCurveOf(const TonemapBlock& block) {
  return {block[0], block[1], block[2], block[3], block[4], block[5], block[6], block[7]};
}

namespace {

double FilmicRaw(const FilmicCurve& curve, double u) {
  return (u * (curve.a * u + curve.c * curve.b) + curve.d * curve.e) /
             (u * (curve.a * u + curve.b) + curve.d * curve.f) -
         curve.e / curve.f;
}

// The u in (0, white] where the picture is `target`, by bisection in log space; the curve
// rises from 0 to 1 there.
std::optional<double> SolveFilmic(const FilmicCurve& curve, double target) {
  double low = std::log2(curve.white) - 30.0;
  double high = std::log2(curve.white);
  if (!(FilmicOutput(curve, std::exp2(low)) < target && FilmicOutput(curve, std::exp2(high)) > target)) {
    return std::nullopt;
  }
  for (int i = 0; i < 80; ++i) {
    const double middle = 0.5 * (low + high);
    (FilmicOutput(curve, std::exp2(middle)) < target ? low : high) = middle;
  }
  const double u = std::exp2(0.5 * (low + high));
  return std::isfinite(u) && u > 0.0 ? std::optional<double>(u) : std::nullopt;
}

}  // namespace

double FilmicOutput(const FilmicCurve& curve, double u) {
  return FilmicRaw(curve, u) / FilmicRaw(curve, curve.white);
}

bool FilmicCurveValid(const FilmicCurve& curve) {
  for (const double term : {curve.white, curve.a, curve.b, curve.c, curve.d, curve.e, curve.f,
                            curve.exposure}) {
    if (!std::isfinite(term) || term <= 0.0) {
      return false;
    }
  }
  const double at_white = FilmicRaw(curve, curve.white);
  return std::isfinite(at_white) && at_white > 0.0;
}

bool ApplyContrast(TonemapBlock& block, int32_t percent) {
  percent = std::clamp(percent, -kContrastLimitPercent, kContrastLimitPercent);
  if (percent == 0) {
    return false;
  }
  const FilmicCurve game = FilmicCurveOf(block);
  if (!FilmicCurveValid(game)) {
    return false;
  }
  const std::optional<double> grey = SolveFilmic(game, kMiddleGrey);
  if (!grey) {
    return false;
  }
  const double scale = std::exp2(-1.5 * double(percent) / double(kContrastLimitPercent));
  FilmicCurve adjusted = game;
  adjusted.b *= scale;
  adjusted.c *= scale;
  if (!FilmicCurveValid(adjusted)) {
    return false;
  }
  const std::optional<double> adjusted_grey = SolveFilmic(adjusted, kMiddleGrey);
  if (!adjusted_grey) {
    return false;
  }
  // The scene value that was middle grey (u / exposure) reaches the new curve's middle grey.
  const double exposure = game.exposure * (*adjusted_grey / *grey);
  if (!std::isfinite(exposure) || exposure <= 0.0) {
    return false;
  }
  block[2] = float(adjusted.b);
  block[3] = float(adjusted.c);
  block[7] = float(exposure);
  return true;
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

bool AdjustTonemapBlock(TonemapBlock& block, float exposure_offset_stops, int32_t contrast_percent,
                        std::span<const TonemapOverride> overrides) {
  const TonemapBlock before = block;
  if (exposure_offset_stops != 0.0f) {
    for (size_t i = 0; i < kAdaptiveExposureCount; ++i) {
      block[kAdaptiveExposureFirst + i] += exposure_offset_stops;
    }
  }
  ApplyContrast(block, contrast_percent);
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
