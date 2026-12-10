#include <cmath>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "look_around.h"

using Catch::Approx;
using namespace fm4_static_recomp::lookaround;

TEST_CASE("The stick at rest leaves the look to the game", "[look_around]") {
  StickLook look;
  CHECK_FALSE(look.Yaw({0, 0}).has_value());
  CHECK_FALSE(look.Yaw({0.2f, 0.1f}).has_value());
  CHECK(look.Yaw({0.3f, 0}).has_value());
}

TEST_CASE("A full push turns as far as its direction says", "[look_around]") {
  StickLook look;
  CHECK(*look.Yaw({1, 0}) == Approx(kPi / 2));
  CHECK(*look.Yaw({-1, 0}) == Approx(-kPi / 2));
  CHECK(*look.Yaw({0, 1}) == Approx(0).margin(1e-6));
  CHECK(*look.Yaw({0.7071f, -0.7071f}) == Approx(3 * kPi / 4).epsilon(1e-3));
  CHECK(std::abs(*look.Yaw({0, -1})) == Approx(kPi));
}

TEST_CASE("How far the stick is pushed sets how much of the turn is taken", "[look_around]") {
  StickLook look;
  const float half = kDeadZone + (1 - kDeadZone) / 2;
  CHECK(*look.Yaw({half, 0}) == Approx(kPi / 4));
  CHECK(*look.Yaw({-half, 0}) == Approx(-kPi / 4));
  // Just past the dead zone the turn starts from nothing, so it never jumps.
  CHECK(std::abs(*look.Yaw({kDeadZone + 0.001f, 0})) < 0.01f);
  // Pushing further only ever turns further (from rest: the left push above set the side).
  look = StickLook{};
  float last = 0;
  for (float x = kDeadZone + 0.01f; x <= 1.0f; x += 0.05f) {
    const float yaw = *look.Yaw({x, 0});
    CHECK(yaw >= last);
    last = yaw;
  }
}

TEST_CASE("Sweeping a full push round from right to back turns smoothly", "[look_around]") {
  StickLook look;
  float last = *look.Yaw({1, 0});
  for (int step = 1; step <= 90; ++step) {
    const float angle = kPi / 2 + step * (kPi / 2) / 90;  // right round to down
    const float yaw = *look.Yaw({std::sin(angle), std::cos(angle)});
    CHECK(yaw > last);
    CHECK(yaw - last < 0.05f);
    last = yaw;
  }
  CHECK(last == Approx(kPi));
}

TEST_CASE("Straight down turns over the side last pushed", "[look_around]") {
  StickLook look;
  CHECK(*look.Yaw({0, -0.6f}) > 0);  // right at first
  look.Yaw({-1, 0});
  CHECK(*look.Yaw({0, -0.6f}) < 0);
  // A wobble near the middle keeps the side.
  CHECK(*look.Yaw({0.05f, -0.6f}) < 0);
  look.Yaw({0.6f, -0.6f});
  CHECK(*look.Yaw({0, -0.6f}) > 0);
}

TEST_CASE("The game's fixed look angles", "[look_around]") {
  CHECK(IsFixedLookAngle(0));
  CHECK(IsFixedLookAngle(kPi));
  CHECK(IsFixedLookAngle(-kPi));
  CHECK(IsFixedLookAngle(kPi / 2));
  CHECK(IsFixedLookAngle(-3 * kPi / 4));
  CHECK_FALSE(IsFixedLookAngle(kPi / 2 + 0.01f));
  CHECK_FALSE(IsFixedLookAngle(1.0f));
}

TEST_CASE("Wrapped turns take the short way", "[look_around]") {
  CHECK(WrappedDelta(kPi - 0.1f, -kPi + 0.1f) == Approx(0.2f));
  CHECK(WrappedDelta(0, kPi / 2) == Approx(kPi / 2));
  CHECK(WrappedDelta(kPi / 2, 0) == Approx(-kPi / 2));
}

TEST_CASE("XInput sticks map to -1..1", "[look_around]") {
  CHECK(StickFromXInput(32767, -32768).x == Approx(1));
  CHECK(StickFromXInput(32767, -32768).y == Approx(-1));
  CHECK(StickFromXInput(0, 0).x == 0);
}

TEST_CASE("The head leans from none at a side look to all of it looking back", "[look_around]") {
  CHECK(LeanAmount(0) == 0);
  CHECK(LeanAmount(kPi / 4) == 0);
  CHECK(LeanAmount(kPi / 2) == Approx(0).margin(1e-6));
  CHECK(LeanAmount(3 * kPi / 4) == Approx(0.5f));
  CHECK(LeanAmount(kPi) == Approx(1));
  CHECK(LeanAmount(-3 * kPi / 4) == Approx(0.5f));
  CHECK(LeanOffset(kPi, 0.3f) == Approx(0.3f));
  CHECK(LeanOffset(-kPi, 0.3f) == Approx(-0.3f));
  CHECK(LeanOffset(-3 * kPi / 4, 0.3f) == Approx(-0.15f));
  CHECK(LeanOffset(kPi / 3, 0.3f) == 0);
}

TEST_CASE("The cockpit's stick: a third toward the window, two thirds toward the cabin",
          "[look_around]") {
  // A left-hand-drive car: the window is to the left, the cabin to the right.
  CHECK(*CockpitYaw({0, 1}, 1) == Approx(0).margin(1e-6));
  CHECK(*CockpitYaw({1, 0}, 1) == Approx(kPi / 2));    // right: across the cabin
  CHECK(*CockpitYaw({-1, 0}, 1) == Approx(-kPi / 2));  // left: out of the window
  // Full down is always straight back over the cabin side.
  CHECK(*CockpitYaw({0, -1}, 1) == Approx(kPi));
  CHECK(*CockpitYaw({-0.001f, -1}, 1) == Approx(kPi).epsilon(1e-2));
  // On round past down toward the window the look goes past 180 ...
  const float a = 220 * kPi / 180;  // the stick's direction, clockwise from up
  CHECK(*CockpitYaw({std::sin(a), std::cos(a)}, 1) == Approx(a).epsilon(1e-3));
  // ... until the window's third, 120 degrees toward it, where it meets the window's turn.
  const float b = 239 * kPi / 180, c = 241 * kPi / 180;
  CHECK(*CockpitYaw({std::sin(b), std::cos(b)}, 1) == Approx(b).epsilon(1e-3));
  CHECK(*CockpitYaw({std::sin(c), std::cos(c)}, 1) == Approx(c - 2 * kPi).epsilon(1e-3));
  // A right-hand-drive car is the mirror.
  CHECK(*CockpitYaw({-1, 0}, -1) == Approx(-kPi / 2));
  CHECK(*CockpitYaw({0, -1}, -1) == Approx(-kPi));
  CHECK(*CockpitYaw({std::sin(-a), std::cos(-a)}, -1) == Approx(-a).epsilon(1e-3));
  // The dead zone and the push still set how much of the turn is taken.
  CHECK_FALSE(CockpitYaw({0.1f, 0}, 1).has_value());
  const float half = kDeadZone + (1 - kDeadZone) / 2;
  CHECK(*CockpitYaw({0, -half}, 1) == Approx(kPi / 2));
}

TEST_CASE("The cockpit leans toward the cabin looking back over it", "[look_around]") {
  CHECK(CockpitLean(0, 1, 0.3f) == 0);
  CHECK(CockpitLean(kPi / 2, 1, 0.3f) == Approx(0).margin(1e-6));
  CHECK(CockpitLean(kPi, 1, 0.3f) == Approx(0.3f));
  CHECK(CockpitLean(-kPi, 1, 0.3f) == Approx(0.3f));       // 180 either way is the cabin's
  CHECK(CockpitLean(-160 * kPi / 180, 1, 0.3f) == Approx(0.3f));  // 200: past straight back
  CHECK(CockpitLean(-110 * kPi / 180, 1, 0.3f) == Approx(-0.3f * 20 / 90).epsilon(1e-3));  // window
  CHECK(CockpitLean(kPi, -1, 0.3f) == Approx(-0.3f));      // right-hand drive: cabin to the left
  CHECK(InteriorYaw(-160 * kPi / 180, 1) == Approx(200 * kPi / 180).epsilon(1e-4));
  CHECK(InteriorSide(-0.35f, -1) == 1);
  CHECK(InteriorSide(0.35f, 1) == -1);
  CHECK(InteriorSide(0.02f, -1) == -1);
}
