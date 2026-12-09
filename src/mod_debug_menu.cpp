// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "mod_debug_menu.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <utility>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>
#include <rex/logging.h>
#include <rex/ui/imgui_drawer.h>

namespace fm4_static_recomp::moddebug {

namespace {

// The SDK's debug overlay window (src/ui/overlay/debug_overlay.cpp in the SDK).
constexpr const char* kOverlayWindow = "Debug##overlay";
// Width for a section's sliders; the overlay opens 220 wide (310 with perf counters).
constexpr ImVec2 kRoomForSections(600.0f, 0.0f);
// The least height the window keeps however near the screen's bottom it is.
constexpr float kMinHeight = 120.0f;
// The overlay is drawn every UI frame while it is open; this long without one, it closed.
constexpr auto kStale = std::chrono::milliseconds(300);

struct Section {
  std::string title;
  std::function<bool()> shown;
  std::function<void()> draw;
  std::function<void()> opened;
  bool was_drawn = false;  // UI thread: drawn in the last overlay frame
};

std::mutex g_mutex;  // the list; sections are added once at startup
std::vector<Section> g_sections;
ImGuiContext* g_context = nullptr;
ImGuiID g_hook = 0;
std::function<void(bool)> g_visible_changed;
std::atomic<bool> g_visible{false};
std::atomic<int64_t> g_last_drawn_ns{0};

int64_t NowNs() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

void SetVisible(bool visible) {
  if (g_visible.exchange(visible) == visible) {
    return;
  }
  REXLOG_INFO("Mod debug sections {} the F3 overlay", visible ? "shown in" : "gone from");
  if (g_visible_changed) {
    g_visible_changed(visible);
  }
}

// ImGui::Render's EndFrame, after every dialog drew: if the SDK drew its overlay this frame,
// the mods' sections go on the end of it (a second Begin of a window adds to it).
void AfterDialogs(ImGuiContext* context, ImGuiContextHook*) {
  ImGuiWindow* const overlay = ImGui::FindWindowByName(kOverlayWindow);
  const bool overlay_open = overlay && overlay->LastFrameActive == context->FrameCount;
  std::vector<Section*> shown;
  if (overlay_open) {
    const std::lock_guard lock(g_mutex);
    for (Section& section : g_sections) {
      if (section.shown && section.shown()) {
        shown.push_back(&section);
      } else {
        section.was_drawn = false;
      }
    }
  } else {
    const std::lock_guard lock(g_mutex);
    for (Section& section : g_sections) {
      section.was_drawn = false;
    }
  }
  if (shown.empty()) {
    SetVisible(false);
    return;
  }
  bool any_open = false;
  float content_height = 0.0f;
  if (ImGui::Begin(kOverlayWindow, nullptr, ImGuiWindowFlags_NoCollapse)) {
    ImGui::SeparatorText("Mods");
    for (Section* section : shown) {
      if (!section->was_drawn && section->opened) {
        section->opened();
      }
      section->was_drawn = true;
      ImGui::PushID(section->title.c_str());
      if (ImGui::CollapsingHeader(section->title.c_str())) {
        any_open = true;
        ImGui::Indent();
        section->draw();
        ImGui::Unindent();
      }
      ImGui::PopID();
    }
    content_height = overlay->DC.CursorMaxPos.y - overlay->DC.CursorStartPos.y;
  }
  ImGui::End();
  // The window's height follows what is in it (up to the screen's bottom); it is as wide as the
  // player made it, and wide enough for a section's sliders while one is open.
  const ImGuiStyle& style = ImGui::GetStyle();
  const float bottom = ImGui::GetIO().DisplaySize.y - overlay->Pos.y - style.WindowPadding.y;
  const ImVec2 want(any_open ? std::max(overlay->Size.x, kRoomForSections.x) : overlay->Size.x,
                    std::min(content_height + overlay->TitleBarHeight + style.WindowPadding.y * 2.0f,
                             std::max(bottom, kMinHeight)));
  if (std::abs(want.x - overlay->Size.x) > 1.0f || std::abs(want.y - overlay->Size.y) > 1.0f) {
    ImGui::SetWindowSize(overlay, want, ImGuiCond_Always);
  }
  g_last_drawn_ns.store(NowNs(), std::memory_order_relaxed);
  SetVisible(true);
}

}  // namespace

void AddSection(std::string title, std::function<bool()> shown, std::function<void()> draw,
                std::function<void()> opened) {
  const std::lock_guard lock(g_mutex);
  g_sections.push_back(Section{std::move(title), std::move(shown), std::move(draw), std::move(opened)});
}

void Install(rex::ui::ImGuiDrawer* drawer, std::function<void(bool)> visible_changed) {
  if (!drawer || g_hook) {
    return;
  }
  g_context = drawer->GetIO().Ctx;
  if (!g_context) {
    REXLOG_WARN("Mod debug sections: the ImGui drawer has no context; the F3 overlay has none");
    return;
  }
  g_visible_changed = std::move(visible_changed);
  ImGuiContextHook hook;
  hook.Type = ImGuiContextHookType_EndFramePre;
  hook.Callback = AfterDialogs;
  g_hook = ImGui::AddContextHook(g_context, &hook);
  REXLOG_INFO("Mod debug sections: {} in the F3 overlay", g_sections.size());
}

void Uninstall() {
  if (g_hook && g_context) {
    ImGui::RemoveContextHook(g_context, g_hook);
  }
  g_hook = 0;
  g_context = nullptr;
  g_visible_changed = nullptr;
  g_visible.store(false);
}

bool ExpireIfNotDrawn() {
  if (!g_visible.load(std::memory_order_relaxed)) {
    return false;
  }
  if (NowNs() - g_last_drawn_ns.load(std::memory_order_relaxed) <
      std::chrono::duration_cast<std::chrono::nanoseconds>(kStale).count()) {
    return false;
  }
  return g_visible.exchange(false);
}

bool Visible() { return g_visible.load(); }

}  // namespace fm4_static_recomp::moddebug
