#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <map>
#include <vector>

#include "hud_diff.h"

using fm4_static_recomp::DiffSmallBytes;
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
