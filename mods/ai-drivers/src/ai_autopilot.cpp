// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
//
// The career spikes' test autopilot (ai_autopilot.h): the AI car nearest ahead at the start
// leaves a trail of points with its speed; the player's car steers at a point on that trail a
// little ahead of it and keeps a share of the speed the AI car had there, braking in time for
// the slower points ahead.
#include "ai_autopilot.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <optional>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>

#include "car_radar_game.h"

REXCVAR_DEFINE_BOOL(fm4_ai_spike_autopilot, false, "Forza Motorsport 4",
                    "Diagnostics (career spikes): drive the player's car along the path of the "
                    "AI car ahead, so a scripted race finishes");
REXCVAR_DEFINE_DOUBLE(fm4_ai_spike_autopilot_pace, 0.75, "Forza Motorsport 4",
                      "Diagnostics (career spikes): the share of the AI car's speed the "
                      "autopilot keeps");

namespace fm4_static_recomp::aiautopilot {
namespace {

using carradar::Vec3;

constexpr float kSpacing = 2.0f;     // metres between trail points
constexpr float kDecel = 6.0f;       // m/s^2 the autopilot plans to brake at
constexpr float kPlanAhead = 160.0f; // metres of trail checked for slower points

struct Point {
  Vec3 p;
  float speed;
};

float Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Sub(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
float Length(const Vec3& a) { return std::sqrt(Dot(a, a)); }

struct State {
  int lead = -1;  // index in the radar's others
  std::vector<Point> trail;
  size_t index = 0;
  double clock = 0, next_log = 0;
  bool active = false;
  PadInput input;
};
State g_state;
std::mutex g_mutex;  // g_state.input/active for the pad hook

void Reset(const char* why) {
  if (g_state.active || !g_state.trail.empty()) {
    REXLOG_INFO("AI spike autopilot: off ({}), trail {} points", why, g_state.trail.size());
  }
  const std::lock_guard lock(g_mutex);
  g_state = State{};
}

}  // namespace

bool Enabled() { return REXCVAR_GET(fm4_ai_spike_autopilot); }

void Tick(double step_seconds) {
  if (!Enabled()) {
    if (g_state.active) {
      Reset("cvar off");
    }
    return;
  }
  const std::optional<carradar::PilotView> view = carradar::Pilot();
  if (!view || view->others.empty()) {
    if (g_state.active || !g_state.trail.empty()) {
      Reset("no race");
    }
    return;
  }
  g_state.clock += step_seconds;
  const Vec3& me = view->player.position;
  const float speed = Length(view->velocity);

  // The lead: the AI car nearest ahead on the grid (within 40 m), chosen before anyone moves.
  if (g_state.lead >= int(view->others.size())) {
    g_state.lead = -1;
  }
  if (g_state.lead < 0) {
    float best = 40.0f;
    for (size_t i = 0; i < view->others.size(); ++i) {
      const Vec3 d = Sub(view->others[i].position, me);
      if (Dot(d, view->player.forward) > 2.0f && Length(d) < best) {
        best = Length(d);
        g_state.lead = int(i);
      }
    }
    if (g_state.lead < 0) {
      return;  // not on the grid yet (the intro shows the cars elsewhere)
    }
    REXLOG_INFO("AI spike autopilot: following AI car {} ({:.1f} m ahead)", g_state.lead, best);
  }
  const carradar::PilotCar& lead = view->others[g_state.lead];
  const float lead_speed = Length(lead.velocity);
  if (!g_state.trail.empty() && Length(Sub(lead.position, g_state.trail.back().p)) > 60.0f) {
    // The lead jumped (the cars were placed again): start over.
    REXLOG_INFO("AI spike autopilot: the lead jumped; trail restarted");
    g_state.trail.clear();
    g_state.index = 0;
    g_state.lead = -1;
    return;
  }
  if (lead_speed > 1.0f &&
      (g_state.trail.empty() || Length(Sub(lead.position, g_state.trail.back().p)) >= kSpacing)) {
    g_state.trail.push_back({lead.position, lead_speed});
  }

  PadInput input;
  bool active = view->driving && g_state.trail.size() >= 3;
  if (active) {
    // The nearest trail point, searched near the last one so laps stay in order.
    const size_t n = g_state.trail.size();
    const size_t from = g_state.index > 30 ? g_state.index - 30 : 0;
    const size_t to = std::min(n, g_state.index + 150);
    float nearest = 1e9f;
    for (size_t i = from; i < to; ++i) {
      const float d = Length(Sub(g_state.trail[i].p, me));
      if (d < nearest) {
        nearest = d;
        g_state.index = i;
      }
    }
    const float lookahead = std::clamp(6.0f + 0.6f * speed, 8.0f, 40.0f);
    const size_t target_index = g_state.index + size_t(lookahead / kSpacing);
    const Vec3 target = target_index < n ? g_state.trail[target_index].p : lead.position;
    const Vec3 d = Sub(target, me);
    const float lateral = Dot(d, view->player.right);
    const float ahead = Dot(d, view->player.forward);
    const float angle = std::atan2(lateral, ahead);
    const float steer = std::clamp(angle * 2.5f, -1.0f, 1.0f);
    input.left_x = int16_t(steer * 32767.0f);

    // Speed: a share of the AI car's at each point ahead, braking in time for the slowest.
    const float pace = float(std::clamp(REXCVAR_GET(fm4_ai_spike_autopilot_pace), 0.3, 1.2));
    float wanted = 1e9f;
    for (size_t i = g_state.index; i < n && float(i - g_state.index) * kSpacing < kPlanAhead;
         ++i) {
      // Never below 10 m/s: the first points are laid while the lead is still pulling away.
      const float cap = std::max(g_state.trail[i].speed * pace, 10.0f);
      const float dist = float(i - g_state.index) * kSpacing;
      wanted = std::min(wanted, std::sqrt(cap * cap + 2.0f * kDecel * dist));
    }
    if (target_index >= n) {
      wanted = std::min(wanted, std::max(lead_speed * pace, 15.0f));
    }
    // Far off the trail (a spin, a wall): slow down and steer back.
    if (nearest > 12.0f) {
      wanted = std::min(wanted, 8.0f);
    }
    if (speed < wanted - 1.0f) {
      input.right_trigger = uint8_t(255.0f * std::clamp((wanted - speed) / 5.0f, 0.4f, 1.0f));
    } else if (speed > wanted + 1.0f) {
      input.left_trigger = uint8_t(255.0f * std::clamp((speed - wanted) / 6.0f, 0.3f, 1.0f));
    }
    if (g_state.clock >= g_state.next_log) {
      g_state.next_log = g_state.clock + 5.0;
      REXLOG_INFO("AI spike autopilot: {:.0f} km/h (want {:.0f}), {:.1f} m off the trail "
                  "(point {} of {}), steer {:+.2f}, throttle {} brake {}",
                  speed * 3.6f, std::min(wanted, 999.0f) * 3.6f, nearest, g_state.index, n,
                  steer, input.right_trigger, input.left_trigger);
    }
  }
  const std::lock_guard lock(g_mutex);
  if (active != g_state.active) {
    REXLOG_INFO("AI spike autopilot: {}", active ? "driving" : "waiting");
  }
  g_state.active = active;
  g_state.input = input;
}

bool Input(PadInput& input) {
  if (!Enabled()) {
    return false;
  }
  const std::lock_guard lock(g_mutex);
  if (!g_state.active) {
    return false;
  }
  input = g_state.input;
  return true;
}

}  // namespace fm4_static_recomp::aiautopilot
