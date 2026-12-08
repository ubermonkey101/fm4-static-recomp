// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "ai_reactions.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <format>
#include <map>
#include <optional>
#include <mutex>
#include <set>
#include <string>
#include <utility>

#include <rex/cvar.h>
#include <rex/logging.h>

REXCVAR_DEFINE_BOOL(fm4_ai_reactions, false, "Forza Motorsport 4",
                    "AI reactions mod (Rev 1): AI drivers answer your rams and passes with an "
                    "emoji line at the left of the screen, and remember who rammed them");
REXCVAR_DEFINE_BOOL(fm4_ai_reactions_log, false, "Forza Motorsport 4",
                    "AI reactions: also log every car once a second (position, speed, race "
                    "position, lap progress)");
REXCVAR_DEFINE_BOOL(fm4_ai_reactions_overhead, true, "Forza Motorsport 4",
                    "AI reactions: also show each reply's emoji over the car that said it");
REXCVAR_DEFINE_BOOL(fm4_ai_reactions_markers, false, "Forza Motorsport 4",
                    "AI reactions (testing): mark every AI car on screen with its race position");

namespace fm4_static_recomp::aireactions {
namespace {

// Rev 1 (SPIKE-ai-emotes.md, section 1).
constexpr uint32_t kAiCarVtable = 0x82003010;
constexpr uint32_t kAiCarDriverKind = 0x14;  // 0 for the human driver
constexpr uint32_t kAiCarCollision = 0x818;  // -> CCarDynamics + kDynCollision
constexpr uint32_t kAiCarLapFraction = 0x868;
constexpr uint32_t kDynVtable = 0x8200316C;
constexpr uint32_t kDynPosition = 0x10;
constexpr uint32_t kDynVelocity = 0x50;
constexpr uint32_t kDynCollision = 0x960;

// The player has started driving above this speed (m/s): the order counts from then.
constexpr float kRaceStartSpeed = 3.0f;

bool InGuest(uint32_t address, uint32_t size) {
  return address >= 0x10000 && address < 0xE0000000u - size;
}

uint32_t Word(const uint8_t* base, uint32_t address) {
  uint32_t value;
  std::memcpy(&value, base + address, 4);
  return std::byteswap(value);
}

float Float(const uint8_t* base, uint32_t address) { return std::bit_cast<float>(Word(base, address)); }

Vec3 LoadVec3(const uint8_t* base, uint32_t address) {
  return {Float(base, address), Float(base, address + 4), Float(base, address + 8)};
}

double WallSeconds() {
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

// Written by the hooks' threads.
std::mutex g_input_mutex;
std::set<uint32_t> g_ai_cars;               // CAICar objects seen constructed
std::map<uint32_t, double> g_stepped;       // CCarDynamics -> clock it was last stepped
std::vector<ContactSample> g_collisions;    // a and b are collision interfaces until Tick
std::map<uint32_t, int> g_collision_index;  // collision interface -> car index, for the hook
double g_clock = 0;                         // seconds of main loop steps

// The game thread's.
struct Race {
  bool active = false;
  bool racing = false;  // the player has set off
  double started = 0;
  double next_roster_check = 0;
  double next_log = 0;
  std::vector<uint32_t> ai_cars;   // CAICar, the player's first
  std::vector<uint32_t> dynamics;  // their CCarDynamics
  std::vector<CarState> cars;
  // The cars a frame earlier: a contact is judged by how they moved into it, before the
  // collision pushed them apart.
  std::vector<CarState> previous_cars;
  RaceOrder order;
  Director director;
  ContactMerger merger;
};
Race g_race;

// --- The camera (SPIKE-ai-emotes.md, phase 2) ---
// The game keeps several camera structs (the grid camera, the chase camera, ...), at addresses
// that change from run to run, and leaves old ones in memory unchanged. A search collects the
// ones near the player; the one in use is the one whose view keeps changing.
constexpr uint64_t kSearchStart = 0x40000000;  // where every camera has been seen
constexpr uint64_t kSearchFocusEnd = 0x50000000;
constexpr uint64_t kSearchEnd = 0xC0000000;
constexpr uint64_t kSearchBytesPerTick = 16u << 20;
constexpr size_t kMaxCandidates = 32;
// The camera follows the player: one further away is some other view (a replay, a menu).
constexpr float kCameraMaxDistance = 80.0f;
// A camera whose view has not changed for this long while the player drives is a leftover.
constexpr double kCameraStaleSeconds = 0.4;
constexpr float kCameraStaleSpeed = 2.0f;  // m/s

struct CameraCandidate {
  std::array<float, 16> view{};
  bool changed = false;  // its view has changed since it was found
  double unchanged_since = 0;
};

struct CameraSearch {
  uint32_t address = 0;  // the camera in use
  std::optional<Camera> camera;
  std::map<uint32_t, CameraCandidate> candidates;
  std::set<uint32_t> stale;  // leftovers seen this race
  bool searching = false;  // no camera in use: since search_started
  bool sweeping = false;   // a sweep of memory is under way
  uint64_t cursor = kSearchStart;
  bool wide = false;  // past the focus range
  uint64_t searched = 0;
  double search_started = 0;
  double search_ms = 0;  // time spent sweeping, for the log
};
CameraSearch g_camera;  // the game thread's

bool Committed(const uint8_t* base, uint64_t address, uint64_t size) {
  MEMORY_BASIC_INFORMATION info;
  if (!VirtualQuery(base + address, &info, sizeof(info)) || info.State != MEM_COMMIT ||
      (info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) || !(info.Protect & 0xEE)) {
    return false;
  }
  const uint64_t end = reinterpret_cast<uintptr_t>(info.BaseAddress) + info.RegionSize -
                       reinterpret_cast<uintptr_t>(base);
  return address + size <= end;
}

std::optional<Camera> ReadCamera(const uint8_t* base, uint32_t address, const Vec3& player) {
  std::array<float, 20> values;
  for (size_t i = 0; i < values.size(); ++i) {
    values[i] = Float(base, address + uint32_t(4 * i));
  }
  auto camera = ParseCamera(values);
  if (camera) {
    const Vec3 eye = CameraEye(*camera);
    const float dx = eye.x - player.x, dy = eye.y - player.y, dz = eye.z - player.z;
    if (dx * dx + dy * dy + dz * dz > kCameraMaxDistance * kCameraMaxDistance) {
      return std::nullopt;
    }
  }
  return camera;
}

// Searches the next slice of guest memory for cameras near the player. A sweep covers the
// focus range, and the rest of memory only if the focus range had none.
void SearchCameras(const uint8_t* base, const Vec3& player) {
  uint64_t budget = kSearchBytesPerTick;
  while (budget > 0 && g_camera.candidates.size() < kMaxCandidates) {
    const uint64_t limit = g_camera.wide ? kSearchEnd : kSearchFocusEnd;
    if (g_camera.cursor >= limit) {
      // A sweep is done. Its candidates are watched until one moves; with none, the next
      // sweep starts, wider if this one was not.
      g_camera.sweeping = g_camera.candidates.empty();
      g_camera.wide = g_camera.candidates.empty() && !g_camera.wide;
      g_camera.cursor = g_camera.wide ? 0x10000 : kSearchStart;
      return;
    }
    MEMORY_BASIC_INFORMATION info;
    if (!VirtualQuery(base + g_camera.cursor, &info, sizeof(info))) {
      g_camera.cursor = limit;
      continue;
    }
    const uint64_t region_end = std::min<uint64_t>(
        reinterpret_cast<uintptr_t>(info.BaseAddress) + info.RegionSize -
            reinterpret_cast<uintptr_t>(base),
        limit);
    const bool readable = info.State == MEM_COMMIT &&
                          !(info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) && (info.Protect & 0xEE);
    if (!readable) {
      g_camera.cursor = region_end;
      continue;
    }
    const uint64_t end = std::min(region_end, g_camera.cursor + budget);
    for (uint64_t at = (g_camera.cursor + 15) & ~uint64_t(15); at + 80 <= region_end && at < end;
         at += 16) {
      // The view matrix's last element is 1 and the field of view follows it.
      if (Word(base, uint32_t(at + 0x3C)) != 0x3F800000u ||
          g_camera.stale.contains(uint32_t(at)) || g_camera.candidates.contains(uint32_t(at))) {
        continue;
      }
      if (const auto camera = ReadCamera(base, uint32_t(at), player)) {
        g_camera.candidates[uint32_t(at)] = {camera->view, false, g_clock};
      }
    }
    budget -= end - g_camera.cursor;
    g_camera.searched += end - g_camera.cursor;
    g_camera.cursor = end;
  }
}

void UpdateCamera(const uint8_t* base, const Vec3& player, float player_speed) {
  // Every candidate: still a camera near the player, and still moving?
  for (auto it = g_camera.candidates.begin(); it != g_camera.candidates.end();) {
    const uint32_t address = it->first;
    CameraCandidate& candidate = it->second;
    const auto camera =
        Committed(base, address, 80) ? ReadCamera(base, address, player) : std::nullopt;
    if (!camera) {
      if (address == g_camera.address) {
        REXLOG_INFO("AI reactions: the camera at {:08X} went away", address);
      }
      it = g_camera.candidates.erase(it);
      continue;
    }
    if (camera->view != candidate.view) {
      candidate.view = camera->view;
      candidate.changed = true;
      candidate.unchanged_since = g_clock;
    } else if (player_speed < kCameraStaleSpeed) {
      candidate.unchanged_since = g_clock;
    } else if (g_clock - candidate.unchanged_since > kCameraStaleSeconds) {
      if (address == g_camera.address) {
        REXLOG_INFO("AI reactions: the camera at {:08X} stopped following the player", address);
      }
      g_camera.stale.insert(address);
      it = g_camera.candidates.erase(it);
      continue;
    }
    ++it;
  }
  // The one in use: a candidate that moves, the nearest the player.
  uint32_t best = 0;
  float best_distance = 0;
  std::optional<Camera> best_camera;
  for (const auto& [address, candidate] : g_camera.candidates) {
    if (!candidate.changed) {
      continue;
    }
    const auto camera = ReadCamera(base, address, player);
    const Vec3 eye = CameraEye(*camera);
    const float distance = (eye.x - player.x) * (eye.x - player.x) +
                           (eye.y - player.y) * (eye.y - player.y) +
                           (eye.z - player.z) * (eye.z - player.z);
    if (!best || distance < best_distance) {
      best = address;
      best_distance = distance;
      best_camera = camera;
    }
  }
  if (best != g_camera.address && best) {
    REXLOG_INFO("AI reactions: camera at {:08X} ({} candidates; {} MB searched, {:.0f} ms, "
                "over {:.1f} s): field of view {:.1f}, aspect {:.3f}",
                best, g_camera.candidates.size(), g_camera.searched >> 20, g_camera.search_ms,
                g_clock - g_camera.search_started, best_camera->fov_y_degrees,
                best_camera->aspect);
  }
  g_camera.address = best;
  g_camera.camera = best_camera;
  // Keep searching until there is a camera in use.
  if (best) {
    g_camera.searching = false;
    return;
  }
  if (!g_camera.searching) {
    g_camera.searching = true;
    g_camera.searched = 0;
    g_camera.search_ms = 0;
    g_camera.search_started = g_clock;
  }
  if (g_camera.sweeping || g_camera.candidates.empty()) {
    g_camera.sweeping = true;
    const auto started = std::chrono::steady_clock::now();
    SearchCameras(base, player);
    g_camera.search_ms += std::chrono::duration<double, std::milli>(
                              std::chrono::steady_clock::now() - started)
                              .count();
  }
}

void ResetCamera() {
  g_camera.address = 0;
  g_camera.camera.reset();
  g_camera.candidates.clear();
  g_camera.stale.clear();
  g_camera.searching = false;
  g_camera.sweeping = false;
  g_camera.cursor = kSearchStart;
  g_camera.wide = false;
}

std::mutex g_feed_mutex;
Feed g_feed;
Bubbles g_bubbles;
std::vector<FloatingEmote> g_floating;
std::function<void(bool)> g_overlay_host;
bool g_overlay_shown = false;

void ShowOverlay(bool show) {
  std::function<void(bool)> host;
  {
    const std::lock_guard lock(g_feed_mutex);
    if (g_overlay_shown == show || !g_overlay_host) {
      return;
    }
    g_overlay_shown = show;
    host = g_overlay_host;
  }
  host(show);
}

// The race's cars: every constructed CAICar whose physics car steps, the human's first.
std::pair<std::vector<uint32_t>, std::vector<uint32_t>> FindCars(
    const uint8_t* base, const std::vector<uint32_t>& stepped) {
  std::vector<uint32_t> candidates;
  {
    const std::lock_guard lock(g_input_mutex);
    // Objects since freed or reused lose their vtable.
    std::erase_if(g_ai_cars, [&](uint32_t car) {
      return !InGuest(car, 0x900) || Word(base, car) != kAiCarVtable;
    });
    candidates.assign(g_ai_cars.begin(), g_ai_cars.end());
  }
  std::vector<std::pair<bool, uint32_t>> found;  // (AI, CAICar)
  for (const uint32_t car : candidates) {
    const uint32_t collision = Word(base, car + kAiCarCollision);
    if (collision < kDynCollision) {
      continue;
    }
    const uint32_t dynamics = collision - kDynCollision;
    if (!std::binary_search(stepped.begin(), stepped.end(), dynamics)) {
      continue;
    }
    found.emplace_back(Word(base, car + kAiCarDriverKind) != 0, car);
  }
  std::sort(found.begin(), found.end());
  std::vector<uint32_t> ai_cars, dynamics;
  // Exactly one human car, and someone to race.
  if (found.size() < 2 || found[0].first || found[1].first == false) {
    return {};
  }
  for (const auto& [ai, car] : found) {
    ai_cars.push_back(car);
    dynamics.push_back(Word(base, car + kAiCarCollision) - kDynCollision);
  }
  return {ai_cars, dynamics};
}

void StartRace(std::vector<uint32_t> ai_cars, std::vector<uint32_t> dynamics) {
  g_race.ai_cars = std::move(ai_cars);
  g_race.dynamics = std::move(dynamics);
  g_race.cars.assign(g_race.ai_cars.size(), CarState{});
  g_race.previous_cars.clear();
  g_race.racing = false;
  g_race.order.Reset(g_race.ai_cars.size());
  g_race.director.Reset(g_race.ai_cars.size());
  g_race.merger.Clear();
  ResetCamera();
  std::map<uint32_t, int> index;
  for (size_t i = 0; i < g_race.dynamics.size(); ++i) {
    index[g_race.dynamics[i] + kDynCollision] = int(i);
  }
  {
    const std::lock_guard lock(g_input_mutex);
    g_collision_index = std::move(index);
    g_collisions.clear();
  }
  std::string list;
  for (size_t i = 0; i < g_race.ai_cars.size(); ++i) {
    list += std::format(" #{}{} {:08X}/{:08X}", i, i == 0 ? "(player)" : "", g_race.ai_cars[i],
                        g_race.dynamics[i]);
  }
  REXLOG_INFO("AI reactions: {} cars:{}", g_race.ai_cars.size(), list);
}

void StopRace(const char* why) {
  if (!g_race.ai_cars.empty()) {
    REXLOG_INFO("AI reactions: race over ({}) after {:.1f} s", why, g_clock - g_race.started);
  }
  g_race.ai_cars.clear();
  g_race.dynamics.clear();
  g_race.cars.clear();
  {
    const std::lock_guard lock(g_feed_mutex);
    g_floating.clear();
    g_bubbles.Clear();
  }
  const std::lock_guard lock(g_input_mutex);
  g_collision_index.clear();
  g_collisions.clear();
}

bool ReadCars(const uint8_t* base) {
  g_race.previous_cars = g_race.cars;
  for (size_t i = 0; i < g_race.ai_cars.size(); ++i) {
    const uint32_t car = g_race.ai_cars[i];
    const uint32_t dynamics = g_race.dynamics[i];
    if (Word(base, car) != kAiCarVtable || Word(base, dynamics) != kDynVtable ||
        Word(base, car + kAiCarCollision) != dynamics + kDynCollision) {
      return false;
    }
    CarState& state = g_race.cars[i];
    state.position = LoadVec3(base, dynamics + kDynPosition);
    state.velocity = LoadVec3(base, dynamics + kDynVelocity);
    state.lap_fraction = Float(base, car + kAiCarLapFraction);
  }
  return true;
}

float Speed(const CarState& car) {
  return std::sqrt(car.velocity.x * car.velocity.x + car.velocity.y * car.velocity.y +
                   car.velocity.z * car.velocity.z);
}

void React(const std::optional<Reaction>& reaction) {
  if (!reaction) {
    return;
  }
  REXLOG_INFO("AI reactions: t={:.2f} P{} (#{}) {} \"{}\": {}", g_clock - g_race.started,
              reaction->position, reaction->car, EmojiName(reaction->emoji), reaction->text,
              reaction->why);
  {
    const std::lock_guard lock(g_feed_mutex);
    g_feed.Add(WallSeconds(), *reaction);
    g_bubbles.Add(WallSeconds(), *reaction);
  }
  ShowOverlay(true);
}

// The emotes over the cars this frame, for the overlay.
void UpdateFloating() {
  std::vector<FloatingEmote> floating;
  const bool markers = REXCVAR_GET(fm4_ai_reactions_markers);
  const bool overhead = REXCVAR_GET(fm4_ai_reactions_overhead);
  if (g_camera.camera && !g_race.cars.empty() && (markers || overhead)) {
    const auto place = [&](int car) {
      return car > 0 && size_t(car) < g_race.cars.size()
                 ? PlaceOverCar(*g_camera.camera, g_race.cars[size_t(car)].position)
                 : std::nullopt;
    };
    if (markers) {
      std::string log;
      for (size_t car = 1; car < g_race.cars.size(); ++car) {
        if (const auto at = place(int(car))) {
          const int position = g_race.order.Position(car);
          floating.push_back({true, Emoji::kAngry, position, *at, 1.0f, 1.0f});
          log += std::format(" P{}({:.2f},{:.2f} {:.0f}m)", position, at->x, at->y, at->depth);
        }
      }
      static double next_log = 0;
      if (g_clock >= next_log) {
        next_log = g_clock + 1.0;
        const Vec3 eye = CameraEye(*g_camera.camera);
        const auto& m = g_camera.camera->view;
        REXLOG_INFO("AI reactions: t={:.1f} camera {:08X} eye ({:.1f},{:.1f},{:.1f}) right "
                    "({:.2f},{:.2f},{:.2f}) ahead ({:.2f},{:.2f},{:.2f}) fov {:.1f}; player "
                    "({:.1f},{:.1f},{:.1f}); on screen:{}",
                    g_clock - g_race.started, g_camera.address, eye.x, eye.y, eye.z, m[0], m[4],
                    m[8], m[2], m[6], m[10], g_camera.camera->fov_y_degrees,
                    g_race.cars[0].position.x, g_race.cars[0].position.y,
                    g_race.cars[0].position.z, log);
      }
    }
    if (overhead) {
      std::vector<Bubble> bubbles;
      {
        const std::lock_guard lock(g_feed_mutex);
        bubbles = g_bubbles.Visible(WallSeconds());
      }
      for (const Bubble& bubble : bubbles) {
        if (const auto at = place(bubble.car)) {
          floating.push_back({false, bubble.emoji, g_race.order.Position(size_t(bubble.car)), *at,
                              bubble.alpha, bubble.scale});
        }
      }
    }
    // The furthest first, so nearer ones draw over them.
    std::stable_sort(floating.begin(), floating.end(),
                     [](const FloatingEmote& a, const FloatingEmote& b) {
                       return a.placement.depth > b.placement.depth;
                     });
  }
  const std::lock_guard lock(g_feed_mutex);
  g_floating = std::move(floating);
}

void LogCars() {
  for (size_t i = 0; i < g_race.cars.size(); ++i) {
    const CarState& car = g_race.cars[i];
    REXLOG_INFO("AI reactions: t={:.1f} #{}{} P{} ({:.1f},{:.1f},{:.1f}) {:.0f} km/h lap {:.4f} "
                "grudge {}",
                g_clock - g_race.started, i, i == 0 ? " player" : "", g_race.order.Position(i),
                car.position.x, car.position.y, car.position.z, Speed(car) * 3.6f,
                g_race.order.Progress(i), g_race.director.Grudge(i));
  }
}

}  // namespace

bool Enabled() { return REXCVAR_GET(fm4_ai_reactions); }

void NoteAiCar(uint32_t ai_car) {
  if (!Enabled()) {
    return;
  }
  const std::lock_guard lock(g_input_mutex);
  if (g_ai_cars.size() < 256) {
    g_ai_cars.insert(ai_car);
  }
}

void NoteCar(uint32_t dynamics) {
  if (!Enabled()) {
    return;
  }
  const std::lock_guard lock(g_input_mutex);
  g_stepped[dynamics] = g_clock;
}

void NoteCollision(uint32_t a, uint32_t b, float intensity) {
  if (!Enabled()) {
    return;
  }
  const std::lock_guard lock(g_input_mutex);
  if (g_collision_index.empty() || g_collisions.size() >= 1024) {
    return;
  }
  const auto ia = g_collision_index.find(a);
  const auto ib = b ? g_collision_index.find(b) : g_collision_index.end();
  if (ia == g_collision_index.end() || (b && ib == g_collision_index.end())) {
    return;  // a car or object not in the race
  }
  const int index_a = ia->second;
  const int index_b = b ? ib->second : -1;
  if (index_a != 0 && index_b != 0) {
    return;  // only the player's contacts matter
  }
  ContactSample sample;
  sample.time = g_clock;
  sample.a = index_a;
  sample.b = index_b;
  sample.intensity = intensity;
  g_collisions.push_back(sample);
}

void Tick(const uint8_t* base, double step_seconds) {
  if (!Enabled()) {
    return;
  }
  std::vector<uint32_t> stepped;
  {
    const std::lock_guard lock(g_input_mutex);
    g_clock += step_seconds;
    std::erase_if(g_stepped, [](const auto& entry) { return g_clock - entry.second > 2.0; });
    for (const auto& [dynamics, time] : g_stepped) {
      stepped.push_back(dynamics);
    }
  }
  bool overlay_needed;
  {
    const std::lock_guard lock(g_feed_mutex);
    overlay_needed = g_feed.Active(WallSeconds()) || g_bubbles.Active(WallSeconds()) ||
                     !g_floating.empty();
  }
  if (overlay_needed) {
    ShowOverlay(true);
  } else {
    ShowOverlay(false);
  }

  if (stepped.empty()) {
    if (g_race.active) {
      StopRace("cars stopped");
      g_race.active = false;
    }
    return;
  }
  if (!g_race.active) {
    g_race.active = true;
    g_race.started = g_clock;
    g_race.next_roster_check = g_clock + 1.0;  // let every car's first steps come in
    g_race.next_log = g_clock;
    return;
  }
  if (g_clock >= g_race.next_roster_check) {
    g_race.next_roster_check = g_clock + 1.0;
    // A check that finds no race keeps the one there is (a car can miss a step now and then);
    // it ends when a car goes away or the cars stop stepping.
    auto [ai_cars, dynamics] = FindCars(base, stepped);
    if (!ai_cars.empty() && ai_cars != g_race.ai_cars) {
      if (!g_race.ai_cars.empty()) {
        StopRace("the cars changed");
      }
      StartRace(std::move(ai_cars), std::move(dynamics));
    }
  }
  if (g_race.ai_cars.empty()) {
    return;
  }
  if (!ReadCars(base)) {
    StopRace("a car went away");
    return;
  }
  UpdateCamera(base, g_race.cars[0].position, Speed(g_race.cars[0]));
  UpdateFloating();
  if (!g_race.racing) {
    // The cars settling on the grid touch: nothing counts before the player sets off.
    {
      const std::lock_guard lock(g_input_mutex);
      g_collisions.clear();
    }
    if (Speed(g_race.cars[0]) < kRaceStartSpeed) {
      return;
    }
    g_race.racing = true;
    g_race.order.Reset(g_race.cars.size());
    REXLOG_INFO("AI reactions: t={:.2f} the player set off", g_clock - g_race.started);
  }

  std::vector<ContactSample> samples;
  {
    const std::lock_guard lock(g_input_mutex);
    samples.swap(g_collisions);
  }
  for (ContactSample& sample : samples) {
    if (sample.a >= 0 && sample.b >= 0) {
      const std::vector<CarState>& before =
          g_race.previous_cars.size() == g_race.cars.size() ? g_race.previous_cars : g_race.cars;
      const auto [aggressor, closing] = BlameContact(sample.a, before[size_t(sample.a)], sample.b,
                                                     before[size_t(sample.b)]);
      sample.aggressor = aggressor;
      sample.closing_speed = closing;
    }
    g_race.merger.Note(sample);
  }
  for (const Contact& contact : g_race.merger.Flush(g_clock)) {
    REXLOG_INFO("AI reactions: t={:.2f} contact #{} with {}: {:.2f} s, {} sounds, peak {:.1f}, "
                "closing {:.1f} m/s, driven by #{}",
                contact.end - g_race.started, contact.a,
                contact.b < 0 ? std::string("the world") : std::format("#{}", contact.b),
                contact.end - contact.start, contact.samples, contact.peak_intensity,
                contact.closing_speed, contact.aggressor);
    React(g_race.director.OnContact(contact, g_race.order, g_race.cars));
  }
  for (const Overtake& overtake : g_race.order.Update(g_clock, g_race.cars)) {
    REXLOG_INFO("AI reactions: t={:.2f} #{} passed #{} (player now P{})",
                overtake.time - g_race.started, overtake.passer, overtake.passed,
                g_race.order.Position(0));
    React(g_race.director.OnOvertake(overtake, g_race.order));
  }
  if (REXCVAR_GET(fm4_ai_reactions_log) && g_clock >= g_race.next_log) {
    g_race.next_log = g_clock + 1.0;
    LogCars();
  }
}

void SetOverlayHost(std::function<void(bool show)> host) {
  const std::lock_guard lock(g_feed_mutex);
  g_overlay_host = std::move(host);
  g_overlay_shown = false;
}

std::vector<FeedLine> VisibleLines() {
  const std::lock_guard lock(g_feed_mutex);
  return g_feed.Visible(WallSeconds());
}

std::vector<FloatingEmote> FloatingEmotes() {
  const std::lock_guard lock(g_feed_mutex);
  return g_floating;
}

}  // namespace fm4_static_recomp::aireactions
