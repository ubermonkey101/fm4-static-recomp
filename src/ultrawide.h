// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace fm4_static_recomp {

// fm4_ultrawide (#21): the race camera keeps its 1280x720 targets and the presenter stretches the
// frame over the window. Wider than 16:9 (Hor+), the camera keeps its vertical field of view and
// its aspect grows by this factor; at most 2 (32:9, the widest supported: the wide artwork is
// drawn for it). Taller (Vert+), the camera keeps its horizontal view and sees more above and
// below; at least 0.9 (16:10, the narrowest supported). 1 for a 16:9 window or one not yet sized.
inline constexpr float kUltrawideMinScale = 0.9f;
inline constexpr float kUltrawideMaxScale = 2.0f;

inline float UltrawideScale(uint32_t width, uint32_t height) {
  if (width == 0 || height == 0) {
    return 1.0f;
  }
  const float scale = (float(width) / float(height)) / (16.0f / 9.0f);
  // A 16:9 size within float noise of it (1366x768) changes nothing.
  if (std::abs(scale - 1.0f) < 0.005f) {
    return 1.0f;
  }
  return std::clamp(scale, kUltrawideMinScale, kUltrawideMaxScale);
}

// Vert+: the vertical field of view (radians) whose projection Y scale is the original's times
// scale, so that with the aspect times scale the X scale stays.
inline float VertPlusFov(float fov, float scale) {
  if (scale >= 1.0f) {
    return fov;
  }
  return 2.0f * std::atan(std::tan(0.5f * fov) / scale);
}

inline constexpr uint32_t FrontendShowroomControl(uint32_t flow, uint32_t background_mode,
                                                  uint32_t control) {
  return ((flow == 2 && background_mode == 15) || (flow == 5 && background_mode == 7) ||
          (flow == 10 && background_mode == 0) || (flow == 11 && background_mode == 6) ||
          (flow == 12 && (background_mode == 9 || background_mode == 10)) ||
          (flow == 13 && background_mode == 0) || (flow == 14 && background_mode == 1)) ? control : 0;
}

enum class FreePlayPicker { kNone, kCar, kManufacturer, kTrack, kAutovista };

inline constexpr bool UsesCarPickerBackdrop(FreePlayPicker picker) {
  return picker == FreePlayPicker::kCar || picker == FreePlayPicker::kAutovista;
}

inline constexpr bool PickerCarouselWide(FreePlayPicker picker, float scale, bool runtime_support) {
  return picker != FreePlayPicker::kNone && scale > 1.0f && runtime_support;
}

inline constexpr uint32_t kTestDriveFlow = 22;

inline constexpr FreePlayPicker RacePickerForScene(uint32_t flow, uint32_t scene_vtable,
                                                   uint32_t car_vtable, uint32_t manufacturer_vtable,
                                                   uint32_t track_vtable, uint32_t environment_vtable,
                                                   bool initialized) {
  if (!initialized) return FreePlayPicker::kNone;
  if ((flow == 5 || flow == kTestDriveFlow) &&
      (scene_vtable == track_vtable || scene_vtable == environment_vtable)) return FreePlayPicker::kTrack;
  if (flow != 5) return FreePlayPicker::kNone;
  if (scene_vtable == car_vtable) return FreePlayPicker::kCar;
  if (scene_vtable == manufacturer_vtable) return FreePlayPicker::kManufacturer;
  return FreePlayPicker::kNone;
}

inline constexpr FreePlayPicker EventPickerForScene(uint32_t flow, uint32_t table, uint32_t race_select,
                                                   uint32_t register_car, bool initialized) {
  if (initialized && flow == 16 && table == race_select) return FreePlayPicker::kTrack;
  if (initialized && flow == 17 && table == register_car) return FreePlayPicker::kCar;
  return FreePlayPicker::kNone;
}

inline constexpr FreePlayPicker CareerCarsPickerForScene(
    uint32_t flow, uint32_t table, uint32_t my_cars, uint32_t homespace, uint32_t manufacturer,
    uint32_t car, bool initialized) {
  if (!initialized) return FreePlayPicker::kNone;
  if (flow == 10 && table == my_cars) return FreePlayPicker::kCar;
  if (flow == 10 && table == homespace) return FreePlayPicker::kTrack;
  if (flow == 11 && table == manufacturer) return FreePlayPicker::kManufacturer;
  if (flow == 11 && table == car) return FreePlayPicker::kCar;
  return FreePlayPicker::kNone;
}

inline constexpr bool IsShowroomAspectSlot(uint32_t control, uint32_t id,
                                           uint32_t x, uint32_t y, uint32_t width,
                                           uint32_t height, uint8_t mode) {
  return control != 0 && id == control && x == 0 && y == 0 && width == 1280 && height == 720 &&
         mode == 0;
}

class PaintExitView {
 public:
  void SetBackground(uint32_t flow, uint32_t previous, uint32_t next, uint32_t control) {
    // The guest requests the picker or career before its last Paint camera submission.
    const bool leaving = flow == 12 && (previous == 9 || previous == 10) && (next == 3 || next == 0);
    owner_.store(leaving ? control : 0, std::memory_order_relaxed);
  }

  bool pending() const { return owner_.load(std::memory_order_relaxed) != 0; }

  bool Submit(uint32_t owner, uint32_t x, uint32_t y, uint32_t width, uint32_t height, uint8_t mode) {
    if (!owner || x || y || width != 1280 || mode || owner_.load(std::memory_order_relaxed) != owner) return false;
    if (height == 720) owner_.compare_exchange_strong(owner, 0, std::memory_order_relaxed);
    return height == 719;
  }

 private:
  std::atomic<uint32_t> owner_{0};
};

// What the SDK gets for an adapted view factor: the HUD squeeze on one axis (fh1_hud_squeeze,
// fh1_hud_squeeze_y) and the aspect the presenter fits the frame to the window by
// (present_source_aspect, 0 = the game's 16:9 with its bars).
struct UltrawideOutputs {
  float scale;
  float squeeze_x;
  float squeeze_y;
  float source_aspect;
  bool legacy_stretch;
};

inline UltrawideOutputs UltrawideOutputsFor(float scale, bool has_source_aspect = true,
                                           bool has_hud_squeeze_y = true) {
  if (scale > 1.0f) {
    return {scale, scale, 1.0f, has_source_aspect ? 16.0f / 9.0f * scale : 0.0f, !has_source_aspect};
  }
  if (scale < 1.0f && has_source_aspect && has_hud_squeeze_y) {
    return {scale, 1.0f, 1.0f / scale, 16.0f / 9.0f * scale, false};
  }
  return {1.0f, 1.0f, 1.0f, 0.0f, false};
}

class ShowroomOpening {
 public:
  bool Tick(uint32_t control, uint32_t drawn) {
    if (control != control_) {
      control_ = control;
      pending_ = control != 0;
    }
    if (drawn == control) pending_ = false;
    return pending_;
  }

 private:
  uint32_t control_ = 0;
  bool pending_ = false;
};

// Hold the view through a camera cut or a missed render, but not past a known screen exit.
class WideViewSwitch {
 public:
  static constexpr uint32_t kNarrowAfterTicks = 30;

  // True when wide() changed this tick.
  bool Tick(bool view_seen, bool admitted = true) {
    const bool was = wide_;
    if (!admitted) {
      ticks_without_ = 0;
      wide_ = false;
    } else if (view_seen) {
      ticks_without_ = 0;
      wide_ = true;
    } else if (wide_ && ++ticks_without_ > kNarrowAfterTicks) {
      wide_ = false;
    }
    return wide_ != was;
  }

  bool wide() const { return wide_; }

 private:
  bool wide_ = false;
  uint32_t ticks_without_ = 0;
};

// fm4_ultrawide's race UI: the game lays its UI out on a 1280x720 canvas (x -640..640, centre
// origin) that the presenter squeezes back to 16:9 in the middle of the wide frame, so the wide
// frame's edges are at +-640 * scale on the canvas. Placement maps canvas x to x' = scale * x +
// offset for a whole UI subtree.
struct XMap {
  float scale = 1.0f;
  float offset = 0.0f;

  float operator()(float x) const { return scale * x + offset; }
  float Inverse(float x) const { return (x - offset) / scale; }
  XMap Inverted() const { return {1.0f / scale, -offset / scale}; }
  // This map, then `next`.
  XMap Then(XMap next) const { return {next.scale * scale, next.scale * offset + next.offset}; }
  bool identity() const { return scale == 1.0f && offset == 0.0f; }
};

inline constexpr uint32_t kExpandedPickerRows = 15;

inline uint32_t PickerRowCount(FreePlayPicker picker, uint32_t bytes) {
  if (picker != FreePlayPicker::kNone && bytes == 4 * kExpandedPickerRows) return kExpandedPickerRows;
  return bytes == 4 * 9 ? 9 : 0;
}

template <std::size_t N>
inline std::optional<XMap> NativePickerRowPlacement(const std::array<uint32_t, N>& rows,
                                                    uint32_t packet, XMap inherited) {
  if (!packet || std::find(rows.begin(), rows.end(), packet) == rows.end()) return {};
  return inherited.Inverted();
}

// A horizontal extent on the canvas; empty until something is added.
struct XSpan {
  float lo = std::numeric_limits<float>::infinity();
  float hi = -std::numeric_limits<float>::infinity();

  bool empty() const { return lo > hi; }
  void Add(float a, float b) {
    lo = std::min({lo, a, b});
    hi = std::max({hi, a, b});
  }
  void Add(const XSpan& other) {
    if (!other.empty()) Add(other.lo, other.hi);
  }
};

enum class UiPlacement {
  kUnknown,    // nothing drawn under it yet: its children decide
  kContainer,  // a group spanning the canvas: its children decide
  kStretch,    // a quad spanning the canvas: its ends at the canvas edges go to the window edges
  kLeft,       // moves with the window's left edge
  kCentre,     // stays in the middle
  kRight,      // moves with the window's right edge
};

inline constexpr float kUiCanvasHalfWidth = 640.0f;

struct PickerBackdropPlacement {
  XMap geometry;
  XMap texture;
};

inline PickerBackdropPlacement PlacePickerBackdrop(XSpan source, float scale, float covered_width = 0.0f) {
  if (scale <= 1.0f || source.hi <= source.lo) return {};
  const float edge = (scale - 1.0f) * kUiCanvasHalfWidth;
  const float width_scale = 1.0f + std::max(0.0f, 2.0f * edge - covered_width) / (source.hi - source.lo);
  const float height_fraction = 1.0f / width_scale;
  return {{width_scale, source.lo * (1.0f - width_scale) - edge},
          {height_fraction, (1.0f - height_fraction) * 0.8f}};
}

// Content at least this wide spans the canvas (backdrops, bars, fades).
inline constexpr float kUiFullWidth = 1150.0f;
// UI this close belongs together (a border next to its panel).
inline constexpr float kUiTouch = 2.0f;
// A group reaching this far out reaches a canvas edge.
inline constexpr float kUiEdge = 600.0f;
// A quad end this far out belongs to the edge (a rule ending under the edge's widgets); a group
// reaching this far on both sides spans the canvas (the race HUD's widgets end at about +-575).
inline constexpr float kUiQuadEdge = 540.0f;
// UI within this distance of the middle, or centred on the middle within it, stays there (a
// countdown digit, the rewind prompt).
inline constexpr float kUiMiddle = 64.0f;
// UI reaching less than this past the middle belongs to its side (photo mode's button hints with
// the effects' extra buttons); a table across the middle reaches further.
inline constexpr float kUiCross = 160.0f;

// A text's extent along one axis of its element, around its origin, from the layout the game
// caches in the element: alignment (0 left/top, 1 centre, 2 right/bottom), measured size and the
// layout's offset (RE 8235E2C0, which bins text by the same box). Empty for an unmeasured text.
inline XSpan TextSpan(uint32_t align, float size, float offset, bool vertical) {
  XSpan span;
  if (!(size > 0.0f) || align > 2) return span;
  if (align == 1) {
    span.Add(-0.5f * size, 0.5f * size);
  } else if (vertical) {
    span.Add(offset, offset - size);
  } else {
    span.Add(offset, align == 0 ? size - offset : size + offset);
  }
  return span;
}

// A UI subtree's drawn content on the canvas (y up), before placement.
struct UiBox {
  XSpan x, y;

  bool empty() const { return x.empty(); }
  void Add(const UiBox& other) {
    x.Add(other.x);
    y.Add(other.y);
  }
  // Overlapping or within kUiTouch of each other.
  bool Touches(const UiBox& other) const {
    return !empty() && !other.empty() && x.lo <= other.x.hi + kUiTouch && other.x.lo <= x.hi + kUiTouch &&
           y.lo <= other.y.hi + kUiTouch && other.y.lo <= y.hi + kUiTouch;
  }
};

struct UiSibling {
  UiBox box;
  bool quad = false;  // a drawn quad (stretches when it spans the canvas)
};

// Where each child of one UI group goes. A child spanning the canvas, or reaching from its middle
// to one edge, stretches (a quad) or leaves it to its own children (a group); any other child
// moves as one. Children well across the canvas's middle or close to it stay, and so does every
// child touching one that stays (a table's frame, a panel's border); the rest go to the window edge
// on the side most of them lie on. Off-canvas children go further off.
inline std::vector<UiPlacement> PlaceUiSiblings(const std::vector<UiSibling>& siblings,
                                                bool keep_edge_bands = false) {
  std::vector<UiPlacement> placed(siblings.size(), UiPlacement::kUnknown);
  std::vector<size_t> open;
  for (size_t i = 0; i < siblings.size(); ++i) {
    const UiBox& box = siblings[i].box;
    if (box.empty()) continue;
    // A rotating telemetry gauge can overlap a cross-canvas footer without sharing its anchor.
    if (keep_edge_bands && box.y.lo <= -kUiQuadEdge && box.y.hi >= kUiQuadEdge) {
      constexpr float inner = kUiQuadEdge - kUiMiddle;
      if (box.x.lo <= -kUiQuadEdge && box.x.hi <= -inner) {
        placed[i] = UiPlacement::kLeft;
        continue;
      }
      if (box.x.hi >= kUiQuadEdge && box.x.lo >= inner) {
        placed[i] = UiPlacement::kRight;
        continue;
      }
    }
    const float lo = std::max(box.x.lo, -kUiCanvasHalfWidth), hi = std::min(box.x.hi, kUiCanvasHalfWidth);
    if (hi - lo >= kUiFullWidth) {
      placed[i] = siblings[i].quad ? UiPlacement::kStretch : UiPlacement::kContainer;
    } else if (box.x.lo > -kUiMiddle && box.x.hi < kUiMiddle) {
      placed[i] = UiPlacement::kCentre;
    } else if (lo < 0.0f && hi > 0.0f) {
      // From the middle to one edge (a button bar): it reaches that window edge.
      const float edge = siblings[i].quad ? kUiQuadEdge : kUiEdge;
      const bool left = box.x.lo <= -edge, right = box.x.hi >= edge;
      const bool spans = !siblings[i].quad && box.x.lo <= -kUiQuadEdge && box.x.hi >= kUiQuadEdge;
      if (spans || left != right) {
        placed[i] = siblings[i].quad ? UiPlacement::kStretch : UiPlacement::kContainer;
      } else if (std::min(-box.x.lo, box.x.hi) >= kUiCross ||
                 std::abs(box.x.lo + box.x.hi) < 2.0f * kUiMiddle) {
        placed[i] = UiPlacement::kCentre;
      } else {
        open.push_back(i);
      }
    } else {
      open.push_back(i);
    }
  }
  for (bool joined = true; joined;) {
    joined = false;
    for (size_t& i : open) {
      if (i == SIZE_MAX) continue;
      for (size_t j = 0; j < siblings.size(); ++j) {
        if (placed[j] == UiPlacement::kCentre && siblings[i].box.Touches(siblings[j].box)) {
          placed[i] = UiPlacement::kCentre;
          i = SIZE_MAX;
          joined = true;
          break;
        }
      }
    }
  }
  for (const size_t i : open) {
    if (i != SIZE_MAX) {
      placed[i] = siblings[i].box.x.lo + siblings[i].box.x.hi <= 0.0f ? UiPlacement::kLeft : UiPlacement::kRight;
    }
  }
  return placed;
}

inline XMap UiPlacementMap(UiPlacement placement, const XSpan& content, float scale,
                           bool car_picker = false) {
  const float edge_shift = (scale - 1.0f) * kUiCanvasHalfWidth;
  switch (placement) {
    case UiPlacement::kLeft:
      return {1.0f, -edge_shift};
    case UiPlacement::kRight:
      return {1.0f, edge_shift};
    case UiPlacement::kStretch: {
      // An end at a canvas edge moves with the window edge, an end inside the canvas stays.
      // Picker plates start just right of the vertical title rail, at x = -525.
      const float left_edge = car_picker ? -520.0f : -kUiQuadEdge;
      const auto end = [edge_shift, left_edge](float x) {
        return x >= kUiQuadEdge ? x + edge_shift : x <= left_edge ? x - edge_shift : x;
      };
      const float a = (end(content.hi) - end(content.lo)) / (content.hi - content.lo);
      return {a, end(content.lo) - a * content.lo};
    }
    default:
      return {};
  }
}

inline constexpr float kUiCanvasHalfHeight = 360.0f;

inline XMap ProfileGroupMap(uint32_t depth, float x, float y, float scale) {
  if (scale <= 1.0f) return {};
  const auto at = [=](float a, float b) { return std::abs(x - a) < 0.5f && std::abs(y - b) < 0.5f; };
  const float edge = (scale - 1) * kUiCanvasHalfWidth;
  if (depth == 4) {
    if (at(3, -38) || at(-535, 310) || at(-640, 360) || at(254, 0) || at(2, 0)) return {1, -edge};
    if (at(-525, 84) || at(-525, 186)) return {1, -edge};
    if (at(640, -293) || at(635, -293) || at(378, 309)) return {1, edge};
    if (at(215, 385)) return {1, edge / 2};
  }
  if (depth == 5 && (at(554, -376) || at(568, -371))) return {1, edge};
  if (depth == 6 && (at(372, 97) || at(880, -1))) return {1, edge};
  if (depth == 7 && (at(650, 0) || at(966, -417))) return {1, edge};
  return {};
}

inline XMap ProfileRowSpan(XSpan span, float left_shift, float right_shift) {
  const float growth = (right_shift - left_shift) / (span.hi - span.lo);
  return {1 + growth, left_shift - growth * span.lo};
}

inline std::optional<XMap> ProfilePhotoMap(std::string_view path, XSpan stock, float scale) {
  if (!path.starts_with(R"(photo:\)") || !path.substr(path.rfind('\\') + 1).starts_with("image@")) return {};
  // The moving photo starts 208 units wide, inside the stationary 220-unit selection frame.
  const float width = stock.hi - stock.lo;
  if (width <= 208 || scale <= 1) return XMap{};
  const float progress = std::clamp((width - 208) / (2 * kUiCanvasHalfWidth - 208), 0.f, 1.f);
  const float extra = progress * (scale - 1) * kUiCanvasHalfWidth;
  return ProfileRowSpan(stock, -extra, extra);
}

inline XMap BadgeCaptionMap(float grid_scale, float published_origin) {
  // The stock right-aligned caption origin is 14 units inside its moving column edge.
  const float edge = published_origin + 14 * grid_scale;
  return {1 / grid_scale, edge * (1 - 1 / grid_scale)};
}

inline XMap ProfileAffinityBarMap(float edge) {
  return ProfileRowSpan({40, 308}, 0, edge);
}

inline XMap ProfileStatMap(uint32_t depth, uint8_t kind, float x, float y, float scale) {
  const auto close_to = [](float a, float b) { return std::abs(a - b) < 0.5f; };
  const auto column = [=](float left) -> XMap {
    return {1, (2 * (left + 287) / 927 - 1) * (scale - 1) * kUiCanvasHalfWidth};
  };
  const float edge = (scale - 1) * kUiCanvasHalfWidth;
  if (depth == 10 && kind == 1 && close_to(x, 336) && close_to(y, -17)) return ProfileAffinityBarMap(edge);
  if (depth == 10 && kind == 5 && close_to(x, 618) && close_to(y, -17)) return {1, edge};
  if (depth == 9 && kind == 5 && close_to(x, 285) && close_to(y, -1)) return {1, edge};
  if (depth == 5 && kind == 5) {
    if (close_to(x, 370) && (close_to(y, 170) || close_to(y, 168) || close_to(y, 136) || close_to(y, 58))) return {1, edge};
    if ((close_to(y, 168) && (close_to(x, 222) || close_to(x, 223))) || (close_to(y, 170) && close_to(x, 233))) return {1, edge};
  }
  if (depth == 5 && (kind == 2 || kind == 9) && close_to(x, 428) && close_to(y, 104)) return {1, edge};
  if (kind == 5 && ((depth == 5 && close_to(x, -266) && (close_to(y, 168) || close_to(y, 170))) ||
                    (depth == 9 && close_to(x, -204) && close_to(y, -1)))) return column(-287);
  if (depth == 4 && kind == 1) {
    if (close_to(x, 372) && close_to(y, -140)) return column(350);
    if (close_to(x, -310) && close_to(y, 118)) return column(132.5f);
  }
  if (depth == 6 && (kind == 2 || kind == 9)) {
    if (close_to(x, -1092) && close_to(y, -58)) return column(-184);
    if (close_to(x, -993.5f) && close_to(y, -59)) return column(-85);
  }
  if (depth != 5) return {};
  if (kind == 5) {
    if (close_to(y, -303) || close_to(y, -278)) {
      if (close_to(x, -629)) return column(-287);
      if (close_to(x, -428)) return column(-85);
      if (close_to(x, -208)) return column(135);
    }
    if ((close_to(x, -6) && close_to(y, -388)) || (close_to(x, -5) && close_to(y, -371))) return column(350);
  } else if (kind == 2 || kind == 9) {
    if (close_to(x, 156) && close_to(y, -292)) return column(350);
    if (close_to(y, -155.5f) && (close_to(x, -85.5f) || close_to(x, 134.5f) || close_to(x, 349.5f))) return column(x + 0.5f);
  }
  return {};
}

inline XMap AutovistaGroupMap(uint32_t depth, float x, float y, float scale) {
  const auto at = [=](float a, float b) { return std::abs(x - a) < 0.25f && std::abs(y - b) < 0.25f; };
  if (scale < 1.0f) {
    if (depth == 4 && (at(0, -359) || at(0, -360))) return {1, (1 - 1 / scale) * kUiCanvasHalfHeight};
    return {};
  }
  const float edge = (scale - 1) * kUiCanvasHalfWidth;
  if (depth == 4 && (at(-535, 180) || at(-505, -313) || at(-640, 360))) return {1, -edge};
  if (depth == 6 && (at(558, 46) || at(640, 66))) return {1, edge};
  return {};
}

inline constexpr std::string_view kWorldTourPosterPrefix = R"(game:\media\ui\textures\ui4\logos\posters\eventbkgd)";

inline constexpr unsigned kPosterEdgeSampleCount = 20;
inline constexpr unsigned kPosterTapCount = kPosterEdgeSampleCount * 7;

struct PosterTap {
  XMap u;
  XMap v_offset;
  float opacity_scale;
};

inline PosterTap PosterEdgeSample(bool right, unsigned index, float opacity) {
  constexpr float width = 922, height = 617;
  // Paired equal-area samples of a triangular filter, without one sharp row running the length of the gutter.
  const float quantile = (float(index / 2) + .5f) / (kPosterEdgeSampleCount / 2);
  const float offset = (index % 2 ? -1.f : 1.f) * (1 - std::sqrt(1 - quantile));
  const float spread = float((index * 7) % kPosterEdgeSampleCount) / (kPosterEdgeSampleCount - 1);
  const XMap distance = right ? XMap{1, 0} : XMap{-1, 1};
  const XMap edge = right ? XMap{-1 / width, 1} : XMap{1 / width, 0};
  const float coverage = opacity * opacity;
  const float denominator = kPosterEdgeSampleCount * (1 - coverage) + float(index + 1) * coverage;
  return {distance.Then({14 * spread, .5f + 2 * spread}).Then(edge),
          distance.Then({offset * 75 / height, offset * 9 / height}),
          1 / std::sqrt(denominator)};
}

inline PosterTap PosterEdgeTap(bool right, unsigned index, float opacity) {
  constexpr float weights[] = {1, 6, 15, 20, 15, 6, 1};
  constexpr float cumulative[] = {1, 7, 22, 42, 57, 63, 64};
  const unsigned sample = index / 7, blur = index % 7;
  auto tap = PosterEdgeSample(right, sample, opacity);
  const float shift = (float(blur) - 3) * 32 / 617;
  tap.v_offset.scale += right ? shift : -shift;
  if (!right) tap.v_offset.offset += shift;
  // Convolution commutes with the edge average and Y-independent shade. Keep the unfilled
  // background share in the weighted average so the extra samples still take one native fade.
  const float coverage = opacity * opacity;
  const float denominator = kPosterEdgeSampleCount * 64 * (1 - coverage) +
                            (64 * sample + cumulative[blur]) * coverage;
  tap.opacity_scale = std::sqrt(weights[blur] / denominator);
  return tap;
}

inline float PosterBackingOpacityScale(float opacity) {
  // The matte seals translucent art when settled, but must not consume the map a second time on entry.
  return std::pow(opacity, float(kPosterEdgeSampleCount - 1));
}

inline XMap PosterShadeU(bool right) {
  const XMap distance = right ? XMap{1, 0} : XMap{-1, 1};
  const XMap edge = right ? XMap{-1.f / 922, 1} : XMap{1.f / 922, 0};
  return distance.Then({.75f, -.5f}).Then(edge);
}

inline bool IsWorldTourPoster(std::string_view path, const UiBox& box, float width) {
  if (!path.starts_with(kWorldTourPosterPrefix) || !path.ends_with(".xds")) return false;
  const auto id = path.substr(kWorldTourPosterPrefix.size(), path.size() - kWorldTourPosterPrefix.size() - 4);
  return !id.empty() && id.find_first_not_of("0123456789") == id.npos &&
         std::abs(box.x.hi - box.x.lo - width) <= 1 && std::abs(box.y.hi - box.y.lo - 617.5f) <= 1;
}

inline std::optional<XMap> WorldTourPosterArtworkMap(std::string_view path, const UiBox& box, float scale) {
  if (scale <= 1 || !IsWorldTourPoster(path, box, 922)) return {};
  const float stretch = 1 + 2 / (box.x.hi - box.x.lo);
  return XMap{stretch, box.x.lo * (1 - stretch)};
}

inline std::optional<XMap> WorldTourPosterWing(std::string_view path, const UiBox& box, float scale, bool right) {
  if (scale <= 1) return {};
  const float width = box.x.hi - box.x.lo;
  const float overlap = width > 923 ? 2.f : 0.f;
  if (!IsWorldTourPoster(path, box, 922 + overlap)) return {};
  const float extra = (scale - 1) * kUiCanvasHalfWidth, factor = extra / width;
  return XMap{factor, (right ? box.x.hi - overlap : box.x.lo - extra) - factor * box.x.lo};
}

inline bool IsWorldTourTitleRail(uint32_t depth, float y, float parent_x, float parent_y) {
  // Each slide animates the rail's X, but its parent is the fixed origin of the tour panels.
  return depth == 6 && std::abs(y - 360) < 0.25f && std::abs(parent_x + 640) < 0.25f && std::abs(parent_y) < 0.25f;
}

inline bool IsWorldTourMapFade(const UiBox& box) {
  return std::abs(box.x.lo + 642) < 0.25f && std::abs(box.x.hi - 642) < 0.25f &&
         std::abs(box.y.lo + 362) < 0.25f && std::abs(box.y.hi - 362) < 0.25f;
}

inline std::optional<XMap> WorldTourSetupMap(std::string_view texture, const UiBox& box, float scale) {
  if (texture == R"(game:\media\ui\textures\ui4\common\title_gradient.xds)" &&
      std::abs(box.x.hi - box.x.lo - 18) < .25f &&
      std::abs(box.y.lo + 360) < .25f && std::abs(box.y.hi - 362) < .25f) {
    return XMap{1, -(scale - 1) * kUiCanvasHalfWidth};
  }
  if (texture.starts_with(R"(game:\media\ui\textures\ui4\world_tour\sat_images\)")) return XMap{};
  // The chooser submits its first opaque fade while the active page is still event setup.
  if (texture.empty() && IsWorldTourMapFade(box)) return XMap{scale, 0};
  return {};
}

inline XMap WorldTourNodeMap(uint32_t depth, uint8_t kind, float x, float y, float z, const UiBox& box, float scale) {
  const auto close_to = [](float a, float b) { return std::abs(a - b) < 0.25f; };
  const float edge = (scale - 1) * kUiCanvasHalfWidth;
  if (kind == 1) {
    // The chooser slides in along X. Its title shadow, cards and status strip animate independently.
    if (depth == 5 && ((close_to(y, -87) && close_to(z, 0)) || (close_to(y, 0) && close_to(z, 100)) ||
                       (close_to(y, -293) && close_to(z, 25)))) return {1, -edge};
    if (depth == 5 && close_to(x, 387) && close_to(y, 133)) return {1, edge};
    if (depth == 7 && close_to(x, 1199) && close_to(y, -313)) return {1, edge};
  } else if ((kind == 2 || kind == 9) && !box.empty()) {
    if (depth == 7 && close_to(box.x.hi, 574) && close_to(y, -292.5f)) return {scale, (640 - 574) * (scale - 1)};
    if (depth == 7 && ((close_to(x, 1214.5f) && close_to(y, -308)) || (close_to(x, 1275) && close_to(y, -293)))) return {1, edge};
    if (box.x.lo <= -639 && box.x.hi >= 639 && box.x.hi - box.x.lo <= 1282) return {scale, 0};
    if (depth == 6 && IsWorldTourMapFade(box)) return {scale, 0};
  }
  return {};
}

inline float CalendarColumnSpread(float scale) {
  return std::min(250.0f, (scale - 1) * kUiCanvasHalfWidth * (2.0f / 3));
}

inline float CalendarZoom(float scale) {
  return 1 + std::clamp((scale - 1) * 0.64f, 0.f, 0.2f);
}

inline std::optional<XMap> CareerEventMap(uint32_t depth, uint8_t kind, float x, float y, float scale) {
  const bool quad = kind == 2 || kind == 9;
  const auto at = [=](float a, float b) { return std::abs(x - a) < 0.25f && std::abs(y - b) < 0.25f; };
  const float extra = (scale - 1) * kUiCanvasHalfWidth;
  const float zoom = CalendarZoom(scale), progress = (zoom - 1) / 0.2f;
  // The tile bounds are [-512, 132] before column spacing; the pane runs from -525 to 151.
  const XMap grid{zoom, -190 + 3 * progress - zoom * (-190 + CalendarColumnSpread(scale) / 2)};
  if (kind == 1 && depth == 4 && at(-482, 162)) return grid;
  if ((kind == 1 && depth == 4 && at(636, 311)) || (kind == 5 && depth == 5 && at(-135, 186))) {
    return XMap{1, grid(-512) + 512};
  } else if ((kind == 1 && depth == 4 && (at(197, 171) || at(-371, -286))) ||
             (depth == 5 && quad && at(332, 46))) {
    // The poster center is 362; the center between the divider and the right edge is 395.5.
    return XMap{1, extra + 33.5f * progress};
  } else if ((kind == 1 && depth == 4 && at(356, 307)) ||
             (quad && depth == 5 && (at(121.5f, 51) || at(88, -19.5f)))) {
    return XMap{1, extra};
  } else if (quad && ((depth == 5 && (at(28.5f, 250) || at(28.5f, 191.5f) || at(28.5f, 308.5f))) ||
                      (at(-582.5f, 35.5f) || at(-582.5f, 18) || at(-582.5f, 0.5f)))) {
    return UiPlacementMap(UiPlacement::kStretch, {-525, 640}, scale, true);
  }
  if (depth == 4 && kind == 1 && at(1, 0)) return XMap{1, -(scale - 1) * kUiCanvasHalfWidth};
  return {};
}

inline XMap SplashWorldMap(float scale) {
  const float overscan = 0.45f * (scale - 1.0f);
  return {scale + overscan, overscan * kUiCanvasHalfWidth};
}

inline bool IsSplashImage(const UiBox& box) {
  return !box.empty() && std::abs(box.x.hi - 640.0f) < 1 && std::abs(box.x.lo + 9.0f) < 1 &&
         std::abs(box.y.lo + 360.0f) < 1 && std::abs(box.y.hi - 360.0f) < 1;
}

inline XMap SplashImageTextureMap() {
  // The exposed left edge samples the opposite side of the wrapped car artwork.
  constexpr float inset = 2.0f / 649.0f;
  return {1.0f - inset, inset};
}

inline XMap SplashQuadMap(const UiBox& box, float scale) {
  if (scale <= 1.0f || box.empty()) return {};
  if (box.x.lo <= -639 && box.x.hi >= 639 && box.y.lo <= -359 && box.y.hi >= 359) return {scale, 0};
  if (IsSplashImage(box)) return {1, (scale - 1.0f) * kUiCanvasHalfWidth};
  return {};
}

inline XMap SplashRailDrawMap(const UiBox& box, float scale) {
  if (scale <= 1.0f || box.empty()) return {};
  const float start = box.x.lo, width = box.x.hi - start;
  if (start >= -160 || start <= -400 || std::abs(width - 1280) >= 2 ||
      std::abs(box.y.lo + 239) >= 2 || std::abs(box.y.hi + 237) >= 2) return {};
  const float end = (scale - 1.0f) * kUiCanvasHalfWidth + 294.0f;
  const float factor = (end - start) / width;
  return {factor, start * (1.0f - factor)};
}

inline bool IsFullPickerFade(const UiBox& box) {
  return std::abs(box.x.lo + 640.0f) < 1.0f && std::abs(box.x.hi - 640.0f) < 1.0f &&
         std::abs(box.y.lo + 361.0f) < 1.0f && std::abs(box.y.hi - 361.0f) < 1.0f;
}

inline bool IsTrackHeaderPlate(float x, float y) {
  return std::abs(x + 582.5f) < 0.25f &&
         (std::abs(y + 59.0f) < 0.25f || std::abs(y + 0.5f) < 0.25f || std::abs(y + 117.5f) < 0.25f);
}

inline std::optional<XMap> WorkshopPickerMap(uint32_t depth, uint8_t kind, float x, float y, float scale) {
  if (scale <= 1.0f) return {};
  const auto at = [=](float a, float b) { return std::abs(x-a) < 0.25f && std::abs(y-b) < 0.25f; };
  const float edge = (scale - 1) * kUiCanvasHalfWidth;
  if (kind == 1) {
    if (depth == 4 && (at(639,308) || at(640,309) || at(631,309) || at(22,0))) return XMap{1,-edge};
    if ((depth == 4 && (at(355,309) || at(355,191))) || (depth == 6 && at(881,0))) return XMap{1,edge};
    if (depth == 4 && (at(-525,191) || at(-525,74) || at(-525,75) || at(25,-189) || at(25,-171))) return XMap{};
  } else if (kind == 2 || kind == 9) {
    if (depth == 5 && at(355.5f,119)) return XMap{1,edge};
    if (IsTrackHeaderPlate(x,y)) return UiPlacementMap(UiPlacement::kStretch, {-525,640}, scale, true);
    if ((depth == 5 || depth == 7) && at(440,-156.5f)) {
      const float stretch = 1 + 2 * edge / 880;
      return XMap{stretch, -85 * (1 - stretch)};
    }
  }
  return {};
}

inline std::optional<XMap> UpgradeGridStrokeMap(const UiBox& box, float scale) {
  const float width = box.x.hi - box.x.lo;
  if (scale <= 1 || box.empty() || std::abs(width - 1.25f) > 0.05f ||
      std::abs(box.y.hi - box.y.lo - 206.25f) > 0.25f) return {};
  // Like the carousel dividers, a single guest raster sample can still miss a hairline.
  const float stretch = 2 * scale / width;
  return XMap{stretch, (box.x.lo + box.x.hi) * 0.5f * (1 - stretch)};
}

inline std::optional<XMap> UpgradeEndBackingMap(const UiBox& box, bool left, float scale) {
  if (scale <= 1 || box.empty()) return {};
  const float width = box.x.hi - box.x.lo;
  if (std::abs(width - 220) > 0.25f || std::abs(box.y.lo + 250) > 0.25f ||
      std::abs(box.y.hi + 127) > 0.25f) return {};
  const float half = kUiCanvasHalfWidth * scale;
  const float extra = left ? box.x.lo - (115 - half) : half - box.x.hi;
  if (extra <= 0) return {};
  // Only the outside edge of the last physical backing follows the screen during a scroll.
  const float stretch = 1 + extra / width;
  return XMap{stretch, (left ? box.x.hi : box.x.lo) * (1 - stretch)};
}

inline std::optional<XMap> TuneSetupMap(uint32_t depth, uint8_t kind, float x, float y, float scale) {
  if (scale <= 1) return {};
  const auto at = [=](float a, float b) { return std::abs(x - a) < 0.25f && std::abs(y - b) < 0.25f; };
  const float edge = (scale - 1) * kUiCanvasHalfWidth;
  if (depth == 4 && kind == 1 && at(252, 192)) return XMap{1, edge};
  if (kind != 2) return {};
  if (depth == 5 && (at(-517, 1) || at(58.5f, -359))) return XMap{1, -edge};
  if (depth == 7 && at(363.5f, -0.5f)) {
    // The line meets the title rail at -523, but its right end belongs to the centered sliders.
    const float stretch = 1 + edge / 727;
    return XMap{stretch, 204 * (1 - stretch)};
  }
  return {};
}

inline std::optional<XMap> UpgradeMaskMap(const UiBox& box, float scale) {
  if (scale <= 1 || std::abs(box.x.lo + 525) >= 0.5f || std::abs(box.x.hi - 640) >= 0.5f ||
      std::abs(box.y.lo + 286) >= 0.5f || std::abs(box.y.hi - 360) >= 0.5f) return {};
  // The cutout ends at the interior vertex column, not at the mesh's outer edge.
  return PlacePickerBackdrop({-525, 355}, scale).geometry;
}

inline std::optional<XMap> RaceHudWidgetMap(uint32_t parent_id, uint32_t widget_id, float scale) {
  // Rewind rebuilds the HUD with no measured bounds from the previous tick. These Anark groups
  // have fixed edge attachments even on their first visible draw.
  if (parent_id != 0x4009EC49 || scale <= 1.f) return {};
  const float edge = (scale - 1.f) * kUiCanvasHalfWidth;
  switch (widget_id) {
    case 0x28ABC1BA:  // place
    case 0x5D5BFE9B:  // minimap
      return XMap{1.f, -edge};
    case 0x0FB1B76A:  // analog speedometer
    case 0x3605E7F3:  // progress
    case 0xE11AD1C4:  // race time
      return XMap{1.f, edge};
    default: return {};
  }
}

inline bool IsTrackPanelDivider(float x, float y) {
  return std::abs(x - 355.5f) < 0.25f && std::abs(y - 119.0f) < 0.25f;
}

inline XMap TrackPanelDividerMapY(float scale) {
  const float stretch = 1.0f + (1.0f / scale - 1.0f) * 720.0f / 482.0f;
  return {stretch, 119.0f * (1.0f - stretch)};
}

inline bool IsTrackLayoutDescriptionAnchor(bool quad, float x, float y) {
  const auto at = [=](float cx, float cy) { return std::abs(x - cx) < 0.25f && std::abs(y - cy) < 0.25f; };
  // The divider and description elements are siblings of the full-width header, not its value column.
  return quad ? IsTrackPanelDivider(x, y) || at(506.0f, 171.0f) || at(505.0f, 150.5f)
              : at(370.0f, 171.0f) || at(369.0f, 139.0f);
}

inline bool IsManufacturerHistoryAnchor(float x, float y) {
  return std::abs(x - 365.0f) < 0.5f &&
         (std::abs(y - 139.0f) < 0.5f || std::abs(y - 171.0f) < 0.5f);
}

inline XMap ManufacturerHistoryMap(float x, float y, float scale) {
  if (scale <= 1.0f || !IsManufacturerHistoryAnchor(x, y)) return {};
  return {1.0f, (scale - 1.0f) * kUiCanvasHalfWidth};
}

inline bool IsPickerTitleFade(FreePlayPicker picker, const UiBox& box, float local_x, float local_y) {
  // These scenes have a separate rotated title fade as well as the rail's own edge shadow.
  return (picker == FreePlayPicker::kManufacturer || picker == FreePlayPicker::kTrack) &&
         std::abs(local_x + 517.0f) < 0.5f && std::abs(local_y - 1.0f) < 0.5f &&
         std::abs(box.x.hi - box.x.lo - 18.0f) < 0.5f &&
         std::abs(box.y.lo + 360.0f) < 0.5f && std::abs(box.y.hi - 362.0f) < 0.5f;
}

inline bool IsTrackDividerOverlay(float x, float y, float z, float list_x, float list_y) {
  return std::abs(x) < 0.5f && std::abs(y) < 0.5f && std::abs(z - 10.0f) < 0.5f &&
         std::abs(list_x - 25.0f) < 0.5f && std::abs(list_y + 189.0f) < 0.5f;
}

inline bool IsAutovistaTile(const UiBox& box) {
  return !box.empty() && box.y.lo >= -251.0f && box.y.hi <= -126.0f &&
         box.x.hi - box.x.lo <= 221.0f;
}

inline bool IsPickerCarouselDivider(const UiBox& box) {
  return !box.empty() && std::abs(box.y.lo + 250.0f) < 1.0f && std::abs(box.y.hi + 127.0f) < 1.0f &&
         std::abs(box.x.hi - box.x.lo - 1.0f) < 0.01f;
}

inline XMap PickerCarouselMap(const UiBox& box, float scale) {
  if (scale <= 1.0f || box.empty()) return {};
  const float edge = (scale - 1.0f) * kUiCanvasHalfWidth;
  const auto matches = [](float x, float expected) { return std::abs(x - expected) < 1.0f; };
  const float width = box.x.hi - box.x.lo;
  if (IsPickerCarouselDivider(box)) {
    // The wider canvas is still rasterized into the guest target; a stock hairline can miss every sample.
    const float stroke = 2.0f * scale;
    return {stroke, (box.x.lo + width * 0.5f) * (1.0f - stroke)};
  }
  if (matches(box.y.lo, -250.0f) && matches(box.y.hi, -127.0f) && matches(width, 660.0f)) {
    const float stretch = 1.0f + edge / width;
    if (matches(box.x.hi, -85.0f)) return {stretch, box.x.hi * (1.0f - stretch)};
    if (matches(box.x.lo, 135.0f)) return {stretch, box.x.lo * (1.0f - stretch)};
  }
  if (matches(box.y.lo, -257.0f) && matches(box.y.hi, -250.0f) &&
      matches(width, 1100.0f) && matches(box.x.lo, -525.0f)) {
    return PlacePickerBackdrop(box.x, scale).geometry;
  }
  if (matches(box.y.lo, -256.0f) && matches(box.y.hi, -251.0f) && matches(width, 60.0f)) {
    const float progress = std::clamp((box.x.lo + 525.0f) / 1040.0f, 0.0f, 1.0f);
    return {1.0f, edge * (2.0f * progress - 1.0f)};
  }
  return {};
}

inline bool OffUiCanvasSpan(const UiBox& box, float scale, bool wide_picker_row) {
  const bool vertical = scale < 1.0f;
  const auto& span = vertical ? box.y : box.x;
  if (span.empty()) return false;
  if (!vertical && wide_picker_row) {
    const float half = scale * kUiCanvasHalfWidth;
    return span.hi < 115.0f - half || span.lo > half;
  }
  const float half = vertical ? kUiCanvasHalfHeight : kUiCanvasHalfWidth;
  return span.hi < -half || span.lo > half;
}

inline constexpr float kUiPlacementYUnits = kUiCanvasHalfWidth / kUiCanvasHalfHeight;

inline std::vector<UiPlacement> PlaceUiSiblingsY(const std::vector<UiSibling>& siblings) {
  std::vector<UiSibling> rotated;
  rotated.reserve(siblings.size());
  for (const auto& [box, quad] : siblings) {
    rotated.push_back({{XSpan{box.y.lo * kUiPlacementYUnits, box.y.hi * kUiPlacementYUnits}, box.x}, quad});
  }
  auto placed = PlaceUiSiblings(rotated, /*keep_edge_bands=*/true);
  for (size_t i = 0; i < rotated.size(); ++i) {
    if (rotated[i].quad) continue;
    const XSpan& span = rotated[i].box.x;
    // The countdown can share a layer with just the top HUD before the bottom HUD appears.
    if ((placed[i] == UiPlacement::kRight && span.lo < kUiMiddle && span.hi >= kUiQuadEdge) ||
        (placed[i] == UiPlacement::kLeft && span.hi > -kUiMiddle && span.lo <= -kUiQuadEdge)) {
      placed[i] = UiPlacement::kContainer;
    }
  }
  return placed;
}

inline XMap UiPlacementMapY(UiPlacement placement, const XSpan& content, float race_scale,
                            bool car_picker = false) {
  // Keep the title plate attached to the preview when its upper edge moves.
  if (car_picker && placement == UiPlacement::kRight && content.lo >= 185.0f &&
      content.lo <= 197.0f && content.hi >= 303.0f && content.hi <= 313.0f) {
    const float extra = (1.0f / race_scale - 1.0f) * kUiCanvasHalfHeight;
    const float scale = 1.0f + extra / (content.hi - content.lo);
    return {scale, content.lo * (1.0f - scale)};
  }
  const auto map = UiPlacementMap(placement, {content.lo * kUiPlacementYUnits, content.hi * kUiPlacementYUnits},
                                  1.0f / race_scale);
  return {map.scale, map.offset / kUiPlacementYUnits};
}

// A UI control's pixel viewport (the race minimap draws its map into one): the game projects it
// from the control's element in 16:9 pixels of the base viewport and clamps it there, so the
// element's placement is undone for the projection and applied here instead, on the canvas, then
// the centre is squeezed about the base viewport's centre as the HUD draws are. The width stays:
// the game builds the control's projection from it (the minimap's zoom and shape are only right
// with the 16:9 width), and the SDK's HUD squeeze narrows the draws about the viewport's centre.
// The span stays inside the base viewport: the game draws nothing into one starting left of it
// (the left-placed minimap from ~1.67 on: up to 16 guest pixels right of its place at 32:9).
// y is unchanged.
struct PixelSpan {
  int32_t x = 0;
  int32_t width = 0;
  bool operator==(const PixelSpan&) const = default;
};

inline PixelSpan UpgradePreviewViewport(float scale) {
  const int32_t left = std::lround(115 / scale);
  const int32_t right = 1280 - std::lround(285 / scale);
  return {left, right - left};
}

inline PixelSpan PlaceUiViewportX(int32_t x, int32_t width, uint32_t base_x, uint32_t base_width,
                                  XMap map, float scale) {
  const float centre = float(base_x) + 0.5f * float(base_width);
  const float pixels_per_unit = float(base_width) / (2.0f * kUiCanvasHalfWidth);
  const float canvas = map((float(x) + 0.5f * float(width) - centre) / pixels_per_unit);
  const float placed = centre + canvas * pixels_per_unit / scale;
  const int32_t lowest = int32_t(base_x);
  const int32_t highest = std::max(int32_t(base_x + base_width) - width, lowest);
  return {std::clamp(int32_t(std::lround(placed - 0.5f * float(width))), lowest, highest), width};
}

inline PixelSpan PlaceUiViewportY(int32_t y, int32_t height, uint32_t base_y, uint32_t base_height,
                                  XMap map, float race_scale) {
  const float centre = float(base_y) + 0.5f * float(base_height);
  const float pixels_per_unit = float(base_height) / (2.0f * kUiCanvasHalfHeight);
  const float canvas = map((centre - (float(y) + 0.5f * float(height))) / pixels_per_unit);
  const float placed = centre - canvas * pixels_per_unit * race_scale;
  const int32_t lowest = int32_t(base_y);
  const int32_t highest = std::max(int32_t(base_y + base_height) - height, lowest);
  return {std::clamp(int32_t(std::lround(placed - 0.5f * float(height))), lowest, highest), height};
}

}  // namespace fm4_static_recomp
