// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "ai_steering.h"

#include <algorithm>
#include <cmath>

namespace fm4_static_recomp::aireactions {

std::string_view SteerMoveName(SteerMove move) {
  switch (move) {
    case SteerMove::kNone: return "none";
    case SteerMove::kBlock: return "block";
    case SteerMove::kAside: return "move aside";
    case SteerMove::kReturn: return "back to the line";
  }
  return "?";
}

namespace {

bool Moving(SteerMove move) { return move == SteerMove::kBlock || move == SteerMove::kAside; }

float Toward(float value, float target, float step) {
  if (value < target) {
    return std::min(target, value + step);
  }
  return std::max(target, value - step);
}

}  // namespace

void Steering::Reset(size_t car_count) { cars_.assign(car_count, State{}); }

float Steering::Left(const CarState& car, const Vec3& point) {
  const float speed = std::hypot(car.velocity.x, car.velocity.z);
  if (speed < 1e-3f) {
    return 0.0f;
  }
  const float dx = point.x - car.position.x, dz = point.z - car.position.z;
  return (dx * -car.velocity.z + dz * car.velocity.x) / speed;
}

float Steering::Ahead(const CarState& car, const Vec3& point) {
  const float speed = std::hypot(car.velocity.x, car.velocity.z);
  if (speed < 1e-3f) {
    return 0.0f;
  }
  const float dx = point.x - car.position.x, dz = point.z - car.position.z;
  return (dx * car.velocity.x + dz * car.velocity.z) / speed;
}

std::vector<SteerEvent> Steering::Update(double time, double step_seconds, size_t car,
                                         const SteerInput& input) {
  std::vector<SteerEvent> events;
  if (car >= cars_.size()) {
    cars_.resize(car + 1);
  }
  State& state = cars_[car];
  const float dt = float(std::max(0.0, step_seconds));

  // Corners: less offset while the car steers hard, eased so it does not chase its own steering.
  const float steer = std::fabs(input.steer);
  const float scale_target =
      std::clamp((options_.steer_none - steer) / (options_.steer_none - options_.steer_full), 0.0f,
                 1.0f);
  state.scale = Toward(state.scale, scale_target, options_.scale_rate * dt);

  // Off the line and nearly stopped: off the road or in trouble. Back to the line.
  const float speed = std::hypot(input.car.velocity.x, input.car.velocity.z);
  if (Moving(state.move) && std::fabs(state.offset * state.scale) > options_.slow_offset &&
      speed < options_.slow_speed) {
    return Cancel(time, car, "too slow off the line", true);
  }

  SteerMove want = time < state.blocked_until ? SteerMove::kNone : input.want;
  const float behind = input.has_chaser ? -Ahead(input.car, input.chaser.position) : 0.0f;
  if (!input.has_chaser || behind > options_.behind_range) {
    want = SteerMove::kNone;
  }

  float target = 0.0f;
  float rate = options_.return_rate;
  const float sloppy = std::clamp(input.sloppiness, 0.0f, 1.0f);
  const float scale = std::max(0.0f, input.scale);
  if (want == SteerMove::kBlock) {
    const float limit =
        options_.max_offset * (0.6f + 0.4f * std::clamp(input.confidence, 0.0f, 1.0f)) *
        std::max(1.0f, input.magnify) * scale * (1.0f + 0.35f * sloppy);
    target = std::clamp(Left(input.car, input.chaser.position), -limit, limit);
    const float speed_ahead = speed;
    const float chaser_ahead =
        Ahead(input.car, Vec3{input.car.position.x + input.chaser.velocity.x, 0.0f,
                              input.car.position.z + input.chaser.velocity.z});
    const float closing = chaser_ahead - speed_ahead;
    const bool urgent = closing >= options_.closing_urgent || behind < 2.0f * options_.alongside;
    rate = urgent ? options_.block_rate_urgent : options_.block_rate;
    if (behind < options_.alongside) {
      // A nose alongside: moving across now is a swipe. Hold where it is.
      target = state.offset;
    }
  } else if (want == SteerMove::kAside) {
    if (state.move != SteerMove::kAside) {
      // Away from the chaser: if it is to the left, go right.
      const float chaser_left = Left(input.car, input.chaser.position);
      state.side = chaser_left >= 0.0f ? -1.0f : 1.0f;
    }
    target = state.side * options_.aside_offset * scale * (1.0f + 0.35f * sloppy);
    rate = options_.aside_rate;
  }
  if (sloppy > 0.0f && want != SteerMove::kNone) {
    // A sloppy driver sees the chaser late and steers for where it was, overshooting.
    if (time >= state.next_aim || state.move != want) {
      state.aim = target * (1.0f + 0.3f * sloppy);
      state.next_aim = time + 0.1 + 0.5 * sloppy;
    }
    target = state.aim;
    rate *= 1.0f - 0.3f * sloppy;
  }

  const SteerMove next = want != SteerMove::kNone ? want
                         : state.offset != 0.0f   ? SteerMove::kReturn
                                                  : SteerMove::kNone;
  if (Moving(next) && next != state.move) {
    state.peak = 0;
    state.against = input.chaser_index;
    events.push_back({SteerEvent::Kind::kStart, time, int(car), state.against, next,
                      state.offset * state.scale, 0, {}});
  } else if (Moving(state.move) && !Moving(next)) {
    events.push_back({SteerEvent::Kind::kEnd, time, int(car), state.against, state.move,
                      state.offset * state.scale, state.peak, {}});
  }
  state.move = next;
  state.offset = Toward(state.offset, target, rate * dt);
  // The wobble: half a metre at full sloppiness, while a move is on.
  state.wobble = Moving(next) ? 0.5f * sloppy * float(std::sin(time * 3.8 + double(car))) : 0.0f;
  state.extra = Toward(state.extra, input.extra, 4.0f * dt);
  state.peak = std::max(state.peak, std::fabs(state.offset * state.scale));
  if (state.move == SteerMove::kReturn && state.offset == 0.0f) {
    state.move = SteerMove::kNone;
  }
  return events;
}

std::vector<SteerEvent> Steering::Cancel(double time, size_t car, std::string_view why,
                                         bool wall) {
  std::vector<SteerEvent> events;
  if (car >= cars_.size()) {
    return events;
  }
  State& state = cars_[car];
  if (!Moving(state.move)) {
    return events;
  }
  events.push_back({SteerEvent::Kind::kCancel, time, int(car), state.against, state.move,
                    state.offset * state.scale, state.peak, std::string(why)});
  state.move = state.offset != 0.0f ? SteerMove::kReturn : SteerMove::kNone;
  state.blocked_until = time + (wall ? options_.wall_cooldown : options_.contact_cooldown);
  return events;
}

float Steering::Offset(size_t car) const {
  if (car >= cars_.size()) {
    return 0.0f;
  }
  const State& state = cars_[car];
  // A mistake running wide is not scaled down in corners: that is where it happens.
  return (state.offset + state.wobble) * state.scale + state.extra;
}

SteerMove Steering::Move(size_t car) const {
  return car < cars_.size() ? cars_[car].move : SteerMove::kNone;
}

float Steering::Scale(size_t car) const { return car < cars_.size() ? cars_[car].scale : 1.0f; }

}  // namespace fm4_static_recomp::aireactions
