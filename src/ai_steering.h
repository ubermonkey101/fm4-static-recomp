// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
// E6 steering for the AI drivers (PLAN-ai-drivers.md): a defending driver moves across to block
// the car behind, a driver letting a car by moves to the other side. The game steers each AI car
// at a point on its racing line; a hook (Fm4AiSteerTarget) moves that point sideways by the
// offset decided here (SPIKE-ai-emotes.md, R3b). Plain logic, no game memory: src/ai_reactions.cpp
// feeds it each frame and applies what it decides. Covered by tests/ai_reactions_test.cpp.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "ai_reactions_logic.h"

namespace fm4_static_recomp::aireactions {

enum class SteerMove : uint8_t {
  kNone,
  kBlock,   // across to the chaser's side
  kAside,   // to the side away from the chaser, to let it by
  kReturn,  // back to the racing line
};
std::string_view SteerMoveName(SteerMove move);

struct SteerInput {
  CarState car;
  // The car behind it (the chaser), if any.
  bool has_chaser = false;
  CarState chaser;
  int chaser_index = -1;
  SteerMove want = SteerMove::kNone;  // kBlock, kAside or kNone
  float confidence = 0.5f;            // the driver's, 0 to 1: the brave move further
  float magnify = 1.0f;               // 1.5 for the player's rivals
  float steer = 0.0f;                 // the car's own steering output this frame (-1 to 1)
  // 0 to 1: a rookie's moves are late, overshoot and wobble.
  float sloppiness = 0.0f;
  float scale = 1.0f;  // the debug view's intensity: how far the moves go
  // Metres added on top of the move (a mistake running wide), before the corner scale.
  float extra = 0.0f;
};

struct SteerEvent {
  enum class Kind : uint8_t { kStart, kEnd, kCancel };
  Kind kind = Kind::kStart;
  double time = 0;
  int car = -1;
  int against = -1;
  SteerMove move = SteerMove::kNone;
  float offset = 0;  // metres left of the line: where it was
  float peak = 0;    // the largest offset of the move (ends and cancels)
  std::string why;   // cancels
};

struct SteeringOptions {
  float max_offset = 3.0f;      // metres, before the rivals' magnify
  float aside_offset = 2.5f;
  float block_rate = 1.5f;      // metres per second across
  float block_rate_urgent = 3.0f;  // when the chaser closes fast or gets a nose alongside
  float aside_rate = 1.5f;
  float return_rate = 1.5f;
  float behind_range = 25.0f;   // metres: a chaser further back is not blocked
  float alongside = 4.0f;       // metres: the chaser's nose this close stops the move across
  float closing_urgent = 5.0f;  // metres per second of closing speed for the urgent rate
  float steer_full = 0.2f;      // the car's steering below this: the whole offset
  float steer_none = 0.6f;      // above this: none (a corner)
  float scale_rate = 2.0f;      // how fast the corner scale follows the steering, per second
  float slow_speed = 12.0f;     // m/s: slower than this while off the line, the move is cancelled
  float slow_offset = 1.0f;     // metres: what counts as off the line for that
  double wall_cooldown = 20.0;  // seconds without moves after a wall hit or a slow-down
  double contact_cooldown = 5.0;
};

class Steering {
 public:
  using Options = SteeringOptions;
  Steering() : Steering(Options{}) {}
  explicit Steering(Options options) : options_(options) {}

  void Reset(size_t car_count);
  // Each frame for each AI car (index > 0). Returns starts, ends and cancels.
  std::vector<SteerEvent> Update(double time, double step_seconds, size_t car,
                                 const SteerInput& input);
  // A wall hit or a contact: back to the line, no moves for a while.
  std::vector<SteerEvent> Cancel(double time, size_t car, std::string_view why, bool wall);

  // Metres left of the racing line to steer at now (with the corner scale applied).
  float Offset(size_t car) const;
  SteerMove Move(size_t car) const;
  float Scale(size_t car) const;

  // Where a car's target lies across, in metres to the left of the car's direction of travel
  // (positive left), and how far ahead (negative behind).
  static float Left(const CarState& car, const Vec3& point);
  static float Ahead(const CarState& car, const Vec3& point);

 private:
  struct State {
    SteerMove move = SteerMove::kNone;
    float offset = 0;   // before the corner scale
    float scale = 1;
    float side = 0;     // the side an aside move keeps to: +1 left, -1 right
    float aim = 0;      // the target a sloppy driver is steering for, updated late
    double next_aim = -1e9;
    float wobble = 0;   // the sloppy wobble, metres
    float extra = 0;
    float peak = 0;
    int against = -1;
    double blocked_until = -1e9;
  };
  Options options_;
  std::vector<State> cars_;
};

}  // namespace fm4_static_recomp::aireactions
