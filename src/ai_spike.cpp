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
    if (pointer < 0x40000000 || Readable(base, pointer + *field.then, 16) < 16) {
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

// Every committed guest page from 0x40000000 to 0xC0000000 (the virtual heaps, the executable's
// image and the first physical view), for words equal to a known vtable.
void Scan(const uint8_t* base) {
  const auto started = std::chrono::steady_clock::now();
  g_race.instances.clear();
  uint64_t scanned_bytes = 0;
  uint64_t address = 0x40000000;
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
  if (pointer >= 0x40000000 && Readable(base, pointer, 4) == 4) {
    return fmt::format("{:08X}(vt {:08X})", pointer, Word(base, pointer));
  }
  return fmt::format("{:08X}", pointer);
}

std::string Vector(const uint8_t* base, uint32_t pointer) {
  if (pointer < 0x40000000 || Readable(base, pointer, 16) < 16) {
    return fmt::format("<{:08X}>", pointer);
  }
  const float x = Float(base, pointer), y = Float(base, pointer + 4), z = Float(base, pointer + 8);
  return fmt::format("({:.2f},{:.2f},{:.2f}|{:.2f})", x, y, z, std::sqrt(x * x + y * y + z * z));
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

void Tick(uint8_t* base, double step_seconds) {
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
  if (cars.empty()) {
    if (g_race.active) {
      REXLOG_INFO("AI spike: cars stopped stepping after {:.1f} s", g_clock - g_race.started);
      g_race = RaceState{};
    }
    return;
  }
  if (!g_race.active) {
    g_race = RaceState{};
    g_race.active = true;
    g_race.started = g_clock;
    g_race.next_log = g_clock + 3.0;  // let every car's first steps come in
    REXLOG_INFO("AI spike: cars stepping");
    return;
  }
  ApplyPokes(base);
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
  }
  for (uint32_t car : cars) {
    DumpObject(base, 1, Word(base, car), car, 0x4000);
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
}

}  // namespace fm4_static_recomp::aispike
