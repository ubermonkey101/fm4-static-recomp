// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "head_motion_debug.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include <fmt/format.h>
#include <imgui.h>
#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/memory.h>
#include <rex/system/kernel_state.h>
#include <rex/ui/imgui_dialog.h>

#include "config/host_config.h"
#include "head_motion.h"

REXCVAR_DEFINE_BOOL(fm4_head_motion_probe, false, "Forza Motorsport 4",
                    "Log the rotation matrices in the cockpit camera and its car twice a second "
                    "(\"Head motion probe\" lines), to find the car's attitude for the horizon");
REXCVAR_DEFINE_STRING(fm4_head_motion_attitude, "", "Forza Motorsport 4",
                      "Where the car's rotation matrix is, for the horizon correction: "
                      "<car|cam>:<offset>:<rows>:<pitch sign>:<roll sign> (src/head_motion.h); "
                      "empty: no horizon correction");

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

// The horizon correction, read by the game thread every frame without the lock.
std::atomic<float> g_horizon{0.0f};
std::atomic<bool> g_horizon_on{false};
// What the summed hook last did, for the window (radians).
std::atomic<float> g_last_car_pitch{0}, g_last_car_roll{0}, g_last_fix_pitch{0}, g_last_fix_roll{0};
std::atomic<bool> g_attitude_seen{false};

// The summed outputs (sub_82345D10's struct, the camera's +0x20): yaw, pitch, roll (radians) of
// the car-space rotation at +0x10 and the camera-space rotation at +0x30.
constexpr uint32_t kCarYpr = 0x10, kCameraYpr = 0x30;
// The camera's car (sub_82378C20 hands the layers *(camera + 0x14)), from the sums' base.
constexpr uint32_t kCameraFromSums = 0x20, kCameraCar = 0x14;

std::string Describe(const Settings& s) {
  std::string text = fmt::format("on={} master={:.2f}", s.enabled, s.master);
  for (int i = 0; i < kSourceCount; ++i) {
    text += fmt::format(" {}={:.2f}({})", SourceName(Source(i)), s.source[i],
                        GroupName(s.source_group[i])[0]);
  }
  for (int g = 0; g < kGroupCount; ++g) {
    const GroupSettings& group = s.group[g];
    text += fmt::format(" {} {:.2f}x slug {:.2f} side/up/fore={:.2f}/{:.2f}/{:.2f}"
                        " yaw/pitch/roll={:.2f}/{:.2f}/{:.2f}",
                        GroupName(Group(g)), group.strength, group.sluggishness,
                        group.translation[0], group.translation[1], group.translation[2],
                        group.rotation[0], group.rotation[1], group.rotation[2]);
  }
  return text + fmt::format(" horizon={:.2f} bumps low/high={:.2f}/{:.2f}", s.horizon,
                            s.bump_low_speed, s.bump_high_speed);
}

bool GuestPointer(uint32_t address) { return address >= 0x40000000 && address < 0xF0000000; }

// Three rows of four floats at `at` that make a rotation (unit, orthogonal).
std::optional<std::array<std::array<float, 3>, 3>> ReadRotation(uint32_t at) {
  std::array<std::array<float, 3>, 3> rows;
  for (uint32_t r = 0; r < 3; ++r) {
    for (uint32_t i = 0; i < 3; ++i) {
      rows[r][i] = LoadF32(at + 16 * r + 4 * i);
      if (!std::isfinite(rows[r][i])) return std::nullopt;
    }
  }
  auto dot = [](const auto& a, const auto& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
  for (int r = 0; r < 3; ++r) {
    if (std::abs(dot(rows[r], rows[r]) - 1.0f) > 0.02f) return std::nullopt;
  }
  if (std::abs(dot(rows[0], rows[1])) > 0.02f || std::abs(dot(rows[0], rows[2])) > 0.02f ||
      std::abs(dot(rows[1], rows[2])) > 0.02f) {
    return std::nullopt;
  }
  return rows;
}

// The probe: every rotation in the camera (0x800 bytes) and its car (0x2000 bytes), twice a
// second, with the summed head rotation. Finds where the car's attitude is.
void Probe(uint32_t sums) {
  static auto last = std::chrono::steady_clock::time_point{};
  const auto now = std::chrono::steady_clock::now();
  if (now - last < std::chrono::milliseconds(500)) {
    return;
  }
  last = now;
  const uint32_t camera = sums - kCameraFromSums;
  const uint32_t car = LoadU32(camera + kCameraCar);
  REXLOG_INFO("Head motion probe: camera {:08X} car {:08X} carYPR {:.4f} {:.4f} {:.4f} "
              "camYPR {:.4f} {:.4f} {:.4f}",
              camera, car, LoadF32(sums + kCarYpr), LoadF32(sums + kCarYpr + 4),
              LoadF32(sums + kCarYpr + 8), LoadF32(sums + kCameraYpr),
              LoadF32(sums + kCameraYpr + 4), LoadF32(sums + kCameraYpr + 8));
  const std::array<std::pair<const char*, uint32_t>, 2> objects{
      std::pair{"cam", camera}, std::pair{"car", GuestPointer(car) ? car : 0u}};
  for (const auto& [name, base] : objects) {
    if (!base) continue;
    const uint32_t size = std::string_view(name) == "cam" ? 0x800 : 0x2000;
    int found = 0;
    for (uint32_t offset = 0; offset + 48 <= size && found < 24; offset += 4) {
      const auto rows = ReadRotation(base + offset);
      if (!rows) continue;
      ++found;
      REXLOG_INFO("Head motion probe: {}+0x{:X} ({:.3f} {:.3f} {:.3f}) ({:.3f} {:.3f} {:.3f}) "
                  "({:.3f} {:.3f} {:.3f})",
                  name, offset, (*rows)[0][0], (*rows)[0][1], (*rows)[0][2], (*rows)[1][0],
                  (*rows)[1][1], (*rows)[1][2], (*rows)[2][0], (*rows)[2][1], (*rows)[2][2]);
      offset += 44;  // the next candidate after this block
    }
  }
}

const std::optional<AttitudeSource>& HorizonSource() {
  static const std::optional<AttitudeSource> source = [] {
    const std::string text = REXCVAR_GET(fm4_head_motion_attitude);
    if (text.empty()) {
      REXLOG_INFO("Head motion: no fm4_head_motion_attitude, so no horizon correction");
      return std::optional<AttitudeSource>{};
    }
    auto parsed = ParseAttitudeSource(text);
    if (parsed) {
      REXLOG_INFO("Head motion: horizon reads the car's attitude at {}", text);
    } else {
      REXLOG_WARN("Head motion: fm4_head_motion_attitude '{}' is not readable", text);
    }
    return parsed;
  }();
  return source;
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
  g_horizon.store(g_settings.horizon, std::memory_order_relaxed);
  g_horizon_on.store(g_settings.enabled && g_settings.horizon > 0, std::memory_order_relaxed);
  REXLOG_INFO("Head motion: applied {}", Describe(g_settings));
}

void OnCameraPhysicsSummed(uint32_t sums) {
  if (sums != g_driver_vector.load(std::memory_order_relaxed)) {
    return;  // another camera
  }
  if (REXCVAR_GET(fm4_head_motion_probe)) {
    Probe(sums);
  }
  if (!g_horizon_on.load(std::memory_order_relaxed)) {
    return;
  }
  const auto& source = HorizonSource();
  if (!source) {
    return;
  }
  const uint32_t camera = sums - kCameraFromSums;
  const uint32_t base = source->from_car ? LoadU32(camera + kCameraCar) : camera;
  if (!GuestPointer(base)) {
    return;
  }
  const auto rows = ReadRotation(base + source->offset);
  if (!rows) {
    return;  // not a rotation (yet): leave the view alone
  }
  const Attitude car = AttitudeFromStoredRows(*source, *rows);
  // The head's own pitch and roll from the layers, in Attitude's signs.
  const Attitude head{
      source->pitch_sign * (LoadF32(sums + kCarYpr + 4) + LoadF32(sums + kCameraYpr + 4)),
      source->roll_sign * (LoadF32(sums + kCarYpr + 8) + LoadF32(sums + kCameraYpr + 8))};
  const Attitude fix = HorizonCorrection(car, head, g_horizon.load(std::memory_order_relaxed));
  StoreF32(sums + kCarYpr + 4, LoadF32(sums + kCarYpr + 4) + source->pitch_sign * fix.pitch);
  StoreF32(sums + kCarYpr + 8, LoadF32(sums + kCarYpr + 8) + source->roll_sign * fix.roll);
  g_last_car_pitch.store(car.pitch, std::memory_order_relaxed);
  g_last_car_roll.store(car.roll, std::memory_order_relaxed);
  g_last_fix_pitch.store(fix.pitch, std::memory_order_relaxed);
  g_last_fix_roll.store(fix.roll, std::memory_order_relaxed);
  if (!g_attitude_seen.exchange(true, std::memory_order_relaxed)) {
    REXLOG_INFO("Head motion: horizon on; car pitch {:.2f} roll {:.2f} deg", car.pitch * 57.2958f,
                car.roll * 57.2958f);
  }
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

  // 1 = the camera file's springs; logarithmic, with a button back to the group's default.
  static void Sluggishness(const char* label, float* value, float reset) {
    ImGui::PushID(label);
    ImGui::SetNextItemWidth(300);
    ImGui::SliderFloat(label, value, kSluggishnessMin, kSluggishnessMax, "%.2f",
                       ImGuiSliderFlags_Logarithmic);
    if (ImGui::IsItemHovered()) {
      ImGui::SetTooltip("How slowly this group follows: 1 = the camera file's springs,\n"
                        "2 = twice as slow, 0.5 = twice as quick. Noise is not affected.");
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("default")) {
      *value = reset;
    }
    ImGui::PopID();
  }

  static void DrawHorizon(Settings& s) {
    ImGui::PushID("horizon");
    ImGui::SetNextItemWidth(300);
    float percent = s.horizon * 100.0f;
    if (ImGui::SliderFloat("Horizon correction", &percent, 0, 100, "%.0f %%")) {
      s.horizon = std::clamp(percent / 100.0f, 0.0f, 1.0f);
    }
    if (ImGui::IsItemHovered()) {
      ImGui::SetTooltip("How much the view levels itself to the horizon (pitch and roll).\n"
                        "100 %% keeps it locked to the horizon.");
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("0")) {
      s.horizon = 0;
    }
    ImGui::PopID();
    if (!HorizonSource()) {
      ImGui::TextColored(ImVec4(1, 0.8f, 0.2f, 1),
                         "Horizon: not calibrated yet (needs fm4_head_motion_attitude).");
    } else if (s.horizon > 0 && g_attitude_seen.load(std::memory_order_relaxed)) {
      constexpr float kDegrees = 57.2958f;
      ImGui::TextDisabled("Car pitch %.1f roll %.1f deg; correcting pitch %.1f roll %.1f deg",
                          g_last_car_pitch.load() * kDegrees, g_last_car_roll.load() * kDegrees,
                          g_last_fix_pitch.load() * kDegrees, g_last_fix_roll.load() * kDegrees);
    }
  }

  // One group: strength, sluggishness, its own movement and rotation axes, the sources it
  // reacts to (each can move to the other group) and, for the brain, the horizon.
  static void DrawGroup(Settings& s, Group group_id, const char* title) {
    static constexpr std::array<const char*, kSourceCount> kLabels{
        "Acceleration", "Braking", "Cornering", "Body roll / pitch", "Surface bumps",
        "Road bumpiness", "High-speed shake", "Wheel slip", "Collisions"};
    static constexpr std::array<const char*, kSourceCount> kTips{
        "Head back and pitch under throttle (Gs_Longitudinal > 0)",
        "Head forward, down and pitch under braking (Gs_Longitudinal < 0)",
        "Sideways slide, roll and yaw in corners (Gs_Lateral)",
        "The car body rolling and pitching on its suspension (SuspensionBias)",
        "Each wheel's bump on the road surface (SurfaceBumpOffset)",
        "Speed-driven road texture from low speed: grows with speed (SpeedMPH noise)",
        "The game's high-speed shake from 100 mph up (SpeedMPH noise)",
        "Wobble when the tyres slide (Slip)",
        "Jolts from hitting walls and cars (Collision)"};
    const bool brain = group_id == Group::kBrain;
    GroupSettings& g = s.group[size_t(group_id)];
    ImGui::PushID(GroupName(group_id));
    ImGui::SeparatorText(title);
    Slider("Strength", &g.strength, 0, 4, "Everything this group does");
    Sluggishness("Sluggishness", &g.sluggishness, Settings{}.group[size_t(group_id)].sluggishness);

    ImGui::TextDisabled("Movement");
    Slider("Side", &g.translation[0], -3, 3, "Sideways head movement (negative turns it round)");
    Slider("Up / down", &g.translation[1], -3, 3, "Vertical head movement");
    Slider("Fore / aft", &g.translation[2], -3, 3, "Forward and back head movement");
    ImGui::TextDisabled("Rotation");
    Slider("Yaw", &g.rotation[0], -3, 3, "Head turning left and right (negative turns it round)");
    Slider("Pitch", &g.rotation[1], -3, 3, "Head nodding");
    Slider("Roll", &g.rotation[2], -3, 3, "Head tilting");
    if (brain) {
      DrawHorizon(s);
    }

    ImGui::TextDisabled("Reacts to");
    bool any = false;
    for (int i = 0; i < kSourceCount; ++i) {
      if (s.source_group[i] != group_id) continue;
      any = true;
      Slider(kLabels[i], &s.source[i], 0, 4, kTips[i]);
      ImGui::SameLine();
      ImGui::PushID(i);
      if (ImGui::SmallButton(brain ? "to muscle" : "to brain")) {
        s.source_group[i] = brain ? Group::kMuscle : Group::kBrain;
      }
      ImGui::PopID();
    }
    if (!any) {
      ImGui::TextDisabled("  (nothing: move a source here from the other group)");
    }
    ImGui::PopID();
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

    DrawGroup(s, Group::kMuscle, "Muscle: large-scale corrections, the head's mass held by the neck");
    DrawGroup(s, Group::kBrain, "Brain: processed corrections, quick and fine");

    ImGui::SeparatorText("Road bumpiness against speed");
    Slider("At 20 mph and below", &s.bump_low_speed, 0, 4,
           "Road bumpiness multiplier at low speed");
    Slider("At 140 mph and above", &s.bump_high_speed, 0, 4,
           "Road bumpiness multiplier at high speed; blended in between");

    ImGui::Separator();
    if (ImGui::Button("Save")) {
      Save();
    }
    ImGui::SameLine();
    if (ImGui::Button("Defaults")) {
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
