// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
// The other cars' volume mod's settings and rows; no game code.
#include "other_cars_audio.h"

#include <algorithm>
#include <charconv>
#include <cmath>

#include "config/host_config.h"

namespace fm4_static_recomp::otheraudio {
namespace {

constexpr std::string_view kName = "other_cars_volume";

}  // namespace

int ClampPercent(double percent) {
  if (!std::isfinite(percent)) {
    return kMinPercent;
  }
  const double clamped = std::clamp(percent, double(kMinPercent), double(kMaxPercent));
  return int(std::lround(clamped / kStepPercent)) * kStepPercent;
}

std::optional<int> ParseSettings(std::string_view text) {
  const auto value = config::GetValue(text, kName);
  if (!value) {
    return std::nullopt;
  }
  int percent = 0;
  const char* const end = value->data() + value->size();
  const auto [at, error] = std::from_chars(value->data(), end, percent);
  if (error != std::errc{} || at != end) {
    return std::nullopt;
  }
  return ClampPercent(percent);
}

std::string FormatSettings(std::string_view text, int percent) {
  return config::SetValue(text, kName, std::to_string(ClampPercent(percent)));
}

Row RowAt(uint32_t index) {
  return index == kMasterRow      ? Row::kMaster
         : index == kOtherCarsRow ? Row::kOtherCars
                                  : Row::kChoice;
}

}  // namespace fm4_static_recomp::otheraudio
