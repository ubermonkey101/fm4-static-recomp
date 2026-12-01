// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "tonemap_debug.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <map>
#include <mutex>
#include <string>

#include <fmt/format.h>
#include <imgui.h>
#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ui/imgui_dialog.h>

namespace fm4_static_recomp::tonemapdebug {

namespace {

struct CallerBlock {
  TonemapBlock game{};
  TonemapBlock adjusted{};
  uint64_t calls = 0;
  std::chrono::steady_clock::time_point at{};
};

std::atomic<bool> g_open{false};
std::atomic<bool> g_compare{false};
std::mutex g_mutex;
std::map<uint32_t, CallerBlock> g_callers;

// What each float is: floats 0-7 are the track's filmicTone in its file order.
constexpr std::array<const char*, kTonemapBlockFloats> kFloatNames = {
    "filmic: white point",
    "filmic: shoulder strength (A)",
    "filmic: linear strength (B)",
    "filmic: linear angle (C)",
    "filmic: toe strength (D)",
    "filmic: toe numerator (E)",
    "filmic: toe denominator (F)",
    "filmic: exposure",
    "luminance key: extra dark",
    "luminance key: dark",
    "luminance key: light",
    "luminance key: extra light",
    "exposure at extra dark (stops)",
    "exposure at dark (stops)",
    "exposure at light (stops)",
    "exposure at extra light (stops)",
    "weight range.x",
    "weight range.y",
    "weight range.z",
    "weight range.w",
};

void ShowBlock(const char* label, const TonemapBlock& block) {
  ImGui::TextUnformatted(label);
  for (size_t vector = 0; vector < 5; ++vector) {
    const float* const v = &block[vector * 4];
    ImGui::Text("  [%2zu-%2zu] %10.5g %10.5g %10.5g %10.5g", vector * 4, vector * 4 + 3, v[0],
                v[1], v[2], v[3]);
  }
}

class TonemapDialog : public rex::ui::ImGuiDialog {
 public:
  explicit TonemapDialog(rex::ui::ImGuiDrawer* drawer) : ImGuiDialog(drawer) {
    g_open.store(true, std::memory_order_relaxed);
    // Start the editor from fm4_tonemap_override as it is.
    if (const auto parsed = ParseTonemapOverrides(rex::cvar::GetFlagByName("fm4_tonemap_override"))) {
      for (const TonemapOverride& entry : *parsed) {
        enabled_[entry.index] = true;
        values_[entry.index] = entry.value;
      }
    }
    REXLOG_INFO("Tonemap debug window opened");
  }
  ~TonemapDialog() override {
    g_open.store(false, std::memory_order_relaxed);
    REXLOG_INFO("Tonemap debug window closed");
  }

 protected:
  void OnDraw(ImGuiIO& io) override {
    (void)io;
    ImGui::SetNextWindowSize(ImVec2(620, 760), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(40, 40), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Tonemap (debug, F9)")) {
      ImGui::End();
      return;
    }
    DrawCompare();
    DrawExposure();
    const std::map<uint32_t, CallerBlock> callers = Snapshot();
    DrawCallers(callers);
    DrawOverrides(callers);
    ImGui::End();
  }

 private:
  static std::map<uint32_t, CallerBlock> Snapshot() {
    const std::lock_guard lock(g_mutex);
    return g_callers;
  }

  static void DrawCompare() {
    bool compare = ComparingWithGame();
    if (compare) {
      ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.8f, 0.2f, 1.0f));
    }
    if (ImGui::Checkbox("Game defaults (compare; F10)", &compare)) {
      ToggleCompareWithGame();
    }
    if (compare) {
      ImGui::SameLine();
      ImGui::TextUnformatted("ON: showing the game's own tonemap");
      ImGui::PopStyleColor();
    }
  }

  void DrawExposure() {
    ImGui::SeparatorText("Exposure offset (stops)");
    const int tenths = std::atoi(rex::cvar::GetFlagByName("fm4_exposure_offset").c_str());
    float stops = float(tenths) / 10.0f;
    ImGui::SetNextItemWidth(320);
    if (ImGui::SliderFloat("##exposure", &stops, -3.0f, 3.0f, "%+.1f")) {
      SetExposure(int(std::lround(stops * 10.0f)));
    }
    ImGui::SameLine();
    if (ImGui::Button("0##exposure")) {
      SetExposure(0);
    }
    for (const int step : {-10, -5, 5, 10}) {
      ImGui::SameLine();
      if (ImGui::Button(fmt::format("{:+.1f}##step{}", step / 10.0, step).c_str())) {
        SetExposure(tenths + step);
      }
    }
    ImGui::SeparatorText("Contrast (percent, middle grey kept)");
    int percent = std::atoi(rex::cvar::GetFlagByName("fm4_contrast_offset").c_str());
    ImGui::SetNextItemWidth(320);
    if (ImGui::SliderInt("##contrast", &percent, -kContrastLimitPercent, kContrastLimitPercent,
                         "%+d")) {
      SetContrast(percent);
    }
    ImGui::SameLine();
    if (ImGui::Button("0##contrast")) {
      SetContrast(0);
    }
    for (const int step : {-10, 10}) {
      ImGui::SameLine();
      if (ImGui::Button(fmt::format("{:+d}##cstep{}", step, step).c_str())) {
        SetContrast(percent + step);
      }
    }
    ImGui::TextDisabled(
        "Live for this session only; the GRAPHICS page (F6) saves EXPOSURE and CONTRAST. "
        "Ctrl+click a slider to type a value.");
  }

  static void SetExposure(int tenths) {
    tenths = std::clamp(tenths, -kExposureOffsetLimitTenths, kExposureOffsetLimitTenths);
    rex::cvar::SetFlagByName("fm4_exposure_offset", std::to_string(tenths));
    REXLOG_INFO("Tonemap debug window: fm4_exposure_offset = {}", tenths);
  }

  static void SetContrast(int percent) {
    percent = std::clamp(percent, -kContrastLimitPercent, kContrastLimitPercent);
    rex::cvar::SetFlagByName("fm4_contrast_offset", std::to_string(percent));
    REXLOG_INFO("Tonemap debug window: fm4_contrast_offset = {}", percent);
  }

  static void DrawCallers(const std::map<uint32_t, CallerBlock>& callers) {
    ImGui::SeparatorText("The setter's callers (lr), live");
    if (callers.empty()) {
      ImGui::TextUnformatted("No tonemap block yet: start a race or open the showroom.");
      return;
    }
    const auto now = std::chrono::steady_clock::now();
    for (const auto& [caller, block] : callers) {
      const double age =
          std::chrono::duration<double>(now - block.at).count();
      const std::string header = fmt::format("{:08X}: {} calls, last {:.1f} s ago###caller{:08X}",
                                             caller, block.calls, age, caller);
      if (ImGui::CollapsingHeader(header.c_str())) {
        ShowBlock("As the game made it:", block.game);
        if (block.adjusted != block.game) {
          ShowBlock("Adjusted:", block.adjusted);
        }
      }
    }
  }

  void DrawOverrides(const std::map<uint32_t, CallerBlock>& callers) {
    ImGui::SeparatorText("Override floats (fm4_tonemap_override)");
    ImGui::TextDisabled(
        "Tick a float to replace it in every caller's block; the value starts from the game's. "
        "x2 and /2 double and halve it.");
    // The game's values to start from: the most recently active caller's.
    const CallerBlock* latest = nullptr;
    for (const auto& [caller, block] : callers) {
      if (!latest || block.at > latest->at) {
        latest = &block;
      }
    }
    bool changed = false;
    for (size_t i = 0; i < kTonemapBlockFloats; ++i) {
      ImGui::PushID(int(i));
      if (ImGui::Checkbox("##on", &enabled_[i])) {
        changed = true;
        if (enabled_[i] && latest) {
          values_[i] = latest->game[i];
        }
      }
      ImGui::SameLine();
      ImGui::BeginDisabled(!enabled_[i]);
      ImGui::SetNextItemWidth(140);
      changed |= ImGui::InputFloat("##value", &values_[i], 0.0f, 0.0f, "%.6g");
      ImGui::SameLine();
      if (ImGui::Button("x2")) {
        values_[i] *= 2.0f;
        changed = true;
      }
      ImGui::SameLine();
      if (ImGui::Button("/2")) {
        values_[i] *= 0.5f;
        changed = true;
      }
      ImGui::EndDisabled();
      ImGui::SameLine();
      ImGui::Text("%2zu  %s", i, kFloatNames[i]);
      if (latest) {
        ImGui::SameLine();
        ImGui::TextDisabled("(game %.5g)", latest->game[i]);
      }
      ImGui::PopID();
    }
    if (ImGui::Button("Clear all overrides")) {
      enabled_.fill(false);
      changed = true;
    }
    if (changed) {
      ApplyOverrides();
    }
    const std::string current = rex::cvar::GetFlagByName("fm4_tonemap_override");
    ImGui::TextWrapped("fm4_tonemap_override = %s", current.empty() ? "(none)" : current.c_str());
  }

  void ApplyOverrides() {
    std::string text;
    for (size_t i = 0; i < kTonemapBlockFloats; ++i) {
      if (enabled_[i] && std::isfinite(values_[i])) {
        text += fmt::format("{}{}={}", text.empty() ? "" : ",", i, values_[i]);
      }
    }
    rex::cvar::SetFlagByName("fm4_tonemap_override", text);
    REXLOG_INFO("Tonemap debug window: fm4_tonemap_override = '{}'", text);
  }

  std::array<bool, kTonemapBlockFloats> enabled_{};
  std::array<float, kTonemapBlockFloats> values_{};
};

}  // namespace

void NoteTonemapBlock(uint32_t caller, const TonemapBlock& game, const TonemapBlock& adjusted) {
  if (!g_open.load(std::memory_order_relaxed)) {
    return;
  }
  const std::lock_guard lock(g_mutex);
  CallerBlock& block = g_callers[caller];
  block.game = game;
  block.adjusted = adjusted;
  ++block.calls;
  block.at = std::chrono::steady_clock::now();
}

bool ComparingWithGame() { return g_compare.load(std::memory_order_relaxed); }

void ToggleCompareWithGame() {
  const bool on = !g_compare.load(std::memory_order_relaxed);
  g_compare.store(on, std::memory_order_relaxed);
  REXLOG_INFO("Tonemap: compare with the game {}", on ? "on (game defaults shown)" : "off");
}

std::unique_ptr<rex::ui::ImGuiDialog> CreateTonemapDialog(rex::ui::ImGuiDrawer* drawer) {
  return std::make_unique<TonemapDialog>(drawer);
}

}  // namespace fm4_static_recomp::tonemapdebug
