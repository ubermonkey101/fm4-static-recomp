// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
// The car radar mod's game side: the race's cars from the CAICar constructor and the cars'
// physics steps, the camera in use from the cameras' updates, and what the overlay draws.
#include "car_radar_game.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <format>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>

#include <rex/cvar.h>
#include <rex/logging.h>

#include "ai_reactions.h"

REXCVAR_DEFINE_BOOL(fm4_car_radar, true, "Forza Motorsport 4",
                    "Car radar mod (Rev 1): a radar seen from above fades in when other cars are "
                    "near and shows where they are, with a bar on the side a car is alongside");
REXCVAR_DEFINE_BOOL(fm4_car_radar_external_views, false, "Forza Motorsport 4",
                    "Car radar mod: also show the radar in the chase (outside) views; false shows "
                    "it only in the cockpit, hood and bumper views");
REXCVAR_DEFINE_DOUBLE(fm4_car_radar_range, 20.0, "Forza Motorsport 4",
                      "Car radar mod: how far around the player the radar reaches, in metres "
                      "(10 to 40); it fades in as a car comes inside 70 % of this");
REXCVAR_DEFINE_DOUBLE(fm4_car_radar_size, 0.8, "Forza Motorsport 4",
                      "Car radar mod: the radar's size on screen, 1 = 100 % (0.5 to 2)");
REXCVAR_DEFINE_BOOL(fm4_car_radar_show_always, false, "Forza Motorsport 4",
                    "Car radar mod (testing): show the radar while driving in any view, cars near "
                    "or not (the F3 section's Show the radar now)");
REXCVAR_DEFINE_DOUBLE(fm4_car_radar_opacity, 0.5, "Forza Motorsport 4",
                      "Car radar mod: the radar's opacity when fully shown (0.3 to 1)");

namespace fm4_static_recomp::carradar {
namespace {

// Rev 1 (mods/ai-drivers/SPIKE-ai-emotes.md, section 1).
constexpr uint32_t kAiCarVtable = 0x82003010;
constexpr uint32_t kAiCarDriverKind = 0x14;  // 0 for the human driver
constexpr uint32_t kAiCarCollision = 0x818;  // -> CCarDynamics + kDynCollision
constexpr uint32_t kDynVtable = 0x8200316C;
constexpr uint32_t kDynPosition = 0x10;
constexpr uint32_t kDynRows = 0x20;  // right, up, forward; 16 bytes each
constexpr uint32_t kDynVelocity = 0x50;
constexpr uint32_t kDynCollision = 0x960;

// A car that has not stepped for this many main loop ticks has left the race (or it is paused).
constexpr uint64_t kSteppedTicks = 30;
// The camera in use: the kind whose update ran in the last few ticks.
constexpr uint64_t kCameraTicks = 4;

bool InGuest(uint32_t address, uint32_t size) {
  return address >= 0x10000 && address < 0xE0000000u - size;
}

uint32_t Word(const uint8_t* base, uint32_t address) {
  uint32_t value;
  std::memcpy(&value, base + address, 4);
  return std::byteswap(value);
}

float Float(const uint8_t* base, uint32_t address) {
  return std::bit_cast<float>(Word(base, address));
}

Vec3 LoadVec3(const uint8_t* base, uint32_t address) {
  return {Float(base, address), Float(base, address + 4), Float(base, address + 8)};
}

// Written by the hooks' threads.
std::mutex g_input_mutex;
std::set<uint32_t> g_ai_cars;                     // CAICar objects seen constructed
std::unordered_map<uint32_t, uint64_t> g_stepped;  // CCarDynamics -> tick it last stepped
std::atomic<uint64_t> g_tick{0};
std::atomic<bool> g_keep_player{false};

bool Tracking() {
  return REXCVAR_GET(fm4_car_radar) || g_keep_player.load(std::memory_order_relaxed);
}

// The cameras' updates (game thread).
std::atomic<uint64_t> g_in_car_tick{0}, g_external_tick{0};
std::atomic<uint32_t> g_in_car_vtable{0}, g_external_vtable{0};

// The game thread's own.
struct Race {
  uint32_t player = 0;               // CAICar
  uint32_t player_dynamics = 0;
  std::vector<uint32_t> others;      // CCarDynamics
  uint64_t next_roster = 0;
  CameraView view = CameraView::kUnknown;
  uint32_t view_vtable = 0;
  Fader fader;
  bool cars_near = false;  // a car is inside the range's show distance (see CarsWantRadar)
  double next_log = 0;
  double clock = 0;
  bool logged_rows = false;
};
Race g_race;

// For the overlay and the F3 section.
std::mutex g_shown_mutex;
RadarShown g_shown;
RadarDebug g_debug;
std::optional<PilotView> g_pilot;  // under g_shown_mutex

std::mutex g_host_mutex;
std::function<void(bool)> g_overlay_host;
bool g_overlay_shown = false;
std::function<uint64_t()> g_frame_counter;

void ShowOverlay(bool show) {
  std::function<void(bool)> host;
  {
    const std::lock_guard lock(g_host_mutex);
    if (!g_overlay_host || g_overlay_shown == show) {
      return;
    }
    g_overlay_shown = show;
    host = g_overlay_host;
  }
  host(show);
}

Pose ReadPose(const uint8_t* base, uint32_t dynamics) {
  Pose pose;
  pose.position = LoadVec3(base, dynamics + kDynPosition);
  pose.right = LoadVec3(base, dynamics + kDynRows);
  pose.up = LoadVec3(base, dynamics + kDynRows + 0x10);
  pose.forward = LoadVec3(base, dynamics + kDynRows + 0x20);
  return pose;
}

bool DynamicsValid(const uint8_t* base, uint32_t dynamics) {
  return InGuest(dynamics, 0x1000) && Word(base, dynamics) == kDynVtable;
}

// The race's cars: every constructed CAICar whose physics car stepped lately, the human's
// first. False when there is no human car or nobody else.
bool FindCars(const uint8_t* base, uint64_t tick) {
  std::vector<uint32_t> candidates;
  std::unordered_map<uint32_t, uint64_t> stepped;
  {
    const std::lock_guard lock(g_input_mutex);
    std::erase_if(g_ai_cars, [&](uint32_t car) {
      return !InGuest(car, 0x900) || Word(base, car) != kAiCarVtable;
    });
    std::erase_if(g_stepped, [&](const auto& entry) { return entry.second + kSteppedTicks < tick; });
    candidates.assign(g_ai_cars.begin(), g_ai_cars.end());
    stepped = g_stepped;
  }
  uint32_t player = 0, player_dynamics = 0;
  std::vector<uint32_t> others;
  for (const uint32_t car : candidates) {
    const uint32_t collision = Word(base, car + kAiCarCollision);
    if (collision < kDynCollision) {
      continue;
    }
    const uint32_t dynamics = collision - kDynCollision;
    if (!stepped.contains(dynamics) || !DynamicsValid(base, dynamics)) {
      continue;
    }
    if (Word(base, car + kAiCarDriverKind) == 0 && !player) {
      player = car;
      player_dynamics = dynamics;
    } else {
      others.push_back(dynamics);
    }
  }
  std::sort(others.begin(), others.end());
  const bool changed = player != g_race.player || others != g_race.others;
  g_race.player = player;
  g_race.player_dynamics = player_dynamics;
  g_race.others = std::move(others);
  if (changed) {
    REXLOG_INFO("Car radar: {} ({} other cars)",
                player ? std::format("player car {:08X} (dynamics {:08X})", player, player_dynamics)
                       : std::string("no player car"),
                g_race.others.size());
  }
  return player && !g_race.others.empty();
}

CameraView CurrentView(uint64_t tick, uint32_t& vtable) {
  const uint64_t in_car = g_in_car_tick.load(std::memory_order_relaxed);
  const uint64_t external = g_external_tick.load(std::memory_order_relaxed);
  const bool in_car_recent = in_car && in_car + kCameraTicks >= tick;
  const bool external_recent = external && external + kCameraTicks >= tick;
  if (in_car_recent && (!external_recent || in_car >= external)) {
    vtable = g_in_car_vtable.load(std::memory_order_relaxed);
    return CameraView::kInCar;
  }
  if (external_recent) {
    vtable = g_external_vtable.load(std::memory_order_relaxed);
    return CameraView::kExternal;
  }
  vtable = 0;
  return CameraView::kUnknown;
}

void Publish(RadarShown shown, const RadarDebug& debug) {
  const std::lock_guard lock(g_shown_mutex);
  g_shown = std::move(shown);
  g_debug = debug;
}

}  // namespace

bool Enabled() { return REXCVAR_GET(fm4_car_radar); }

void NoteAiCar(uint32_t ai_car) {
  if (!Tracking()) {
    return;
  }
  const std::lock_guard lock(g_input_mutex);
  if (g_ai_cars.size() < 256) {
    g_ai_cars.insert(ai_car);
  }
}

void NoteCar(uint32_t dynamics) {
  if (!Tracking()) {
    return;
  }
  const uint64_t tick = g_tick.load(std::memory_order_relaxed);
  const std::lock_guard lock(g_input_mutex);
  if (g_stepped.size() < 256) {
    g_stepped[dynamics] = tick;
  }
}

void NoteCamera(const uint8_t* base, uint32_t camera, CameraView view) {
  if (!Enabled() || !InGuest(camera, 4)) {
    return;
  }
  const uint64_t tick = g_tick.load(std::memory_order_relaxed);
  const uint32_t vtable = Word(base, camera);
  if (view == CameraView::kInCar) {
    g_in_car_tick.store(tick, std::memory_order_relaxed);
    g_in_car_vtable.store(vtable, std::memory_order_relaxed);
  } else {
    g_external_tick.store(tick, std::memory_order_relaxed);
    g_external_vtable.store(vtable, std::memory_order_relaxed);
  }
}

void Tick(const uint8_t* base, double step_seconds, bool driving) {
  if (!Tracking()) {
    return;
  }
  const uint64_t tick = g_tick.fetch_add(1, std::memory_order_relaxed) + 1;
  const float seconds = float(std::clamp(step_seconds, 0.0, 0.1));
  g_race.clock += seconds;

  uint32_t vtable = 0;
  const CameraView view = CurrentView(tick, vtable);
  if (view != g_race.view || vtable != g_race.view_vtable) {
    REXLOG_INFO("Car radar: camera {} (vtable {:08X})", CameraViewName(view), vtable);
    g_race.view = view;
    g_race.view_vtable = vtable;
  }

  if (tick >= g_race.next_roster) {
    g_race.next_roster = tick + 30;
    FindCars(base, tick);
  }
  if (!Enabled()) {
    ShowOverlay(false);
    return;
  }

  const float range = float(std::clamp(REXCVAR_GET(fm4_car_radar_range), 10.0, 40.0));
  RadarShown shown;
  shown.range = range;
  shown.size = float(std::clamp(REXCVAR_GET(fm4_car_radar_size), 0.5, 2.0));
  RadarDebug debug;
  debug.view = view;
  debug.view_vtable = vtable;
  debug.driving = driving;
  const bool force = REXCVAR_GET(fm4_car_radar_show_always);
  debug.allowed = ViewAllowed(view, REXCVAR_GET(fm4_car_radar_external_views));

  bool cars_ok = g_race.player && DynamicsValid(base, g_race.player_dynamics);
  float nearest = range;
  if (cars_ok) {
    const Pose player = ReadPose(base, g_race.player_dynamics);
    const Vec3 velocity = LoadVec3(base, g_race.player_dynamics + kDynVelocity);
    const float speed = std::sqrt(velocity.x * velocity.x + velocity.y * velocity.y +
                                  velocity.z * velocity.z);
    debug.speed = speed;
    if (speed > 3) {
      debug.forward_alignment = (player.forward.x * velocity.x + player.forward.y * velocity.y +
                                 player.forward.z * velocity.z) /
                                speed;
      if (!g_race.logged_rows && speed > 8) {
        g_race.logged_rows = true;
        const auto along = [&](const Vec3& row) {
          return (row.x * velocity.x + row.y * velocity.y + row.z * velocity.z) / speed;
        };
        REXLOG_INFO("Car radar: the player's rows against its velocity: right {:+.2f} up {:+.2f} "
                    "forward {:+.2f} (forward should be near +1)",
                    along(player.right), along(player.up), along(player.forward));
      }
    }
    for (const uint32_t dynamics : g_race.others) {
      if (!DynamicsValid(base, dynamics)) {
        continue;
      }
      if (auto blip = Relative(player, ReadPose(base, dynamics), range)) {
        if (const auto mark = aireactions::CareerMarkFor(dynamics)) {
          blip->heat = mark->heat;
          blip->target = mark->target;
          blip->upgrades = mark->upgrades;
          blip->friendly = mark->friendly;
          blip->rival = mark->rival;
          blip->name = mark->name;
        }
        nearest = std::min(nearest, blip->distance);
        shown.cars.push_back(*blip);
      }
    }
  }
  {
    std::optional<PilotView> pilot;
    if (cars_ok) {
      pilot.emplace();
      pilot->player = ReadPose(base, g_race.player_dynamics);
      pilot->velocity = LoadVec3(base, g_race.player_dynamics + kDynVelocity);
      pilot->driving = driving;
      for (const uint32_t dynamics : g_race.others) {
        if (DynamicsValid(base, dynamics)) {
          pilot->others.push_back({LoadVec3(base, dynamics + kDynPosition),
                                   LoadVec3(base, dynamics + kDynVelocity)});
        }
      }
    }
    const std::lock_guard lock(g_shown_mutex);
    g_pilot = std::move(pilot);
  }
  // The furthest first, so the nearest draws on top.
  std::sort(shown.cars.begin(), shown.cars.end(),
            [](const Blip& a, const Blip& b) { return a.distance > b.distance; });
  shown.sides = SideWarnings(shown.cars);
  debug.cars = shown.cars.size();
  debug.nearest = nearest;

  g_race.cars_near = CarsWantRadar(nearest, range, g_race.cars_near);
  const bool want = cars_ok && driving && (debug.allowed || force) &&
                    (g_race.cars_near || force);
  const float fade = g_race.fader.Update(want, seconds);
  shown.alpha = fade * float(std::clamp(REXCVAR_GET(fm4_car_radar_opacity), 0.3, 1.0));
  if (g_race.clock >= g_race.next_log && want) {
    g_race.next_log = g_race.clock + 5;
    REXLOG_INFO("Car radar: shown, {} cars within {:.0f} m, nearest {:.1f} m, sides L {:.2f} "
                "R {:.2f}, camera {}",
                shown.cars.size(), range, nearest, shown.sides.left, shown.sides.right,
                CameraViewName(view));
  }
  const bool visible = fade > 0;
  Publish(std::move(shown), debug);
  ShowOverlay(visible);
}

std::optional<PilotView> Pilot() {
  const std::lock_guard lock(g_shown_mutex);
  return g_pilot;
}

void KeepPlayerTracked(bool on) { g_keep_player.store(on, std::memory_order_relaxed); }

std::optional<PlayerBody> Player(const uint8_t* base) {
  if (!g_race.player || !DynamicsValid(base, g_race.player_dynamics)) {
    return std::nullopt;
  }
  return PlayerBody{LoadVec3(base, g_race.player_dynamics + kDynVelocity),
                    LoadVec3(base, g_race.player_dynamics + kDynRows + 0x10)};
}

void SetOverlayHost(std::function<void(bool show)> host) {
  const std::lock_guard lock(g_host_mutex);
  g_overlay_host = std::move(host);
  g_overlay_shown = false;
}

void SetGuestFrameCounter(std::function<uint64_t()> counter) {
  const std::lock_guard lock(g_host_mutex);
  g_frame_counter = std::move(counter);
}

uint64_t GuestFrames() {
  const std::lock_guard lock(g_host_mutex);
  return g_frame_counter ? g_frame_counter() : 0;
}

RadarShown Shown() {
  const std::lock_guard lock(g_shown_mutex);
  return g_shown;
}

RadarDebug DebugNow() {
  const std::lock_guard lock(g_shown_mutex);
  return g_debug;
}

void SetForceShow(bool on) {
  rex::cvar::SetFlagByName("fm4_car_radar_show_always", on ? "true" : "false");
}
bool ForceShow() { return REXCVAR_GET(fm4_car_radar_show_always); }

}  // namespace fm4_static_recomp::carradar
