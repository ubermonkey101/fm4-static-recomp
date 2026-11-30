#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <map>
#include <vector>

#include "hud_diff.h"

using fm4_static_recomp::DiffSmallBytes;
using fm4_static_recomp::CollectPointers;
using fm4_static_recomp::PointersInto;
using fm4_static_recomp::HudToggle;
using fm4_static_recomp::NarrowToggles;

TEST_CASE("HUD diff keeps small-value changes at their guest address", "[hud_diff]") {
  const std::vector<uint8_t> before{0, 1, 2, 0x40, 3, 0x0F};
  const std::vector<uint8_t> after{0, 0, 2, 0x41, 0x20, 0x0E};
  const auto changes = DiffSmallBytes(0x40001000, before, after, 100);
  REQUIRE(changes.size() == 2);
  CHECK(changes[0].address == 0x40001001);
  CHECK(changes[0].before == 1);
  CHECK(changes[0].after == 0);
  CHECK(changes[1].address == 0x40001005);
  CHECK(changes[1].before == 0x0F);
  CHECK(changes[1].after == 0x0E);
}

TEST_CASE("HUD diff stops at its limit and at the shorter copy", "[hud_diff]") {
  const std::vector<uint8_t> before{0, 0, 0, 0};
  const std::vector<uint8_t> after{1, 1, 1};
  CHECK(DiffSmallBytes(0, before, after, 2).size() == 2);
  CHECK(DiffSmallBytes(0, before, after, 100).size() == 3);
}

TEST_CASE("HUD diff keeps only bytes that toggle back and forth on every visit", "[hud_diff]") {
  std::map<uint32_t, HudToggle> candidates;
  NarrowToggles(candidates, {{0x100, 1, 0}, {0x200, 0, 1}, {0x300, 2, 3}}, true);
  CHECK(candidates.size() == 3);
  // 0x100 toggles back, 0x200 does not change, 0x300 moves on instead of back.
  NarrowToggles(candidates, {{0x100, 0, 1}, {0x300, 3, 4}}, false);
  REQUIRE(candidates.size() == 1);
  CHECK(candidates.at(0x100).before == 0);
  CHECK(candidates.at(0x100).after == 1);
  NarrowToggles(candidates, {{0x100, 1, 0}}, false);
  CHECK(candidates.size() == 1);
}

TEST_CASE("HUD diff indexes aligned big-endian pointers and finds those into a range",
          "[hud_diff]") {
  // Region at 0x1002: the aligned words are at 0x1004 and 0x1008 and 0x100C.
  const std::vector<uint8_t> bytes{0x41, 0x85, 0x41, 0x85, 0xF8, 0x00, 0x12, 0x34,
                                   0x56, 0x78, 0x41, 0x85, 0xF8, 0x10};
  std::vector<fm4_static_recomp::GuestPointer> index;
  CollectPointers(0x1002, bytes, index);
  REQUIRE(index.size() == 2);
  std::sort(index.begin(), index.end(),
            [](const auto& a, const auto& b) { return a.value < b.value; });
  const auto found = PointersInto(index, 0x4185F000, 0x4185F80F, 10);
  REQUIRE(found.size() == 1);
  CHECK(found[0].address == 0x1004);
  CHECK(PointersInto(index, 0x4185F000, 0x4185F810, 10).size() == 2);
}

using fm4_static_recomp::ChangedBytes;
using fm4_static_recomp::DropUnsettled;
using fm4_static_recomp::EventChanges;
using fm4_static_recomp::GuestSnapshot;

TEST_CASE("Event diff keeps the bytes the event changed, not the noisy ones", "[hud_diff]") {
  const GuestSnapshot s0{{0x1000, {1, 2, 3, 4, 5, 6}}};
  const GuestSnapshot s1{{0x1000, {1, 9, 3, 4, 5, 6}}};  // 0x1001 changes on its own
  const auto noise = ChangedBytes(s0, s1);
  const GuestSnapshot s2{{0x1000, {1, 8, 7, 7, 5, 0}}};  // the event: 0x1002-3 and 0x1005
  auto runs = EventChanges(s1, s2, noise, 100);
  REQUIRE(runs.size() == 2);
  CHECK(runs[0].address == 0x1002);
  CHECK(runs[0].before == std::vector<uint8_t>{3, 4});
  CHECK(runs[0].after == std::vector<uint8_t>{7, 7});
  CHECK(runs[1].address == 0x1005);

  const GuestSnapshot s3{{0x1000, {1, 8, 7, 7, 5, 1}}};  // 0x1005 keeps changing
  DropUnsettled(runs, s3);
  REQUIRE(runs.size() == 1);
  CHECK(runs[0].address == 0x1002);
}

TEST_CASE("Event diff treats bytes the earlier copy lacks as noise", "[hud_diff]") {
  const GuestSnapshot s0{{0x1000, {1, 2}}};
  const GuestSnapshot s1{{0x1000, {1, 2}}, {0x2000, {5}}};
  const auto noise = ChangedBytes(s0, s1);
  const GuestSnapshot s2{{0x1000, {1, 3}}, {0x2000, {6}}};
  const auto runs = EventChanges(s1, s2, noise, 100);
  REQUIRE(runs.size() == 1);
  CHECK(runs[0].address == 0x1001);
}
