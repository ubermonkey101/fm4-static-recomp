#include <catch2/catch_test_macros.hpp>

#include "hud_toggle.h"

using fm4_static_recomp::HudTimersToggle;
using Action = HudTimersToggle::Action;

TEST_CASE("Lap time and position starts hidden and flips on each press", "[hud_toggle]") {
  HudTimersToggle toggle;
  CHECK_FALSE(toggle.shown());
  CHECK(toggle.SetupValue() == 0);
  CHECK(toggle.Update(true, true, false) == Action::kShow);
  CHECK(toggle.SetupValue() == 1);
  CHECK(toggle.Update(true, true, false) == Action::kNone);  // held: no repeat
  CHECK(toggle.Update(true, false, false) == Action::kNone);
  CHECK(toggle.Update(true, true, false) == Action::kHide);
  CHECK_FALSE(toggle.shown());
}

TEST_CASE("The toggle ignores presses outside driving", "[hud_toggle]") {
  HudTimersToggle toggle;
  CHECK(toggle.Update(false, true, false) == Action::kNone);
  CHECK(toggle.Update(false, false, true) == Action::kNone);
  // Entering a race with the button still held is not a press.
  CHECK(toggle.Update(false, true, false) == Action::kNone);
  CHECK(toggle.Update(true, true, false) == Action::kNone);
  CHECK_FALSE(toggle.shown());
}

TEST_CASE("The toggle key flips it like the button", "[hud_toggle]") {
  HudTimersToggle toggle;
  CHECK(toggle.Update(true, false, true) == Action::kShow);
  CHECK(toggle.Update(true, false, true) == Action::kHide);
}
