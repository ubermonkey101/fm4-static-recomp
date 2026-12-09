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
#include <rex/system/xmemory.h>
#include <rex/ui/imgui_dialog.h>

#include "config/host_config.h"
#include "head_motion.h"

namespace fm4_static_recomp::headmotion {
namespace {

// The loader's section table: FollowCam, FollowCam2, DriverCam, Hood, BumperHigh (View's order).
constexpr uint32_t kLayerSize = 0x110;
constexpr uint32_t kMaxLayers = 256;

namespace offset {
constexpr uint32_t kEnabled = 0x40, kInput = 0x44, kNoise = 0x48, kOutput = 0x4C;
constexpr uint32_t kClampMin = 0x54, kClampMax = 0x58, kMapping = 0xA8, kCurveIn = 0xAC;
constexpr uint32_t kCurveOut = 0xC0, kParam = 0xE0, kSprung = 0xF8, kSpringK = 0xFC;
constexpr uint32_t kSpringD = 0x100;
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
  layer.spring_d = LoadF32(at + offset::kSpringD);
  return layer;
}

// Writes only what Apply may change: param, the curve's outputs and the spring (the soft
// suspension springs layers the file has without one).
void WriteLayer(uint32_t at, const Layer& layer) {
  for (uint32_t i = 0; i < 5; ++i) {
    StoreF32(at + offset::kCurveOut + 4 * i, layer.curve_out[i]);
  }
  for (uint32_t i = 0; i < 4; ++i) {
    StoreF32(at + offset::kParam + 4 * i, layer.param[i]);
  }
  StoreF32(at + offset::kSpringK, layer.spring_k);
  StoreF32(at + offset::kSpringD, layer.spring_d);
  *Guest(at + offset::kSprung) = layer.sprung ? 1 : 0;
  // The evaluator skips a disabled layer (sub_82345D10: lbz +0x40); off disables the tuned file's
  // own layers.
  *Guest(at + offset::kEnabled) = layer.enabled ? 1 : 0;
}

std::mutex g_mutex;
ViewSettings g_settings = DefaultViewSettings();  // what the window set, per view
bool g_global_enabled = true;                     // the window's switch for every view
uint64_t g_settings_version = 1;
uint64_t g_saved_version = 1;                     // what the settings file holds
std::chrono::steady_clock::time_point g_changed;  // the window's last change
std::filesystem::path g_settings_path;
std::string g_file_name;
// The game's own camera layers (the camera file the installer kept, and the one without effects),
// written back when a view is off.
VanillaLayers g_vanilla_main, g_vanilla_sans;
bool g_vanilla_logged = false;

// Each view's layers: as the game parsed them, as last written, and where they are.
struct ViewLayers {
  std::vector<Layer> file;
  std::vector<Layer> applied;
  uint32_t begin = 0;
};
std::array<ViewLayers, kViewCount> g_layers;  // under g_mutex

// Each view's camera layer vector (the camera + 0x20), and whether it was just parsed.
std::array<std::atomic<uint32_t>, kViewCount> g_vectors{};
std::array<std::atomic<bool>, kViewCount> g_parsed{};
thread_local uint32_t t_section = ~0u;

// Per view, for the game thread every frame without the lock: the horizon correction and the
// muscles' sluggishness it follows.
std::array<std::atomic<float>, kViewCount> g_horizon{};
std::array<std::atomic<float>, kViewCount> g_muscle_sluggishness{};
// What the summed hook last did, per view, for the window (radians).
struct HorizonShown {
  std::atomic<bool> car_found{false};
  std::atomic<float> car_pitch{0}, car_roll{0}, fix_pitch{0}, fix_roll{0};
};
std::array<HorizonShown, kViewCount> g_shown;

// The car being driven: its suspension softness (read about twice a second on the game thread),
// what the window shows of it, and a version the tick re-applies the layers on.
struct CarShown {
  std::atomic<bool> valid{false};
  std::atomic<float> softness{0}, ride_hz{0}, mass{0}, spring_front{0}, spring_rear{0};
};
CarShown g_car;
std::atomic<uint64_t> g_softness_version{0};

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
    text += fmt::format(" {} {:.2f}x slug {:.2f} side/up/fore/aft={:.2f}/{:.2f}/{:.2f}/{:.2f}"
                        " yaw/pitch/roll={:.2f}/{:.2f}/{:.2f}",
                        GroupName(Group(g)), group.strength, group.sluggishness,
                        group.translation[0], group.translation[1], group.translation[2],
                        group.translation[3],
                        group.rotation[0], group.rotation[1], group.rotation[2]);
  }
  return text + fmt::format(" horizon={:.2f} suspension={:.2f} bumps low/high={:.2f}/{:.2f}",
                            s.horizon, s.suspension, s.bump_low_speed, s.bump_high_speed);
}

// The virtual heaps (objects live from 0x2xxxxxxx up) and the executable's image; the physical
// mirrors above 0xA0000000 map differently and are left out. Readable() checks the pages.
bool GuestPointer(uint32_t address) { return address >= 0x00010000 && address < 0xA0000000; }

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

// Whether the guest can read [address, address + size): a stray pointer must not be followed into
// memory that is not there. Only committed, readable pages count: a reserved page in a heap is not
// mapped, and reading it faults (the range-access query reports reserved pages as readable).
bool Readable(uint32_t address, uint32_t size) {
  if (!GuestPointer(address) || address % 4 || size == 0) {
    return false;
  }
  auto* const memory = rex::system::kernel_state()->memory();
  auto* const heap = memory->LookupHeap(address);
  if (!heap) {
    return false;
  }
  const uint64_t end = uint64_t(address) + size;
  if (end > uint64_t(heap->heap_base()) + heap->heap_size()) {
    return false;
  }
  uint64_t at = address & ~uint64_t(heap->page_size() - 1);
  while (at < end) {
    rex::memory::HeapAllocationInfo info{};
    if (!heap->QueryRegionInfo(uint32_t(at), &info) ||
        !(info.state & rex::memory::kMemoryAllocationCommit) ||
        !(info.protect & rex::memory::kMemoryProtectRead) || info.region_size == 0) {
      return false;
    }
    const uint64_t region_end = uint64_t(info.base_address) + info.region_size;
    if (region_end <= at) {
      return false;
    }
    at = region_end;
  }
  return true;
}

// The view a section index or a camera's layer vector belongs to.
std::optional<int> ViewOfVector(uint32_t vector) {
  for (int v = 0; v < kViewCount; ++v) {
    if (vector && g_vectors[v].load(std::memory_order_relaxed) == vector) return v;
  }
  return std::nullopt;
}

// Takes in a view's layers after a parse (under g_mutex).
void CaptureLayers(int view, uint32_t vector) {
  ViewLayers& layers = g_layers[view];
  const uint32_t begin = LoadU32(vector);
  const uint32_t end = LoadU32(vector + 4);
  const uint32_t bytes = end - begin;
  const char* const name = ViewLabel(View(view));
  if (!begin || end < begin || bytes % kLayerSize || bytes / kLayerSize > kMaxLayers) {
    REXLOG_WARN("Head motion: {} layers look wrong ({:08X}..{:08X}); left alone", name, begin, end);
    layers = {};
    return;
  }
  layers.begin = begin;
  layers.file.clear();
  for (uint32_t at = begin; at < end; at += kLayerSize) {
    layers.file.push_back(ReadLayer(at));
  }
  layers.applied = layers.file;
  REXLOG_INFO("Head motion: {} has {} layers at {:08X} ({})", name, layers.file.size(), begin,
              g_file_name);
  for (size_t i = 0; i < layers.file.size(); ++i) {
    const Layer& l = layers.file[i];
    REXLOG_INFO("Head motion:   {} {:2} {:14} {:28} {:22} {:10} param {:.4g} {:.4g} {:.4g}{}",
                ViewKey(View(view)), i, SourceName(Classify(l)), InputName(l.input),
                OutputName(l.output), NoiseName(l.noise), l.param[0], l.param[1], l.param[2],
                l.enabled ? "" : " (disabled)");
  }
}

}  // namespace

void SetSettingsPath(const std::filesystem::path& path) {
  const std::lock_guard lock(g_mutex);
  g_settings_path = path;
  const auto text = config::ReadFile(path);
  if (!text) {
    REXLOG_INFO("Head motion: no saved settings at {}; the mod's defaults", path.string());
    return;
  }
  g_global_enabled = ParseGlobalEnabled(*text);
  if (const auto parsed = ParseViews(*text)) {
    g_settings = *parsed;
    ++g_settings_version;
    g_saved_version = g_settings_version;
    for (int v = 0; v < kViewCount; ++v) {
      REXLOG_INFO("Head motion: loaded {} {}: {}", path.string(), ViewKey(View(v)),
                  Describe(g_settings[v]));
    }
  } else {
    REXLOG_WARN("Head motion: nothing readable in {}; the mod's defaults", path.string());
  }
}

void SetGameFolder(const std::filesystem::path& game) {
  const auto camera = game / "Media" / "Camera";
  // The installer keeps the game's own beside the tuned file; without it, the file is the game's.
  auto main = config::ReadFile(camera / "CameraPhysics.xml.head-motion-original");
  const bool kept = main.has_value();
  if (!main) main = config::ReadFile(camera / "CameraPhysics.xml");
  const auto sans = config::ReadFile(camera / "CameraPhysicsSansEffects.xml");
  const std::lock_guard lock(g_mutex);
  if (main) g_vanilla_main = ParseCameraPhysics(*main);
  if (sans) g_vanilla_sans = ParseCameraPhysics(*sans);
  REXLOG_INFO("Head motion: the game's own camera layers from {} ({}): {} {} {} {} {} layers",
              kept ? "CameraPhysics.xml.head-motion-original" : "CameraPhysics.xml",
              main ? "read" : "missing", g_vanilla_main[0].size(), g_vanilla_main[1].size(),
              g_vanilla_main[2].size(), g_vanilla_main[3].size(), g_vanilla_main[4].size());
}

void NoteCameraPhysicsFile(uint32_t path_address) {
  const char* const path = reinterpret_cast<const char*>(Guest(path_address));
  const std::lock_guard lock(g_mutex);
  g_file_name.assign(path, strnlen(path, 128));
  REXLOG_INFO("Head motion: the game loads {}", g_file_name);
}

void NoteCameraPhysicsSection(uint32_t layer_vector, uint32_t section) {
  t_section = section;
  if (section < uint32_t(kViewCount)) {
    g_vectors[section].store(layer_vector, std::memory_order_relaxed);
  }
}

void NoteCameraPhysicsSectionDone() {
  if (t_section < uint32_t(kViewCount)) {
    g_parsed[t_section].store(true, std::memory_order_release);
  }
  t_section = ~0u;
}

void Tick() {
  static uint64_t applied_version = 0;
  static uint64_t applied_softness = 0;
  const uint64_t softness_version = g_softness_version.load(std::memory_order_acquire);
  const std::lock_guard lock(g_mutex);
  bool captured = false;
  for (int v = 0; v < kViewCount; ++v) {
    const uint32_t vector = g_vectors[v].load(std::memory_order_relaxed);
    if (vector && g_parsed[v].exchange(false, std::memory_order_acquire)) {
      CaptureLayers(v, vector);
      captured = true;
    }
  }
  // Saved a second after the window's last change.
  if (g_saved_version != g_settings_version && !g_settings_path.empty() &&
      std::chrono::steady_clock::now() - g_changed > std::chrono::seconds(1)) {
    if (config::WriteAtomically(g_settings_path,
                                SerializeGlobalEnabled(g_global_enabled) + SerializeViews(g_settings))) {
      g_saved_version = g_settings_version;
      REXLOG_INFO("Head motion: saved {} (all {})", g_settings_path.string(),
                  g_global_enabled ? "on" : "off");
      for (int v = 0; v < kViewCount; ++v) {
        REXLOG_INFO("Head motion: saved {}: {}", ViewKey(View(v)), Describe(g_settings[v]));
      }
    } else {
      g_saved_version = g_settings_version;  // not again every tick
      REXLOG_ERROR("Head motion: could not save {}", g_settings_path.string());
    }
  }
  if (!captured && applied_version == g_settings_version && applied_softness == softness_version) {
    return;
  }
  applied_softness = softness_version;
  const float softness =
      g_car.valid.load(std::memory_order_relaxed) ? g_car.softness.load(std::memory_order_relaxed) : 0;
  const bool sans = g_file_name.find("SansEffects") != std::string::npos;
  const VanillaLayers& vanilla = sans ? g_vanilla_sans : g_vanilla_main;
  for (int v = 0; v < kViewCount; ++v) {
    ViewLayers& layers = g_layers[v];
    const Settings& s = g_settings[v];
    const bool on = g_global_enabled && s.enabled;
    if (!on && vanilla[v].empty() && !layers.file.empty() && !g_vanilla_logged) {
      g_vanilla_logged = true;
      REXLOG_WARN("Head motion: the game's own {} layers were not read; off keeps the camera "
                  "file's", ViewKey(View(v)));
    }
    for (size_t i = 0; i < layers.file.size(); ++i) {
      if (on) {
        layers.applied[i] = Apply(layers.file[i], s, BrainFilterFactor(softness, s.suspension));
      } else if (vanilla[v].empty()) {
        layers.applied[i] = layers.file[i];
      } else {
        layers.applied[i] = Vanilla(layers.file[i], i < vanilla[v].size() ? &vanilla[v][i] : nullptr);
      }
      WriteLayer(layers.begin + uint32_t(i) * kLayerSize, layers.applied[i]);
    }
    g_horizon[v].store(on ? s.horizon : 0.0f, std::memory_order_relaxed);
    g_muscle_sluggishness[v].store(s.group[size_t(Group::kMuscle)].sluggishness,
                                   std::memory_order_relaxed);
  }
  if (applied_version != g_settings_version) {
    REXLOG_INFO("Head motion: applied (all {})", g_global_enabled ? "on" : "off");
    for (int v = 0; v < kViewCount; ++v) {
      REXLOG_INFO("Head motion: applied {}: {}", ViewKey(View(v)), Describe(g_settings[v]));
    }
  }
  applied_version = g_settings_version;
}

namespace {

// The car body behind a camera (Rev 1), read straight from the game's own code: the camera's +0x14
// is its target, whose +0x2D2C is the car; the car's local-to-world transform (vtable +0x414,
// sub_82309970 through sub_823099C8) works on the body at car - 0x950: the position at +0x00, then
// rows right (+0x10), up (+0x20) and forward (+0x30), four floats each (forward: the cockpit
// camera's eye to its look-at point; right: the left-hand-drive seat sits at -x).
constexpr uint32_t kTargetCar = 0x2D2C;
constexpr uint32_t kCarBody = 0x950;
constexpr uint32_t kBodyRows = 0x10;
// How the head's summed pitch and roll turn the view (measured in the game: +20 degrees of
// pitch looks down, +20 of roll lifts the right side): the opposite of Attitude's nose up and
// right side down.
constexpr float kPitchSign = -1, kRollSign = -1;

// The car body behind a camera, if the chain reads.
std::optional<uint32_t> CarBody(uint32_t camera) {
  if (!Readable(camera + kCameraCar, 4)) return std::nullopt;
  const uint32_t target = LoadU32(camera + kCameraCar);
  if (!Readable(target + kTargetCar, 4)) return std::nullopt;
  const uint32_t car = LoadU32(target + kTargetCar);
  if (car < kCarBody) return std::nullopt;
  return car - kCarBody;
}

// The car's attitude, if the chain from the camera reads.
std::optional<Attitude> CarAttitude(uint32_t camera) {
  const auto body = CarBody(camera);
  if (!body) return std::nullopt;
  const uint32_t rows_at = *body + kBodyRows;
  if (!Readable(rows_at, 48)) return std::nullopt;
  const auto rows = ReadRotation(rows_at);
  if (!rows) return std::nullopt;
  return AttitudeFromRows((*rows)[0], (*rows)[1], (*rows)[2]);
}

// The car's suspension in its body (Rev 1; found against the game database's stock values for
// the Abarth 500): the mass (the database's CurbWeight) at +0xD0, the front weight share at
// +0x15B8, and four wheel blocks 0x420 apart (front left, front right, rear left, rear right)
// holding the spring rate at +0x1B5C and the bump damping at +0x1B60, both times the mass, so
// tuning and upgrades count.
constexpr uint32_t kBodyMass = 0xD0, kBodyFrontShare = 0x15B8;
constexpr uint32_t kWheelSpring = 0x1B5C, kWheelBump = 0x1B60, kWheelStride = 0x420;

std::optional<CarSuspension> ReadSuspension(uint32_t camera) {
  const auto body = CarBody(camera);
  if (!body || !Readable(*body, kWheelSpring + 4 * kWheelStride)) return std::nullopt;
  CarSuspension car;
  car.mass = LoadF32(*body + kBodyMass);
  car.front_share = LoadF32(*body + kBodyFrontShare);
  for (int axle = 0; axle < 2; ++axle) {
    for (int side = 0; side < 2; ++side) {
      const uint32_t wheel = *body + uint32_t(axle * 2 + side) * kWheelStride;
      car.spring[axle] += LoadF32(wheel + kWheelSpring) / 2;
      car.bump[axle] += LoadF32(wheel + kWheelBump) / 2;
    }
  }
  return car;
}

// About twice a second: the car's softness, for the window and the brain's filter; a change the
// tick should apply bumps g_softness_version.
void ReadCarSoftness(uint32_t camera) {
  static auto last = std::chrono::steady_clock::time_point{};
  static float applied = -1;
  const auto now = std::chrono::steady_clock::now();
  if (now - last < std::chrono::milliseconds(500)) return;
  last = now;
  const auto car = ReadSuspension(camera);
  const auto softness = car ? CarSoftness(*car) : std::nullopt;
  const bool valid = softness.has_value();
  if (valid != g_car.valid.load(std::memory_order_relaxed) ||
      (valid && std::abs(softness->value - applied) > 0.01f)) {
    if (valid) {
      REXLOG_INFO("Head motion: car softness {:.0f} % (ride ~{:.2f} Hz; springs {:.1f} / {:.1f}, "
                  "bump {:.2f} / {:.2f}, mass {:.0f} kg, front {:.0f} %)",
                  softness->value * 100, softness->ride_hz, car->spring[0] / car->mass,
                  car->spring[1] / car->mass, car->bump[0] / car->mass, car->bump[1] / car->mass,
                  car->mass * 100, car->front_share * 100);
      applied = softness->value;
    } else {
      REXLOG_INFO("Head motion: no car suspension to read; the brain is not filtered");
      applied = -1;
    }
    g_car.valid.store(valid, std::memory_order_relaxed);
    if (valid) {
      g_car.softness.store(softness->value, std::memory_order_relaxed);
      g_car.ride_hz.store(softness->ride_hz, std::memory_order_relaxed);
      g_car.mass.store(car->mass * 100, std::memory_order_relaxed);
      g_car.spring_front.store(car->spring[0] / car->mass, std::memory_order_relaxed);
      g_car.spring_rear.store(car->spring[1] / car->mass, std::memory_order_relaxed);
    }
    g_softness_version.fetch_add(1, std::memory_order_release);
  }
}

// A view's horizon state, on the game thread.
struct HorizonState {
  Attitude smoothed;  // the correction as it follows
  std::chrono::steady_clock::time_point last_frame;
  bool car_logged = false;
  bool missing_logged = false;
};

}  // namespace

void OnCameraPhysicsSummed(uint32_t sums) {
  const auto found = ViewOfVector(sums);
  if (!found) {
    return;  // a camera without head motion layers
  }
  const int view = *found;
  static std::array<HorizonState, kViewCount> states;
  HorizonState& h = states[view];
  HorizonShown& shown = g_shown[view];
  const auto now = std::chrono::steady_clock::now();
  const float seconds = std::min(0.1f, std::chrono::duration<float>(now - h.last_frame).count());
  h.last_frame = now;
  ReadCarSoftness(sums - kCameraFromSums);

  const float amount = g_horizon[view].load(std::memory_order_relaxed);
  if (amount <= 0 && std::abs(h.smoothed.pitch) < 1e-6f && std::abs(h.smoothed.roll) < 1e-6f) {
    return;  // no horizon correction for this view
  }
  const auto car = CarAttitude(sums - kCameraFromSums);
  shown.car_found.store(car.has_value(), std::memory_order_relaxed);
  if (!car) {
    if (!h.missing_logged) {
      h.missing_logged = true;
      REXLOG_WARN("Head motion: the {} camera's car body does not read; no horizon correction",
                  ViewKey(View(view)));
    }
    h.smoothed = {};
    return;
  }
  if (!h.car_logged) {
    h.car_logged = true;
    REXLOG_INFO("Head motion: the {} camera's car body reads; pitch {:.2f} roll {:.2f} deg",
                ViewKey(View(view)), car->pitch * 57.2958f, car->roll * 57.2958f);
  }
  const float pitch = LoadF32(sums + kCarYpr + 4) + LoadF32(sums + kCameraYpr + 4);
  const float roll = LoadF32(sums + kCarYpr + 8) + LoadF32(sums + kCameraYpr + 8);
  // The head's own pitch and roll from the layers, in Attitude's signs.
  const Attitude head{kPitchSign * pitch, kRollSign * roll};
  const Attitude target = HorizonCorrection(*car, head, amount);
  // The neck follows: the muscles' sluggishness.
  const float follow =
      HorizonFollow(seconds, g_muscle_sluggishness[view].load(std::memory_order_relaxed));
  h.smoothed.pitch += (target.pitch - h.smoothed.pitch) * follow;
  h.smoothed.roll += (target.roll - h.smoothed.roll) * follow;
  if (std::abs(h.smoothed.pitch) > 1e-6f || std::abs(h.smoothed.roll) > 1e-6f) {
    StoreF32(sums + kCarYpr + 4, LoadF32(sums + kCarYpr + 4) + kPitchSign * h.smoothed.pitch);
    StoreF32(sums + kCarYpr + 8, LoadF32(sums + kCarYpr + 8) + kRollSign * h.smoothed.roll);
  }
  shown.car_pitch.store(car->pitch, std::memory_order_relaxed);
  shown.car_roll.store(car->roll, std::memory_order_relaxed);
  shown.fix_pitch.store(h.smoothed.pitch, std::memory_order_relaxed);
  shown.fix_roll.store(h.smoothed.roll, std::memory_order_relaxed);
}

namespace {

class HeadMotionDialog final : public rex::ui::ImGuiDialog {
 public:
  explicit HeadMotionDialog(rex::ui::ImGuiDrawer* drawer) : ImGuiDialog(drawer) {
    const std::lock_guard lock(g_mutex);
    settings_ = g_settings;
    global_ = g_global_enabled;
    REXLOG_INFO("Head motion window opened");
  }
  ~HeadMotionDialog() override { REXLOG_INFO("Head motion window closed"); }

 protected:
  void OnDraw(ImGuiIO& io) override {
    (void)io;
    ImGui::SetNextWindowSize(ImVec2(580, 860), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(40, 40), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Head motion (\\ key)")) {
      ImGui::End();
      return;
    }
    const ViewSettings before = settings_;
    const bool global_before = global_;
    ImGui::Checkbox("Head motion mod on (all views; off: the game's own cameras)", &global_);
    if (!global_) {
      ImGui::TextColored(ImVec4(1, 0.8f, 0.2f, 1),
                         "Off: every view has the game's own camera motion.");
    }
    // The cockpit first: the view the mod is mostly for.
    static constexpr std::array<View, kViewCount> kTabs{View::kCockpit, View::kHood, View::kBumper,
                                                        View::kChaseNear, View::kChase};
    if (ImGui::BeginTabBar("views")) {
      for (View view : kTabs) {
        if (ImGui::BeginTabItem(ViewLabel(view))) {
          DrawView(view);
          ImGui::EndTabItem();
        }
      }
      ImGui::EndTabBar();
    }
    bool saved = false;
    {
      const std::lock_guard lock(g_mutex);
      if (!(settings_ == before) || global_ != global_before) {
        g_settings = settings_;
        g_global_enabled = global_;
        ++g_settings_version;
        g_changed = std::chrono::steady_clock::now();
      }
      saved = g_saved_version == g_settings_version;
    }
    ImGui::Separator();
    ImGui::TextDisabled(saved ? "Saved." : "Saving...");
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

  // 1 = the camera file's springs; logarithmic, with a button back to the view's default.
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

  static void DrawHorizon(Settings& s, View view) {
    ImGui::PushID("horizon");
    ImGui::SetNextItemWidth(300);
    float percent = s.horizon * 100.0f;
    if (ImGui::SliderFloat("Horizon correction", &percent, 0, 100, "%.0f %%")) {
      s.horizon = std::clamp(percent / 100.0f, 0.0f, 1.0f);
    }
    if (ImGui::IsItemHovered()) {
      ImGui::SetTooltip("How much the view levels itself to the horizon (pitch and roll).\n"
                        "100 %% keeps it locked to the horizon. It follows with the muscles'\n"
                        "sluggishness.");
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("0")) {
      s.horizon = 0;
    }
    ImGui::PopID();
    const HorizonShown& shown = g_shown[size_t(view)];
    if (s.horizon <= 0) {
      return;
    }
    if (!shown.car_found.load(std::memory_order_relaxed)) {
      ImGui::TextColored(ImVec4(1, 0.8f, 0.2f, 1), "Horizon: no car in this view yet.");
    } else {
      constexpr float kDegrees = 57.2958f;
      ImGui::TextDisabled("Car pitch %.1f roll %.1f deg; correcting pitch %.1f roll %.1f deg",
                          shown.car_pitch.load() * kDegrees, shown.car_roll.load() * kDegrees,
                          shown.fix_pitch.load() * kDegrees, shown.fix_roll.load() * kDegrees);
    }
  }

  static void DrawSuspension(Settings& s) {
    ImGui::PushID("suspension");
    ImGui::SetNextItemWidth(300);
    float percent = s.suspension * 100.0f;
    if (ImGui::SliderFloat("Suspension smoothing", &percent, 0, kSuspensionMax * 100, "%.0f %%")) {
      s.suspension = std::clamp(percent / 100.0f, 0.0f, kSuspensionMax);
    }
    if (ImGui::IsItemHovered()) {
      ImGui::SetTooltip("How much the car's own suspension smooths the brain's movements:\n"
                        "a soft road car filters the bumps far more than a stiff race car.\n"
                        "The filter factor is the car's softness times this; 100 %% takes the\n"
                        "car as it is, 0 %% filters nothing. The muscles are never filtered.");
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("100")) {
      s.suspension = 1;
    }
    ImGui::PopID();
    if (!g_car.valid.load(std::memory_order_relaxed)) {
      ImGui::TextColored(ImVec4(1, 0.8f, 0.2f, 1), "Car softness: no car yet (start driving).");
      return;
    }
    const float softness = g_car.softness.load(std::memory_order_relaxed);
    ImGui::TextDisabled("Car softness %.0f %% (ride ~%.1f Hz; springs %.1f / %.1f; %.0f kg)",
                        softness * 100, g_car.ride_hz.load(), g_car.spring_front.load(),
                        g_car.spring_rear.load(), g_car.mass.load());
    const float factor = BrainFilterFactor(softness, s.suspension);
    if (const auto filter = BrainFilter(factor)) {
      ImGui::TextDisabled("Brain filter: smooths away motion faster than %.1f Hz "
                          "(lower = smoother; factor %.2f)",
                          SpringHz(filter->k), factor);
    } else {
      ImGui::TextDisabled("Brain filter: off, every bump passes through (factor %.2f)", factor);
    }
  }

  // One group: strength, sluggishness, its own movement and rotation axes, the sources it
  // reacts to (each can move to the other group); the muscles' horizon, the brain's suspension.
  static void DrawGroup(Settings& s, const Settings& defaults, View view, Group group_id,
                        const char* title) {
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
        "Wobble when the tyres slide: the four tyres' slip (sideways and along),\n"
        "averaged by how much load each wheel carries (an airborne wheel counts 0)",
        "Jolts from hitting walls and cars (Collision)"};
    const bool brain = group_id == Group::kBrain;
    GroupSettings& g = s.group[size_t(group_id)];
    ImGui::PushID(GroupName(group_id));
    ImGui::SeparatorText(title);
    Slider("Strength", &g.strength, 0, 4, "Everything this group does");
    Sluggishness("Sluggishness", &g.sluggishness, defaults.group[size_t(group_id)].sluggishness);

    ImGui::TextDisabled("Movement");
    Slider("Side", &g.translation[0], -3, 3, "Sideways head movement (negative turns it round)");
    Slider("Up / down", &g.translation[1], -3, 3, "Vertical head movement");
    Slider("Fore", &g.translation[2], -3, 3,
           "The head moving forward (braking)\n"
           "Collisions and noise, which move it both ways, take the mean of fore and aft");
    Slider("Aft", &g.translation[3], -3, 3,
           "The head moving back (accelerating)\n"
           "Collisions and noise, which move it both ways, take the mean of fore and aft");
    ImGui::TextDisabled("Rotation");
    Slider("Yaw", &g.rotation[0], -3, 3, "Head turning left and right (negative turns it round)");
    Slider("Pitch", &g.rotation[1], -3, 3, "Head nodding");
    Slider("Roll", &g.rotation[2], -3, 3, "Head tilting");
    if (brain) {
      DrawSuspension(s);
    } else {
      DrawHorizon(s, view);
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

  void DrawView(View view) {
    Settings& s = settings_[size_t(view)];
    const Settings defaults = DefaultViewSettings()[size_t(view)];
    ImGui::PushID(ViewKey(view));
    ImGui::Checkbox("Head motion on in this view (off: the camera file's values)", &s.enabled);
    {
      const std::lock_guard lock(g_mutex);
      const ViewLayers& layers = g_layers[size_t(view)];
      if (layers.file.empty()) {
        ImGui::TextColored(ImVec4(1, 0.8f, 0.2f, 1),
                           "No layers yet: they appear when the game loads its camera file.");
      } else {
        ImGui::TextDisabled("%zu layers from %s", layers.file.size(), g_file_name.c_str());
      }
    }
    ImGui::TextDisabled("1 = the camera file's value. Changes apply live.");

    ImGui::SeparatorText("Overall");
    Slider("Master", &s.master, 0, 3, "Every head motion layer of this view at once");

    DrawGroup(s, defaults, view, Group::kMuscle,
              "Muscle: large-scale corrections, the head's mass held by the neck");
    DrawGroup(s, defaults, view, Group::kBrain, "Brain: processed corrections, quick and fine");

    ImGui::SeparatorText("Road bumpiness against speed");
    Slider("At 20 mph and below", &s.bump_low_speed, 0, 4,
           "Road bumpiness multiplier at low speed");
    Slider("At 140 mph and above", &s.bump_high_speed, 0, 4,
           "Road bumpiness multiplier at high speed; blended in between");

    ImGui::Separator();
    if (ImGui::Button("This view's defaults")) {
      s = defaults;
    }
    if (view != View::kCockpit) {
      ImGui::SameLine();
      if (ImGui::Button("Copy the cockpit's settings")) {
        s = settings_[size_t(View::kCockpit)];
      }
    }
    DrawLayers(view);
    ImGui::PopID();
  }

  static void DrawLayers(View view) {
    if (!ImGui::CollapsingHeader("This view's layers (file -> now)")) {
      return;
    }
    const std::lock_guard lock(g_mutex);
    const ViewLayers& layers = g_layers[size_t(view)];
    if (ImGui::BeginTable("layers", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
      ImGui::TableSetupColumn("#");
      ImGui::TableSetupColumn("Group");
      ImGui::TableSetupColumn("Input");
      ImGui::TableSetupColumn("Output");
      ImGui::TableSetupColumn("Param x y z (file -> now)");
      ImGui::TableHeadersRow();
      for (size_t i = 0; i < layers.file.size(); ++i) {
        const Layer& f = layers.file[i];
        const Layer& a = layers.applied[i];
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

  ViewSettings settings_;
  bool global_ = true;
};

}  // namespace

std::unique_ptr<rex::ui::ImGuiDialog> CreateHeadMotionDialog(rex::ui::ImGuiDrawer* drawer) {
  return std::make_unique<HeadMotionDialog>(drawer);
}

}  // namespace fm4_static_recomp::headmotion
