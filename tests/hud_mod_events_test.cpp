#include <catch2/catch_test_macros.hpp>

#include "hud_mod_events.h"

using fm4_static_recomp::hudmod::UiEventHash;
using fm4_static_recomp::hudmod::UiEventName;

TEST_CASE("UI event hashes match the game's", "[hud_mod]") {
  // The hashes the game's own hash function gave in a race log (Rev 1 0x822A27C0).
  CHECK(UiEventHash("HIDE") == 0x3A213282u);
  CHECK(UiEventHash("SHOW") == 0x39791DFDu);
  CHECK(UiEventHash("HIDDEN") == 0x1873134Au);
  CHECK(UiEventHash("HIDE_TIMERS") == 0x33111E8Bu);
  CHECK(UiEventHash("") == 0u);
}

TEST_CASE("UI event names are found by hash", "[hud_mod]") {
  CHECK(UiEventName(UiEventHash("HIDE_TIMERS")) == "HIDE_TIMERS");
  CHECK(UiEventName(UiEventHash("SB_LINES_3")) == "SB_LINES_3");
  CHECK(UiEventName(0x12345678u).empty());
}
