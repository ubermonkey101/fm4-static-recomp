// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <cstdint>
#include <map>
#include <span>
#include <vector>

namespace fm4_static_recomp {

// fm4_debug_hud_diff: finds where FM4 keeps a HUD option. Guest memory is copied when the
// race's HUD options screen opens and compared when it closes. Toggling the same option on
// every visit leaves its byte as one of the few that changed between two small values (an
// option's index or a flag) on every visit, back and forth.

// The largest old or new value a candidate byte may hold.
inline constexpr uint8_t kHudDiffMaxValue = 0x0F;

struct HudDiffChange {
  uint32_t address;
  uint8_t before;
  uint8_t after;
};

// The bytes of a region at guest `address` that changed from `before` to `after` with both
// values at most kHudDiffMaxValue, at most `limit` of them.
std::vector<HudDiffChange> DiffSmallBytes(uint32_t address, std::span<const uint8_t> before,
                                          std::span<const uint8_t> after, size_t limit);

// The bytes that toggled on every visit so far: changed from `before` to `after` on this
// visit, and back on the one before. Visit 1 keeps every change; each later visit keeps the
// candidates that changed again, from the previous visit's `after` to its `before`.
struct HudToggle {
  uint8_t before;
  uint8_t after;
};
void NarrowToggles(std::map<uint32_t, HudToggle>& candidates,
                   const std::vector<HudDiffChange>& changes, bool first_visit);

// A guest word that looks like a pointer (its value in [kPointerLow, kPointerEnd)) and where it
// is: entries for an index sorted by value, to find who points near an address.
inline constexpr uint32_t kPointerLow = 0x40000000;
inline constexpr uint32_t kPointerEnd = 0xA0000000;
struct GuestPointer {
  uint32_t value;
  uint32_t address;
};

// Appends the 4-byte aligned big-endian pointer-like words of a region at guest `address`.
void CollectPointers(uint32_t address, std::span<const uint8_t> bytes,
                     std::vector<GuestPointer>& out);

// From an index sorted by value: where the words with a value in [low, high] are, at most
// `limit` of them.
std::vector<GuestPointer> PointersInto(const std::vector<GuestPointer>& sorted, uint32_t low,
                                       uint32_t high, size_t limit);

// A copy of guest memory: committed, readable ranges, sorted by address.
struct GuestRegion {
  uint32_t address;
  std::vector<uint8_t> bytes;
};
using GuestSnapshot = std::vector<GuestRegion>;

// Whether the guest word at `address` is committed and readable (always true off Windows).
bool GuestWordReadable(uint32_t address);

// Copies the committed, readable guest memory in [first, end) (Windows; empty elsewhere).
GuestSnapshot SnapshotGuest(uint64_t first, uint64_t end);

// Which bytes of `after` differ from `before`, a flag per byte of each of after's regions (by
// region address). Bytes `before` has no copy of count as changed.
using ChangeMask = std::map<uint32_t, std::vector<bool>>;
ChangeMask ChangedBytes(const GuestSnapshot& before, const GuestSnapshot& after);

// A run of adjacent bytes an event changed.
struct ByteRun {
  uint32_t address;
  std::vector<uint8_t> before;
  std::vector<uint8_t> after;
};

// The bytes that changed from `before` to `after` and are not flagged in `noise` (a mask of
// `before`'s regions: bytes that changed on their own just before), as runs, at most `limit`.
std::vector<ByteRun> EventChanges(const GuestSnapshot& before, const GuestSnapshot& after,
                                  const ChangeMask& noise, size_t limit);

// Drops the runs whose bytes in `later` are no longer what the event left (still changing).
void DropUnsettled(std::vector<ByteRun>& runs, const GuestSnapshot& later);

// Copies the committed, readable guest memory at the screen's opening.
void HudDiffOpen();
// Compares with the copy and logs the candidates.
void HudDiffClose();

}  // namespace fm4_static_recomp
