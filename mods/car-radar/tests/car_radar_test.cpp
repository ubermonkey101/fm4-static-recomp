// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

#include "car_radar.h"

using namespace fm4_static_recomp::carradar;
using Catch::Approx;

namespace {

// A car on flat ground at (x, z) whose nose points at `yaw` radians from +z toward +x.
Pose Car(float x, float z, float yaw = 0) {
  Pose pose;
  pose.position = {x, 0, z};
  pose.forward = {std::sin(yaw), 0, std::cos(yaw)};
  pose.right = {std::cos(yaw), 0, -std::sin(yaw)};
  pose.up = {0, 1, 0};
  return pose;
}

}  // namespace

TEST_CASE("A car ahead and to the right shows ahead and to the right", "[car_radar]") {
  const auto blip = Relative(Car(0, 0), Car(3, 8), 20);
  REQUIRE(blip);
  CHECK(blip->x == Approx(3));
  CHECK(blip->y == Approx(8));
  CHECK(blip->distance == Approx(std::sqrt(73.0f)));
  CHECK(blip->heading_x == Approx(0).margin(1e-6));
  CHECK(blip->heading_y == Approx(1));
}

TEST_CASE("The radar turns with the player's car", "[car_radar]") {
  // The player faces +x (90 degrees right); a car further along +x is straight ahead.
  const float quarter = 3.14159265f / 2;
  const auto blip = Relative(Car(0, 0, quarter), Car(10, 0, quarter), 20);
  REQUIRE(blip);
  CHECK(blip->x == Approx(0).margin(1e-5));
  CHECK(blip->y == Approx(10));
  CHECK(blip->heading_y == Approx(1));
  // A car at +z is now on the player's left, its nose (along +z) pointing left too.
  const auto left = Relative(Car(0, 0, quarter), Car(0, 5, 0), 20);
  REQUIRE(left);
  CHECK(left->x == Approx(-5));
  CHECK(left->heading_x == Approx(-1));
}

TEST_CASE("Cars outside the range or on another level are left out", "[car_radar]") {
  CHECK_FALSE(Relative(Car(0, 0), Car(0, 25), 20));
  Pose above = Car(0, 5);
  above.position.y = 8;
  CHECK_FALSE(Relative(Car(0, 0), above, 20));
  Pose nan = Car(0, 5);
  nan.position.x = std::nanf("");
  CHECK_FALSE(Relative(Car(0, 0), nan, 20));
}

TEST_CASE("Cars fade toward the edge of the range", "[car_radar]") {
  CHECK(DistanceFade(5, 20) == Approx(1));
  CHECK(DistanceFade(14, 20) == Approx(1));
  CHECK(DistanceFade(17, 20) == Approx(0.5));
  CHECK(DistanceFade(20, 20) == Approx(0));
}

TEST_CASE("The radar comes up at 70 % of the range and holds to 80 %", "[car_radar]") {
  CHECK_FALSE(CarsWantRadar(20, 20, false));  // nothing inside the range
  CHECK_FALSE(CarsWantRadar(15, 20, false));  // inside the range, not yet close enough
  CHECK(CarsWantRadar(13.9f, 20, false));
  CHECK(CarsWantRadar(15, 20, true));         // already up: held until 80 %
  CHECK_FALSE(CarsWantRadar(16.1f, 20, true));
  CHECK_FALSE(CarsWantRadar(std::nanf(""), 20, true));
}

TEST_CASE("A car alongside lights its side", "[car_radar]") {
  std::vector<Blip> cars;
  Blip left;
  left.x = -2.2f;
  left.y = 0.5f;
  cars.push_back(left);
  SideWarning w = SideWarnings(cars);
  CHECK(w.left > 0.8f);
  CHECK(w.right == 0);

  // Right behind (not alongside), or two lanes over: nothing.
  Blip behind;
  behind.x = 0.3f;
  behind.y = -4.0f;
  Blip far;
  far.x = 7.0f;
  far.y = 0;
  w = SideWarnings({behind, far});
  CHECK(w.left == 0);
  CHECK(w.right == 0);

  // Its nose just reaching the player's rear wheels: a little.
  Blip arriving;
  arriving.x = 2.5f;
  arriving.y = -4.4f;
  w = SideWarnings({arriving});
  CHECK(w.right > 0);
  CHECK(w.right < 0.5f);
}

TEST_CASE("The radar shows in in-car views, and in the chase views only when asked", "[car_radar]") {
  CHECK(ViewAllowed(CameraView::kInCar, false));
  CHECK_FALSE(ViewAllowed(CameraView::kExternal, false));
  CHECK(ViewAllowed(CameraView::kExternal, true));
  CHECK_FALSE(ViewAllowed(CameraView::kUnknown, true));
}

TEST_CASE("The radar fades in and out without popping", "[car_radar]") {
  Fader fader;
  CHECK(fader.Update(true, 0.1f) == Approx(0.5));
  CHECK(fader.Update(true, 0.1f) == Approx(1));
  CHECK(fader.Update(false, 0.1f) == Approx(0.8));
  // A long hitch counts as at most a tenth of a second.
  CHECK(fader.Update(false, 5.0f) == Approx(0.6));
}
