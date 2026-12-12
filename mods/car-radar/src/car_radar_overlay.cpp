// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
// The car radar on screen: a dark disc seen from above with the player's car in the middle, nose
// up, the cars near it as their outlines (white far off, amber then red as they close in), and a
// bar on the rim at the side a car is alongside. Drawn with ImGui over the game's frame.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <format>
#include <memory>
#include <string>
#include <thread>

#include <imgui.h>
#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ui/imgui_dialog.h>

#include "car_radar_game.h"
#include "ui/overlay_pacing.h"

REXCVAR_DEFINE_DOUBLE(fm4_car_radar_x, 0.5, "Forza Motorsport 4",
                      "Car radar mod: where the radar's centre sits across the screen, 0 left "
                      "edge to 1 right edge");
REXCVAR_DEFINE_DOUBLE(fm4_car_radar_y, 0.7, "Forza Motorsport 4",
                      "Car radar mod: where the radar's centre sits down the screen, 0 top to 1 "
                      "bottom");

REXCVAR_DECLARE(bool, fm4_car_radar_external_views);

namespace fm4_static_recomp::carradar {
namespace {

constexpr float kPi = 3.14159265f;
// The radar's radius at 1080 lines and 100 %.
constexpr float kRadius = 125.0f;

ImU32 Rgba(float r, float g, float b, float a) {
  return IM_COL32(int(std::clamp(r, 0.0f, 255.0f)), int(std::clamp(g, 0.0f, 255.0f)),
                  int(std::clamp(b, 0.0f, 255.0f)), int(std::clamp(a, 0.0f, 1.0f) * 255.0f));
}

float Mix(float a, float b, float t) { return a + (b - a) * t; }

// A car's colour by how close it is: white, then amber, then red.
ImU32 CarColor(float closeness, float alpha) {
  const float t = std::clamp(closeness, 0.0f, 1.0f);
  if (t < 0.6f) {
    const float u = t / 0.6f;
    return Rgba(Mix(225, 255, u), Mix(228, 186, u), Mix(232, 40, u), alpha);
  }
  const float u = (t - 0.6f) / 0.4f;
  return Rgba(255, Mix(186, 52, u), Mix(40, 36, u), alpha);
}

// A car seen from above: a body with its nose corners cut, so which way it points shows.
void DrawCar(ImDrawList* draw, ImVec2 center, float metres, float x, float y, float hx, float hy,
             ImU32 fill, ImU32 edge) {
  const float half_l = kCarLength * 0.5f, half_w = kCarWidth * 0.5f, cut = 0.45f;
  // Car space: a across, b along (nose +b).
  const std::array<std::array<float, 2>, 6> shape{{{-half_w, -half_l},
                                                  {half_w, -half_l},
                                                  {half_w, half_l - cut},
                                                  {half_w - cut, half_l},
                                                  {-half_w + cut, half_l},
                                                  {-half_w, half_l - cut}}};
  // The nose (hx, hy) and its right (hy, -hx), in radar space (x right, y ahead).
  std::array<ImVec2, 6> points;
  for (size_t i = 0; i < shape.size(); ++i) {
    const float a = shape[i][0], b = shape[i][1];
    const float rx = x + a * hy + b * hx;
    const float ry = y - a * hx + b * hy;
    points[i] = {center.x + rx * metres, center.y - ry * metres};
  }
  draw->AddConvexPolyFilled(points.data(), int(points.size()), fill);
  draw->AddPolyline(points.data(), int(points.size()), edge, ImDrawFlags_Closed, 1.2f);
}

// A bar on the rim, centred on `angle` (radians; 0 right, pi left), `level` 0..1.
void DrawSideBar(ImDrawList* draw, ImVec2 center, float radius, float angle, float level,
                 float alpha, float scale) {
  if (level <= 0.01f) {
    return;
  }
  const float spread = 0.55f;
  const ImU32 glow = Rgba(255, Mix(170, 40, level), 30, alpha * level * 0.35f);
  const ImU32 bar = Rgba(255, Mix(170, 40, level), 30, alpha * std::min(1.0f, 0.4f + level));
  draw->PathArcTo(center, radius + 1.0f * scale, angle - spread, angle + spread, 24);
  draw->PathStroke(glow, ImDrawFlags_None, 12.0f * scale);
  draw->PathArcTo(center, radius + 1.0f * scale, angle - spread * level, angle + spread * level,
                  24);
  draw->PathStroke(bar, ImDrawFlags_None, 5.0f * scale);
}

// The race's marks on a car: a green ring round a friend, a red one round a rival, a white reticle
// round the target, an orange dot per grudge level above it, and "+n" for a car n upgrade steps ahead.
void DrawCareerMarks(ImDrawList* draw, ImVec2 at, const Blip& car, float alpha, float scale) {
  if (car.target) {
    const float ring = (car.friendly || car.rival ? 19.0f : 15.0f) * scale;
    const ImU32 color = Rgba(255, 255, 255, alpha);
    draw->AddCircle(at, ring, color, 24, 2.0f * scale);
    for (const auto& [dx, dy] : {std::pair{1.0f, 0.0f}, {-1.0f, 0.0f}, {0.0f, 1.0f}, {0.0f, -1.0f}}) {
      draw->AddLine({at.x + dx * ring * 0.75f, at.y + dy * ring * 0.75f},
                    {at.x + dx * ring * 1.3f, at.y + dy * ring * 1.3f}, color, 2.0f * scale);
    }
  }
  if (car.friendly) {
    draw->AddCircle(at, 15.0f * scale, Rgba(60, 200, 95, alpha), 24, 3.0f * scale);
  }
  if (car.rival) {
    draw->AddCircle(at, 15.0f * scale, Rgba(255, 70, 50, alpha), 24, 3.0f * scale);
  }
  for (int i = 0; i < car.heat; ++i) {
    const float x = at.x + (float(i) - float(car.heat - 1) * 0.5f) * 7.0f * scale;
    draw->AddCircleFilled({x, at.y - 21.0f * scale}, 3.0f * scale, Rgba(255, 150, 30, alpha), 10);
  }
  if (car.upgrades > 0) {
    const std::string text = std::format("+{}", car.upgrades);
    draw->AddText(ImGui::GetFont(), 15.0f * scale, {at.x + 13.0f * scale, at.y + 5.0f * scale},
                  Rgba(140, 196, 255, alpha), text.c_str());
  }
}

void DrawName(ImDrawList* draw, ImVec2 at, const Blip& car, float alpha, float scale,
              std::vector<ImVec4>& taken) {
  ImFont* const font = ImGui::GetFont();
  const float px = 18.0f * scale;
  const float width = font->CalcTextSizeA(px, 1e9f, 0.0f, car.name.c_str()).x;
  const float off = (car.target ? 26.0f : 18.0f) * scale;
  const float x = car.x < 0 ? at.x - off - width : at.x + off;
  float y = at.y - px * 0.5f;
  // Down or up, whichever is nearer, past the names already there.
  for (int step = 0; step < 8; ++step) {
    const float off_y = float((step + 1) / 2) * (step % 2 ? 1.0f : -1.0f) * (px + 3 * scale);
    const float top = at.y - px * 0.5f + off_y;
    if (std::none_of(taken.begin(), taken.end(), [&](const ImVec4& box) {
          return x < box.z && x + width > box.x && top < box.w && top + px > box.y;
        })) {
      y = top;
      break;
    }
  }
  taken.push_back({x, y, x + width, y + px});
  draw->AddRectFilled({x - 3 * scale, y - 1 * scale}, {x + width + 3 * scale, y + px + 1 * scale},
                      Rgba(10, 12, 16, alpha * 0.75f), 3.0f * scale);
  draw->AddText(font, px, {x, y},
                car.friendly ? Rgba(120, 235, 150, alpha)
                : car.rival  ? Rgba(255, 140, 120, alpha)
                             : Rgba(255, 255, 255, alpha),
                car.name.c_str());
}

class RadarOverlay final : public rex::ui::ImGuiDialog {
 public:
  explicit RadarOverlay(rex::ui::ImGuiDrawer* imgui_drawer) : ImGuiDialog(imgui_drawer) {
    // Painted once per game frame (Pace), with the game presenting each frame once while the
    // radar is up: otherwise the UI thread presents at the display's rate and the race stutters.
    overlaypacing::Hold("Car radar");
    last_frames_ = GuestFrames();
    REXLOG_INFO("Car radar: overlay shown");
  }
  ~RadarOverlay() override {
    overlaypacing::Release();
    REXLOG_INFO("Car radar: overlay hidden");
  }

 protected:
  void OnDraw(ImGuiIO& io) override {
    Pace();
    if (io.DisplaySize.y <= 0.0f) {
      return;
    }
    const RadarShown shown = Shown();
    if (shown.alpha <= 0.0f) {
      return;
    }
    ImDrawList* const draw = ImGui::GetForegroundDrawList();
    const float scale = io.DisplaySize.y / 1080.0f * shown.size;
    const float radius = kRadius * scale;
    const ImVec2 center{
        float(std::clamp(REXCVAR_GET(fm4_car_radar_x), 0.0, 1.0)) * io.DisplaySize.x,
        float(std::clamp(REXCVAR_GET(fm4_car_radar_y), 0.0, 1.0)) * io.DisplaySize.y};
    const float a = shown.alpha;
    const float metres = radius / shown.range;

    // The disc, its rim, a ring at half the range and the lines through the player.
    draw->AddCircleFilled(center, radius, Rgba(10, 12, 16, a * 0.75f), 64);
    draw->AddCircle(center, radius, Rgba(255, 255, 255, a * 0.5f), 64, 1.5f * scale);
    draw->AddCircle(center, radius * 0.5f, Rgba(255, 255, 255, a * 0.16f), 48, 1.0f * scale);
    draw->AddLine({center.x - radius, center.y}, {center.x + radius, center.y},
                  Rgba(255, 255, 255, a * 0.08f), 1.0f * scale);
    draw->AddLine({center.x, center.y - radius}, {center.x, center.y + radius},
                  Rgba(255, 255, 255, a * 0.08f), 1.0f * scale);

    DrawSideBar(draw, center, radius, kPi, shown.sides.left, a, scale);
    DrawSideBar(draw, center, radius, 0.0f, shown.sides.right, a, scale);

    // ImGui's y runs down: the radar's ahead is up.
    draw->PushClipRect({center.x - radius, center.y - radius}, {center.x + radius, center.y + radius},
                       true);
    for (const Blip& car : shown.cars) {
      const float car_alpha = a * car.alpha;
      DrawCar(draw, center, metres, car.x, car.y, car.heading_x, car.heading_y,
              CarColor(car.closeness, car_alpha), Rgba(0, 0, 0, car_alpha * 0.6f));
      DrawCareerMarks(draw, {center.x + car.x * metres, center.y - car.y * metres}, car, car_alpha,
                      scale);
    }
    DrawCar(draw, center, metres, 0, 0, 0, 1, Rgba(70, 190, 255, a),
            Rgba(255, 255, 255, a * 0.8f));
    draw->PopClipRect();
    // Friends' and rivals' names, over everything, on the outer side of their cars, clear of each
    // other.
    std::vector<ImVec4> taken;
    for (const Blip& car : shown.cars) {
      if (!car.name.empty()) {
        DrawName(draw, {center.x + car.x * metres, center.y - car.y * metres}, car, a * car.alpha,
                 scale, taken);
      }
    }
  }

 private:
  // Waits (at most 40 ms) until a game frame has been presented since the last paint, so the
  // UI thread paints once per game frame rather than at the display's rate.
  void Pace() {
    using Clock = std::chrono::steady_clock;
    uint64_t frames = GuestFrames();
    if (frames == last_frames_) {
      const auto deadline = Clock::now() + std::chrono::milliseconds(40);
      while (frames == last_frames_ && Clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        frames = GuestFrames();
      }
    }
    last_frames_ = frames;
  }

  uint64_t last_frames_ = 0;
};

// A setting the F3 section changes for this session (the launcher passes the saved one).
void SetDouble(const char* name, double value) {
  rex::cvar::SetFlagByName(name, std::format("{}", value));
}

}  // namespace

std::unique_ptr<rex::ui::ImGuiDialog> CreateOverlay(rex::ui::ImGuiDrawer* imgui_drawer) {
  return std::make_unique<RadarOverlay>(imgui_drawer);
}

void DrawDebugSection() {
  const RadarDebug debug = DebugNow();
  bool force = ForceShow();
  if (ImGui::Checkbox("Show the radar now (any view, cars near or not)", &force)) {
    SetForceShow(force);
    REXLOG_INFO("Car radar: show now {}", force ? "on" : "off");
  }
  ImGui::Text("Camera: %s (vtable %08X), radar %s in it", CameraViewName(debug.view),
              debug.view_vtable, debug.allowed ? "shows" : "does not show");
  ImGui::Text("Driving: %s   cars within range: %zu   nearest: %.1f m",
              debug.driving ? "yes" : "no", debug.cars, debug.nearest);
  ImGui::Text("Speed %.1f m/s, nose row along it %+.2f (1 = right way round)", debug.speed,
              debug.forward_alignment);

  ImGui::SeparatorText("Settings (this session; the MODS page keeps them)");
  bool external = REXCVAR_GET(fm4_car_radar_external_views);
  if (ImGui::Checkbox("Also in the chase views", &external)) {
    rex::cvar::SetFlagByName("fm4_car_radar_external_views", external ? "true" : "false");
  }
  struct Slider {
    const char* label;
    const char* name;
    float low, high;
    const char* format;
  };
  static constexpr Slider kSliders[] = {
      {"Range", "fm4_car_radar_range", 10, 40, "%.0f m"},
      {"Size", "fm4_car_radar_size", 0.5f, 2, "x%.2f"},
      {"Opacity", "fm4_car_radar_opacity", 0.3f, 1, "%.2f"},
      {"Across", "fm4_car_radar_x", 0, 1, "%.2f"},
      {"Down", "fm4_car_radar_y", 0, 1, "%.2f"},
  };
  for (const Slider& slider : kSliders) {
    float value = std::strtof(rex::cvar::GetFlagByName(slider.name).c_str(), nullptr);
    ImGui::SetNextItemWidth(200.0f);
    if (ImGui::SliderFloat(slider.label, &value, slider.low, slider.high, slider.format)) {
      SetDouble(slider.name, value);
    }
  }
}

}  // namespace fm4_static_recomp::carradar
