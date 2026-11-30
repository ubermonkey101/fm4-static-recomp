#include <catch2/catch_test_macros.hpp>

#include "hud_mod_events.h"

using fm4_static_recomp::hudmod::UiEventHash;
using fm4_static_recomp::hudmod::UiEventName;

TEST_CASE("UI event hashes match the game's", "[hud_mod]") {
  // Hashes the game itself sent in a race (logged at Rev 1 0x822B1D58).
  CHECK(UiEventHash("HIDE_TIMERS") == 0x2FC18435u);
  CHECK(UiEventHash("SB_MODE_TIME") == 0x38E99227u);
  CHECK(UiEventHash("HIDE") == 0x00AD6DFEu);
  CHECK(UiEventHash("HIDDEN") == 0x179BBF36u);
  CHECK(UiEventHash("SHOWN") == 0x519E02AFu);
  CHECK(UiEventHash("") == 0u);
}

TEST_CASE("UI event names are found by hash", "[hud_mod]") {
  CHECK(UiEventName(UiEventHash("HIDE_TIMERS")) == "HIDE_TIMERS");
  CHECK(UiEventName(UiEventHash("SB_LINES_3")) == "SB_LINES_3");
  CHECK(UiEventName(0x12345678u).empty());
}
