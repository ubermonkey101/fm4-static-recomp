// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "ai_reactions.h"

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

std::mutex g_feed_mutex;
Feed g_feed;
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
  }
  ShowOverlay(true);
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
  bool feed_active;
  {
    const std::lock_guard lock(g_feed_mutex);
    feed_active = g_feed.Active(WallSeconds());
  }
  if (!feed_active) {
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

}  // namespace fm4_static_recomp::aireactions
