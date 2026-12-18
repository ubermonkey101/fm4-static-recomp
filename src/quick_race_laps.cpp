// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "quick_race_laps.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iterator>

#include <rex/cvar.h>

REXCVAR_DEFINE_INT32(fm4_quick_race_laps, 0, "Forza Motorsport 4",
                     "Experimental: Quick Race laps on every track, 1 to 99; 0 keeps each "
                     "track's own count")
    .range(0, fm4_static_recomp::kQuickRaceLapsMax);

namespace fm4_static_recomp {

int QuickRaceLapsSetting() { return REXCVAR_GET(fm4_quick_race_laps); }

int QuickRaceLaps(int track_laps, uint32_t mode, int setting) {
  if (setting <= 0 || track_laps <= 0 || mode == 1 || mode == 0x22) {
    return track_laps;
  }
  return setting;
}

std::optional<std::string> QuickRaceLapsQuery(std::string_view sql, int setting, bool extra) {
  constexpr std::string_view kColumn = ", QuickRaceLapCount FROM Tracks ";
  const size_t at = sql.find(kColumn);
  if ((setting <= 0 && !extra) || at == std::string_view::npos) {
    return std::nullopt;
  }
  // The list reads the column by name, so the replacement keeps it.
  const std::string laps =
      setting > 0 ? std::to_string(setting)
                  // Point-to-point and drag ribbons (RibbonConfiguration 2, 3) have no laps.
                  : "QuickRaceLapCount + (RibbonConfiguration < 2)";
  return std::string(sql.substr(0, at)) + ", (CASE WHEN QuickRaceLapCount > 0 THEN " + laps +
         " ELSE QuickRaceLapCount END) AS QuickRaceLapCount FROM Tracks " +
         std::string(sql.substr(at + kColumn.size()));
}

bool LaplessTrack(int track) {
  static constexpr int kTracks[] = {72,  73,  74,  75,  79,  80,  81,  82,  84,  85,  86,  87,  88,
                                    89,  90,  91,  146, 147, 148, 149, 224, 225, 226, 253, 262};
  return std::find(std::begin(kTracks), std::end(kTracks), track) != std::end(kTracks);
}

bool ExtraLapSetupQuery(char* sql, size_t length) {
  constexpr std::string_view kStart = "SELECT QuickRaceLapCount, QuickRaceLapCountKinect FROM Tracks WHERE Id=";
  const std::string_view text(sql, length);
  if (!text.starts_with(kStart) || LaplessTrack(std::atoi(sql + kStart.size()))) {
    return false;
  }
  // Both columns, as long as they were; the Kinect count is not read.
  std::string columns = "QuickRaceLapCount+(QuickRaceLapCount>0), 0";
  constexpr size_t kWidth = std::string_view("QuickRaceLapCount, QuickRaceLapCountKinect").size();
  columns.resize(kWidth, ' ');
  std::memcpy(sql + 7, columns.data(), kWidth);
  return true;
}

}  // namespace fm4_static_recomp
