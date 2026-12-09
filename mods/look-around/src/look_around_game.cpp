// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "look_around_game.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <optional>
#include <unordered_set>

#include <rex/cvar.h>
#include <rex/input/input.h>
#include <rex/input/input_system.h>
#include <rex/logging.h>

#include "look_around.h"

REXCVAR_DEFINE_BOOL(fm4_look_around, true, "Forza Motorsport 4",
                    "Look around mod (Rev 1): the right stick turns the current camera about its "
                    "own pivot, as far as it is pushed, and the cockpit stays drawn when looking "
                    "back; false gives the game's own fixed look directions");

REXCVAR_DEFINE_DOUBLE(fm4_look_around_lean, 0.3, "Forza Motorsport 4",
                      "Look around mod: how far in metres the head leans toward the side it "
                      "looks over in the cockpit, none at a side look rising to this looking "
                      "straight back, 0 to 0.6");

namespace fm4_static_recomp::lookaround {
namespace {

// The game's angle spring (sub_822BBCC0): +0 a byte that sets the angle straight to a target
// beyond 45 degrees (the cockpit's and chase cameras' look have it), +4 the angle, +8 its stiffness, +12 its
// damping, +16 a byte that sets the angle straight to pi, +20 the target.
constexpr uint32_t kSpringJumpsPast45 = 0;
constexpr uint32_t kSpringAngle = 4;
constexpr uint32_t kSpringSnapBack = 16;
constexpr uint32_t kSpringTarget = 20;
constexpr uint32_t kCockpitSpring = 0xE4;
constexpr uint32_t kChaseSpring = 0x108;

float LoadFloat(const uint8_t* base, uint32_t address) {
  uint32_t word;
  std::memcpy(&word, base + address, 4);
  return std::bit_cast<float>(std::byteswap(word));
}

void StoreFloat(uint8_t* base, uint32_t address, float value) {
  const uint32_t word = std::byteswap(std::bit_cast<uint32_t>(value));
  std::memcpy(base + address, &word, 4);
}

uint32_t LoadWord(const uint8_t* base, uint32_t address) {
  uint32_t word;
  std::memcpy(&word, base + address, 4);
  return std::byteswap(word);
}

std::optional<Stick> PlayerStick() {
  rex::input::InputSystem* const input = rex::input::InputSystem::Live();
  if (!input) {
    return std::nullopt;
  }
  rex::input::X_INPUT_STATE state = {};
  using rex::X_RESULT;  // X_ERROR_SUCCESS expands to an unqualified cast
  if (input->GetState(0, &state) != X_ERROR_SUCCESS) {
    return std::nullopt;
  }
  return StickFromXInput(int16_t(state.gamepad.thumb_rx), int16_t(state.gamepad.thumb_ry));
}

using Clock = std::chrono::steady_clock;

// One camera kind's look, for the log: what changed since the last line, and a line a second
// while the stick turns it.
struct LookLog {
  const char* name;
  uint32_t camera = 0;
  uint32_t vtable = 0;
  bool stick = false;
  float game_target = 0;
  Clock::time_point next_sample{};

  void Note(const uint8_t* base, uint32_t camera_now, uint32_t spring, bool stick_now,
            Stick s, float game, float target, bool snap_back, uint32_t& last_camera) {
    const uint32_t vtable_now = LoadWord(base, camera_now);
    const auto now = Clock::now();
    const float angle = LoadFloat(base, spring + kSpringAngle);
    // Every switch of camera (of either kind), stick or game target, and while the look is
    // still turning a line every 0.1 s (a second when it has arrived), so the easing shows.
    const bool changed = camera_now != last_camera || vtable_now != vtable ||
                         stick_now != stick ||
                         std::abs(WrappedDelta(game, game_target)) > 1e-3f || snap_back;
    const bool turning = std::abs(WrappedDelta(angle, target)) > 0.5f * kPi / 180;
    if (!changed && now < next_sample) {
      return;
    }
    if (!changed && !turning && !stick_now) {
      return;
    }
    last_camera = camera_now;
    REXLOG_INFO(
        "Look around: {} camera {:08X} (vtable {:08X}) stick {} ({:+.2f}, {:+.2f}) game target "
        "{:+.1f} deg{} -> target {:+.1f} deg, angle {:+.1f} deg",
        name, camera_now, vtable_now, stick_now ? "on" : "off", s.x, s.y, game * 180 / kPi,
        snap_back ? " (game's snap to 180 cleared)" : "", target * 180 / kPi, angle * 180 / kPi);
    camera = camera_now;
    vtable = vtable_now;
    stick = stick_now;
    game_target = game;
    next_sample = now + (turning ? std::chrono::milliseconds(100) : std::chrono::seconds(1));
  }
};

thread_local StickLook t_cockpit_look;
thread_local StickLook t_chase_look;
thread_local LookLog t_cockpit_log{"cockpit"};
thread_local LookLog t_chase_log{"chase"};
thread_local uint32_t t_last_camera = 0;
thread_local std::unordered_set<uint32_t> t_eased_cameras;
// The cockpit cameras (CCamDriver and the class that shares its activation).
constexpr uint32_t kDriverVtables[] = {0x82004D0C, 0x82004F44};
std::atomic<uint32_t> g_kept_drawn_camera{0};
thread_local float t_logged_lean = 0;
thread_local Clock::time_point t_next_lean_log{};

bool IsDriverCamera(const uint8_t* base, uint32_t camera) {
  const uint32_t vtable = LoadWord(base, camera);
  return vtable == kDriverVtables[0] || vtable == kDriverVtables[1];
}
thread_local uint32_t t_cockpit_spring = 0;
thread_local uint32_t t_chase_spring = 0;
thread_local bool t_logged_state = false;
thread_local bool t_logged_enabled = false;
thread_local uint32_t t_fixed_view_camera = 0;

void LogState() {
  const bool enabled = Enabled();
  if (t_logged_state && t_logged_enabled == enabled) {
    return;
  }
  REXLOG_INFO("Look around: {}", enabled ? "on (right stick turns the camera about its pivot)"
                                         : "off (the game's own look directions)");
  t_logged_state = true;
  t_logged_enabled = enabled;
}

// The stick's yaw replaces the game's target; with the stick at rest the game's own target is
// kept (the look-back button, the camera's return ahead), and its snap to 180 becomes a turn.
void Step(uint8_t* base, uint32_t camera, uint32_t spring, StickLook& look, LookLog& log) {
  const std::optional<Stick> stick = PlayerStick();
  const std::optional<float> yaw = stick ? look.Yaw(*stick) : std::nullopt;
  const float game = LoadFloat(base, spring + kSpringTarget);
  const bool snap_back = base[spring + kSpringSnapBack] != 0;
  float target = game;
  if (base[spring + kSpringJumpsPast45]) {
    base[spring + kSpringJumpsPast45] = 0;
    if (t_eased_cameras.insert(camera).second) {
      REXLOG_INFO("Look around: camera {:08X} (vtable {:08X}) turns its look past 45 degrees "
                  "with its spring now, not in one jump",
                  camera, LoadWord(base, camera));
    }
  }
  if (snap_back) {
    base[spring + kSpringSnapBack] = 0;
    target = kPi;
  }
  if (yaw) {
    target = *yaw;
  }
  StoreFloat(base, spring + kSpringTarget, target);
  log.Note(base, camera, spring, yaw.has_value(), stick.value_or(Stick{}), game, target,
           snap_back, t_last_camera);
}

}  // namespace

bool Enabled() { return REXCVAR_GET(fm4_look_around); }

void CockpitLookStep(uint8_t* base, uint32_t camera) {
  LogState();
  if (!Enabled()) {
    t_cockpit_spring = 0;
    return;
  }
  t_cockpit_spring = camera + kCockpitSpring;
  Step(base, camera, t_cockpit_spring, t_cockpit_look, t_cockpit_log);
}

bool SkipFixedLookView(uint8_t* base, uint32_t camera) {
  if (!Enabled()) {
    return false;
  }
  const float angle = LoadFloat(base, camera + kCockpitSpring + kSpringAngle);
  const bool fixed = IsFixedLookAngle(angle) && std::abs(angle) > 0.5f;
  if (fixed != (t_fixed_view_camera == camera)) {
    if (fixed) {
      REXLOG_INFO("Look around: camera {:08X} settled at {:+.1f} deg; the game's view from "
                  "outside the car is skipped, the eye stays in place",
                  camera, angle * 180 / kPi);
    }
    t_fixed_view_camera = fixed ? camera : 0;
  }
  return true;
}

void ChaseLookStep(uint8_t* base, uint32_t camera, bool mouse_look) {
  LogState();
  if (!Enabled() || mouse_look) {
    t_chase_spring = 0;
    return;
  }
  t_chase_spring = camera + kChaseSpring;
  Step(base, camera, t_chase_spring, t_chase_look, t_chase_log);
}

bool KeepCockpitDrawn(const uint8_t* base, uint32_t camera) {
  if (!Enabled() || !camera) {
    return false;
  }
  if (!IsDriverCamera(base, camera)) {
    return false;
  }
  const float angle = LoadFloat(base, camera + kCockpitSpring + kSpringAngle);
  const bool away = std::abs(angle) > kPi / 4;
  if (away && g_kept_drawn_camera.exchange(camera, std::memory_order_relaxed) != camera) {
    REXLOG_INFO("Look around: cockpit camera {:08X} looks {:+.1f} deg away; the cockpit stays "
                "drawn (the game would hide the car past 45 deg)",
                camera, angle * 180 / kPi);
  }
  return true;
}

void LeanEye(uint8_t* base, uint32_t camera, uint32_t eye) {
  if (!Enabled() || !IsDriverCamera(base, camera)) {
    return;
  }
  const float full = float(std::clamp(REXCVAR_GET(fm4_look_around_lean), 0.0, 0.6));
  const float angle = LoadFloat(base, camera + kCockpitSpring + kSpringAngle);
  const float lean = LeanOffset(angle, full);
  if (lean != 0) {
    StoreFloat(base, eye, LoadFloat(base, eye) + lean);
  }
  // The lean as it changes, at most every 0.1 s, and when it returns to none.
  const auto now = Clock::now();
  if ((std::abs(lean - t_logged_lean) > 0.005f && now >= t_next_lean_log) ||
      (lean == 0 && t_logged_lean != 0)) {
    REXLOG_INFO("Look around: cockpit camera {:08X} at {:+.1f} deg leans {:+.3f} m ({:.0f}% of "
                "{:.2f} m)",
                camera, angle * 180 / kPi, lean, LeanAmount(angle) * 100, full);
    t_logged_lean = lean;
    t_next_lean_log = now + std::chrono::milliseconds(100);
  }
}

bool KeepEasing(uint32_t spring) {
  return Enabled() && spring != 0 && (spring == t_cockpit_spring || spring == t_chase_spring);
}

}  // namespace fm4_static_recomp::lookaround
