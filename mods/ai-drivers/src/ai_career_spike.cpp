// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
//
// Career meta spikes S1 to S5 (SPIKE-ai-emotes.md, "Career meta spikes"). Diagnostics only:
// every hook here returns at once while its cvar is off.
#include "ai_career_spike.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <fmt/format.h>
#include <rex/cvar.h>
#include <rex/logging.h>

#include "ai_reactions_logic.h"

REXCVAR_DEFINE_BOOL(fm4_ai_spike_sql_log, false, "Forza Motorsport 4",
                    "Diagnostics (career spike S1): log every SQL statement the game prepares "
                    "(the first 3 of each text, then every 500th)");
REXCVAR_DEFINE_BOOL(fm4_ai_spike_grid_log, false, "Forza Motorsport 4",
                    "Diagnostics (career spike S2/S4): log each race's start grid as the game "
                    "orders it (driver, sort key, slot, PI)");
REXCVAR_DEFINE_BOOL(fm4_ai_spike_grid_reverse, false, "Forza Motorsport 4",
                    "Diagnostics (career spike S2): reverse the start grid the game ordered");
REXCVAR_DEFINE_INT32(fm4_ai_spike_credits_bonus, 0, "Forza Motorsport 4",
                     "Diagnostics (career spike S3): add this many credits to every race's "
                     "winnings; TEST PROFILES ONLY. 0 is off");
REXCVAR_DEFINE_BOOL(fm4_ai_spike_pad_grab, false, "Forza Motorsport 4",
                    "Diagnostics (career spike S5): in the menus, the D-pad moves a test panel "
                    "and the game never sees it");

namespace fm4_static_recomp::aicareerspike {
namespace {

// Grid entries (sub_824903B0): 12 bytes each, {CPlayer, sort key, race settings}. The game
// writes each car's start slot as a byte at CPlayer+0x30C8 right before the hook, its team at
// +0x30C9, and the PI ordering (type 1) sorts by the float at CPlayer+0x3278.
constexpr uint32_t kGridSlot = 0x30C8;
constexpr uint32_t kGridTeam = 0x30C9;
constexpr uint32_t kPlayerPi = 0x3278;
// The race settings: the ordering type (0 none, 1 PI, 2 lobby points, 3 heats points,
// 4 series points, 5 AI driver rank, 6 random), team count, interleave, and the index the
// human is placed at.
constexpr uint32_t kOrderingType = 0x21D;
constexpr uint32_t kTeams = 0x204;
constexpr uint32_t kInterleave = 0x220;
constexpr uint32_t kSkipFront = 0x222;
constexpr uint32_t kEntrySize = 12;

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

std::mutex g_sql_mutex;
std::unordered_map<std::string, uint64_t> g_sql_seen;
uint64_t g_sql_total = 0;
std::atomic<int> g_races{0};

std::mutex g_pad_mutex;
uint16_t g_pad_previous = 0;
int g_pad_target = 0;
int g_pad_presses = 0;
std::string g_pad_last;
std::atomic<bool> g_pad_active{false};

}  // namespace

void NoteSql(const uint8_t* base, uint32_t sql) {
  if (!REXCVAR_GET(fm4_ai_spike_sql_log) || !InGuest(sql, 1)) {
    return;
  }
  const char* const text = reinterpret_cast<const char*>(base + sql);
  const size_t length = strnlen(text, 4096);
  std::string statement(text, length);
  std::replace(statement.begin(), statement.end(), '\n', ' ');
  std::replace(statement.begin(), statement.end(), '\r', ' ');
  uint64_t count, total;
  {
    const std::lock_guard lock(g_sql_mutex);
    count = ++g_sql_seen[statement];
    total = ++g_sql_total;
  }
  if (count <= 3 || count % 500 == 0) {
    REXLOG_INFO("AI spike SQL #{} (x{}): {}", total, count,
                statement.size() > 1500 ? statement.substr(0, 1500) + "..." : statement);
  }
}

void NoteGrid(uint8_t* base, uint32_t begin, uint32_t end) {
  const bool log = REXCVAR_GET(fm4_ai_spike_grid_log);
  const bool reverse = REXCVAR_GET(fm4_ai_spike_grid_reverse);
  if ((!log && !reverse) || end <= begin || !InGuest(begin, end - begin) ||
      end - begin > 64 * kEntrySize || (end - begin) % kEntrySize != 0) {
    return;
  }
  const uint32_t count = (end - begin) / kEntrySize;
  const int race = ++g_races;
  const uint32_t settings = Word(base, begin + 8);
  if (log && InGuest(settings, kSkipFront + 1)) {
    REXLOG_INFO("AI spike S2 grid #{}: {} cars, ordering type {}, teams {}, interleave {}, "
                "human at index {} (settings {:08X})",
                race, count, base[settings + kOrderingType], base[settings + kTeams],
                base[settings + kInterleave], base[settings + kSkipFront], settings);
  }
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t entry = begin + i * kEntrySize;
    const uint32_t player = Word(base, entry);
    if (!InGuest(player, kPlayerPi + 4)) {
      REXLOG_INFO("AI spike S2 grid #{}:   entry {}: player {:08X} out of range", race, i, player);
      continue;
    }
    const uint8_t slot = base[player + kGridSlot];
    if (log) {
      REXLOG_INFO("AI spike S2 grid #{}:   entry {}: player {:08X} vtable {:08X}, key {:.3f}, "
                  "slot {}, team {}, PI {:.1f}",
                  race, i, player, Word(base, player), Float(base, entry + 4), slot,
                  base[player + kGridTeam], Float(base, player + kPlayerPi));
    }
    if (reverse && slot < count) {
      base[player + kGridSlot] = uint8_t(count - 1 - slot);
    }
  }
  if (reverse) {
    REXLOG_INFO("AI spike S2 grid #{}: slots reversed ({} cars)", race, count);
  }
}

uint32_t NoteRacePayout(uint32_t amount) {
  const int32_t bonus = REXCVAR_GET(fm4_ai_spike_credits_bonus);
  if (bonus <= 0 && !REXCVAR_GET(fm4_ai_spike_sql_log) && !REXCVAR_GET(fm4_ai_spike_grid_log)) {
    return amount;
  }
  const uint32_t result = bonus > 0 ? amount + uint32_t(bonus) : amount;
  REXLOG_INFO("AI spike S3: race winnings {} CR, paying {} CR", amount, result);
  return result;
}

void NotePadRead(uint8_t* base, uint32_t state, uint32_t result, bool menus) {
  if (!REXCVAR_GET(fm4_ai_spike_pad_grab)) {
    g_pad_active.store(false, std::memory_order_relaxed);
    return;
  }
  g_pad_active.store(menus, std::memory_order_relaxed);
  if (result != 0 || !menus) {
    return;
  }
  // X_INPUT_STATE: packet number, then the big-endian buttons word; the D-pad is its low 4 bits.
  uint8_t* const buttons = base + state + 4;
  const uint16_t dpad = buttons[1] & 0x0F;
  {
    const std::lock_guard lock(g_pad_mutex);
    const uint16_t pressed = dpad & ~g_pad_previous;
    g_pad_previous = dpad;
    if (pressed) {
      static constexpr const char* kNames[] = {"UP", "DOWN", "LEFT", "RIGHT"};
      for (int bit = 0; bit < 4; ++bit) {
        if (pressed & (1 << bit)) {
          ++g_pad_presses;
          if (bit == 2) {
            g_pad_target = (g_pad_target + 7) % 8;
          } else if (bit == 3) {
            g_pad_target = (g_pad_target + 1) % 8;
          }
          g_pad_last = kNames[bit];
          REXLOG_INFO("AI spike S5: D-pad {} taken by the panel (target {}, {} presses); the "
                      "game sees no D-pad",
                      kNames[bit], g_pad_target + 1, g_pad_presses);
        }
      }
    }
  }
  buttons[1] &= uint8_t(~0x0F);
}

std::string Panel() {
  if (!g_pad_active.load(std::memory_order_relaxed)) {
    return {};
  }
  const std::lock_guard lock(g_pad_mutex);
  return fmt::format("SPIKE S5 rival picker: target {} of 8  (D-pad left/right, {} presses{})",
                     g_pad_target + 1, g_pad_presses,
                     g_pad_last.empty() ? std::string() : ", last " + g_pad_last);
}

}  // namespace fm4_static_recomp::aicareerspike
