// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "head_motion_debug.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include <fmt/format.h>
#include <imgui.h>
#include <rex/logging.h>
#include <rex/memory.h>
#include <rex/system/kernel_state.h>
#include <rex/ui/imgui_dialog.h>

#include "config/host_config.h"
#include "head_motion.h"

namespace fm4_static_recomp::headmotion {
namespace {

// The loader's section table: FollowCam, FollowCam2, DriverCam, Hood, BumperHigh, ...
constexpr uint32_t kDriverCamSection = 2;
constexpr uint32_t kLayerSize = 0x110;
constexpr uint32_t kMaxLayers = 256;

namespace offset {
constexpr uint32_t kEnabled = 0x40, kInput = 0x44, kNoise = 0x48, kOutput = 0x4C;
constexpr uint32_t kClampMin = 0x54, kClampMax = 0x58, kMapping = 0xA8, kCurveIn = 0xAC;
constexpr uint32_t kCurveOut = 0xC0, kParam = 0xE0, kSprung = 0xF8, kSpringK = 0xFC;
}  // namespace offset

uint8_t* Guest(uint32_t address) {
  return rex::system::kernel_state()->memory()->virtual_membase() + address;
}
uint32_t LoadU32(uint32_t address) {
  uint32_t word;
  std::memcpy(&word, Guest(address), sizeof(word));
  return std::byteswap(word);
}
float LoadF32(uint32_t address) { return std::bit_cast<float>(LoadU32(address)); }
void StoreF32(uint32_t address, float value) {
  const uint32_t word = std::byteswap(std::bit_cast<uint32_t>(value));
  std::memcpy(Guest(address), &word, sizeof(word));
}

Layer ReadLayer(uint32_t at) {
  Layer layer;
  layer.enabled = *Guest(at + offset::kEnabled) != 0;
  layer.input = LoadU32(at + offset::kInput);
  layer.noise = LoadU32(at + offset::kNoise);
  layer.output = LoadU32(at + offset::kOutput);
  layer.clamp_min = LoadF32(at + offset::kClampMin);
  layer.clamp_max = LoadF32(at + offset::kClampMax);
  layer.mapping = LoadU32(at + offset::kMapping);
  for (uint32_t i = 0; i < 5; ++i) {
    layer.curve_in[i] = LoadF32(at + offset::kCurveIn + 4 * i);
    layer.curve_out[i] = LoadF32(at + offset::kCurveOut + 4 * i);
  }
  for (uint32_t i = 0; i < 4; ++i) {
    layer.param[i] = LoadF32(at + offset::kParam + 4 * i);
  }
  layer.sprung = *Guest(at + offset::kSprung) != 0;
  layer.spring_k = LoadF32(at + offset::kSpringK);
  return layer;
}

// Writes only what Apply may change: param, the curve's outputs and the spring.
void WriteLayer(uint32_t at, const Layer& layer) {
  for (uint32_t i = 0; i < 5; ++i) {
    StoreF32(at + offset::kCurveOut + 4 * i, layer.curve_out[i]);
  }
  for (uint32_t i = 0; i < 4; ++i) {
    StoreF32(at + offset::kParam + 4 * i, layer.param[i]);
  }
  StoreF32(at + offset::kSpringK, layer.spring_k);
}

std::mutex g_mutex;
Settings g_settings;                  // what the window set
uint64_t g_settings_version = 1;
std::filesystem::path g_settings_path;
std::vector<Layer> g_file;            // the layers as the game parsed them
std::vector<Layer> g_applied;         // as last written
uint32_t g_begin = 0;                 // where they were
std::string g_file_name;

std::atomic<uint32_t> g_driver_vector{0};
std::atomic<bool> g_parsed{false};
thread_local uint32_t t_section = ~0u;

std::string Describe(const Settings& s) {
  std::string text = fmt::format("on={} master={:.2f}", s.enabled, s.master);
  for (int i = 0; i < kSourceCount; ++i) {
    text += fmt::format(" {}={:.2f}", SourceName(Source(i)), s.source[i]);
  }
  return text + fmt::format(" side/up/fore={:.2f}/{:.2f}/{:.2f} yaw/pitch/roll={:.2f}/{:.2f}/{:.2f} "
                            "response={:.2f} bumps low/high={:.2f}/{:.2f}",
                            s.translation[0], s.translation[1], s.translation[2], s.rotation[0],
                            s.rotation[1], s.rotation[2], s.response, s.bump_low_speed,
                            s.bump_high_speed);
}

}  // namespace

void SetSettingsPath(const std::filesystem::path& path) {
  const std::lock_guard lock(g_mutex);
  g_settings_path = path;
  const auto text = config::ReadFile(path);
  if (!text) {
    REXLOG_INFO("Head motion: no saved intensities at {}, all 1", path.string());
    return;
  }
  if (const auto parsed = Parse(*text)) {
    g_settings = *parsed;
    ++g_settings_version;
    REXLOG_INFO("Head motion: loaded {}: {}", path.string(), Describe(g_settings));
  } else {
    REXLOG_WARN("Head motion: nothing readable in {}, all 1", path.string());
  }
}

void NoteCameraPhysicsFile(uint32_t path_address) {
  const char* const path = reinterpret_cast<const char*>(Guest(path_address));
  const std::lock_guard lock(g_mutex);
  g_file_name.assign(path, strnlen(path, 128));
  REXLOG_INFO("Head motion: the game loads {}", g_file_name);
}

void NoteCameraPhysicsSection(uint32_t layer_vector, uint32_t section) {
  t_section = section;
  if (section == kDriverCamSection) {
    g_driver_vector.store(layer_vector, std::memory_order_relaxed);
  }
}

void NoteCameraPhysicsSectionDone() {
  if (t_section == kDriverCamSection) {
    g_parsed.store(true, std::memory_order_release);
  }
  t_section = ~0u;
}

void Tick() {
  const uint32_t vector = g_driver_vector.load(std::memory_order_relaxed);
  if (!vector) {
    return;
  }
  static uint64_t applied_version = 0;
  const std::lock_guard lock(g_mutex);
  if (g_parsed.exchange(false, std::memory_order_acquire)) {
    const uint32_t begin = LoadU32(vector);
    const uint32_t end = LoadU32(vector + 4);
    const uint32_t bytes = end - begin;
    if (!begin || end < begin || bytes % kLayerSize || bytes / kLayerSize > kMaxLayers) {
      REXLOG_WARN("Head motion: DriverCam's layers look wrong ({:08X}..{:08X}); left alone",
                  begin, end);
      g_file.clear();
      g_applied.clear();
      g_begin = 0;
      return;
    }
    g_begin = begin;
    g_file.clear();
    for (uint32_t at = begin; at < end; at += kLayerSize) {
      g_file.push_back(ReadLayer(at));
    }
    g_applied = g_file;
    applied_version = 0;
    REXLOG_INFO("Head motion: DriverCam has {} layers at {:08X} ({})", g_file.size(), begin,
                g_file_name);
    for (size_t i = 0; i < g_file.size(); ++i) {
      const Layer& l = g_file[i];
      REXLOG_INFO("Head motion:   {:2} {:14} {:28} {:22} {:10} param {:.4g} {:.4g} {:.4g}{}", i,
                  SourceName(Classify(l)), InputName(l.input), OutputName(l.output),
                  NoiseName(l.noise), l.param[0], l.param[1], l.param[2],
                  l.enabled ? "" : " (disabled)");
    }
  }
  if (!g_begin || applied_version == g_settings_version) {
    return;
  }
  for (size_t i = 0; i < g_file.size(); ++i) {
    g_applied[i] = Apply(g_file[i], g_settings);
    WriteLayer(g_begin + uint32_t(i) * kLayerSize, g_applied[i]);
  }
  applied_version = g_settings_version;
  REXLOG_INFO("Head motion: applied {}", Describe(g_settings));
}

namespace {

class HeadMotionDialog final : public rex::ui::ImGuiDialog {
 public:
  explicit HeadMotionDialog(rex::ui::ImGuiDrawer* drawer) : ImGuiDialog(drawer) {
    const std::lock_guard lock(g_mutex);
    settings_ = g_settings;
    REXLOG_INFO("Head motion window opened");
  }
  ~HeadMotionDialog() override { REXLOG_INFO("Head motion window closed"); }

 protected:
  void OnDraw(ImGuiIO& io) override {
    (void)io;
    ImGui::SetNextWindowSize(ImVec2(560, 820), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(40, 40), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Head motion (\\ key)")) {
      ImGui::End();
      return;
    }
    const Settings before = settings_;
    DrawControls();
    if (!(settings_ == before)) {
      const std::lock_guard lock(g_mutex);
      g_settings = settings_;
      ++g_settings_version;
    }
    DrawLayers();
    ImGui::End();
  }

 private:
  // A multiplier slider with a button back to 1.
  static bool Slider(const char* label, float* value, float low, float high, const char* tip,
                     float reset = 1.0f) {
    ImGui::PushID(label);
    ImGui::SetNextItemWidth(300);
    bool changed = ImGui::SliderFloat(label, value, low, high, "%.2f");
    if (tip && ImGui::IsItemHovered()) {
      ImGui::SetTooltip("%s", tip);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton(reset == 1.0f ? "1" : "reset")) {
      *value = reset;
      changed = true;
    }
    ImGui::PopID();
    return changed;
  }

  void DrawControls() {
    Settings& s = settings_;
    ImGui::Checkbox("Head motion on (off: the camera file's values)", &s.enabled);
    {
      const std::lock_guard lock(g_mutex);
      if (g_file.empty()) {
        ImGui::TextColored(ImVec4(1, 0.8f, 0.2f, 1),
                           "No cockpit layers yet: they appear when the game loads its camera file.");
      } else {
        ImGui::TextDisabled("%zu cockpit layers from %s", g_file.size(), g_file_name.c_str());
      }
    }
    ImGui::TextDisabled("1 = the camera file's value (the installed preset). Changes apply live.");

    ImGui::SeparatorText("Overall");
    Slider("Master", &s.master, 0, 3, "Every head motion layer below at once");
    ImGui::PushID("response");
    ImGui::SetNextItemWidth(300);
    ImGui::SliderFloat("Response", &s.response, kResponseMin, kResponseMax, "%.2f",
                       ImGuiSliderFlags_Logarithmic);
    if (ImGui::IsItemHovered()) {
      ImGui::SetTooltip("Spring stiffness of the G-force and body layers: higher snaps faster,\n"
                        "lower floats and lags more");
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("1")) s.response = 1;
    ImGui::PopID();

    ImGui::SeparatorText("What the head reacts to");
    constexpr std::array<const char*, kSourceCount> kLabels{
        "Acceleration", "Braking", "Cornering", "Body roll / pitch", "Surface bumps",
        "Road bumpiness", "High-speed shake", "Wheel slip", "Collisions"};
    constexpr std::array<const char*, kSourceCount> kTips{
        "Head back and pitch under throttle (Gs_Longitudinal > 0)",
        "Head forward, down and pitch under braking (Gs_Longitudinal < 0)",
        "Sideways slide, roll and yaw in corners (Gs_Lateral)",
        "The car body rolling and pitching on its suspension (SuspensionBias)",
        "Each wheel's bump on the road surface (SurfaceBumpOffset)",
        "Speed-driven road texture from low speed: grows with speed (SpeedMPH noise)",
        "The game's high-speed shake from 100 mph up (SpeedMPH noise)",
        "Wobble when the tyres slide (Slip)",
        "Jolts from hitting walls and cars (Collision)"};
    for (int i = 0; i < kSourceCount; ++i) {
      Slider(kLabels[i], &s.source[i], 0, 4, kTips[i]);
    }

    ImGui::SeparatorText("Road bumpiness against speed");
    Slider("At 20 mph and below", &s.bump_low_speed, 0, 4,
           "Road bumpiness multiplier at low speed");
    Slider("At 140 mph and above", &s.bump_high_speed, 0, 4,
           "Road bumpiness multiplier at high speed; blended in between");

    ImGui::SeparatorText("Movement axes (negative turns a direction round)");
    Slider("Side", &s.translation[0], -3, 3, "Sideways head movement, all sources");
    Slider("Up / down", &s.translation[1], -3, 3, "Vertical head movement, all sources");
    Slider("Fore / aft", &s.translation[2], -3, 3, "Forward and back head movement, all sources");
    ImGui::SeparatorText("Rotation axes (negative turns a direction round)");
    Slider("Yaw", &s.rotation[0], -3, 3, "Head turning left and right, all sources");
    Slider("Pitch", &s.rotation[1], -3, 3, "Head nodding, all sources");
    Slider("Roll", &s.rotation[2], -3, 3, "Head tilting, all sources");

    ImGui::Separator();
    if (ImGui::Button("Save")) {
      Save();
    }
    ImGui::SameLine();
    if (ImGui::Button("All to 1")) {
      const bool enabled = s.enabled;
      s = Settings{};
      s.enabled = enabled;
    }
    ImGui::SameLine();
    if (ImGui::Button("Load saved")) {
      Load();
    }
    if (!status_.empty()) {
      ImGui::SameLine();
      ImGui::TextUnformatted(status_.c_str());
    }
  }

  void Save() {
    std::filesystem::path path;
    {
      const std::lock_guard lock(g_mutex);
      path = g_settings_path;
    }
    if (path.empty()) {
      status_ = "No settings folder";
      return;
    }
    const bool saved = config::WriteAtomically(path, Serialize(settings_));
    status_ = saved ? "Saved" : "Save failed";
    if (saved) {
      REXLOG_INFO("Head motion: saved {}: {}", path.string(), Describe(settings_));
    } else {
      REXLOG_ERROR("Head motion: could not save {}", path.string());
    }
  }

  void Load() {
    std::filesystem::path path;
    {
      const std::lock_guard lock(g_mutex);
      path = g_settings_path;
    }
    const auto text = config::ReadFile(path);
    const auto parsed = text ? Parse(*text) : std::nullopt;
    if (parsed) {
      settings_ = *parsed;
      status_ = "Loaded";
      REXLOG_INFO("Head motion: reloaded {}", path.string());
    } else {
      status_ = "Nothing saved";
    }
  }

  static void DrawLayers() {
    if (!ImGui::CollapsingHeader("Cockpit layers (file -> now)")) {
      return;
    }
    const std::lock_guard lock(g_mutex);
    if (ImGui::BeginTable("layers", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
      ImGui::TableSetupColumn("#");
      ImGui::TableSetupColumn("Group");
      ImGui::TableSetupColumn("Input");
      ImGui::TableSetupColumn("Output");
      ImGui::TableSetupColumn("Param x y z (file -> now)");
      ImGui::TableHeadersRow();
      for (size_t i = 0; i < g_file.size(); ++i) {
        const Layer& f = g_file[i];
        const Layer& a = g_applied[i];
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::Text("%zu", i);
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(SourceName(Classify(f)));
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(InputName(f.input));
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(OutputName(f.output));
        ImGui::TableNextColumn();
        ImGui::Text("%.3g %.3g %.3g -> %.3g %.3g %.3g", f.param[0], f.param[1], f.param[2],
                    a.param[0], a.param[1], a.param[2]);
      }
      ImGui::EndTable();
    }
  }

  Settings settings_;
  std::string status_;
};

}  // namespace

std::unique_ptr<rex::ui::ImGuiDialog> CreateHeadMotionDialog(rex::ui::ImGuiDrawer* drawer) {
  return std::make_unique<HeadMotionDialog>(drawer);
}

}  // namespace fm4_static_recomp::headmotion
