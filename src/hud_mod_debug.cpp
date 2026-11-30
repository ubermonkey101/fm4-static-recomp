// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "hud_mod_debug.h"

#include <atomic>
#include <deque>
#include <mutex>
#include <tuple>

#include <fmt/format.h>
#include <imgui.h>
#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ui/imgui_dialog.h>

#include "hud_mod_events.h"
#include "input/input_context.h"

REXCVAR_DECLARE(int32_t, fm4_hud_timers_force);
REXCVAR_DEFINE_BOOL(fm4_hud_mod_log_events, false, "Forza Motorsport 4",
                    "Diagnostics: the HUD mod debug window's UI event log starts on");

namespace fm4_static_recomp::hudmod {

namespace {

constexpr size_t kHistory = 40;

std::mutex g_mutex;
HudState g_state;
std::vector<Request> g_requests;
std::deque<std::string> g_results;
std::deque<std::string> g_game_events;
std::atomic<bool> g_log_events{false};

void Push(std::deque<std::string>& list, std::string text) {
  list.push_back(std::move(text));
  while (list.size() > kHistory) {
    list.pop_front();
  }
}

class HudModDialog : public rex::ui::ImGuiDialog {
 public:
  explicit HudModDialog(rex::ui::ImGuiDrawer* drawer) : ImGuiDialog(drawer) {}

 protected:
  void OnDraw(ImGuiIO& io) override {
    (void)io;
    ImGui::SetNextWindowSize(ImVec2(460, 640), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(40, 40), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("HUD mod (debug, F9)")) {
      ImGui::End();
      return;
    }
    const HudState state = GetHudState();
    const bool driving = input::CurrentInputContext() == input::InputContext::kDriving;
    ImGui::Text("HUD %08X   driving: %s", state.hud, driving ? "yes" : "no (requests wait)");

    ImGui::SeparatorText("Lap time and position, as the HUD's setup reads it");
    int force = REXCVAR_GET(fm4_hud_timers_force);
    bool changed = ImGui::RadioButton("Player's option", &force, -1);
    ImGui::SameLine();
    changed |= ImGui::RadioButton("Hidden", &force, 0);
    ImGui::SameLine();
    changed |= ImGui::RadioButton("Shown", &force, 1);
    if (changed) {
      rex::cvar::SetFlagByName("fm4_hud_timers_force", std::to_string(force));
      REXLOG_INFO("HUD mod: fm4_hud_timers_force = {}", force);
    }
    if (ImGui::Button("Re-run the HUD components' setup")) {
      Queue({Request::Kind::kRerunSetup, Target::kHud, {}});
    }

    ImGui::SeparatorText("Scene node");
    ImGui::SetNextItemWidth(220);
    ImGui::InputText("##node", node_name_, sizeof(node_name_));
    ImGui::SameLine();
    if (ImGui::Button("Bind")) {
      Queue({Request::Kind::kBindNode, Target::kHud, node_name_});
    }
    ImGui::SameLine();
    if (ImGui::Button("Read")) {
      Queue({Request::Kind::kReadNode, Target::kHud, {}});
    }
    if (ImGui::Button("opacity 0")) {
      Queue({Request::Kind::kSetNodeProperty, Target::kHud, "opacity", 0, 0.0f});
    }
    ImGui::SameLine();
    if (ImGui::Button("opacity 1")) {
      Queue({Request::Kind::kSetNodeProperty, Target::kHud, "opacity", 0, 1.0f});
    }
    ImGui::SetNextItemWidth(140);
    ImGui::InputText("##property", property_name_, sizeof(property_name_));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(90);
    ImGui::InputFloat("##value", &property_value_);
    ImGui::SameLine();
    if (ImGui::Button("Set property")) {
      Queue({Request::Kind::kSetNodeProperty, Target::kHud, property_name_, 0, property_value_});
    }

    ImGui::SeparatorText("Send an event");
    ImGui::RadioButton("HUD", &target_, int(Target::kHud));
    ImGui::SameLine();
    ImGui::RadioButton("Timers panel (+112)", &target_, int(Target::kTimers));
    ImGui::SameLine();
    ImGui::RadioButton("Minimap (+116)", &target_, int(Target::kMinimap));
    for (const char* quick : {"SHOWN", "SHOW", "HIDE", "HIDDEN", "HIDE_TIMERS", "SHOW_MAIN", "HIDE_MAIN"}) {
      if (ImGui::Button(quick)) {
        Queue({Request::Kind::kEvent, Target(target_), quick});
      }
      ImGui::SameLine();
    }
    ImGui::NewLine();
    const auto events = HudSceneEvents();
    const std::string preview(events[size_t(selected_)]);
    if (ImGui::BeginCombo("##event", preview.c_str())) {
      for (size_t i = 0; i < events.size(); ++i) {
        const std::string name(events[i]);
        if (ImGui::Selectable(name.c_str(), int(i) == selected_)) {
          selected_ = int(i);
        }
      }
      ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("Send")) {
      Queue({Request::Kind::kEvent, Target(target_), std::string(events[size_t(selected_)])});
    }

    ImGui::SeparatorText("Rebuild");
    if (ImGui::Button("Rebuild the HUD screen (as resuming does)")) {
      Queue({Request::Kind::kRebuildHudScreen, Target::kHud, {}});
    }

    ImGui::SeparatorText("Panel elements: opacity / scale.x");
    for (const char* node : {"GROUP_LIST", "GROUP_LINE_1", "TEXT_LINE_1", "PlaceBlock",
                             "TEXT_PLACE", "LINE_END", "EndConditionBlock", "RaceModeHuds",
                             "COMPONENT_TIMERS"}) {
      ImGui::PushID(node);
      ImGui::TextUnformatted(node);
      ImGui::SameLine(170);
      for (const auto& [label, property, value] :
           {std::tuple{"op 0", "opacity", 0.0f}, std::tuple{"op 1", "opacity", 1.0f},
            std::tuple{"sc 0", "scale.x", 0.0f}, std::tuple{"sc 1", "scale.x", 1.0f}}) {
        if (ImGui::SmallButton(label)) {
          Request request{Request::Kind::kSetNamedNodeProperty, Target::kHud, property, 0, value};
          request.node = node;
          Queue(std::move(request));
        }
        ImGui::SameLine();
      }
      ImGui::NewLine();
      ImGui::PopID();
    }

    ImGui::SeparatorText("Memory diff of an event (hold still, about 4 s)");
    if (ImGui::Button("Diff HIDE_TIMERS to HUD")) {
      Queue({Request::Kind::kDiffEvent, Target::kHud, "HIDE_TIMERS"});
    }
    if (ImGui::Button("Restore all")) {
      Queue({Request::Kind::kRestoreDiff, Target::kHud, {}, 0});
    }
    ImGui::SameLine();
    if (ImGui::Button("Restore runs <= 4 bytes")) {
      Queue({Request::Kind::kRestoreDiff, Target::kHud, {}, 4});
    }
    ImGui::SameLine();
    if (ImGui::Button("Re-apply")) {
      Queue({Request::Kind::kReapplyDiff, Target::kHud, {}, 0});
    }

    ImGui::SeparatorText("Results");
    DrawList(g_results, "results", 120);

    ImGui::SeparatorText("UI events the game sends");
    bool log_events = EventLogEnabled();
    if (ImGui::Checkbox("Log them (also to runtime.log)", &log_events)) {
      g_log_events.store(log_events, std::memory_order_relaxed);
    }
    DrawList(g_game_events, "game_events", 0);
    ImGui::End();
  }

 private:
  static void Queue(Request request) {
    const std::lock_guard lock(g_mutex);
    REXLOG_INFO("HUD mod: queued request {} {} {} {}", int(request.kind), request.event,
                request.value, request.fvalue);
    g_requests.push_back(std::move(request));
  }

  static void DrawList(const std::deque<std::string>& list, const char* id, float height) {
    ImGui::BeginChild(id, ImVec2(0, height), ImGuiChildFlags_Borders);
    {
      const std::lock_guard lock(g_mutex);
      for (const std::string& line : list) {
        ImGui::TextUnformatted(line.c_str());
      }
    }
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) {
      ImGui::SetScrollHereY(1.0f);
    }
    ImGui::EndChild();
  }

  char node_name_[64] = "COMPONENT_TIMERS";
  char property_name_[32] = "scale.x";
  float property_value_ = 1.0f;
  int target_ = int(Target::kTimers);
  int selected_ = 0;
};

}  // namespace

void SetHudState(const HudState& state) {
  const std::lock_guard lock(g_mutex);
  g_state = state;
}

HudState GetHudState() {
  const std::lock_guard lock(g_mutex);
  return g_state;
}

std::vector<Request> TakeRequests() {
  const std::lock_guard lock(g_mutex);
  return std::exchange(g_requests, {});
}

void NoteResult(std::string text) {
  REXLOG_INFO("HUD mod: {}", text);
  const std::lock_guard lock(g_mutex);
  Push(g_results, std::move(text));
}

bool EventLogEnabled() {
  return g_log_events.load(std::memory_order_relaxed) || REXCVAR_GET(fm4_hud_mod_log_events);
}

void NoteGameEvent(uint32_t scene, uint32_t hash) {
  const std::string_view name = UiEventName(hash);
  std::string text = name.empty() ? fmt::format("{:08X} <- {:08X}", scene, hash)
                                  : fmt::format("{:08X} <- {}", scene, name);
  REXLOG_INFO("HUD mod: game sent {}", text);
  const std::lock_guard lock(g_mutex);
  Push(g_game_events, std::move(text));
}

std::unique_ptr<rex::ui::ImGuiDialog> CreateHudModDialog(rex::ui::ImGuiDrawer* drawer) {
  return std::make_unique<HudModDialog>(drawer);
}

}  // namespace fm4_static_recomp::hudmod
