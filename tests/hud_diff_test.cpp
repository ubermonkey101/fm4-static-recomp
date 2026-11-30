#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <vector>

#include "hud_diff.h"

using fm4_static_recomp::DiffSmallBytes;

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
