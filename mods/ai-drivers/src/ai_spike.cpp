// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
//
// Research spike for an AI reactions mod: find each car's state, the AI drivers and their
// tunables in guest memory (SPIKE-ai-emotes.md). Everything here is diagnostics behind
// --fm4_ai_spike_log; the game is only written to when --fm4_ai_spike_poke asks for it.
#include "ai_spike.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <bit>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <fmt/format.h>
#include <rex/cvar.h>
#include <rex/logging.h>

REXCVAR_DEFINE_BOOL(fm4_ai_spike_log, false, "Forza Motorsport 4",
                    "Diagnostics (AI reactions spike): log every car the physics steps, find the "
                    "AI driver objects in guest memory when a race starts and log the fields "
                    "fm4_ai_spike_fields names");
REXCVAR_DEFINE_STRING(fm4_ai_spike_dump, "", "Forza Motorsport 4",
                      "Diagnostics (AI reactions spike): a file that receives raw dumps of the "
                      "cars and AI objects (at race start, then every fm4_ai_spike_period)");
REXCVAR_DEFINE_DOUBLE(fm4_ai_spike_period, 1.0, "Forza Motorsport 4",
                      "Diagnostics (AI reactions spike): seconds between field logs and dumps");
REXCVAR_DEFINE_STRING(fm4_ai_spike_fields, "", "Forza Motorsport 4",
                      "Diagnostics (AI reactions spike): fields logged per object, as "
                      "<target>:<offset>[><offset>]:<type>:<label>,... where target is car or a "
                      "vtable in hex, > follows a pointer and type is f, f3, w, h or b");
REXCVAR_DEFINE_STRING(fm4_ai_spike_poke, "", "Forza Motorsport 4",
                      "Diagnostics (AI reactions spike): writes, as <vtable>:<offset>=<float>,... "
                      "(or =<n>i for a word), to every object of that vtable, applied every tick "
                      "from fm4_ai_spike_poke_after seconds into a race");
REXCVAR_DEFINE_DOUBLE(fm4_ai_spike_poke_after, 20.0, "Forza Motorsport 4",
                      "Diagnostics (AI reactions spike): race seconds before fm4_ai_spike_poke "
                      "applies");

REXCVAR_DEFINE_BOOL(fm4_ai_spike_events, true, "Forza Motorsport 4",
                    "Diagnostics (AI reactions spike): with fm4_ai_spike_log, log each car's state "
                    "every fm4_ai_spike_period and the player's contacts and overtakes as they "
                    "happen");
REXCVAR_DEFINE_BOOL(fm4_ai_spike_raw_collisions, false, "Forza Motorsport 4",
                    "Diagnostics (AI reactions spike): log every collision sound call (40 a second "
                    "at most)");
REXCVAR_DEFINE_DOUBLE(fm4_ai_spike_aggression, -1.0, "Forza Motorsport 4",
                      "Diagnostics (AI reactions spike): from fm4_ai_spike_poke_after seconds into "
                      "a race, every AI driver's passing aggression (0 to 1) is set to this and "
                      "the game's own blend (sub_82A91C08) runs again; -1 leaves it");
REXCVAR_DEFINE_DOUBLE(fm4_ai_spike_torque_call, 0.0, "Forza Motorsport 4",
                      "AI spike: if > 0, after fm4_ai_spike_poke_after s (with fm4_ai_spike_skill) "
                      "call the meta driver's torque setter sub_82A91A70 on every AI with this "
                      "factor (torque = NominalTorqueScale x factor)");
REXCVAR_DEFINE_INT32(fm4_ai_spike_lane, -1, "Forza Motorsport 4",
                     "AI spike (R3): force the chosen AI cars (fm4_ai_spike_only) onto this AI "
                     "line (0-7 the alternates, 8 the racing line) for fm4_ai_spike_lane_seconds "
                     "from fm4_ai_spike_lane_at; -1 off");
REXCVAR_DEFINE_DOUBLE(fm4_ai_spike_offset, 0.0, "Forza Motorsport 4",
                      "AI spike (R3b): steer the chosen AI cars (fm4_ai_spike_only) this many "
                      "metres off the racing line (+ left) through the follower's target override, "
                      "for fm4_ai_spike_lane_seconds from fm4_ai_spike_lane_at; 0 off");
REXCVAR_DEFINE_DOUBLE(fm4_ai_spike_lane_at, 35.0, "Forza Motorsport 4",
                      "AI spike (R3): seconds after the cars start stepping to force the line");
REXCVAR_DEFINE_DOUBLE(fm4_ai_spike_lane_seconds, 10.0, "Forza Motorsport 4",
                      "AI spike (R3): how long the line is forced");
REXCVAR_DEFINE_STRING(fm4_ai_spike_only, "", "Forza Motorsport 4",
                      "AI spike: 'odd' or 'even' applies fm4_ai_spike_skill, the re-apply and the "
                      "torque call only to AI cars with that roster index (the rest are the "
                      "control group); empty: every AI");
REXCVAR_DEFINE_BOOL(fm4_ai_spike_reapply, false, "Forza Motorsport 4",
                    "AI spike: after fm4_ai_spike_skill is applied, call the meta driver's "
                    "config apply sub_82A94F78(meta, 0) on every AI, which the game runs only at "
                    "set-up (torque scale, cheat level, traction assist)");
REXCVAR_DEFINE_BOOL(fm4_ai_spike_names, false, "Forza Motorsport 4",
                    "AI spike: at the start, search guest memory for each car's driver name "
                    "(slow: seconds per car, holds up the pre-race scene)");
REXCVAR_DEFINE_DOUBLE(fm4_ai_spike_measure, 0.0, "Forza Motorsport 4",
                      "AI spike: if > 0, measures how the AI drives for that many seconds from "
                      "when the player sets off (contacts, passes, side by side, gaps) and logs "
                      "a summary");
REXCVAR_DEFINE_STRING(fm4_ai_spike_skill, "", "Forza Motorsport 4",
                      "AI spike: '<offset>=<value>|*<factor>,...' into every AI driver's skill "
                      "config (CMetaAIDriver+0x4C -> 1676 bytes; decimal offsets into its AISkills "
                      "block at +280, e.g. 68 is NominalTorqueScale; b<offset>=<n> writes a byte) after "
                      "fm4_ai_spike_poke_after s; logs the skill "
                      "fields then and when the measurement ends");
REXCVAR_DEFINE_DOUBLE(fm4_ai_spike_hold_skill, 0.0, "Forza Motorsport 4",
                      "AI spike: if > 0, from fm4_ai_spike_poke_after s on, write this braking and "
                      "cornering skill into the chosen AI cars' line followers (+140/+132) every "
                      "tick, so the game's own re-rolls cannot undo it; logs what it overwrote");
REXCVAR_DEFINE_DOUBLE(fm4_ai_spike_hold_torque, 0.0, "Forza Motorsport 4",
                      "AI spike: if > 0, from fm4_ai_spike_poke_after s on, set the chosen AI cars' "
                      "torque factor to this every tick (through sub_82A91A70) when the game changed it");
REXCVAR_DEFINE_DOUBLE(fm4_ai_spike_camera_at, 0.0, "Forza Motorsport 4",
                      "Diagnostics (AI reactions spike): this many seconds into a race, search "
                      "guest memory for camera matrices near the player's car (view, world or "
                      "view-projection), then recheck the hits three times 1.5 s apart; 0 is off");

namespace fm4_static_recomp::aispike {
namespace {

uint32_t Word(const uint8_t* base, uint32_t address) {
  uint32_t value;
  std::memcpy(&value, base + address, 4);
  return std::byteswap(value);
}

float Float(const uint8_t* base, uint32_t address) {
  return std::bit_cast<float>(Word(base, address));
}

// The RacingAI classes and others of interest, by vtable (Rev 1, from their RTTI).
struct KnownClass {
  uint32_t vtable;
  const char* name;
};
constexpr KnownClass kClasses[] = {
    {0x82002DB4, "CAIDrivatar"},       {0x82184A80, "CDrivatarDriverBase"},
    {0x82184794, "CAIDriver"},         {0x821848DC, "CMetaAIDriver"},
    {0x82184738, "CDriver"},           {0x8218486C, "CPassingDriver"},
    {0x82002360, "CHumanDriver"},      {0x82003010, "CAICar"},
    {0x821848D4, "CGameInfo"},         {0x8218472C, "CAIStateMachine2"},
    {0x821847E0, "CCrashRecoveryDriver"}, {0x82184838, "CLearningAI"},
    {0x82002594, "CCollisionModifier"}, {0x82001CD4, "CPassFeat"},
    {0x820031FC, "CRaceFeatComponent"}, {0x8205391C, "CPositionIndicatorCtrl"},
    {0x8214C904, "CPresentationCamera"}, {0x8214CD90, "CPresentationCameraDeferred"},
    {0x820581AC, "CCamCockpit"},       {0x82057F4C, "CCamFollow"},
    {0x82004E44, "CCamHood"},          {0x82004D0C, "CCamDriver"},
    {0x82004B7C, "CCamBumperHigh"},    {0x821561F8, "CCollisionAudio"},
    {0x8200DCF4, "CCar"},              {0x82006E34, "CPlayer"},
    {0x82004044, "CPlayerManager"},    {0x8201EDA4, "CNumLapsEndCondition"},
    {0x8200BAB8, "CCarLocal"},         {0x820D10DC, "CAICarStatsImp"},
};

// Dumped every period, not only at race start.
bool DumpedEveryPeriod(uint32_t vtable) {
  switch (vtable) {
    case 0x82002DB4:  // CAIDrivatar
    case 0x82002360:  // CHumanDriver
    case 0x82003010:  // CAICar
    case 0x8214C904:  // CPresentationCamera
    case 0x820581AC:  // the cameras
    case 0x82057F4C:
    case 0x82004E44:
    case 0x82004D0C:
    case 0x82004B7C:
    case 0x8200DCF4:  // CCar
    case 0x82006E34:  // CPlayer
    case 0x8201EDA4:  // CNumLapsEndCondition
      return true;
    default:
      return false;
  }
}

const char* ClassName(uint32_t vtable) {
  for (const KnownClass& known : kClasses) {
    if (known.vtable == vtable) {
      return known.name;
    }
  }
  return nullptr;
}

// How much of [address, address + size) is committed, readable host memory.
uint32_t Readable(const uint8_t* base, uint32_t address, uint32_t size) {
  MEMORY_BASIC_INFORMATION info;
  uint32_t done = 0;
  while (done < size) {
    if (!VirtualQuery(base + address + done, &info, sizeof(info)) || info.State != MEM_COMMIT ||
        (info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) || !(info.Protect & 0xEE)) {
      break;
    }
    const uintptr_t end = reinterpret_cast<uintptr_t>(info.BaseAddress) + info.RegionSize;
    done = uint32_t(std::min<uintptr_t>(end - reinterpret_cast<uintptr_t>(base + address), size));
  }
  return done;
}

struct Field {
  bool car = false;
  uint32_t vtable = 0;
  uint32_t offset = 0;
  std::optional<uint32_t> then;  // after following the pointer at offset
  std::string type;
  std::string label;
};

std::optional<uint32_t> ParseHex(std::string_view text) {
  if (text.starts_with("0x") || text.starts_with("0X")) {
    text.remove_prefix(2);
  }
  uint32_t value = 0;
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value, 16);
  if (error != std::errc{} || end != text.data() + text.size() || text.empty()) {
    return std::nullopt;
  }
  return value;
}

std::vector<std::string_view> Split(std::string_view text, char separator) {
  std::vector<std::string_view> parts;
  while (!text.empty()) {
    const size_t at = text.find(separator);
    parts.push_back(text.substr(0, at));
    if (at == std::string_view::npos) {
      break;
    }
    text.remove_prefix(at + 1);
  }
  return parts;
}

std::vector<Field> ParseFields(std::string_view text) {
  std::vector<Field> fields;
  for (std::string_view entry : Split(text, ',')) {
    const auto parts = Split(entry, ':');
    if (parts.size() < 3) {
      REXLOG_WARN("AI spike: field '{}' ignored", entry);
      continue;
    }
    Field field;
    field.car = parts[0] == "car";
    const auto vtable = field.car ? std::optional<uint32_t>(0) : ParseHex(parts[0]);
    const auto path = Split(parts[1], '>');
    const auto offset = ParseHex(path[0]);
    if (!vtable || !offset || path.size() > 2) {
      REXLOG_WARN("AI spike: field '{}' ignored", entry);
      continue;
    }
    field.vtable = *vtable;
    field.offset = *offset;
    if (path.size() == 2) {
      field.then = ParseHex(path[1]);
      if (!field.then) {
        REXLOG_WARN("AI spike: field '{}' ignored", entry);
        continue;
      }
    }
    field.type = std::string(parts[2]);
    field.label = parts.size() > 3 ? std::string(parts[3]) : std::string(parts[1]);
    fields.push_back(field);
  }
  return fields;
}

std::string FormatField(const uint8_t* base, uint32_t object, const Field& field) {
  uint32_t address = object + field.offset;
  if (field.then) {
    const uint32_t pointer = Word(base, address);
    if (pointer < 0x10000 || Readable(base, pointer + *field.then, 16) < 16) {
      return fmt::format("{}=<{:08X}>", field.label, pointer);
    }
    address = pointer + *field.then;
  }
  if (Readable(base, address, 12) < 12) {
    return fmt::format("{}=?", field.label);
  }
  if (field.type == "f") {
    return fmt::format("{}={:.4g}", field.label, Float(base, address));
  }
  if (field.type == "f3") {
    return fmt::format("{}=({:.3f},{:.3f},{:.3f})", field.label, Float(base, address),
                       Float(base, address + 4), Float(base, address + 8));
  }
  if (field.type == "h") {
    return fmt::format("{}={}", field.label, uint32_t(base[address]) << 8 | base[address + 1]);
  }
  if (field.type == "b") {
    return fmt::format("{}={}", field.label, base[address]);
  }
  return fmt::format("{}={:08X}", field.label, Word(base, address));
}

struct Poke {
  uint32_t vtable = 0;
  uint32_t offset = 0;
  uint32_t word = 0;
  bool is_float = true;
  float value = 0;
};

std::vector<Poke> ParsePokes(std::string_view text) {
  std::vector<Poke> pokes;
  for (std::string_view entry : Split(text, ',')) {
    const size_t colon = entry.find(':');
    const size_t equals = entry.find('=');
    if (colon == std::string_view::npos || equals == std::string_view::npos || equals < colon) {
      REXLOG_WARN("AI spike: poke '{}' ignored", entry);
      continue;
    }
    const auto vtable = ParseHex(entry.substr(0, colon));
    const auto offset = ParseHex(entry.substr(colon + 1, equals - colon - 1));
    std::string value(entry.substr(equals + 1));
    if (!vtable || !offset || value.empty()) {
      REXLOG_WARN("AI spike: poke '{}' ignored", entry);
      continue;
    }
    Poke poke{*vtable, *offset};
    if (value.back() == 'i') {
      poke.is_float = false;
      poke.word = uint32_t(std::stoll(value.substr(0, value.size() - 1), nullptr, 0));
    } else {
      poke.value = std::stof(value);
      poke.word = std::bit_cast<uint32_t>(poke.value);
    }
    pokes.push_back(poke);
  }
  return pokes;
}

std::mutex g_cars_mutex;
std::map<uint32_t, double> g_cars;  // car -> race time it was last stepped
double g_clock = 0;

struct RaceState {
  bool active = false;
  double started = 0;
  double next_log = 0;
  bool scanned = false;
  size_t car_count = 0;
  std::map<uint32_t, std::vector<uint32_t>> instances;  // vtable -> objects
  std::string fields_text, pokes_text;
  std::vector<Field> fields;
  std::vector<Poke> pokes;
  std::map<uint64_t, uint32_t> poked;  // object << 32 | offset -> the game's word before
};
RaceState g_race;
std::FILE* g_dump = nullptr;
std::string g_dump_path;

std::FILE* Dump() {
  const std::string path = REXCVAR_GET(fm4_ai_spike_dump);
  if (path != g_dump_path) {
    if (g_dump) {
      std::fclose(g_dump);
      g_dump = nullptr;
    }
    g_dump_path = path;
    if (!path.empty()) {
      g_dump = std::fopen(path.c_str(), "ab");
      REXLOG_INFO("AI spike: dumps {} {}", g_dump ? "go to" : "cannot open", path);
    }
  }
  return g_dump;
}

// A record: 'AISP', kind (1 car, 2 object), its vtable, address, race seconds (double), size,
// then the guest bytes as they are (big-endian).
void DumpObject(const uint8_t* base, uint32_t kind, uint32_t vtable, uint32_t address,
                uint32_t size) {
  std::FILE* const file = Dump();
  if (!file) {
    return;
  }
  size = Readable(base, address, size);
  const double time = g_clock - g_race.started;
  std::fwrite("AISP", 1, 4, file);
  std::fwrite(&kind, 4, 1, file);
  std::fwrite(&vtable, 4, 1, file);
  std::fwrite(&address, 4, 1, file);
  std::fwrite(&time, 8, 1, file);
  std::fwrite(&size, 4, 1, file);
  std::fwrite(base + address, 1, size, file);
}

// Every committed guest page from 0x00010000 to 0xC0000000 (the virtual heaps, the executable's
// image and the first physical view), for words equal to a known vtable.
void Scan(const uint8_t* base) {
  const auto started = std::chrono::steady_clock::now();
  g_race.instances.clear();
  uint64_t scanned_bytes = 0;
  uint64_t address = 0x10000;
  while (address < 0xC0000000) {
    MEMORY_BASIC_INFORMATION info;
    if (!VirtualQuery(base + address, &info, sizeof(info))) {
      break;
    }
    const uint64_t region_end =
        address + (reinterpret_cast<uintptr_t>(info.BaseAddress) + info.RegionSize -
                   reinterpret_cast<uintptr_t>(base + address));
    const bool readable = info.State == MEM_COMMIT &&
                          !(info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) && (info.Protect & 0xEE);
    if (readable) {
      const uint64_t end = std::min<uint64_t>(region_end, 0xC0000000);
      for (uint64_t at = address; at + 4 <= end; at += 4) {
        const uint32_t word = Word(base, uint32_t(at));
        if ((word & 0xFF000000) != 0x82000000) {
          continue;
        }
        if (ClassName(word)) {
          auto& list = g_race.instances[word];
          if (list.size() < 64) {
            list.push_back(uint32_t(at));
          }
        }
      }
      scanned_bytes += end - address;
    }
    address = region_end;
  }
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() -
                                                              started)
                        .count();
  REXLOG_INFO("AI spike: scanned {} MB of guest memory in {:.0f} ms", scanned_bytes >> 20, ms);
}

void LogInstances(const uint8_t* base, const std::vector<uint32_t>& cars) {
  const std::set<uint32_t> car_set(cars.begin(), cars.end());
  for (const auto& [vtable, objects] : g_race.instances) {
    std::string list;
    for (uint32_t object : objects) {
      list += fmt::format(" {:08X}", object);
    }
    REXLOG_INFO("AI spike: {} ({:08X}) x{}:{}", ClassName(vtable), vtable, objects.size(), list);
    for (uint32_t object : objects) {
      // Which cars, and which other known objects, this one points at (first 0x2000 bytes).
      const uint32_t size = Readable(base, object, 0x2000) & ~3u;
      std::string links;
      for (uint32_t offset = 0; offset < size; offset += 4) {
        const uint32_t word = Word(base, object + offset);
        if (car_set.contains(word)) {
          links += fmt::format(" +{:X}=car {:08X}", offset, word);
        }
        for (const auto& [other_vtable, others] : g_race.instances) {
          if (std::find(others.begin(), others.end(), word) != others.end()) {
            links += fmt::format(" +{:X}={} {:08X}", offset, ClassName(other_vtable), word);
          }
        }
      }
      if (!links.empty()) {
        REXLOG_INFO("AI spike:   {} {:08X} links:{}", ClassName(vtable), object, links);
      }
      DumpObject(base, 2, vtable, object, 0x2000);
    }
  }
}

void LogFields(const uint8_t* base, const std::vector<uint32_t>& cars) {
  const std::string text = REXCVAR_GET(fm4_ai_spike_fields);
  if (text != g_race.fields_text) {
    g_race.fields_text = text;
    g_race.fields = ParseFields(text);
  }
  if (g_race.fields.empty()) {
    return;
  }
  const double time = g_clock - g_race.started;
  auto log_object = [&](uint32_t object, bool car, uint32_t vtable, const char* what) {
    std::string line;
    for (const Field& field : g_race.fields) {
      if (field.car == car && (car || field.vtable == vtable)) {
        line += " " + FormatField(base, object, field);
      }
    }
    if (!line.empty()) {
      REXLOG_INFO("AI spike: t={:.1f} {} {:08X}{}", time, what, object, line);
    }
  };
  for (uint32_t car : cars) {
    log_object(car, true, 0, "car");
  }
  for (const auto& [vtable, objects] : g_race.instances) {
    for (uint32_t object : objects) {
      log_object(object, false, vtable, ClassName(vtable));
    }
  }
}

void ApplyPokes(uint8_t* base) {
  const std::string text = REXCVAR_GET(fm4_ai_spike_poke);
  if (text != g_race.pokes_text) {
    g_race.pokes_text = text;
    g_race.pokes = ParsePokes(text);
  }
  if (g_race.pokes.empty() || g_clock - g_race.started < REXCVAR_GET(fm4_ai_spike_poke_after)) {
    return;
  }
  for (const Poke& poke : g_race.pokes) {
    const auto it = g_race.instances.find(poke.vtable);
    if (it == g_race.instances.end()) {
      continue;
    }
    for (uint32_t object : it->second) {
      const uint32_t address = object + poke.offset;
      const uint32_t before = Word(base, address);
      const uint64_t key = uint64_t(object) << 32 | poke.offset;
      const auto [entry, first] = g_race.poked.try_emplace(key, before);
      if (first) {
        REXLOG_INFO("AI spike: poke {:08X}+{:X}: game's {:08X} ({:.4g}) -> {:08X}", object,
                    poke.offset, before, std::bit_cast<float>(before), poke.word);
      } else if (before != poke.word) {
        // The game wrote the field again since the last tick: it is live state, not a copy
        // made at race start.
        REXLOG_INFO("AI spike: poke {:08X}+{:X}: the game rewrote it to {:08X} ({:.4g})", object,
                    poke.offset, before, std::bit_cast<float>(before));
      }
      const uint32_t value = std::byteswap(poke.word);
      std::memcpy(base + address, &value, 4);
    }
  }
}

// What a guest pointer is, for the log: a car the physics steps, a known object, or its vtable.
std::string Describe(const uint8_t* base, uint32_t pointer) {
  {
    const std::lock_guard lock(g_cars_mutex);
    if (g_cars.contains(pointer)) {
      return fmt::format("car {:08X}", pointer);
    }
  }
  for (const auto& [vtable, objects] : g_race.instances) {
    if (std::find(objects.begin(), objects.end(), pointer) != objects.end()) {
      return fmt::format("{} {:08X}", ClassName(vtable), pointer);
    }
  }
  if (pointer >= 0x10000 && Readable(base, pointer, 4) == 4) {
    return fmt::format("{:08X}(vt {:08X})", pointer, Word(base, pointer));
  }
  return fmt::format("{:08X}", pointer);
}

std::string Vector(const uint8_t* base, uint32_t pointer) {
  if (pointer < 0x10000 || Readable(base, pointer, 16) < 16) {
    return fmt::format("<{:08X}>", pointer);
  }
  const float x = Float(base, pointer), y = Float(base, pointer + 4), z = Float(base, pointer + 8);
  return fmt::format("({:.2f},{:.2f},{:.2f}|{:.2f})", x, y, z, std::sqrt(x * x + y * y + z * z));
}

struct Vec3 {
  float x = 0, y = 0, z = 0;
};

Vec3 LoadVec3(const uint8_t* base, uint32_t address) {
  return {Float(base, address), Float(base, address + 4), Float(base, address + 8)};
}

float Length(const Vec3& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }

// CCarDynamics (Rev 1): +0x10 world position (y up), +0x20 orientation (3 rows of 16 bytes),
// +0x50 world velocity in m/s, +0x60 angular velocity; its collision interface at +0x960 is what
// CAICar +0x818 and the collision sounds hold. CAICar +0x14 is 0 for the human player.
// CPassingDriver +0x1C is its CAICar, +0x4C its CMetaAIDriver, +0x2CC the temperament
// (aggression, start pass at impact time, trailing distance, car clearance, track edge clearance,
// two more, scripted / interaction line / low relative velocity pass probabilities) and +0x2F4
// the 15 values the game blends from the aggression.
constexpr uint32_t kDynPosition = 0x10;
constexpr uint32_t kDynVelocity = 0x50;
constexpr uint32_t kDynCollision = 0x960;
constexpr uint32_t kAiCarCollision = 0x818;
constexpr uint32_t kAiCarDriverKind = 0x14;
constexpr uint32_t kPassingCar = 0x1C;
constexpr uint32_t kPassingMeta = 0x4C;
constexpr uint32_t kPassingAggression = 0x2CC;
constexpr uint32_t kPassingBlended = 0x2F4;
constexpr uint32_t kAggressionBlend = 0x82A91C08;
constexpr uint32_t kPassingVtable = 0x8218486C;
constexpr uint32_t kAiCarVtable = 0x82003010;

struct Entry {
  int index = 0;
  uint32_t aicar = 0, dyn = 0, passing = 0, meta = 0;
  bool human = false;
  double odometer = 0;
  Vec3 last{};
  bool has_last = false;
  int side = 0;            // overtakes: the side of the player this car was last on (+ ahead)
  double side_since = 0;   // when that side was first seen this time
  int pending_side = 0;
};

// The roster is read by the collision sound hook on another thread.
std::mutex g_roster_mutex;
std::vector<Entry> g_roster;
bool g_aggression_done = false;

struct Contact {
  double first = 0, last = 0;
  float peak = 0;
  int calls = 0;
};
std::map<std::pair<int, int>, Contact> g_contacts;  // (car, other car or -1 for the world)

// --- Driving measurement (fm4_ai_spike_measure) ---
struct Measure {
  bool running = false, done = false;
  double start = 0, last = 0;
  // Contacts: a pair's sounds less than 0.5 s apart are one contact. Written by the audio hook.
  std::map<std::pair<int, int>, double> contact_last;
  int ai_ai_contacts = 0, ai_player_contacts = 0, ai_ai_sounds = 0;
  float ai_ai_peak_sum = 0;
  // AI pairs (i < j): who is ahead by distance driven, held 1 s.
  std::map<std::pair<int, int>, std::pair<int, double>> order;  // (side, pending since)
  std::map<std::pair<int, int>, int> order_held;
  int ai_ai_passes = 0;
  double alongside_seconds = 0;  // summed over AI pairs
  float min_lateral_sum = 0;
  std::map<std::pair<int, int>, float> min_lateral;
  double follow_gap_sum = 0, follow_samples = 0, close_follow_seconds = 0, ai_seconds = 0;
  double near_player_seconds = 0;  // summed over AI cars within 8 m of the player
  std::map<int, double> start_odometer;
  bool half_logged = false;
  // Spinning: an AI car turning faster than 1.5 rad/s about the vertical above 8 m/s, by car.
  std::map<int, double> spin_seconds;
};
Measure g_measure;

int IndexOfCollision(uint32_t collision) {
  for (const Entry& entry : g_roster) {
    if (entry.dyn + kDynCollision == collision) {
      return entry.index;
    }
  }
  return -2;
}

std::string CarName(int index) {
  if (index == -1) {
    return "world";
  }
  for (const Entry& entry : g_roster) {
    if (entry.index == index) {
      return entry.human ? fmt::format("#{} (player)", index) : fmt::format("#{}", index);
    }
  }
  return fmt::format("#{}?", index);
}

// --- Driver names (phase 4 lead) ---
constexpr uint32_t kPlayerVtable = 0x82006E34;

// Text at `address`: ASCII or big-endian UTF-16, 3 or more letters. Empty if none.
std::string TextAt(const uint8_t* base, uint32_t address) {
  if (Readable(base, address, 64) != 64) {
    return {};
  }
  const auto letter = [](uint32_t c) { return c >= 0x20 && c < 0x7F; };
  std::string ascii, wide;
  for (uint32_t i = 0; i < 64 && letter(base[address + i]); ++i) {
    ascii += char(base[address + i]);
  }
  for (uint32_t i = 0; i + 1 < 64 && base[address + i] == 0 && letter(base[address + i + 1]);
       i += 2) {
    wide += char(base[address + i + 1]);
  }
  const auto words = [](const std::string& t) {
    return t.size() >= 3 && std::count_if(t.begin(), t.end(), [](char c) {
                               return std::isalpha(static_cast<unsigned char>(c));
                             }) >= 3;
  };
  if (words(wide)) {
    return "u\"" + wide + "\"";
  }
  if (words(ascii)) {
    return "\"" + ascii + "\"";
  }
  return {};
}

// Logs the text in an object and in what its words point to, `depth` levels down.
void LogTextIn(const uint8_t* base, uint32_t object, uint32_t size, int depth,
               const std::string& path, std::string& out, int& found) {
  if (Readable(base, object, size) != size) {
    return;
  }
  for (uint32_t off = 0; off + 4 <= size && found < 40; off += 4) {
    const std::string here = TextAt(base, object + off);
    if (!here.empty() && (off == 0 || TextAt(base, object + off - 4).empty())) {
      out += fmt::format(" {}+{:X}={}", path, off, here);
      ++found;
    }
    const uint32_t pointer = Word(base, object + off);
    if (depth > 0 && pointer >= 0x10000 && pointer < 0xE0000000u && pointer != object) {
      const std::string there = TextAt(base, pointer);
      if (!there.empty()) {
        out += fmt::format(" {}+{:X}>{}", path, off, there);
        ++found;
      } else if (depth > 1) {
        LogTextIn(base, pointer, 0x80, depth - 1, fmt::format("{}+{:X}>", path, off), out, found);
      }
    }
  }
}

void LogDriverNames(const uint8_t* base) {
  const auto players = g_race.instances.find(kPlayerVtable);
  if (players == g_race.instances.end()) {
    REXLOG_INFO("AI spike: names: no CPlayer found");
    return;
  }
  for (const uint32_t player : players->second) {
    const uint32_t row = Readable(base, player + 0xA8, 4) == 4 ? Word(base, player + 0xA8) : 0;
    const uint32_t id = row >= 0x10000 && Readable(base, row + 0x10, 4) == 4
                            ? Word(base, row + 0x10)
                            : 0;
    const uint32_t ccar = Word(base, player + 0x98);
    // Which CAICar or CCarDynamics the CCar points to, or which CAICar points to the CCar.
    std::string link;
    for (const Entry& entry : g_roster) {
      for (uint32_t off = 0; off < 0x2000 && Readable(base, ccar + off, 4) == 4; off += 4) {
        const uint32_t word = Word(base, ccar + off);
        if (word == entry.aicar || word == entry.dyn) {
          link += fmt::format(" CCar+{:X}->{}#{}", off, word == entry.aicar ? "CAICar" : "dyn",
                              entry.index);
        }
      }
      for (uint32_t off = 0; off < 0x900; off += 4) {
        if (Word(base, entry.aicar + off) == ccar) {
          link += fmt::format(" CAICar#{}+{:X}->CCar", entry.index, off);
        }
        if (Word(base, entry.aicar + off) == player) {
          link += fmt::format(" CAICar#{}+{:X}->CPlayer", entry.index, off);
        }
      }
    }
    // Any of the car's objects holding the CPlayer or its CCar.
    const auto drivatars = g_race.instances.find(0x82002DB4);
    for (const Entry& entry : g_roster) {
      std::vector<std::pair<const char*, std::pair<uint32_t, uint32_t>>> objects = {
          {"dyn", {entry.dyn, 0x1000}},
          {"passing", {entry.passing, 0x330}},
          {"meta", {entry.meta, 0x1A0}}};
      if (drivatars != g_race.instances.end()) {
        for (const uint32_t drivatar : drivatars->second) {
          if (Word(base, drivatar + 0x1C) == entry.aicar) {
            objects.push_back({"drivatar", {drivatar, 0x400}});
          }
        }
      }
      for (const auto& [kind, object] : objects) {
        const auto [address, size] = object;
        if (address < 0x10000 || Readable(base, address, size) != size) {
          continue;
        }
        for (uint32_t off = 0; off < size; off += 4) {
          const uint32_t word = Word(base, address + off);
          if (word == player || word == ccar) {
            link += fmt::format(" {}#{}+{:X}->{}", kind, entry.index, off,
                                word == player ? "CPlayer" : "CCar");
          }
        }
      }
    }
    std::string text;
    int found = 0;
    LogTextIn(base, player, 0x200, 3, "P", text, found);
    if (row >= 0x10000) {
      LogTextIn(base, row, 0x100, 2, "row", text, found);
    }
    REXLOG_INFO("AI spike: names: CPlayer {:08X} AIPlayers id {} CCar {:08X}:{} text:{}", player,
                id, ccar, link, text);
    // The raw words near the name pointers, with what each points to.
    std::string words;
    for (uint32_t off = 0x60; off < 0xB0; off += 4) {
      const uint32_t w = Word(base, player + off);
      words += fmt::format(" +{:X}:{:08X}", off, w);
    }
    for (const uint32_t field : {0x7Cu, 0x80u}) {
      const uint32_t target = Word(base, player + field);
      if (target < 0x10000 || Readable(base, target, 0x40) != 0x40) {
        continue;
      }
      words += fmt::format(" | [{:X}]={:08X}:", field, target);
      for (uint32_t off = 0; off < 0x40; off += 4) {
        const uint32_t w = Word(base, target + off);
        const std::string t = w >= 0x10000 ? TextAt(base, w) : std::string();
        words += fmt::format(" {:08X}{}", w, t.empty() ? "" : "=" + t);
      }
    }
    REXLOG_INFO("AI spike: names raw {:08X} id {}:{}", player, id, words);
  }
}

// A string value object (vt 0x8200267C: wchar_t* at +4, length + 1 at +8): its text.
std::string NameValue(const uint8_t* base, uint32_t value) {
  if (value < 0x10000 || Readable(base, value, 12) != 12 || Word(base, value) != 0x8200267Cu) {
    return {};
  }
  const uint32_t text = Word(base, value + 4);
  const uint32_t length = Word(base, value + 8);
  if (length == 0 || length > 64 || Readable(base, text, length * 2) != length * 2) {
    return {};
  }
  std::string out;
  for (uint32_t i = 0; i + 1 < length; ++i) {
    const uint32_t c = uint32_t(base[text + 2 * i]) << 8 | base[text + 2 * i + 1];
    out += c < 0x80 ? char(c) : '?';
  }
  return out;
}

// Name values reachable from a car object, two pointers deep.
void FindNameValues(const uint8_t* base, uint32_t object, uint32_t size, int depth,
                    const std::string& path, std::string& out, std::set<uint32_t>& seen) {
  if (object < 0x10000 || Readable(base, object, size) != size || !seen.insert(object).second) {
    return;
  }
  for (uint32_t off = 0; off < size; off += 4) {
    const uint32_t word = Word(base, object + off);
    const std::string name = NameValue(base, word);
    if (!name.empty()) {
      out += fmt::format(" {}+{:X}=\"{}\"", path, off, name);
    } else if (depth > 0 && word >= 0x10000 && word < 0xE0000000u) {
      FindNameValues(base, word, 0x100, depth - 1, fmt::format("{}+{:X}>", path, off), out, seen);
    }
  }
}

// Which roster car each CPlayer drives: look for the car's position (CCarDynamics +0x10)
// inside the player's CCar.
void LogCarNames(const uint8_t* base) {
  const auto players = g_race.instances.find(kPlayerVtable);
  if (players == g_race.instances.end()) {
    return;
  }
  for (const uint32_t player : players->second) {
    const uint32_t ccar = Word(base, player + 0x98);
    const uint32_t value = Word(base, player + 0x80);
    std::string out;
    for (const Entry& entry : g_roster) {
      const float x = Float(base, entry.dyn + 0x10), y = Float(base, entry.dyn + 0x14),
                  z = Float(base, entry.dyn + 0x18);
      for (uint32_t off = 0; off + 12 <= 0x4000 && Readable(base, ccar + off, 12) == 12;
           off += 4) {
        if (std::abs(Float(base, ccar + off) - x) < 0.01f &&
            std::abs(Float(base, ccar + off + 4) - y) < 0.01f &&
            std::abs(Float(base, ccar + off + 8) - z) < 0.01f) {
          out += fmt::format(" +{:X}=#{}", off, entry.index);
        }
      }
    }
    REXLOG_INFO("AI spike: names: CPlayer {:08X} \"{}\" CCar {:08X} position at:{}", player,
                NameValue(base, value), ccar, out);
  }
}

void BuildRoster(const uint8_t* base, const std::vector<uint32_t>& cars) {
  const std::lock_guard lock(g_roster_mutex);
  g_roster.clear();
  g_contacts.clear();
  g_aggression_done = false;
  const auto ai_cars = g_race.instances.find(kAiCarVtable);
  const auto passing = g_race.instances.find(kPassingVtable);
  if (ai_cars == g_race.instances.end()) {
    REXLOG_WARN("AI spike: no CAICar found, no roster");
    return;
  }
  for (uint32_t aicar : ai_cars->second) {
    Entry entry;
    entry.aicar = aicar;
    entry.dyn = Word(base, aicar + kAiCarCollision) - kDynCollision;
    entry.human = Word(base, aicar + kAiCarDriverKind) == 0;
    if (std::find(cars.begin(), cars.end(), entry.dyn) == cars.end()) {
      REXLOG_WARN("AI spike: CAICar {:08X} points at {:08X}, not a stepped car", aicar, entry.dyn);
      continue;
    }
    if (passing != g_race.instances.end()) {
      for (uint32_t driver : passing->second) {
        if (Word(base, driver + kPassingCar) == aicar) {
          entry.passing = driver;
          entry.meta = Word(base, driver + kPassingMeta);
        }
      }
    }
    g_roster.push_back(entry);
  }
  // The player first, then by address, so the numbers stay the same through a race.
  std::sort(g_roster.begin(), g_roster.end(), [](const Entry& a, const Entry& b) {
    return a.human != b.human ? a.human : a.aicar < b.aicar;
  });
  for (size_t i = 0; i < g_roster.size(); ++i) {
    Entry& entry = g_roster[i];
    entry.index = int(i);
    REXLOG_INFO("AI spike: roster #{} {}: CAICar {:08X} CCarDynamics {:08X} CPassingDriver {:08X} "
                "CMetaAIDriver {:08X} (vt {:08X}) aggression {:.2f}",
                entry.index, entry.human ? "player" : "AI", entry.aicar, entry.dyn, entry.passing,
                entry.meta,
                entry.meta >= 0x10000 && Readable(base, entry.meta, 4) ? Word(base, entry.meta) : 0,
                entry.passing ? Float(base, entry.passing + kPassingAggression) : -1.0f);
  }
}

std::string Blended(const uint8_t* base, uint32_t passing) {
  std::string text;
  for (uint32_t i = 0; i < 15; ++i) {
    text += fmt::format("{}{:.3g}", i ? "," : "", Float(base, passing + kPassingBlended + 4 * i));
  }
  return text;
}

// --- Camera matrix search (fm4_ai_spike_camera_at) ---

struct CameraCandidate {
  uint32_t address = 0;
  int kind = 0;  // see kCameraKinds
};
constexpr const char* kCameraKinds[] = {"world (row)", "view (row)", "world (column)",
                                        "view (column)", "view-projection (row)",
                                        "view-projection (column)"};
std::vector<CameraCandidate> g_camera_candidates;
int g_camera_stage = 0;  // 0 not yet, 1-3 rechecks done, 4 finished
double g_camera_next = 0;

bool Near(float a, float b, float tolerance) { return std::fabs(a - b) <= tolerance; }

// What the 16 floats at `address` say about the camera, as kinds that fit the player at `p`.
// `detail` gets a description of the first fit.
uint32_t CameraFits(const uint8_t* base, uint32_t address, const Vec3& p, std::string* detail) {
  float m[16];
  for (int i = 0; i < 16; ++i) {
    m[i] = Float(base, address + 4 * i);
    if (!std::isfinite(m[i]) || std::fabs(m[i]) > 1e5f) {
      return 0;
    }
  }
  uint32_t fits = 0;
  const auto close = [&](const Vec3& c) {
    const float d = Length(Vec3{c.x - p.x, c.y - p.y, c.z - p.z});
    return d >= 0.5f && d <= 30.0f;
  };
  const auto orthonormal = [&](const float (&r)[3][3]) {
    for (int i = 0; i < 3; ++i) {
      if (!Near(r[i][0] * r[i][0] + r[i][1] * r[i][1] + r[i][2] * r[i][2], 1.0f, 0.02f)) {
        return false;
      }
      const int j = (i + 1) % 3;
      if (std::fabs(r[i][0] * r[j][0] + r[i][1] * r[j][1] + r[i][2] * r[j][2]) > 0.02f) {
        return false;
      }
    }
    return true;
  };
  const float r[3][3] = {{m[0], m[1], m[2]}, {m[4], m[5], m[6]}, {m[8], m[9], m[10]}};
  // Row vectors (v' = v R + t): translation in the last row.
  if (Near(m[3], 0, 1e-3f) && Near(m[7], 0, 1e-3f) && Near(m[11], 0, 1e-3f) &&
      Near(m[15], 1, 1e-3f) && orthonormal(r)) {
    const Vec3 t{m[12], m[13], m[14]};
    const Vec3 eye{-(t.x * r[0][0] + t.y * r[0][1] + t.z * r[0][2]),
                   -(t.x * r[1][0] + t.y * r[1][1] + t.z * r[1][2]),
                   -(t.x * r[2][0] + t.y * r[2][1] + t.z * r[2][2])};
    if (close(t)) fits |= 1u << 0;
    if (close(eye)) fits |= 1u << 1;
    if (detail && fits) {
      *detail = fmt::format("t=({:.2f},{:.2f},{:.2f}) eye=({:.2f},{:.2f},{:.2f})", t.x, t.y, t.z,
                            eye.x, eye.y, eye.z);
    }
  }
  // Column vectors (v' = R v + t): translation in the last column.
  if (Near(m[12], 0, 1e-3f) && Near(m[13], 0, 1e-3f) && Near(m[14], 0, 1e-3f) &&
      Near(m[15], 1, 1e-3f) && orthonormal(r)) {
    const Vec3 t{m[3], m[7], m[11]};
    const Vec3 eye{-(r[0][0] * t.x + r[1][0] * t.y + r[2][0] * t.z),
                   -(r[0][1] * t.x + r[1][1] * t.y + r[2][1] * t.z),
                   -(r[0][2] * t.x + r[1][2] * t.y + r[2][2] * t.z)};
    if (close(t)) fits |= 1u << 2;
    if (close(eye)) fits |= 1u << 3;
    if (detail && (fits & 12)) {
      *detail = fmt::format("t=({:.2f},{:.2f},{:.2f}) eye=({:.2f},{:.2f},{:.2f})", t.x, t.y, t.z,
                            eye.x, eye.y, eye.z);
    }
  }
  // A view-projection: the player's car in front of the camera, near the middle of the screen.
  const auto on_screen = [&](float x, float y, float z, float w) {
    return w >= 1.5f && w <= 40.0f && std::fabs(x / w) < 0.6f && std::fabs(y / w) < 0.8f &&
           z / w >= 0.0f && z / w <= 1.05f;
  };
  // Every row and column of its 3x3 must matter (memory that is nearly all zeros fits too).
  bool sizable = true;
  for (int i = 0; i < 3 && sizable; ++i) {
    const float row = m[4 * i] * m[4 * i] + m[4 * i + 1] * m[4 * i + 1] + m[4 * i + 2] * m[4 * i + 2];
    const float column = m[i] * m[i] + m[4 + i] * m[4 + i] + m[8 + i] * m[8 + i];
    sizable = row > 0.01f && row < 1e4f && column > 0.01f && column < 1e4f;
  }
  if (sizable && (!Near(m[15], 1, 1e-3f) || !Near(m[3], 0, 1e-3f) || !Near(m[12], 0, 1e-3f))) {
    float c[4];
    for (int j = 0; j < 4; ++j) {
      c[j] = p.x * m[j] + p.y * m[4 + j] + p.z * m[8 + j] + m[12 + j];
    }
    if (on_screen(c[0], c[1], c[2], c[3])) {
      fits |= 1u << 4;
      if (detail) {
        *detail = fmt::format("player at ({:.3f},{:.3f}) depth {:.3f} w {:.2f}", c[0] / c[3],
                              c[1] / c[3], c[2] / c[3], c[3]);
      }
    }
    for (int i = 0; i < 4; ++i) {
      c[i] = m[4 * i] * p.x + m[4 * i + 1] * p.y + m[4 * i + 2] * p.z + m[4 * i + 3];
    }
    if (on_screen(c[0], c[1], c[2], c[3])) {
      fits |= 1u << 5;
      if (detail) {
        *detail = fmt::format("player at ({:.3f},{:.3f}) depth {:.3f} w {:.2f}", c[0] / c[3],
                              c[1] / c[3], c[2] / c[3], c[3]);
      }
    }
  }
  return fits;
}

std::string MatrixText(const uint8_t* base, uint32_t address) {
  std::string text;
  for (int i = 0; i < 16; ++i) {
    text += fmt::format("{}{:.4g}", i == 0 ? "" : (i % 4 == 0 ? " | " : " "),
                        Float(base, address + 4 * i));
  }
  return text;
}

// A view matrix with its view-projection right after it is the game's camera: log the
// floats around each such pair and the guest pointers to it, to find a way back to it.
void LogCameraPairs(const uint8_t* base, const Vec3& player) {
  std::vector<uint32_t> pairs;
  for (const CameraCandidate& candidate : g_camera_candidates) {
    if (candidate.kind == 1 && pairs.size() < 14) {
      pairs.push_back(candidate.address);
    }
  }
  for (uint32_t pair : pairs) {
    std::string floats;
    for (uint32_t at = pair - 0x80; at < pair + 0x100; at += 4) {
      floats += fmt::format("{}{:X}:{:.4g}", at == pair - 0x80 ? "" : " ", at - pair,
                            Float(base, at));
    }
    REXLOG_INFO("AI spike: camera pair {:08X}, around it: {}", pair, floats);
  }
  if (pairs.empty()) {
    REXLOG_INFO("AI spike: no camera pair (view then view-projection)");
    return;
  }
  std::map<uint32_t, int> logged;
  uint64_t address = 0x10000;
  while (address < 0xC0000000) {
    MEMORY_BASIC_INFORMATION info;
    if (!VirtualQuery(base + address, &info, sizeof(info))) {
      break;
    }
    const uint64_t region_end =
        address + (reinterpret_cast<uintptr_t>(info.BaseAddress) + info.RegionSize -
                   reinterpret_cast<uintptr_t>(base + address));
    if (info.State == MEM_COMMIT && !(info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) &&
        (info.Protect & 0xEE)) {
      const uint64_t end = std::min<uint64_t>(region_end, 0xC0000000);
      for (uint64_t at = (address + 3) & ~uint64_t(3); at + 4 <= end; at += 4) {
        const uint32_t value = Word(base, uint32_t(at));
        for (uint32_t pair : pairs) {
          if (value + 0x1000 >= pair && value <= pair + 0x40 && logged[pair] < 40) {
            ++logged[pair];
            REXLOG_INFO("AI spike: camera pair {:08X}: pointer at {:08X} to {}{:X}", pair,
                        uint32_t(at), value >= pair ? "+" : "-",
                        value >= pair ? value - pair : pair - value);
          }
        }
      }
    }
    address = region_end;
  }
}

void FindCamera(const uint8_t* base) {
  const double at = REXCVAR_GET(fm4_ai_spike_camera_at);
  if (at <= 0 || g_camera_stage >= 4 || g_clock - g_race.started < at || g_clock < g_camera_next) {
    return;
  }
  Vec3 player{};
  std::vector<std::pair<int, Vec3>> others;
  {
    const std::lock_guard lock(g_roster_mutex);
    bool found = false;
    for (const Entry& entry : g_roster) {
      const Vec3 position = LoadVec3(base, entry.dyn + kDynPosition);
      if (entry.human) {
        player = position;
        found = true;
      } else {
        others.emplace_back(entry.index, position);
      }
    }
    if (!found) {
      return;
    }
  }
  if (g_camera_stage == 0) {
    const auto started = std::chrono::steady_clock::now();
    uint64_t address = 0x10000;
    size_t total = 0;
    while (address < 0xC0000000) {
      MEMORY_BASIC_INFORMATION info;
      if (!VirtualQuery(base + address, &info, sizeof(info))) {
        break;
      }
      const uint64_t region_end =
          address + (reinterpret_cast<uintptr_t>(info.BaseAddress) + info.RegionSize -
                     reinterpret_cast<uintptr_t>(base + address));
      const bool readable = info.State == MEM_COMMIT &&
                            !(info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) &&
                            (info.Protect & 0xEE);
      if (readable) {
        const uint64_t end = std::min<uint64_t>(region_end, 0xC0000000);
        for (uint64_t at16 = (address + 15) & ~uint64_t(15); at16 + 64 <= end; at16 += 16) {
          const uint32_t fits = CameraFits(base, uint32_t(at16), player, nullptr);
          for (int kind = 0; kind < 6; ++kind) {
            if (fits & (1u << kind)) {
              ++total;
              if (g_camera_candidates.size() < 20000) {
                g_camera_candidates.push_back({uint32_t(at16), kind});
              }
            }
          }
        }
      }
      address = region_end;
    }
    const double ms = std::chrono::duration<double, std::milli>(
                          std::chrono::steady_clock::now() - started)
                          .count();
    REXLOG_INFO("AI spike: camera search at t={:.1f}, player ({:.1f},{:.1f},{:.1f}): {} fits "
                "in {:.0f} ms",
                g_clock - g_race.started, player.x, player.y, player.z, total, ms);
  } else {
    std::erase_if(g_camera_candidates, [&](const CameraCandidate& candidate) {
      return !(CameraFits(base, candidate.address, player, nullptr) & (1u << candidate.kind));
    });
    std::map<int, size_t> counts;
    for (const CameraCandidate& candidate : g_camera_candidates) {
      ++counts[candidate.kind];
    }
    std::string summary;
    for (const auto& [kind, count] : counts) {
      summary += fmt::format(" {} {},", kCameraKinds[kind], count);
    }
    REXLOG_INFO("AI spike: camera recheck {} at t={:.1f}, player ({:.1f},{:.1f},{:.1f}): {} "
                "left:{}",
                g_camera_stage, g_clock - g_race.started, player.x, player.y, player.z,
                g_camera_candidates.size(), summary);
    if (g_camera_stage == 3) {
      // The rotation matrices first.
      std::stable_sort(g_camera_candidates.begin(), g_camera_candidates.end(),
                       [](const CameraCandidate& a, const CameraCandidate& b) {
                         return (a.kind >= 4) < (b.kind >= 4);
                       });
      size_t logged = 0;
      for (const CameraCandidate& candidate : g_camera_candidates) {
        if (++logged > 80) {
          break;
        }
        std::string detail;
        CameraFits(base, candidate.address, player, &detail);
        REXLOG_INFO("AI spike: camera {:08X} {}: {} [{}]", candidate.address,
                    kCameraKinds[candidate.kind], detail, MatrixText(base, candidate.address));
        if (candidate.kind >= 4) {
          // Where the other cars land with it.
          std::string cars;
          for (const auto& [index, position] : others) {
            float c[4];
            for (int j = 0; j < 4; ++j) {
              const uint32_t a = candidate.address;
              c[j] = candidate.kind == 4
                         ? position.x * Float(base, a + 4 * j) +
                               position.y * Float(base, a + 16 + 4 * j) +
                               position.z * Float(base, a + 32 + 4 * j) + Float(base, a + 48 + 4 * j)
                         : position.x * Float(base, a + 16 * j) +
                               position.y * Float(base, a + 16 * j + 4) +
                               position.z * Float(base, a + 16 * j + 8) +
                               Float(base, a + 16 * j + 12);
            }
            if (c[3] > 0.1f) {
              cars += fmt::format(" #{}({:.2f},{:.2f} w{:.0f})", index, c[0] / c[3], c[1] / c[3],
                                  c[3]);
            }
          }
          REXLOG_INFO("AI spike:   cars in front:{}", cars);
        }
      }
      LogCameraPairs(base, player);
    }
  }
  ++g_camera_stage;
  g_camera_next = g_clock + 1.5;
}

// The skill fields of the AI config (sub_824577D8), by byte offset.
constexpr std::pair<uint32_t, const char*> kSkillFields[] = {
    {36, "BrakingMin"},           {40, "BrakingMax"},
    {44, "CorneringMin"},         {48, "CorneringMax"},
    {52, "DistBehindForMaxPerf"}, {56, "OfflineTractionAssist"},
    {60, "DistBehindForTorqueBoost"}, {64, "FarBehindTorqueBoost"},
    {68, "NominalTorqueScale"},   {72, "NominalCheatLevel"},
    {76, "TorqueBoostCheatLevel"}};
constexpr uint32_t kMetaConfig = 0x4C;
constexpr uint32_t kSkillBlock = 280;  // sub_824577D8 writes the AISkills row from config+280
bool g_skill_done = false;

uint32_t SkillConfig(const uint8_t* base, const Entry& entry) {
  if (entry.meta < 0x10000 || Readable(base, entry.meta + kMetaConfig, 4) != 4) {
    return 0;
  }
  const uint32_t config = Word(base, entry.meta + kMetaConfig);
  return config >= 0x10000 && Readable(base, config, 1676) == 1676 ? config : 0;
}

std::string SkillText(const uint8_t* base, uint32_t config) {
  std::string text;
  for (const auto& [offset, name] : kSkillFields) {
    if (offset == 72 || offset == 76) {  // integers (sub_82A94F78 loads them with lwz)
      text += fmt::format(" {}={}", name, int32_t(Word(base, config + kSkillBlock + offset)));
      continue;
    }
    text += fmt::format(" {}={:.4g}", name, Float(base, config + kSkillBlock + offset));
  }
  // The gates of the live torque path in the meta driver's frame (sub_82A94F78 and
  // sub_82A91A70): config+0 must not be -1 and the byte at +361 must be set.
  uint32_t first;
  std::memcpy(&first, base + config, 4);
  text += fmt::format(" [+0]={} [+360]={} [+361]={}", int32_t(std::byteswap(first)),
                      base[config + 360], base[config + 361]);
  return text;
}

bool Chosen(const Entry& entry);

// Logs every AI's skill fields (`why` says when); first == true applies fm4_ai_spike_skill.
void SkillPass(uint8_t* base, const char* why, bool apply) {
  const std::string text = REXCVAR_GET(fm4_ai_spike_skill);
  std::vector<std::tuple<uint32_t, bool, float>> changes;  // offset, factor?, value
  std::vector<std::pair<uint32_t, uint8_t>> bytes;         // offset, value
  std::vector<std::pair<uint32_t, int32_t>> ints;          // offset, value
  for (std::string_view item : Split(text, ',')) {
    const size_t equals = item.find('=');
    if (equals == std::string_view::npos) {
      continue;
    }
    std::string offset(item.substr(0, equals));
    std::string value(item.substr(equals + 1));
    // b<offset>=<value>: one byte instead of a float; i<offset>=<value>: a 32-bit integer
    // (the cheat levels are integers).
    if (!offset.empty() && offset[0] == 'b') {
      offset.erase(0, 1);
      bytes.emplace_back(uint32_t(std::stoul(offset)), uint8_t(std::stoul(value)));
      continue;
    }
    if (!offset.empty() && offset[0] == 'i') {
      offset.erase(0, 1);
      ints.emplace_back(uint32_t(std::stoul(offset)), int32_t(std::stol(value)));
      continue;
    }
    const bool factor = !value.empty() && value[0] == '*';
    if (factor) {
      value.erase(0, 1);
    }
    changes.emplace_back(uint32_t(std::stoul(offset)), factor, std::stof(value));
  }
  const std::lock_guard lock(g_roster_mutex);
  for (const Entry& entry : g_roster) {
    if (entry.human) {
      continue;
    }
    const uint32_t config = SkillConfig(base, entry);
    if (!config) {
      REXLOG_INFO("AI spike: #{} has no skill config", entry.index);
      continue;
    }
    const std::string before = SkillText(base, config);
    if (apply && Chosen(entry)) {
      for (const auto& [offset, factor, value] : changes) {
        const float now = Float(base, config + kSkillBlock + offset);
        const float next = factor ? now * value : value;
        const uint32_t word = std::byteswap(std::bit_cast<uint32_t>(next));
        std::memcpy(base + config + kSkillBlock + offset, &word, 4);
      }
      for (const auto& [offset, value] : bytes) {
        base[config + kSkillBlock + offset] = value;
      }
      for (const auto& [offset, value] : ints) {
        const uint32_t word = std::byteswap(uint32_t(value));
        std::memcpy(base + config + kSkillBlock + offset, &word, 4);
      }
      REXLOG_INFO("AI spike: #{} skill {:08X} {}:{} ->{}", entry.index, config, why, before,
                  SkillText(base, config));
    } else {
      // What sub_82AA0C50 made of the cheat level in the drivatar (meta+80).
      const uint32_t drivatar = Word(base, entry.meta + 80);
      std::string cheat;
      if (drivatar >= 0x10000 && Readable(base, drivatar, 704) == 704) {
        cheat = fmt::format("; drivatar {:08X} level {} [+700] {:.4g} [+132] {:.4g} [+140] {:.4g}",
                            drivatar, int32_t(Word(base, drivatar + 696)),
                            Float(base, drivatar + 700), Float(base, drivatar + 132),
                            Float(base, drivatar + 140));
      }
      REXLOG_INFO("AI spike: #{} skill {:08X} {}:{}{}", entry.index, config, why, before, cheat);
    }
  }
}

// The meta driver's torque setter: (meta, f1 = factor) sets the car's torque to
// NominalTorqueScale x factor when that changed (meta+208 keeps the last).
constexpr uint32_t kSetTorque = 0x82A91A70;

constexpr uint32_t kApplyConfig = 0x82A94F78;

// fm4_ai_spike_only: whether a change goes to this car.
bool Chosen(const Entry& entry) {
  const std::string only = REXCVAR_GET(fm4_ai_spike_only);
  return only.empty() || (only == "odd") == (entry.index % 2 == 1);
}

// R3: the line follower of an AI car: CMetaAIDriver+60 is the CAIDrivatar, its +68 the follower
// (sub_82AA1350 each frame). Follower +756: off the racing line (byte), +760: the line it follows
// (0-7 alternates, 8 the racing line; sub_82AA06D0 sets them), +32: the car's position.
constexpr uint32_t kFollowerUseLane = 756;
constexpr uint32_t kFollowerLane = 760;
uint32_t Follower(const uint8_t* base, const Entry& entry) {
  if (entry.meta < 0x10000 || !Readable(base, entry.meta + 60, 4)) {
    return 0;
  }
  const uint32_t drivatar = Word(base, entry.meta + 60);
  if (drivatar < 0x10000 || !Readable(base, drivatar + 68, 4)) {
    return 0;
  }
  const uint32_t follower = Word(base, drivatar + 68);
  return follower >= 0x10000 && Readable(base, follower, 0x400) == 0x400 ? follower : 0;
}

void StoreWord(uint8_t* base, uint32_t address, uint32_t value) {
  value = __builtin_bswap32(value);
  std::memcpy(base + address, &value, 4);
}

struct LaneTest {
  bool started = false, ended = false;
  double next_log = 0;
};
LaneTest g_lane;

// R3b: steering a car off its line. The follower's steering (sub_822F8498) asks its line for
// the target point ahead (line vtable +4, at 0x822F8660 the point is in the caller's stack copy
// at r1+144) and steers at it (sub_822ECDB8). A hook there (SteerTarget) moves that point to the
// left of the car's direction of travel by the metres the tick set for that follower.
struct SteerShift {
  float left_x = 0, left_z = 0;  // unit vector to the car's left
  float metres = 0;
};
std::mutex g_shift_mutex;
std::map<uint32_t, SteerShift> g_shifts;  // by follower
// Each follower's target point as its line gave it (x, z), while the offset test is configured.
std::map<uint32_t, std::pair<float, float>> g_targets;
bool g_record_targets = false;
uint64_t g_shift_applied = 0, g_shift_skipped = 0;

struct OffsetTest {
  bool started = false, ended = false;
  double next_log = 0;
};
OffsetTest g_offset;

void SteerOffset(uint8_t* base) {
  const double offset = REXCVAR_GET(fm4_ai_spike_offset);
  if (offset == 0.0) {
    return;
  }
  const double t = g_clock - g_race.started;
  {
    // Every AI car: how far left of its line's own target it is (target ahead in the car's
    // frame; the line's offset from the car is minus this), every 0.2 s from 20 s to 65 s.
    std::map<uint32_t, std::pair<float, float>> targets;
    {
      const std::lock_guard lock(g_shift_mutex);
      g_record_targets = true;
      targets = g_targets;
    }
    static double next_sample = 0;
    if (t >= 20.0 && t < 65.0 && g_clock >= next_sample) {
      next_sample = g_clock + 0.2;
      std::string list;
      const std::lock_guard lock(g_roster_mutex);
      for (const Entry& entry : g_roster) {
        if (entry.human) {
          continue;
        }
        const uint32_t follower = Follower(base, entry);
        const auto it = targets.find(follower);
        if (!follower || it == targets.end()) {
          continue;
        }
        const Vec3 p = LoadVec3(base, entry.dyn + kDynPosition);
        const Vec3 v = LoadVec3(base, entry.dyn + kDynVelocity);
        const float speed = std::hypot(v.x, v.z);
        if (speed < 1.0f) {
          continue;
        }
        const float tx = it->second.first - p.x, tz = it->second.second - p.z;
        // The target's offset to the car's left: dot with (-vz, vx).
        const float left = (tx * -v.z + tz * v.x) / speed;
        list += fmt::format(" {}:{:.2f}", entry.index, -left);
      }
      REXLOG_INFO("AI spike: LATERAL t={:.1f}{}", t, list);
    }
  }
  if (g_offset.ended) {
    return;
  }
  const double from = REXCVAR_GET(fm4_ai_spike_lane_at);
  const double until = from + REXCVAR_GET(fm4_ai_spike_lane_seconds);
  if (t < from) {
    return;
  }
  const bool ending = t >= until;
  const bool log = !g_offset.started || ending || g_clock >= g_offset.next_log;
  std::map<uint32_t, SteerShift> shifts;
  std::string list;
  {
    const std::lock_guard lock(g_roster_mutex);
    for (const Entry& entry : g_roster) {
      if (ending || entry.human || !Chosen(entry)) {
        continue;
      }
      const uint32_t follower = Follower(base, entry);
      if (!follower) {
        continue;
      }
      const Vec3 v = LoadVec3(base, entry.dyn + kDynVelocity);
      const float speed = std::hypot(v.x, v.z);
      if (speed < 1.0f) {
        continue;
      }
      // Left of the direction of travel: (-vz, vx) (the analysis's sign).
      shifts[follower] = {-v.z / speed, v.x / speed, float(offset)};
      if (log) {
        list += fmt::format(" #{}", entry.index);
      }
    }
  }
  uint64_t applied, skipped;
  {
    const std::lock_guard lock(g_shift_mutex);
    g_shifts = std::move(shifts);
    applied = g_shift_applied;
    skipped = g_shift_skipped;
  }
  if (log) {
    REXLOG_INFO("AI spike: OFFSET {} t={:.1f} ({:+.1f} m) cars:{}; targets moved {}, skipped {}",
                !g_offset.started ? "start" : ending ? "end (released)" : "hold", t, offset, list,
                applied, skipped);
    g_offset.next_log = g_clock + 1.0;
  }
  g_offset.started = true;
  g_offset.ended = ending;
}

void ForceLane(uint8_t* base) {
  const int lane = REXCVAR_GET(fm4_ai_spike_lane);
  if (lane < 0 || g_lane.ended) {
    return;
  }
  const double t = g_clock - g_race.started;
  const double from = REXCVAR_GET(fm4_ai_spike_lane_at);
  const double until = from + REXCVAR_GET(fm4_ai_spike_lane_seconds);
  if (t < from) {
    return;
  }
  const bool ending = t >= until;
  const bool log = !g_lane.started || ending || g_clock >= g_lane.next_log;
  if (!g_lane.started) {
    // The AI line table (sub_82AA66E8): shared points first (+936), then per line two runs of
    // points (+1272 + 112 * line, +2168 + 112 * line); the racing line's second run at +1160.
    constexpr uint32_t kLines = 0x82E11670;
    std::string counts = fmt::format("shared {} racing {}", int32_t(Word(base, kLines + 936)),
                                     int32_t(Word(base, kLines + 1160)));
    for (uint32_t line = 0; line < 8; ++line) {
      counts += fmt::format(" | {}: {}+{}", line, int32_t(Word(base, kLines + 1272 + 112 * line)),
                            int32_t(Word(base, kLines + 2168 + 112 * line)));
    }
    REXLOG_INFO("AI spike: LANE table {:08X}: {}", kLines, counts);
    std::string records;
    for (uint32_t record = 0; record < 27; ++record) {
      records += fmt::format(" {}:{:08X}", record, Word(base, kLines + 112 * record + 36));
    }
    REXLOG_INFO("AI spike: LANE point arrays (+36 of each 112-byte record):{}", records);
  }
  std::string list;
  const std::lock_guard lock(g_roster_mutex);
  for (const Entry& entry : g_roster) {
    if (entry.human || !Chosen(entry)) {
      continue;
    }
    const uint32_t follower = Follower(base, entry);
    if (!follower) {
      continue;
    }
    if (log) {
      list += fmt::format(" #{}:{}{}", entry.index, int32_t(Word(base, follower + kFollowerLane)),
                          base[follower + kFollowerUseLane] ? "*" : "");
    }
    if (!ending) {
      base[follower + kFollowerUseLane] = lane == 8 ? 0 : 1;
      StoreWord(base, follower + kFollowerLane, uint32_t(lane));
    }
  }
  if (log) {
    REXLOG_INFO("AI spike: LANE {} t={:.1f} line before this frame's write (* off the racing "
                "line):{}",
                !g_lane.started ? "start" : ending ? "end (released)" : "hold", t, list);
    g_lane.next_log = g_clock + 1.0;
  }
  g_lane.started = true;
  g_lane.ended = ending;
}

void CallTorque(uint8_t* base, const GuestCall& call) {
  if (REXCVAR_GET(fm4_ai_spike_reapply)) {
    const std::lock_guard lock(g_roster_mutex);
    for (const Entry& entry : g_roster) {
      if (entry.human || entry.meta < 0x10000 || !Chosen(entry)) {
        continue;
      }
      const float torque = Float(base, entry.meta + 208);
      call(kApplyConfig, entry.meta, 0.0);
      const uint32_t drivatar = Word(base, entry.meta + 80);
      REXLOG_INFO("AI spike: #{} config applied again: torque {:.3f} -> {:.3f}, cheat level {}",
                  entry.index, torque, Float(base, entry.meta + 208),
                  drivatar >= 0x10000 ? int32_t(Word(base, drivatar + 696)) : -1);
    }
  }
  const double factor = REXCVAR_GET(fm4_ai_spike_torque_call);
  if (factor <= 0) {
    return;
  }
  const std::lock_guard lock(g_roster_mutex);
  for (const Entry& entry : g_roster) {
    if (entry.human || entry.meta < 0x10000 || !Chosen(entry)) {
      continue;
    }
    const float before = Float(base, entry.meta + 208);
    call(kSetTorque, entry.meta, factor);
    REXLOG_INFO("AI spike: #{} torque {:.3f} -> {:.3f} (factor {:.2f})", entry.index, before,
                Float(base, entry.meta + 208), factor);
  }
}

// fm4_ai_spike_hold_skill: braking (+140) and cornering (+132) skill held in the follower that
// the braking planner (sub_82AA27E8) reads. Also reports the other two objects the game writes
// skill through: [meta+64]+68 (sub_82AA0608/0618) and meta+80 (sub_82AA0C50).
struct HoldSkill {
  double next_log = 0;
  int overwritten = 0;  // ticks where the game had changed a held value
  int ticks = 0;
  int torque_sets = 0;
};
HoldSkill g_hold;

void HoldTorque(uint8_t* base, const GuestCall& call) {
  const double factor = REXCVAR_GET(fm4_ai_spike_hold_torque);
  if (factor <= 0 || !g_skill_done || !call) {
    return;
  }
  const std::lock_guard lock(g_roster_mutex);
  for (const Entry& entry : g_roster) {
    if (entry.human || entry.meta < 0x10000 || !Chosen(entry)) {
      continue;
    }
    const uint32_t config = SkillConfig(base, entry);
    if (!config) {
      continue;
    }
    const float nominal = Float(base, config + kSkillBlock + 68);
    if (std::fabs(Float(base, entry.meta + 208) - nominal * float(factor)) > 1e-4f) {
      call(kSetTorque, entry.meta, factor);
      ++g_hold.torque_sets;
    }
  }
}

void HoldSkillValues(uint8_t* base) {
  const double value = REXCVAR_GET(fm4_ai_spike_hold_skill);
  if (value <= 0 || !g_skill_done) {
    return;
  }
  const bool log = g_clock >= g_hold.next_log;
  std::string list;
  const std::lock_guard lock(g_roster_mutex);
  for (const Entry& entry : g_roster) {
    if (entry.human || !Chosen(entry)) {
      continue;
    }
    const uint32_t follower = Follower(base, entry);
    if (!follower) {
      continue;
    }
    const float cornering = Float(base, follower + 132);
    const float braking = Float(base, follower + 140);
    if (std::fabs(cornering - float(value)) > 1e-4f || std::fabs(braking - float(value)) > 1e-4f) {
      ++g_hold.overwritten;
    }
    if (log) {
      const uint32_t via64 = Readable(base, entry.meta + 64, 4) == 4 ? Word(base, entry.meta + 64) : 0;
      const uint32_t setter = via64 >= 0x10000 && Readable(base, via64 + 68, 4) == 4
                                  ? Word(base, via64 + 68) : 0;
      const uint32_t meta80 = Word(base, entry.meta + 80);
      list += fmt::format(" #{}:{:.3f}/{:.3f}{}{}", entry.index, braking, cornering,
                          setter == follower ? "" : fmt::format(" setter {:08X}!", setter),
                          meta80 == follower ? "" : fmt::format(" m80 {:08X}!", meta80));
    }
    const uint32_t word = std::byteswap(std::bit_cast<uint32_t>(float(value)));
    std::memcpy(base + follower + 132, &word, 4);
    std::memcpy(base + follower + 140, &word, 4);
  }
  ++g_hold.ticks;
  if (log) {
    REXLOG_INFO("AI spike: HOLD skill {:.3f} t={:.1f}, game changed it on {} of {} ticks; "
                "braking/cornering before this write:{}",
                value, g_clock - g_race.started, g_hold.overwritten, g_hold.ticks, list);
    g_hold.next_log = g_clock + 5.0;
  }
}

void TestSkill(uint8_t* base) {
  if (g_skill_done || g_roster.empty() ||
      g_clock - g_race.started < REXCVAR_GET(fm4_ai_spike_poke_after)) {
    return;
  }
  g_skill_done = true;
  SkillPass(base, "before the race", !REXCVAR_GET(fm4_ai_spike_skill).empty());
}

void MeasureDriving(uint8_t* base) {
  const double window = REXCVAR_GET(fm4_ai_spike_measure);
  Measure& m = g_measure;
  if (window <= 0 || m.done) {
    return;
  }
  const std::lock_guard lock(g_roster_mutex);
  const Entry* player = nullptr;
  for (const Entry& entry : g_roster) {
    if (entry.human) {
      player = &entry;
    }
  }
  if (!player) {
    return;
  }
  if (!m.running) {
    if (Length(LoadVec3(base, player->dyn + kDynVelocity)) < 3) {
      return;
    }
    m.running = true;
    m.start = m.last = g_clock;
    for (const Entry& entry : g_roster) {
      m.start_odometer[entry.index] = entry.odometer;
    }
    REXLOG_INFO("AI spike: measuring for {:.0f} s from t={:.1f}", window, g_clock - g_race.started);
    return;
  }
  const double dt = g_clock - m.last;
  m.last = g_clock;
  struct Car {
    int index;
    bool human;
    Vec3 p, heading;
    bool moving;
    double odometer;
  };
  std::vector<Car> cars;
  for (const Entry& entry : g_roster) {
    const Vec3 v = LoadVec3(base, entry.dyn + kDynVelocity);
    const float speed = Length(v);
    cars.push_back({entry.index, entry.human, entry.last,
                    speed > 3 ? Vec3{v.x / speed, v.y / speed, v.z / speed} : Vec3{},
                    speed > 3, entry.odometer});
  }
  const auto relative = [](const Car& from, const Car& to, float& along, float& lateral) {
    const Vec3 r{to.p.x - from.p.x, to.p.y - from.p.y, to.p.z - from.p.z};
    along = r.x * from.heading.x + r.y * from.heading.y + r.z * from.heading.z;
    lateral = Length(Vec3{r.x - along * from.heading.x, r.y - along * from.heading.y,
                          r.z - along * from.heading.z});
  };
  for (const Entry& entry : g_roster) {
    if (!entry.human && Length(LoadVec3(base, entry.dyn + kDynVelocity)) > 8 &&
        std::fabs(LoadVec3(base, entry.dyn + 0x60).y) > 1.5f) {
      m.spin_seconds[entry.index] += dt;
    }
  }
  for (const Car& a : cars) {
    if (a.human || !a.moving) {
      continue;
    }
    m.ai_seconds += dt;
    float best_gap = 1e9f;
    for (const Car& b : cars) {
      if (&a == &b) {
        continue;
      }
      float along, lateral;
      relative(a, b, along, lateral);
      if (along > 0 && along < 60 && lateral < 3) {
        best_gap = std::min(best_gap, along);
      }
      if (b.human) {
        if (along * along + lateral * lateral < 64) {
          m.near_player_seconds += dt;
        }
        continue;
      }
      if (b.index < a.index) {
        continue;
      }
      const std::pair<int, int> pair{a.index, b.index};
      if (std::fabs(along) < 4.5f && lateral < 5) {
        m.alongside_seconds += dt;
        auto [it, added] = m.min_lateral.try_emplace(pair, lateral);
        it->second = std::min(it->second, lateral);
      }
      // Passes between AI cars, by distance driven, when they are close.
      if (std::fabs(along) < 30 && lateral < 10) {
        const int side = a.odometer > b.odometer ? 1 : -1;
        auto& [pending, since] = m.order.try_emplace(pair, side, g_clock).first->second;
        if (side != pending) {
          pending = side;
          since = g_clock;
        }
        auto [held, first] = m.order_held.try_emplace(pair, side);
        if (!first && held->second != pending && g_clock - since >= 1.0) {
          held->second = pending;
          ++m.ai_ai_passes;
        }
      }
    }
    if (best_gap < 60) {
      m.follow_gap_sum += best_gap * dt;
      m.follow_samples += dt;
      if (best_gap < 12) {
        m.close_follow_seconds += dt;
      }
    }
  }
  if (!m.half_logged && g_clock - m.start >= window / 2) {
    m.half_logged = true;
    double driven = 0;
    int ai = 0;
    for (const Entry& entry : g_roster) {
      if (!entry.human) {
        driven += entry.odometer - m.start_odometer[entry.index];
        ++ai;
      }
    }
    REXLOG_INFO("AI spike: MEASURE first half: AI driven mean {:.0f} m", ai ? driven / ai : 0.0);
  }
  if (g_clock - m.start < window) {
    return;
  }
  m.done = true;
  m.running = false;
  double driven = 0, least = 1e9, most = 0;
  int ai = 0;
  std::string aggression;
  for (const Entry& entry : g_roster) {
    if (entry.human) {
      continue;
    }
    const double d = entry.odometer - m.start_odometer[entry.index];
    driven += d;
    least = std::min(least, d);
    most = std::max(most, d);
    ++ai;
    if (entry.passing) {
      aggression += fmt::format(" {:.2f}", Float(base, entry.passing + kPassingAggression));
    }
  }
  float min_lateral = 0;
  for (const auto& [pair, lateral] : m.min_lateral) {
    min_lateral += lateral;
  }
  const double player_driven = player->odometer - m.start_odometer[player->index];
  REXLOG_INFO("AI spike: MEASURE {:.0f} s: aggression{}; AI-AI contacts {} ({} sounds, mean "
              "strength {:.1f}); AI-player contacts {}; AI-AI passes {}; side by side {:.1f} "
              "car-s over {} pairs, mean closest {:.2f} m; following gap mean {:.1f} m, under 12 m "
              "{:.0f}% of the time; AI within 8 m of the player {:.1f} car-s; AI driven mean "
              "{:.0f} m (least {:.0f}, most {:.0f}), player {:.0f} m",
              window, aggression, m.ai_ai_contacts, m.ai_ai_sounds,
              m.ai_ai_contacts ? m.ai_ai_peak_sum / m.ai_ai_contacts : 0.0f, m.ai_player_contacts,
              m.ai_ai_passes, m.alongside_seconds, m.min_lateral.size(),
              m.min_lateral.empty() ? 0.0f : min_lateral / m.min_lateral.size(),
              m.follow_samples > 0 ? m.follow_gap_sum / m.follow_samples : 0.0,
              m.ai_seconds > 0 ? 100.0 * m.close_follow_seconds / m.ai_seconds : 0.0,
              m.near_player_seconds, ai ? driven / ai : 0.0, least, most, player_driven);
  std::string per_car;
  std::string spins;
  for (const Entry& entry : g_roster) {
    per_car += fmt::format(" #{}:{:.0f}", entry.index,
                           entry.odometer - m.start_odometer[entry.index]);
    if (const auto it = m.spin_seconds.find(entry.index); it != m.spin_seconds.end()) {
      spins += fmt::format(" #{}:{:.2f}", entry.index, it->second);
    }
  }
  REXLOG_INFO("AI spike: MEASURE spinning (s above 1.5 rad/s yaw):{}; torque re-set {} times",
              spins.empty() ? " none" : spins, g_hold.torque_sets);
  REXLOG_INFO("AI spike: MEASURE driven per car:{}", per_car);
  g_roster_mutex.unlock();
  SkillPass(base, "at the end", false);
  g_roster_mutex.lock();
}

void TestAggression(uint8_t* base, const GuestCall& call) {
  const double value = REXCVAR_GET(fm4_ai_spike_aggression);
  if (value < 0 || g_aggression_done || !call ||
      g_clock - g_race.started < REXCVAR_GET(fm4_ai_spike_poke_after)) {
    return;
  }
  g_aggression_done = true;
  const std::lock_guard lock(g_roster_mutex);
  for (const Entry& entry : g_roster) {
    if (entry.human || !entry.passing) {
      continue;
    }
    const float before = Float(base, entry.passing + kPassingAggression);
    const std::string blended_before = Blended(base, entry.passing);
    const uint32_t word = std::byteswap(std::bit_cast<uint32_t>(float(value)));
    std::memcpy(base + entry.passing + kPassingAggression, &word, 4);
    call(kAggressionBlend, entry.passing, 0.0);
    REXLOG_INFO("AI spike: #{} aggression {:.2f} -> {:.2f}; blended {} -> {}", entry.index, before,
                value, blended_before, Blended(base, entry.passing));
  }
}

// The player's contacts that ended (no sound for half a second), one line each.
void FlushContacts() {
  const std::lock_guard lock(g_roster_mutex);
  for (auto it = g_contacts.begin(); it != g_contacts.end();) {
    const Contact& contact = it->second;
    if (g_clock - contact.last < 0.5) {
      ++it;
      continue;
    }
    REXLOG_INFO("AI spike: t={:.2f} contact {} with {}: {:.2f} s, peak {:.1f}, {} sounds",
                contact.first - g_race.started, CarName(it->first.first),
                CarName(it->first.second), contact.last - contact.first, contact.peak,
                contact.calls);
    it = g_contacts.erase(it);
  }
}

// Every tick: odometers, and overtakes between the player and each AI car (the sign of the AI
// car's distance along the player's direction of travel, within 10 m sideways and 30 m along).
void TrackCars(const uint8_t* base) {
  const std::lock_guard lock(g_roster_mutex);
  const Entry* player = nullptr;
  for (Entry& entry : g_roster) {
    const Vec3 position = LoadVec3(base, entry.dyn + kDynPosition);
    if (entry.has_last) {
      const Vec3 d{position.x - entry.last.x, position.y - entry.last.y, position.z - entry.last.z};
      const float step = Length(d);
      if (step < 20) {  // not a reset to the track
        entry.odometer += step;
      }
    }
    entry.last = position;
    entry.has_last = true;
    if (entry.human) {
      player = &entry;
    }
  }
  if (!player) {
    return;
  }
  const Vec3 velocity = LoadVec3(base, player->dyn + kDynVelocity);
  const float speed = Length(velocity);
  if (speed < 3) {
    return;
  }
  const Vec3 forward{velocity.x / speed, velocity.y / speed, velocity.z / speed};
  for (Entry& entry : g_roster) {
    if (&entry == player) {
      continue;
    }
    const Vec3 r{entry.last.x - player->last.x, entry.last.y - player->last.y,
                 entry.last.z - player->last.z};
    const float along = r.x * forward.x + r.y * forward.y + r.z * forward.z;
    const Vec3 side{r.x - along * forward.x, r.y - along * forward.y, r.z - along * forward.z};
    if (Length(side) > 10 || std::abs(along) > 30) {
      entry.side = 0;  // too far apart to call it a pass
      entry.pending_side = 0;
      continue;
    }
    const int now = along > 0 ? 1 : -1;
    if (now != entry.pending_side) {
      entry.pending_side = now;
      entry.side_since = g_clock;
    }
    // A side held for half a second counts; a change from one held side to the other is a pass.
    if (entry.pending_side != entry.side && g_clock - entry.side_since >= 0.5) {
      if (entry.side != 0) {
        const Vec3 their = LoadVec3(base, entry.dyn + kDynVelocity);
        REXLOG_INFO("AI spike: t={:.2f} overtake: {} {} {} ({:.0f} vs {:.0f} km/h, {:.1f} m "
                    "apart sideways)",
                    g_clock - g_race.started, now < 0 ? "player" : CarName(entry.index),
                    "passed", now < 0 ? CarName(entry.index) : "player", speed * 3.6f,
                    Length(their) * 3.6f, Length(side));
      }
      entry.side = entry.pending_side;
    }
  }
}

void LogRoster(const uint8_t* base) {
  const std::lock_guard lock(g_roster_mutex);
  for (const Entry& entry : g_roster) {
    const Vec3 p = LoadVec3(base, entry.dyn + kDynPosition);
    const Vec3 v = LoadVec3(base, entry.dyn + kDynVelocity);
    REXLOG_INFO("AI spike: t={:.1f} {}{} pos ({:.1f},{:.1f},{:.1f}) {:.0f} km/h odometer {:.0f} m"
                "{}",
                g_clock - g_race.started, entry.human ? "player " : "", CarName(entry.index), p.x,
                p.y, p.z, Length(v) * 3.6f, entry.odometer,
                entry.passing ? fmt::format(" aggression {:.2f} blended[0] {:.3g}",
                                            Float(base, entry.passing + kPassingAggression),
                                            Float(base, entry.passing + kPassingBlended))
                              : std::string());
  }
}

}  // namespace

void NoteCar(uint32_t car) {
  if (!REXCVAR_GET(fm4_ai_spike_log)) {
    return;
  }
  const std::lock_guard lock(g_cars_mutex);
  g_cars[car] = g_clock;
}

void NoteCollisionAudio(const uint8_t* base, uint32_t r1, const uint32_t (&args)[7]) {
  if (!REXCVAR_GET(fm4_ai_spike_log)) {
    return;
  }
  {
    // A contact of the player's: the other party is a car of the roster or the world (0).
    const std::lock_guard lock(g_roster_mutex);
    int a = IndexOfCollision(args[0]);
    int b = args[1] ? IndexOfCollision(args[1]) : -1;
    const bool player_a = a >= 0 && a < int(g_roster.size()) && g_roster[a].human;
    const bool player_b = b >= 0 && b < int(g_roster.size()) && g_roster[b].human;
    if (g_measure.running && a >= 0 && b >= 0 && a < int(g_roster.size()) &&
        b < int(g_roster.size())) {
      const auto pair = std::minmax(a, b);
      auto [it, added] = g_measure.contact_last.try_emplace({pair.first, pair.second}, -1e9);
      const bool new_contact = g_clock - it->second > 0.5;
      it->second = g_clock;
      if (!player_a && !player_b) {
        ++g_measure.ai_ai_sounds;
        if (new_contact) {
          ++g_measure.ai_ai_contacts;
          const float strength = args[5] >= 0x10000 && Readable(base, args[5], 4) == 4
                                     ? Float(base, args[5])
                                     : 0.0f;
          g_measure.ai_ai_peak_sum += strength;
        }
      } else if (new_contact) {
        ++g_measure.ai_player_contacts;
      }
    }
    if ((player_a || player_b) && a != -2 && b != -2) {
      if (player_b) {
        std::swap(a, b);
      }
      const float intensity = args[5] >= 0x10000 && Readable(base, args[5], 4) == 4
                                  ? Float(base, args[5])
                                  : 0.0f;
      Contact& contact = g_contacts[{a, b}];
      if (contact.calls == 0) {
        contact.first = g_clock;
      }
      contact.last = g_clock;
      contact.peak = std::max(contact.peak, intensity);
      ++contact.calls;
    }
  }
  if (!REXCVAR_GET(fm4_ai_spike_raw_collisions)) {
    return;
  }
  // At most 40 a second in the log; the rest are counted.
  static double window = 0;
  static int logged = 0, dropped = 0;
  if (g_clock - window >= 1.0) {
    if (dropped) {
      REXLOG_INFO("AI spike: {} more collision sounds in the last second", dropped);
    }
    window = g_clock;
    logged = dropped = 0;
  }
  if (++logged > 40) {
    ++dropped;
    return;
  }
  const uint32_t ninth = Readable(base, r1 + 84, 4) == 4 ? Word(base, r1 + 84) : 0;
  REXLOG_INFO("AI spike: t={:.2f} collision sound a={} b={} r6={} r7={} r8={:08X} v9={} v10={} "
              "arg9={:08X}",
              g_clock - g_race.started, Describe(base, args[0]), Describe(base, args[1]), args[2],
              args[3], args[4], Vector(base, args[5]), Vector(base, args[6]), ninth);
}

void Tick(uint8_t* base, double step_seconds, const GuestCall& call) {
  if (!REXCVAR_GET(fm4_ai_spike_log)) {
    return;
  }
  std::vector<uint32_t> cars;
  {
    const std::lock_guard lock(g_cars_mutex);
    g_clock += step_seconds;
    for (auto it = g_cars.begin(); it != g_cars.end();) {
      if (g_clock - it->second > 2.0) {
        it = g_cars.erase(it);
      } else {
        cars.push_back(it->first);
        ++it;
      }
    }
  }
  if (g_race.active && g_race.scanned && cars.size() != g_race.car_count) {
    REXLOG_INFO("AI spike: {} cars now, was {}: scanning again", cars.size(), g_race.car_count);
    g_race.scanned = false;
  }
  g_race.car_count = cars.size();
  if (cars.empty()) {
    if (g_race.active) {
      REXLOG_INFO("AI spike: cars stopped stepping after {:.1f} s", g_clock - g_race.started);
      g_race = RaceState{};
    }
    return;
  }
  if (!g_race.active) {
    {
      const std::lock_guard lock(g_roster_mutex);
      g_roster.clear();
      g_contacts.clear();
    }
    g_race = RaceState{};
    g_camera_candidates.clear();
    {
      const std::lock_guard lock(g_roster_mutex);
      g_measure = Measure{};
    }
    g_skill_done = false;
    g_hold = HoldSkill{};
    g_lane = LaneTest{};
    g_offset = OffsetTest{};
    {
      const std::lock_guard lock(g_shift_mutex);
      g_shifts.clear();
      g_targets.clear();
    }
    g_camera_stage = 0;
    g_camera_next = 0;
    g_race.active = true;
    g_race.started = g_clock;
    g_race.next_log = g_clock + 3.0;  // let every car's first steps come in
    REXLOG_INFO("AI spike: cars stepping");
    return;
  }
  ApplyPokes(base);
  const bool events = REXCVAR_GET(fm4_ai_spike_events);
  if (g_race.scanned && events) {
    TrackCars(base);
    FlushContacts();
    TestAggression(base, call);
    const bool skill_was_done = g_skill_done;
    TestSkill(base);
    if (!skill_was_done && g_skill_done) {
      CallTorque(base, call);
      if (g_measure.running) {
        // Each car's distance so far, to compare its pace before and after the change.
        std::string list;
        const std::lock_guard lock(g_roster_mutex);
        for (const Entry& entry : g_roster) {
          list += fmt::format(" #{}:{:.0f}", entry.index,
                              entry.odometer - g_measure.start_odometer[entry.index]);
        }
        REXLOG_INFO("AI spike: MEASURE at the change ({:.1f} s in):{}", g_clock - g_measure.start,
                    list);
      }
    }
    HoldSkillValues(base);
    HoldTorque(base, call);
    MeasureDriving(base);
    ForceLane(base);
    SteerOffset(base);
    FindCamera(base);
  }
  if (g_clock < g_race.next_log) {
    return;
  }
  g_race.next_log = g_clock + std::max(0.1, REXCVAR_GET(fm4_ai_spike_period));
  if (!g_race.scanned) {
    g_race.scanned = true;
    std::string list;
    for (uint32_t car : cars) {
      list += fmt::format(" {:08X}(vt {:08X})", car, Word(base, car));
    }
    REXLOG_INFO("AI spike: {} cars:{}", cars.size(), list);
    Scan(base);
    LogInstances(base, cars);
    BuildRoster(base, cars);
    LogDriverNames(base);
    if (REXCVAR_GET(fm4_ai_spike_names)) {
      LogCarNames(base);
    }
  }
  for (uint32_t car : cars) {
    DumpObject(base, 1, Word(base, car), car, 0x4000);
  }
  {
    // R3 (steering): each car's dynamics (world position), passing driver and meta driver; the
    // vtable field holds the roster index.
    const std::lock_guard lock(g_roster_mutex);
    for (const Entry& entry : g_roster) {
      DumpObject(base, 3, uint32_t(entry.index), entry.dyn, 0x100);
      if (const uint32_t follower = Follower(base, entry)) {
        DumpObject(base, 6, uint32_t(entry.index), follower, 0x400);
      }
      if (entry.passing) {
        DumpObject(base, 4, uint32_t(entry.index), entry.passing, 0x330);
      }
      if (entry.meta) {
        DumpObject(base, 5, uint32_t(entry.index), entry.meta, 0x1A0);
      }
    }
  }
  for (const auto& [vtable, objects] : g_race.instances) {
    if (DumpedEveryPeriod(vtable)) {
      for (uint32_t object : objects) {
        DumpObject(base, 2, vtable, object, 0x2000);
      }
    }
  }
  if (std::FILE* const file = Dump()) {
    std::fflush(file);
  }
  LogFields(base, cars);
  if (events) {
    LogRoster(base);
  }
}

void SteerTarget(uint8_t* base, uint32_t r1, uint32_t point, uint32_t follower) {
  const std::lock_guard lock(g_shift_mutex);
  if (g_record_targets && point == r1 + 144) {
    uint32_t x, z;
    std::memcpy(&x, base + point, 4);
    std::memcpy(&z, base + point + 8, 4);
    g_targets[follower] = {std::bit_cast<float>(__builtin_bswap32(x)),
                           std::bit_cast<float>(__builtin_bswap32(z))};
  }
  if (g_shifts.empty()) {
    return;
  }
  const auto it = g_shifts.find(follower);
  if (it == g_shifts.end()) {
    return;
  }
  if (point != r1 + 144) {
    ++g_shift_skipped;  // not the stack copy: the line's own data, never written
    return;
  }
  const SteerShift& shift = it->second;
  const auto shift_float = [&](uint32_t address, float by) {
    uint32_t word;
    std::memcpy(&word, base + address, 4);
    float value = std::bit_cast<float>(__builtin_bswap32(word));
    value += by;
    word = __builtin_bswap32(std::bit_cast<uint32_t>(value));
    std::memcpy(base + address, &word, 4);
  };
  shift_float(point, shift.left_x * shift.metres);
  shift_float(point + 8, shift.left_z * shift.metres);
  ++g_shift_applied;
}

}  // namespace fm4_static_recomp::aispike
